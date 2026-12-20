/*!
    @file           AudioTrack.h

    @brief          Plays an audio file (e.g. the original recording) in sync
                    with the MIDI song, using mpv as a slave process.

    Looks for <song>.flac/.wav/.ogg/.opus/.mp3 next to the MIDI file. MIDI time
    0 is audio time 0; the MIDI tempo map defines where each beat is in the
    audio. mpv is controlled through its JSON IPC socket: pause, speed (pitch
    corrected by mpv's scaletempo2) and seek. The playback position is checked
    a few times a second and corrected when it drifts.

    Environment: PB_MPV (path to mpv), PB_MPV_ARGS (extra arguments, e.g.
    "--volume=80 --audio-device=pulse/my-sink").

    This file is part of the PianoBooster application (GPL-3.0-or-later).
*/

#ifndef __AUDIOTRACK_H__
#define __AUDIOTRACK_H__

#include <QString>
#include <QElapsedTimer>
#include <QJsonArray>
#include <deque>
#include <utility>
#include <vector>

class QProcess;
class QLocalSocket;

class CAudioTrack
{
public:
    CAudioTrack();
    ~CAudioTrack();

    // Tempo map of the MIDI file in file ticks (call in order of time)
    void clearTempoMap(int ppqn);
    void addTempo(double fileTick, int usPerQuarter);
    double tickToMs(double fileTick) const;
    double usPerTickAt(double fileTick) const;

    // Load the audio file belonging to this MIDI file (or none)
    void load(const QString &midiFile);
    bool active() const { return !m_file.isEmpty() && m_connected; }

    // running: the song is advancing; fileTick: where the music is (file
    // ticks); rate: song milliseconds per real millisecond
    void update(bool running, double fileTick, double rate);

private:
    struct Seg { double tick; double ms; int us; };
    const Seg &segAt(double fileTick) const;
    bool ensureProcess();
    void send(const QJsonArray &cmd, int requestId = 0);
    void seek(double ms);
    void setSpeed(double speed);
    void readReplies();

    std::vector<Seg> m_tempo;
    int m_ppqn;

    QProcess *m_proc;
    QLocalSocket *m_sock;
    bool m_connected;
    QString m_file;
    QString m_sockPath;

    QElapsedTimer m_clock;
    bool m_running;
    double m_rate;          // nominal: song ms per real ms
    double m_speed;         // speed sent to mpv
    double m_factor;        // PB's real rate / nominal rate (measured)
    std::deque<std::pair<qint64, double>> m_history; // (clock, target)
    qint64 m_resyncAt;      // seek once more after a speed change
    double m_target;        // last wanted audio position (ms)
    qint64 m_nextCheck;     // m_clock time of the next drift check
    int m_requestId;
    bool m_requestPending;
    double m_requestTarget;
    int m_driftCount;
};

#endif // __AUDIOTRACK_H__
