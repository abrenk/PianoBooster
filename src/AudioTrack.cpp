/*!
    @file           AudioTrack.cpp

    @brief          Plays an audio file in sync with the MIDI song (see AudioTrack.h).

    This file is part of the PianoBooster application (GPL-3.0-or-later).
*/

#include "AudioTrack.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>
#include <cmath>
#ifdef __linux__
#include <signal.h>
#include <sys/prctl.h>
#endif

#include "Util.h"

static const int CHECK_INTERVAL_MS = 250;   // how often the position is checked
static const int SETTLE_MS = 700;           // no corrections right after start/seek
static const double MAX_DRIFT_MS = 150.0;   // larger drift is corrected by a seek

CAudioTrack::CAudioTrack()
    : m_ppqn(96), m_proc(nullptr), m_sock(nullptr), m_connected(false),
      m_running(false), m_rate(1.0), m_speed(1.0), m_factor(1.0), m_resyncAt(0), m_target(0), m_nextCheck(0),
      m_requestId(0), m_requestPending(false), m_requestTarget(0), m_driftCount(0)
{
    m_clock.start();
    clearTempoMap(96);
}

CAudioTrack::~CAudioTrack()
{
    if (m_proc)
    {
        if (m_connected)
        {
            send(QJsonArray{"quit"});
            m_sock->flush();
            m_sock->waitForBytesWritten(200);
        }
        if (!m_proc->waitForFinished(500))
        {
            m_proc->kill();
            m_proc->waitForFinished(500);
        }
    }
    delete m_sock;
    delete m_proc;
}

void CAudioTrack::clearTempoMap(int ppqn)
{
    m_ppqn = ppqn > 0 ? ppqn : 96;
    m_tempo.clear();
    m_tempo.push_back({0.0, 0.0, 500000}); // MIDI default: 120 BPM
}

void CAudioTrack::addTempo(double fileTick, int usPerQuarter)
{
    if (usPerQuarter <= 0)
        return;
    Seg &last = m_tempo.back();
    if (fileTick <= last.tick)
    {
        last.us = usPerQuarter;
        return;
    }
    const double ms = last.ms + (fileTick - last.tick) * last.us / 1000.0 / m_ppqn;
    m_tempo.push_back({fileTick, ms, usPerQuarter});
}

const CAudioTrack::Seg &CAudioTrack::segAt(double fileTick) const
{
    size_t lo = 0, hi = m_tempo.size();
    while (hi - lo > 1)
    {
        const size_t mid = (lo + hi) / 2;
        if (m_tempo[mid].tick <= fileTick)
            lo = mid;
        else
            hi = mid;
    }
    return m_tempo[lo];
}

double CAudioTrack::tickToMs(double fileTick) const
{
    const Seg &s = segAt(fileTick);
    return s.ms + (fileTick - s.tick) * s.us / 1000.0 / m_ppqn;
}

double CAudioTrack::usPerTickAt(double fileTick) const
{
    return static_cast<double>(segAt(fileTick).us) / m_ppqn;
}

void CAudioTrack::load(const QString &midiFile)
{
    m_running = false;
    m_requestPending = false;
    m_file.clear();

    const QFileInfo fi(midiFile);
    const QString base = fi.absolutePath() + "/" + fi.completeBaseName();
    for (const char *ext : {"flac", "wav", "ogg", "opus", "mp3"})
    {
        const QString f = base + "." + ext;
        if (QFileInfo::exists(f))
        {
            m_file = f;
            break;
        }
    }

    if (m_file.isEmpty())
    {
        if (m_connected)
            send(QJsonArray{"stop"});
        return;
    }
    if (!ensureProcess())
    {
        m_file.clear();
        return;
    }
    send(QJsonArray{"set_property", "pause", true});
    send(QJsonArray{"loadfile", m_file, "replace"});
    send(QJsonArray{"set_property", "speed", m_speed});
    ppLogInfo("Audio track %s", qPrintable(m_file));
}

bool CAudioTrack::ensureProcess()
{
    if (m_proc && m_proc->state() == QProcess::Running && m_connected)
        return true;

    delete m_sock;
    m_sock = nullptr;
    delete m_proc;
    m_proc = nullptr;
    m_connected = false;

    QString mpv = qEnvironmentVariable("PB_MPV");
    if (mpv.isEmpty())
        mpv = QStandardPaths::findExecutable("mpv");
    if (mpv.isEmpty())
    {
        ppLogWarn("Audio track: mpv not found");
        return false;
    }

    m_sockPath = QDir::temp().filePath(
        QString("pianobooster-mpv-%1").arg(QCoreApplication::applicationPid()));
    QStringList args{"--idle=yes", "--no-video", "--no-terminal", "--pause",
                     "--keep-open=yes", "--audio-client-name=PianoBooster Audio",
                     "--input-ipc-server=" + m_sockPath};
    const QString extra = qEnvironmentVariable("PB_MPV_ARGS");
    if (!extra.isEmpty())
        args += QProcess::splitCommand(extra);

    m_proc = new QProcess;
    m_proc->setProcessChannelMode(QProcess::ForwardedChannels);
#ifdef __linux__
    // mpv ends with PB, even if PB is killed or crashes
    m_proc->setChildProcessModifier([]() { prctl(PR_SET_PDEATHSIG, SIGTERM); });
#endif
    m_proc->start(mpv, args);
    if (!m_proc->waitForStarted(3000))
    {
        ppLogWarn("Audio track: cannot start %s", qPrintable(mpv));
        return false;
    }

    m_sock = new QLocalSocket;
    QObject::connect(m_sock, &QLocalSocket::readyRead, [this]() { readReplies(); });
    QObject::connect(m_sock, &QLocalSocket::disconnected, [this]() { m_connected = false; });
    for (int i = 0; i < 60 && !m_connected; i++)
    {
        m_sock->connectToServer(m_sockPath);
        if (m_sock->waitForConnected(50))
            m_connected = true;
        else
            QThread::msleep(50);
    }
    if (!m_connected)
        ppLogWarn("Audio track: no connection to mpv at %s", qPrintable(m_sockPath));
    return m_connected;
}

void CAudioTrack::send(const QJsonArray &cmd, int requestId)
{
    if (!m_connected)
        return;
    QJsonObject o{{"command", cmd}};
    if (requestId)
        o["request_id"] = requestId;
    m_sock->write(QJsonDocument(o).toJson(QJsonDocument::Compact) + "\n");
    m_sock->flush();
}

void CAudioTrack::seek(double ms)
{
    send(QJsonArray{"seek", std::max(0.0, ms) / 1000.0, "absolute+exact"});
    m_requestPending = false;
    m_driftCount = 0;
    m_nextCheck = m_clock.elapsed() + SETTLE_MS;
}

void CAudioTrack::setSpeed(double speed)
{
    if (std::fabs(speed - m_speed) > 0.0005)
    {
        m_speed = speed;
        send(QJsonArray{"set_property", "speed", m_speed});
    }
}

void CAudioTrack::update(bool running, double fileTick, double rate)
{
    if (!active())
        return;
    const qint64 now = m_clock.elapsed();
    m_target = tickToMs(fileTick);

    if (std::fabs(rate - m_rate) > 1e-6)
    {
        // speed changed in PB: new nominal rate, keep the learned factor
        m_rate = rate;
        m_history.clear();
        setSpeed(m_rate * m_factor);
        if (m_running) // mpv's buffer still holds audio at the old speed
            m_resyncAt = now + 150;
    }
    if (m_resyncAt && now >= m_resyncAt)
    {
        m_resyncAt = 0;
        if (m_running)
            seek(m_target);
    }

    if (running && !m_running)
    {
        m_running = true;
        m_history.clear();
        seek(m_target);
        setSpeed(m_rate * m_factor);
        send(QJsonArray{"set_property", "pause", false});
    }
    else if (!running && m_running)
    {
        m_running = false;
        m_requestPending = false;
        send(QJsonArray{"set_property", "pause", true});
    }
    if (!m_running)
        return;

    // How fast does PB really advance? (Its timer drops fractions of
    // milliseconds, so it runs a few percent slower than its nominal rate.)
    m_history.push_back({now, m_target});
    while (m_history.size() > 2 && now - m_history.front().first > 3000)
        m_history.pop_front();
    const qint64 span = now - m_history.front().first;
    if (span >= 1500 && m_rate > 0)
    {
        const double measured = (m_target - m_history.front().second) / span / m_rate;
        if (measured > 0.8 && measured < 1.2)
            m_factor = 0.9 * m_factor + 0.1 * measured;
    }

    if (!m_requestPending && now >= m_nextCheck)
    {
        m_requestId++;
        m_requestPending = true;
        m_requestTarget = m_target;
        m_nextCheck = now + CHECK_INTERVAL_MS;
        send(QJsonArray{"get_property", "audio-pts"}, m_requestId);
    }
}

void CAudioTrack::readReplies()
{
    while (m_sock && m_sock->canReadLine())
    {
        const QJsonObject o = QJsonDocument::fromJson(m_sock->readLine()).object();
        if (!m_requestPending || o.value("request_id").toInt() != m_requestId)
            continue;
        m_requestPending = false;
        if (!o.value("data").isDouble() || !m_running)
            continue;
        const double drift = o.value("data").toDouble() * 1000.0 - m_requestTarget;
        if (qEnvironmentVariableIsSet("PB_AUDIO_DEBUG"))
            ppLogInfo("Audio track drift %.0f ms, factor %.4f", drift, m_factor);
        // large drift (twice in a row): jump; small drift: catch up softly by
        // playing up to 8 % faster or slower (pitch stays), gone in 1-2 s
        if (std::fabs(drift) > MAX_DRIFT_MS * std::max(1.0, m_rate))
        {
            if (++m_driftCount >= 2)
                seek(m_target);
            continue;
        }
        m_driftCount = 0;
        const double corr = std::max(-0.08, std::min(0.08, -drift / 1000.0));
        setSpeed(m_rate * m_factor * (1.0 + corr));
    }
}
