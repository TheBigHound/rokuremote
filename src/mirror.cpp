#include "mirror.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>

Mirror::Mirror(const QString &launcher, const QString &pidFile, const QString &procDir, QObject *parent)
    : QObject(parent), m_launcher(launcher), m_pidFile(pidFile), m_procDir(procDir)
{
    m_poll.setInterval(2000);
    connect(&m_poll, &QTimer::timeout, this, &Mirror::refresh);
}

QString Mirror::findLauncher()
{
    const QString found = QStandardPaths::findExecutable("roku-display");
    if (!found.isEmpty())
        return found;
    // An app started from the launcher may not have ~/.local/bin on its PATH.
    return QStandardPaths::findExecutable("roku-display", {QDir::homePath() + "/.local/bin"});
}

QString Mirror::defaultPidFile()
{
    return QDir::homePath() + "/.cache/roku-display/watch.pid";
}

bool Mirror::isWatcher(const QByteArray &cmdline)
{
    const QList<QByteArray> words = cmdline.split('\0');
    bool launcher = false;
    for (const QByteArray &word : words)
        launcher = launcher || word.endsWith("roku-display");
    return launcher && words.contains("_watch");
}

void Mirror::start()
{
    refresh();
    m_poll.start();
}

void Mirror::refresh()
{
    bool active = false;
    QFile pid(m_pidFile);
    if (pid.open(QIODevice::ReadOnly)) {
        bool isNumber = false;
        const qlonglong number = pid.readAll().trimmed().toLongLong(&isNumber);
        QFile cmdline(QString("%1/%2/cmdline").arg(m_procDir).arg(number));
        if (isNumber && number > 0 && cmdline.open(QIODevice::ReadOnly))
            active = isWatcher(cmdline.readAll());
    }
    if (active != m_active) {
        m_active = active;
        emit activeChanged();
    }
}

void Mirror::toggle()
{
    if (m_busy)
        return;
    if (!available()) {
        emit failed(tr("Screen mirroring is not installed (roku-display was not found)."));
        return;
    }
    refresh();
    run(m_active ? QStringList{"disconnect"} : QStringList{});
}

void Mirror::run(const QStringList &arguments)
{
    auto *process = new QProcess(this);
    m_busy = true;
    emit busyChanged();

    auto done = [this, process](const QString &problem) {
        process->deleteLater();
        m_busy = false;
        emit busyChanged();
        refresh();
        if (!problem.isEmpty())
            emit failed(problem);
    };
    connect(process, &QProcess::finished, this, [process, done](int code, QProcess::ExitStatus status) {
        if (status == QProcess::NormalExit && code == 0) {
            done({});
            return;
        }
        // The launcher prints the reason on its last line of stderr.
        const QString said = QString::fromUtf8(process->readAllStandardError()).trimmed().section('\n', -1);
        done(said.isEmpty() ? tr("Screen mirroring stopped with an error.") : said);
    });
    connect(process, &QProcess::errorOccurred, this, [process, done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            done(tr("Screen mirroring could not be started."));
    });
    process->start(m_launcher, arguments);
}
