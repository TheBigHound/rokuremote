#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

// Mirrors this machine's screen on a TV by running the roku-display launcher,
// which adds a virtual monitor and casts it over Miracast. This class only
// starts and stops the launcher and watches whether a cast is up.
class Mirror : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    // The defaults are the real launcher and its files; tests pass their own.
    explicit Mirror(const QString &launcher = findLauncher(),
                    const QString &pidFile = defaultPidFile(),
                    const QString &procDir = "/proc",
                    QObject *parent = nullptr);

    bool available() const { return !m_launcher.isEmpty(); }
    bool active() const { return m_active; }
    bool busy() const { return m_busy; }

    // Begins watching for a cast. Kept out of the constructor like Backend's.
    void start();

    // Starts a cast, or stops the one that is up.
    Q_INVOKABLE void toggle();
    Q_INVOKABLE void refresh();

    static QString findLauncher();
    static QString defaultPidFile();
    // True for the command line of the launcher's watcher, which lives exactly
    // as long as a cast does. `cmdline` is /proc/<pid>/cmdline, NUL-separated.
    static bool isWatcher(const QByteArray &cmdline);

signals:
    void activeChanged();
    void busyChanged();
    // The launcher could not start or stop the cast; shown in the window.
    void failed(const QString &message);

private:
    void run(const QStringList &arguments);

    QString m_launcher, m_pidFile, m_procDir;
    bool m_active = false;
    bool m_busy = false;
    QTimer m_poll;
};
