#include "mirror.h"

#include "mediaserver.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

#include <csignal>
#include <sys/prctl.h>

namespace {

// The Roku wants a few pieces in hand before it starts playing.
const int segmentsToStart = 3;
const int startLimitMs = 15000;

// Runs a small tool and returns what it printed; nothing if it failed.
QByteArray ask(const QString &program, const QStringList &arguments)
{
    if (program.isEmpty())
        return {};
    QProcess tool;
    // Its answers are read, so they must not come back translated.
    QProcessEnvironment plain = QProcessEnvironment::systemEnvironment();
    plain.insert("LC_ALL", "C");
    tool.setProcessEnvironment(plain);
    tool.start(program, arguments);
    if (!tool.waitForFinished(3000)) {
        tool.kill();
        tool.waitForFinished(500);
        return {};
    }
    return tool.readAllStandardOutput();
}

}  // namespace

Mirror::Setup Mirror::Setup::real()
{
    Setup setup;
    setup.recorder = QStandardPaths::findExecutable("gpu-screen-recorder");
    setup.pactl = QStandardPaths::findExecutable("pactl");
    setup.hyprctl = QStandardPaths::findExecutable("hyprctl");
    // In memory where there is such a place: the stream is rewritten every
    // second and is of no use afterwards.
    QString base = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (base.isEmpty())
        base = QDir::tempPath();
    setup.folder = base + "/rokuremote-mirror";
    return setup;
}

Mirror::Mirror(MediaServer *server, const Setup &setup, QObject *parent)
    : QObject(parent), m_server(server), m_setup(setup)
{
    if (m_setup.mediaPort == 0)
        m_setup.mediaPort = MediaServer::defaultPort;
    m_ready.setInterval(250);
    connect(&m_ready, &QTimer::timeout, this, &Mirror::checkStream);
    m_watch.setInterval(m_setup.watchMs);
    connect(&m_watch, &QTimer::timeout, this, &Mirror::watch);
    m_linger.setSingleShot(true);
    connect(&m_linger, &QTimer::timeout, this, &Mirror::endShare);
}

Mirror::~Mirror()
{
    stopNow();
}

QString Mirror::chooseMonitor(const QByteArray &listed, const QByteArray &workspace)
{
    QStringList names;
    for (const QByteArray &line : listed.split('\n')) {
        const QString name = QString::fromUtf8(line).section('|', 0, 0).trimmed();
        if (!name.isEmpty())
            names << name;
    }
    const QString inUse = QJsonDocument::fromJson(workspace).object().value("monitor").toString();
    if (names.contains(inUse))
        return inUse;
    // "screen" is the recorder's own name for the first monitor it finds.
    return names.value(0, "screen");
}

QStringList Mirror::recorderArguments(const QString &monitor, const QString &playlist)
{
    return {
        "-w", monitor,
        // No larger than full HD, at a steady rate any Roku can play.
        "-s", "1920x1080", "-f", "30", "-fm", "cfr",
        "-k", "h264", "-bm", "cbr", "-q", "6000",
        // One-second pieces, each starting on a full picture, keep the TV
        // close behind the screen.
        "-keyint", "1",
        "-a", "default_output", "-ac", "aac",
        "-ffmpeg-opts", "hls_time=1;hls_list_size=6;hls_flags=delete_segments+independent_segments",
        "-o", playlist,
    };
}

int Mirror::segmentsIn(const QByteArray &playlist)
{
    int count = 0;
    for (const QByteArray &line : playlist.split('\n'))
        if (line.startsWith("#EXTINF"))
            ++count;
    return count;
}

QString Mirror::playlist() const
{
    return m_setup.folder + "/stream.m3u8";
}

void Mirror::setState(State state)
{
    if (state == m_state)
        return;
    const bool wasActive = active(), wasBusy = busy();
    m_state = state;
    if (wasBusy != busy())
        emit busyChanged();
    if (wasActive != active())
        emit activeChanged();
}

void Mirror::toggle(const QString &ip)
{
    if (busy())
        return;
    if (active())
        stop();
    else
        start(ip);
}

void Mirror::start(const QString &ip)
{
    if (!available()) {
        emit failed(tr("Mirroring the screen needs gpu-screen-recorder, which is not installed."));
        return;
    }
    if (ip.isEmpty()) {
        emit failed(tr("No TV selected."));
        return;
    }
    const QHostAddress here = MediaServer::addressFacing(QHostAddress(ip));
    if (here.isNull()) {
        emit failed(tr("This computer is not on the same network as the Roku."));
        return;
    }

    // A stream that was stopped a moment ago may still be offered.
    endShare();
    QDir().mkpath(m_setup.folder);
    QString problem;
    const QString served = m_server->shareFolder(m_setup.folder, &problem, m_setup.mediaPort);
    if (served.isEmpty()) {
        emit failed(problem);
        return;
    }
    if (!here.isLoopback() && MediaServer::firewallBlocks(m_server->port())) {
        endShare();
        emit failed(tr("The firewall stops the Roku fetching the video. Let your network in on TCP port %1; the README has the command.")
                        .arg(m_server->port()));
        return;
    }
    m_ip = ip;
    m_address = QString("http://%1:%2%3stream.m3u8").arg(here.toString()).arg(m_server->port()).arg(served);

    const QString monitor = chooseMonitor(ask(m_setup.recorder, {"--list-monitors"}),
                                          ask(m_setup.hyprctl, {"-j", "activeworkspace"}));
    muteSpeakers();

    m_said.clear();
    m_recorder = new QProcess(this);
    QProcess *recorder = m_recorder;
    recorder->setProcessChannelMode(QProcess::MergedChannels);
    // Should this app die, the recorder must not carry on without it.
    recorder->setChildProcessModifier([] { prctl(PR_SET_PDEATHSIG, SIGINT); });
    const auto hear = [this, recorder] {
        const QByteArray said = recorder->readAll().trimmed();
        if (!said.isEmpty())
            m_said = said.mid(said.lastIndexOf('\n') + 1);
    };
    connect(recorder, &QProcess::readyRead, this, hear);
    connect(recorder, &QProcess::finished, this, [this, recorder, hear](int code, QProcess::ExitStatus status) {
        if (recorder != m_recorder)
            return;
        hear();
        const bool clean = status == QProcess::NormalExit && code == 0;
        const QString said = QString::fromUtf8(m_said);
        recorderEnded(clean || said.isEmpty() ? tr("The screen recorder stopped.")
                                              : tr("The screen recorder stopped: %1").arg(said));
    });
    connect(recorder, &QProcess::errorOccurred, this, [this, recorder](QProcess::ProcessError error) {
        if (recorder == m_recorder && error == QProcess::FailedToStart)
            recorderEnded(tr("The screen recorder could not be started."));
    });
    setState(Starting);
    m_waited.start();
    m_ready.start();
    recorder->start(m_setup.recorder, recorderArguments(monitor, playlist()));
}

void Mirror::checkStream()
{
    QFile list(playlist());
    if (list.open(QIODevice::ReadOnly) && segmentsIn(list.readAll()) >= segmentsToStart) {
        m_ready.stop();
        launch();
    } else if (m_waited.elapsed() > startLimitMs) {
        fail(tr("The screen recorder did not produce a picture."));
    }
}

void Mirror::launch()
{
    const QString path = "/launch/dev?url=" + QUrl::toPercentEncoding(m_address)
                       + "&title=" + QUrl::toPercentEncoding(tr("Screen")) + "&format=hls";
    QNetworkRequest request(QUrl::fromEncoded(QString("http://%1:%2%3").arg(m_ip).arg(m_setup.rokuPort).arg(path).toUtf8()));
    request.setTransferTimeout(4000);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "text/plain");
    QNetworkReply *reply = m_network.post(request, QByteArray());
    connect(reply, &QNetworkReply::finished, this, [this, reply, ip = m_ip] {
        reply->deleteLater();
        if (m_state != Starting || ip != m_ip)
            return;
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 404) {
            // 404 is the Roku saying it has no sideloaded channel.
            fail(tr("The Roku Remote Player channel is not on this Roku. Install it with bin/install-channel %1.").arg(ip));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            fail(tr("The Roku did not answer."));
            return;
        }
        setState(Up);
        m_watch.start();
        emit done(tr("Mirroring this screen on the TV. The TV runs a few seconds behind."));
    });
}

// Someone may leave the stream with the TV's own remote; this machine should
// then stop recording and get its sound back.
void Mirror::watch()
{
    QNetworkRequest request(QUrl(QString("http://%1:%2/query/active-app").arg(m_ip).arg(m_setup.rokuPort)));
    request.setTransferTimeout(3000);
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, ip = m_ip] {
        reply->deleteLater();
        // No answer is not a "no": a Roku on Wi-Fi misses the odd request.
        if (m_state != Up || ip != m_ip || reply->error() != QNetworkReply::NoError)
            return;
        if (!reply->readAll().contains("<app id=\"dev\""))
            stop();
    });
}

void Mirror::fail(const QString &message)
{
    emit failed(message);
    stop();
}

void Mirror::stop()
{
    if (m_state == Idle || m_state == Stopping)
        return;
    m_ready.stop();
    m_watch.stop();
    setState(Stopping);
    if (!m_recorder || m_recorder->state() == QProcess::NotRunning) {
        recorderEnded({});
        return;
    }
    // Interrupted, the recorder marks the stream as ended, and the TV then
    // leaves it by itself.
    ::kill(static_cast<pid_t>(m_recorder->processId()), SIGINT);
    QTimer::singleShot(3000, m_recorder, &QProcess::kill);
}

void Mirror::recorderEnded(const QString &problem)
{
    const bool asked = m_state == Stopping;
    if (m_recorder) {
        m_recorder->deleteLater();
        m_recorder = nullptr;
    }
    m_ready.stop();
    m_watch.stop();
    restoreSpeakers();
    // Offered a little longer, so the TV can read that the stream has ended.
    m_linger.start(m_setup.lingerMs);
    setState(Idle);
    if (!asked && !problem.isEmpty())
        emit failed(problem);
}

// For when the app is closing and nothing can wait.
void Mirror::stopNow()
{
    m_ready.stop();
    m_watch.stop();
    if (QProcess *recorder = m_recorder) {
        m_recorder = nullptr;
        recorder->disconnect(this);
        if (recorder->state() != QProcess::NotRunning) {
            ::kill(static_cast<pid_t>(recorder->processId()), SIGINT);
            if (!recorder->waitForFinished(3000)) {
                recorder->kill();
                recorder->waitForFinished(1000);
            }
        }
        delete recorder;
    }
    restoreSpeakers();
    endShare();
    m_state = Idle;
}

void Mirror::muteSpeakers()
{
    // The recorder hears what is sent to the speakers whether or not they are
    // muted, so muting them leaves the TV as the one place the sound plays.
    const QString speakers = QString::fromUtf8(ask(m_setup.pactl, {"get-default-sink"})).trimmed();
    if (speakers.isEmpty() || !ask(m_setup.pactl, {"get-sink-mute", speakers}).contains("no"))
        return;
    ask(m_setup.pactl, {"set-sink-mute", speakers, "1"});
    m_muted = speakers;
}

void Mirror::restoreSpeakers()
{
    if (m_muted.isEmpty())
        return;
    ask(m_setup.pactl, {"set-sink-mute", m_muted, "0"});
    m_muted.clear();
}

void Mirror::endShare()
{
    m_linger.stop();
    m_server->stopSharingFolder();
    // Only the stream's own files: the folder is never emptied wholesale.
    QDir folder(m_setup.folder);
    for (const QString &name : folder.entryList({"stream*.ts", "stream.m3u8", "stream.m3u8.tmp"}, QDir::Files))
        folder.remove(name);
    QDir().rmdir(m_setup.folder);
}
