#pragma once

#include <QElapsedTimer>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

class MediaServer;
class QProcess;

// Mirrors this machine's screen, with its sound, on a Roku. gpu-screen-recorder
// captures both into a live stream in a folder, the MediaServer offers that
// folder to the network, and the Roku Remote Player channel plays it, so the
// TV runs a few seconds behind the screen. While it is up this machine's own
// speakers are muted: their sound is on the TV.
class Mirror : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    // What a Mirror works with. real() is this machine's; tests pass stand-ins.
    struct Setup {
        QString recorder;          // gpu-screen-recorder
        QString pactl;             // mutes the speakers; optional
        QString hyprctl;           // says which monitor is in use; optional
        QString folder;            // where the stream is written
        int rokuPort = 8060;
        quint16 mediaPort = 0;     // 0: the MediaServer's usual one
        int watchMs = 5000;        // how often the TV is asked if it still shows the stream
        int lingerMs = 15000;      // how long a stopped stream stays offered

        static Setup real();
    };

    explicit Mirror(MediaServer *server, const Setup &setup = Setup::real(), QObject *parent = nullptr);
    ~Mirror() override;

    bool available() const { return !m_setup.recorder.isEmpty(); }
    bool active() const { return m_state == Up; }
    bool busy() const { return m_state == Starting || m_state == Stopping; }

    // Starts mirroring on the Roku at `ip`, or stops the mirror that is up.
    Q_INVOKABLE void toggle(const QString &ip);
    Q_INVOKABLE void stop();

    // The monitor to capture: the one in use if the recorder can see it,
    // otherwise the first it lists. `listed` is the recorder's
    // "--list-monitors", `workspace` is "hyprctl -j activeworkspace".
    static QString chooseMonitor(const QByteArray &listed, const QByteArray &workspace);
    static QStringList recorderArguments(const QString &monitor, const QString &playlist);
    // How many pieces of video a live playlist lists so far.
    static int segmentsIn(const QByteArray &playlist);

signals:
    void activeChanged();
    void busyChanged();
    // Mirroring could not start, or stopped by itself; shown in the window.
    void failed(const QString &message);
    void done(const QString &message);

private:
    enum State { Idle, Starting, Up, Stopping };

    void start(const QString &ip);
    void fail(const QString &message);
    void setState(State state);
    void checkStream();
    void launch();
    void watch();
    void recorderEnded(const QString &problem);
    void stopNow();
    void muteSpeakers();
    void restoreSpeakers();
    void endShare();
    QString playlist() const;

    MediaServer *m_server;
    Setup m_setup;
    State m_state = Idle;
    QString m_ip;                  // the Roku being mirrored to
    QString m_address;             // where it fetches the stream
    QString m_muted;               // the speakers this muted, to unmute again
    QProcess *m_recorder = nullptr;
    QByteArray m_said;             // the recorder's last words
    QNetworkAccessManager m_network;
    QElapsedTimer m_waited;
    QTimer m_ready, m_watch, m_linger;
};
