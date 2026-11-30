#include "backend.h"

#include "mediaserver.h"
#include "webos.h"

#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSettings>
#include <QUdpSocket>
#include <QUrl>
#include <QWebSocket>
#include <QXmlStreamReader>
#include <algorithm>

namespace {

const int ecpPort = 8060;

// Every key Roku's /keypress accepts that the remote uses. Typed characters
// go as Lit_<character> and are checked separately.
const QSet<QString> &knownKeys()
{
    static const QSet<QString> keys{
        "Home", "Rev", "Fwd", "Play", "Select", "Left", "Right", "Down", "Up",
        "Back", "InstantReplay", "Info", "Backspace", "Search", "Enter",
        "VolumeDown", "VolumeUp", "VolumeMute", "PowerOff", "PowerOn", "Power",
        "FindRemote", "PlayPause"};
    return keys;
}

quint32 ipNumber(const QString &ip) { return QHostAddress(ip).toIPv4Address(); }

int httpStatus(QNetworkReply *reply)
{
    return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

// What is remembered about each paired LG TV: its key, model, and hardware
// address (the only way to switch it back on).
QString tvSetting(const QString &ip, const char *name) { return QString("webos/%1/%2").arg(ip, name); }

} // namespace

Backend::Backend(QObject *parent) : QObject(parent)
{
    m_poll.setInterval(4000);
    connect(&m_poll, &QTimer::timeout, this, &Backend::refresh);
}

void Backend::start()
{
    QSettings settings;
    m_preferredIp = settings.value("lastIp").toString();

    // Paired LG TVs are listed straight away, answering or not, since one
    // that is switched off can still be woken from here.
    settings.beginGroup("webos");
    const QStringList paired = settings.childGroups();
    settings.endGroup();
    for (const auto &ip : paired)
        m_devices.insert(ip, webosDevice(ip, true));
    if (!paired.isEmpty()) {
        emit devicesChanged();
        emit currentIndexChanged();
    }
    if (m_devices.contains(m_preferredIp))
        select(m_preferredIp);

    m_poll.start();
    rescan();
}

// ---------------------------------------------------------------- state

QVariantList Backend::devices() const
{
    QStringList ips = m_devices.keys();
    std::sort(ips.begin(), ips.end(), [](const QString &a, const QString &b) { return ipNumber(a) < ipNumber(b); });
    QVariantList list;
    for (const auto &ip : ips)
        list.append(m_devices.value(ip));
    return list;
}

int Backend::currentIndex() const
{
    const auto list = devices();
    for (int i = 0; i < list.size(); ++i)
        if (list.at(i).toMap().value("ip").toString() == m_currentIp)
            return i;
    return -1;
}

bool Backend::locked() const
{
    const QString mode = m_status.value("ecpMode").toString();
    return mode == "limited" || mode == "disabled";
}

void Backend::setActiveApp(const QString &id, const QString &name)
{
    if (id == m_activeAppId && name == m_activeAppName)
        return;
    m_activeAppId = id;
    m_activeAppName = name;
    emit activeAppChanged();
}

// ---------------------------------------------------------------- parsing

bool Backend::isValidKey(const QString &name)
{
    if (knownKeys().contains(name))
        return true;
    // One character, which may be two UTF-16 units (an emoji, say).
    return name.startsWith("Lit_") && name.mid(4).toUcs4().size() == 1;
}

QVariantMap Backend::parseDeviceInfo(const QByteArray &xml, const QString &ip)
{
    QHash<QString, QString> fields;
    QXmlStreamReader reader(xml);
    if (!reader.readNextStartElement() || reader.name() != QLatin1String("device-info"))
        return {};   // Port 8060 answered, but it isn't a Roku.
    while (reader.readNextStartElement())
        fields.insert(reader.name().toString(), reader.readElementText(QXmlStreamReader::SkipChildElements).trimmed());

    QString name = fields.value("user-device-name");
    if (name.isEmpty()) name = fields.value("friendly-device-name");
    if (name.isEmpty()) name = fields.value("model-name");
    if (name.isEmpty()) name = ip;

    const QString power = fields.value("power-mode");
    return {
        {"ip", ip},
        {"kind", "roku"},
        {"name", name},
        {"label", QString("%1 · %2").arg(name, ip)},
        {"model", fields.value("model-name")},
        {"power", power},
        {"on", power == "PowerOn"},
        {"supportsFindRemote", fields.value("supports-find-remote") == "true"},
        {"ecpMode", fields.value("ecp-setting-mode")},   // default, permissive, limited, disabled
        {"responding", true},
    };
}

QVariantList Backend::parseApps(const QByteArray &xml, const QString &ip)
{
    QVariantList apps;
    QXmlStreamReader reader(xml);
    if (!reader.readNextStartElement())
        return apps;
    while (reader.readNextStartElement()) {
        if (reader.name() != QLatin1String("app")) {
            reader.skipCurrentElement();
            continue;
        }
        const QString id = reader.attributes().value("id").toString();
        const QString name = reader.readElementText().trimmed();
        apps.append(QVariantMap{
            {"id", id},
            {"name", name},
            {"icon", QString("http://%1:%2/query/icon/%3").arg(ip).arg(ecpPort).arg(id)},
        });
    }
    return apps;
}

QVariantMap Backend::parseActiveApp(const QByteArray &xml)
{
    QXmlStreamReader reader(xml);
    if (!reader.readNextStartElement())
        return {};
    while (reader.readNextStartElement()) {
        if (reader.name() == QLatin1String("app")) {
            const QString id = reader.attributes().value("id").toString();
            return {{"id", id}, {"name", reader.readElementText().trimmed()}};
        }
        reader.skipCurrentElement();
    }
    return {};
}

// ---------------------------------------------------------------- discovery

// Roku's multicast discovery is often blocked by a VPN, so the scan asks every
// address on the real LAN directly. VPN, container, and loopback interfaces
// are skipped: a Roku is never behind them, and scanning them would knock on
// strangers' doors.
bool Backend::isLanInterface(const QString &name, const QString &address)
{
    static const QRegularExpression notLan("^(tun|tap|wg|utun|ppp|ipsec|nordlynx|tailscale|zt|docker|br-|veth|virbr|lo)");
    if (notLan.match(name).hasMatch())
        return false;
    const QHostAddress host(address);
    if (host.protocol() != QAbstractSocket::IPv4Protocol || !host.isPrivateUse())
        return false;
    return !host.isInSubnet(QHostAddress("100.64.0.0"), 10);
}

QStringList Backend::hostsAround(const QString &address)
{
    QStringList hosts;
    const quint32 self = ipNumber(address), base = self & 0xFFFFFF00u;
    for (quint32 last = 1; last < 255; ++last)
        if ((base | last) != self)
            hosts.append(QHostAddress(base | last).toString());
    return hosts;
}

QStringList Backend::scanTargets()
{
    QStringList targets;
    for (const auto &interface : QNetworkInterface::allInterfaces()) {
        if (!(interface.flags() & QNetworkInterface::IsUp) || !(interface.flags() & QNetworkInterface::IsRunning))
            continue;
        for (const auto &entry : interface.addressEntries())
            if (isLanInterface(interface.name(), entry.ip().toString()))
                targets += hostsAround(entry.ip().toString());
    }
    targets.removeDuplicates();
    return targets;
}

void Backend::rescan()
{
    const QStringList targets = scanTargets();
    if (targets.isEmpty()) {
        emit failed(tr("This computer isn't on a local network, so there is nowhere to look for TVs."));
        return;
    }
    ++m_generation;
    m_seen.clear();
    m_pendingProbes = targets.size() * 2;   // each address is asked both ways
    if (!m_scanning) {
        m_scanning = true;
        emit scanningChanged();
    }
    for (const auto &ip : targets) {
        probe(ip, 0, m_generation);
        probeWebos(ip, true, m_generation);
    }
}

void Backend::found(const QString &ip, const QVariantMap &info)
{
    m_seen.insert(ip);
    m_devices.insert(ip, info);
    emit devicesChanged();
    emit currentIndexChanged();
    if (m_currentIp.isEmpty() && ip == m_preferredIp)
        select(ip);
}

void Backend::probe(const QString &ip, int attempt, int generation)
{
    QNetworkReply *reply = get(ip, "/query/device-info", attempt == 0 ? 1500 : 2500);
    connect(reply, &QNetworkReply::finished, this, [=, this] {
        reply->deleteLater();
        if (generation != m_generation)
            return;   // A newer scan replaced this one.

        if (reply->error() == QNetworkReply::NoError) {
            const QVariantMap info = parseDeviceInfo(reply->readAll(), ip);
            if (!info.isEmpty())
                found(ip, info);
        } else if (attempt == 0 && (reply->error() == QNetworkReply::TimeoutError
                                    || reply->error() == QNetworkReply::OperationCanceledError)) {
            // A Roku in Wi-Fi power save can miss the first packet.
            probe(ip, 1, generation);
            return;
        }
        probeDone(generation);
    });
}

// An LG TV answers "hello" on its control socket without being paired, so
// looking for one never makes a prompt appear on anybody's screen.
void Backend::probeWebos(const QString &ip, bool secure, int generation)
{
    auto *socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    // Shared, so that whichever of the answer, an error, or the timeout comes
    // first is the only one counted.
    auto finished = std::make_shared<bool>(false);
    auto finish = [=, this](bool isTv) {
        if (*finished)
            return;
        *finished = true;
        socket->abort();
        socket->deleteLater();
        if (generation != m_generation)
            return;
        if (isTv && !m_devices.contains(ip))
            found(ip, webosDevice(ip, secure));
        else if (isTv)
            m_seen.insert(ip);
        probeDone(generation);
    };
    // Self-signed by LG, with nothing to check it against; see WebosTv.
    connect(socket, &QWebSocket::sslErrors, socket, [socket] { socket->ignoreSslErrors(); });
    connect(socket, &QWebSocket::connected, socket, [socket] {
        socket->sendTextMessage(QString::fromUtf8(WebosTv::helloMessage()));
    });
    connect(socket, &QWebSocket::textMessageReceived, socket, [finish](const QString &message) {
        finish(WebosTv::isWebosHello(message.toUtf8()));
    });
    connect(socket, &QWebSocket::errorOccurred, socket, [=, this](QAbstractSocket::SocketError error) {
        // Something is there but not on the secure port: older sets only
        // listen on the plain one.
        if (secure && error == QAbstractSocket::ConnectionRefusedError && generation == m_generation && !*finished) {
            *finished = true;
            socket->deleteLater();
            probeWebos(ip, false, generation);
            return;
        }
        finish(false);
    });
    QTimer::singleShot(2500, socket, [finish] { finish(false); });
    socket->open(WebosTv::controlUrl(ip, secure));
}

QVariantMap Backend::webosDevice(const QString &ip, bool secure) const
{
    const QSettings settings;
    const QString model = settings.value(tvSetting(ip, "model")).toString();
    const QString name = model.isEmpty() ? tr("LG TV") : tr("LG %1").arg(model);
    return {
        {"ip", ip},
        {"kind", "webos"},
        {"name", name},
        {"label", QString("%1 · %2").arg(name, ip)},
        {"model", model.isEmpty() ? tr("LG webOS TV") : model},
        {"secure", secure},
        {"on", true},
        {"supportsFindRemote", false},
        {"ecpMode", QString()},
        {"pairing", QString()},
        {"responding", true},
    };
}

bool Backend::isWebos(const QString &ip) const
{
    return m_devices.value(ip).value("kind").toString() == "webos";
}

void Backend::probeDone(int generation)
{
    if (generation != m_generation || --m_pendingProbes > 0)
        return;

    // Forget devices that have gone, but keep the one in use: it may only be
    // asleep, and the status line already says when it isn't answering. A
    // paired LG TV stays too, because it stops answering whenever it is off.
    bool removed = false;
    for (const auto &ip : m_devices.keys()) {
        const bool paired = isWebos(ip) && QSettings().contains(tvSetting(ip, "key"));
        if (!m_seen.contains(ip) && ip != m_currentIp && !paired) {
            m_devices.remove(ip);
            removed = true;
        }
    }
    if (removed) {
        emit devicesChanged();
        emit currentIndexChanged();
    }
    m_scanning = false;
    emit scanningChanged();

    if (m_currentIp.isEmpty() && !m_devices.isEmpty())
        select(devices().first().toMap().value("ip").toString());
}

// ---------------------------------------------------------------- control

QNetworkReply *Backend::get(const QString &ip, const QString &path, int timeoutMs)
{
    QNetworkRequest request(QUrl(QString("http://%1:%2%3").arg(ip).arg(ecpPort).arg(path)));
    request.setTransferTimeout(timeoutMs);
    return m_network.get(request);
}

// `path` is already percent-encoded, so a typed "%" or "/" reaches the Roku
// as that character instead of being read as part of the address.
QNetworkReply *Backend::post(const QString &ip, const QString &path)
{
    QNetworkRequest request(QUrl::fromEncoded(QString("http://%1:%2%3").arg(ip).arg(ecpPort).arg(path).toUtf8()));
    request.setTransferTimeout(4000);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "text/plain");
    return m_network.post(request, QByteArray());
}

QString Backend::describeFailure(QNetworkReply *reply) const
{
    const int code = httpStatus(reply);
    if (code == 403)
        return tr("The Roku refused. On the TV, open Settings > System > Advanced system settings > "
                  "Control by mobile apps and set Network access to Default.");
    if (code > 0)
        return tr("The Roku replied with error %1.").arg(code);
    return tr("The Roku did not respond.");
}

void Backend::select(const QString &ip)
{
    if (ip == m_currentIp || !m_devices.contains(ip))
        return;
    m_currentIp = ip;
    m_status = m_devices.value(ip);
    m_apps.clear();
    m_appsMessage.clear();
    m_appsLoadedFor.clear();
    m_typeQueue.clear();
    QSettings().setValue("lastIp", ip);

    if (m_tv) {
        m_tv->disconnect(this);
        m_tv->shutdown();
        m_tv->deleteLater();
        m_tv = nullptr;
    }
    if (isWebos(ip)) {
        m_tv = new WebosTv(ip, QSettings().value(tvSetting(ip, "key")).toString(), this);
        m_tvOn = true;
        m_tvPaused = false;
        m_tvWasAsking = false;
        connect(m_tv, &WebosTv::stateChanged, this, &Backend::webosStateChanged);
        connect(m_tv, &WebosTv::paired, this, [this, ip](const QString &key) {
            QSettings().setValue(tvSetting(ip, "key"), key);
        });
    }

    emit currentIpChanged();
    emit currentIndexChanged();
    emit statusChanged();
    emit appsChanged();
    emit typingChanged();
    setActiveApp({}, {});
    refresh();
}

void Backend::refresh()
{
    if (m_currentIp.isEmpty())
        return;
    if (m_tv) {
        webosRefresh();
        return;
    }
    const QString ip = m_currentIp;

    QNetworkReply *info = get(ip, "/query/device-info", 3000);
    connect(info, &QNetworkReply::finished, this, [=, this] {
        info->deleteLater();
        if (ip != m_currentIp)
            return;

        QVariantMap status = info->error() == QNetworkReply::NoError ? parseDeviceInfo(info->readAll(), ip) : QVariantMap();
        if (status.isEmpty()) {
            status = m_status;
            status["responding"] = false;
            status["on"] = false;
        } else {
            m_devices.insert(ip, status);
        }
        if (status != m_status) {
            m_status = status;
            emit statusChanged();
        }
        if (!status.value("responding").toBool())
            return;

        if (locked()) {
            // A locked Roku refuses the channel list too; load it once unlocked.
            m_appsLoadedFor.clear();
            if (!m_apps.isEmpty() || !m_appsMessage.isEmpty()) {
                m_apps.clear();
                m_appsMessage.clear();
                emit appsChanged();
            }
        } else if (m_appsLoadedFor != ip) {
            loadApps();
        }
    });

    QNetworkReply *active = get(ip, "/query/active-app", 2000);
    connect(active, &QNetworkReply::finished, this, [=, this] {
        active->deleteLater();
        if (ip != m_currentIp || active->error() != QNetworkReply::NoError)
            return;
        const QVariantMap app = parseActiveApp(active->readAll());
        setActiveApp(app.value("id").toString(), app.value("name").toString());
    });
}

void Backend::loadApps()
{
    const QString ip = m_currentIp;
    m_appsLoadedFor = ip;
    QNetworkReply *reply = get(ip, "/query/apps", 4000);
    connect(reply, &QNetworkReply::finished, this, [=, this] {
        reply->deleteLater();
        if (ip != m_currentIp)
            return;

        QVariantList apps;
        QString message;
        if (reply->error() == QNetworkReply::NoError) {
            apps = parseApps(reply->readAll(), ip);
            if (apps.isEmpty())
                message = tr("This Roku reported no channels.");
        } else {
            // Leave it unloaded so the next status poll tries again.
            m_appsLoadedFor.clear();
            message = describeFailure(reply);
        }
        if (apps != m_apps || message != m_appsMessage) {
            m_apps = apps;
            m_appsMessage = message;
            emit appsChanged();
        }
    });
}

void Backend::key(const QString &name)
{
    if (m_currentIp.isEmpty()) {
        emit failed(tr("No TV selected."));
        return;
    }
    if (m_tv) {
        webosKey(name);
        return;
    }
    if (!isValidKey(name))
        return;

    // A Roku has one key for both.
    QString path = "/keypress/" + (name == "PlayPause" ? QString("Play") : name);
    if (name.startsWith("Lit_"))
        path = "/keypress/Lit_" + QString::fromLatin1(QUrl::toPercentEncoding(name.mid(4)));

    QNetworkReply *reply = post(m_currentIp, path);
    connect(reply, &QNetworkReply::finished, this, [=, this] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError)
            emit failed(describeFailure(reply));
    });
}

void Backend::launch(const QString &appId)
{
    if (m_tv) {
        // Only what the TV itself listed can be launched.
        const bool listed = std::any_of(m_apps.cbegin(), m_apps.cend(), [&](const QVariant &app) {
            return app.toMap().value("id").toString() == appId;
        });
        if (!listed)
            return;
        WebosTv *tv = m_tv;
        tv->request("ssap://system.launcher/launch", {{"id", appId}}, [this, tv](bool ok, const QJsonObject &) {
            if (tv != m_tv)
                return;
            if (!ok)
                emit failed(tr("The TV did not open that app."));
            QTimer::singleShot(1500, this, &Backend::refresh);
        });
        return;
    }

    static const QRegularExpression digits("^[0-9]+$");
    if (m_currentIp.isEmpty() || !digits.match(appId).hasMatch())
        return;
    const QString ip = m_currentIp;

    QNetworkReply *reply = post(ip, "/launch/" + appId);
    connect(reply, &QNetworkReply::finished, this, [=, this] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit failed(describeFailure(reply));
            return;
        }
        if (ip != m_currentIp)
            return;
        for (const auto &app : std::as_const(m_apps))
            if (app.toMap().value("id").toString() == appId)
                setActiveApp(appId, app.toMap().value("name").toString());
        // The Roku takes a moment to report the new channel as running.
        QTimer::singleShot(2500, this, &Backend::refresh);
    });
}

void Backend::playFile(const QUrl &file)
{
    if (m_currentIp.isEmpty()) {
        emit failed(tr("No TV selected."));
        return;
    }
    if (isWebos(m_currentIp)) {
        emit failed(tr("Playing a file works on a Roku, not on an LG TV."));
        return;
    }
    const QString ip = m_currentIp;
    const QHostAddress here = MediaServer::addressFacing(QHostAddress(ip));
    if (here.isNull()) {
        emit failed(tr("This computer is not on the same network as the Roku."));
        return;
    }

    if (!m_media)
        m_media = new MediaServer(this);
    const QString path = file.isLocalFile() ? file.toLocalFile() : file.toString();
    QString problem;
    const QString served = m_media->share(path, &problem);
    if (served.isEmpty()) {
        emit failed(problem);
        return;
    }
    const auto read = [](const QString &name) {
        QFile source(name);
        return source.open(QIODevice::ReadOnly) ? QString::fromUtf8(source.readAll()) : QString();
    };
    if (MediaServer::firewallBlocks(read("/etc/ufw/ufw.conf"), read("/etc/ufw/user.rules"), m_media->port())) {
        emit failed(tr("The firewall stops the Roku fetching the video. Let your network in on TCP port %1; the README has the command.")
                        .arg(m_media->port()));
        return;
    }

    const QString name = QFileInfo(path).completeBaseName();
    const QString address = QString("http://%1:%2%3").arg(here.toString()).arg(m_media->port()).arg(served);
    QString request = "/launch/dev?url=" + QUrl::toPercentEncoding(address)
                    + "&title=" + QUrl::toPercentEncoding(name);
    const QString format = MediaServer::streamFormat(path);
    if (!format.isEmpty())
        request += "&format=" + format;

    QNetworkReply *reply = post(ip, request);
    connect(reply, &QNetworkReply::finished, this, [=, this] {
        reply->deleteLater();
        if (httpStatus(reply) == 404) {
            // 404 is the Roku saying it has no sideloaded channel.
            emit failed(tr("The Roku Remote Player channel is not on this Roku. Install it with bin/install-channel %1.").arg(ip));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            emit failed(describeFailure(reply));
            return;
        }
        emit done(tr("Playing %1 on the TV.").arg(name));
        QTimer::singleShot(2500, this, &Backend::refresh);
    });
}

// Roku takes typed text one character per request, in order, so they are sent
// one after another rather than all at once.
void Backend::typeText(const QString &text)
{
    if (text.isEmpty())
        return;
    if (m_currentIp.isEmpty()) {
        emit failed(tr("No TV selected."));
        return;
    }
    if (m_tv) {
        // An LG takes the whole text at once, but only into a text box that
        // is open on its screen.
        if (!tvReady()) {
            emit failed(tr("The TV is not connected."));
            return;
        }
        WebosTv *tv = m_tv;
        tv->request("ssap://com.webos.service.ime/insertText", {{"text", text}, {"replace", 0}}, [this, tv](bool ok, const QJsonObject &) {
            if (tv == m_tv && !ok)
                emit failed(tr("The TV has no text box open to type into."));
        });
        return;
    }
    const bool idle = m_typeQueue.isEmpty();
    for (const char32_t character : text.toUcs4())
        m_typeQueue.append(QString::fromUcs4(&character, 1));
    if (idle) {
        emit typingChanged();
        sendNextCharacter();
    }
}

void Backend::sendNextCharacter()
{
    const QString ip = m_currentIp;
    const QString path = "/keypress/Lit_" + QString::fromLatin1(QUrl::toPercentEncoding(m_typeQueue.first()));
    QNetworkReply *reply = post(ip, path);
    connect(reply, &QNetworkReply::finished, this, [=, this] {
        reply->deleteLater();
        if (ip != m_currentIp || m_typeQueue.isEmpty())
            return;   // Another Roku was picked, which already dropped the queue.
        if (reply->error() != QNetworkReply::NoError) {
            m_typeQueue.clear();
            emit typingChanged();
            emit failed(describeFailure(reply));
            return;
        }
        m_typeQueue.removeFirst();
        if (m_typeQueue.isEmpty())
            emit typingChanged();
        else
            sendNextCharacter();
    });
}

// ---------------------------------------------------------------- LG webOS

bool Backend::tvReady() const
{
    return m_tv && m_tv->state() == WebosTv::State::Ready;
}

void Backend::pair()
{
    if (m_tv)
        m_tv->pair();
}

void Backend::webosUpdateStatus()
{
    using State = WebosTv::State;
    const State state = m_tv->state();

    QVariantMap status = m_devices.value(m_currentIp);
    // While connecting, keep saying whatever was last known rather than
    // flickering to "not responding" every time the poll retries.
    status["responding"] = state == State::Connecting ? m_status.value("responding").toBool() : state != State::Off;
    status["on"] = state == State::Ready && m_tvOn;
    status["pairing"] = state == State::NeedsPairing ? "needed"
                      : state == State::WaitingForAccept ? "waiting"
                      : state == State::Refused ? "refused" : "";
    if (status != m_status) {
        m_status = status;
        emit statusChanged();
    }
}

void Backend::webosStateChanged()
{
    using State = WebosTv::State;
    const State state = m_tv->state();
    const QString ip = m_currentIp;
    webosUpdateStatus();

    if (state == State::NeedsPairing && m_tvWasAsking)
        emit failed(tr("The TV did not respond. Is it switched on?"));
    m_tvWasAsking = state == State::Connecting && !QSettings().contains(tvSetting(ip, "key"));

    if (state != State::Ready) {
        if (!m_apps.isEmpty() || !m_appsLoadedFor.isEmpty()) {
            m_apps.clear();
            m_appsLoadedFor.clear();
            emit appsChanged();
        }
        setActiveApp({}, {});
        return;
    }

    // Connected. Note what it takes to wake this TV later, and what it is.
    QFile arp("/proc/net/arp");
    if (arp.open(QIODevice::ReadOnly)) {
        const QString mac = WebosTv::macFromArpTable(arp.readAll(), ip);
        if (!mac.isEmpty())
            QSettings().setValue(tvSetting(ip, "mac"), mac);
    }
    WebosTv *tv = m_tv;
    tv->request("ssap://system/getSystemInfo", {}, [this, tv, ip](bool ok, const QJsonObject &payload) {
        const QString model = payload.value("modelName").toString();
        if (tv != m_tv || !ok || model.isEmpty() || model == QSettings().value(tvSetting(ip, "model")).toString())
            return;
        QSettings().setValue(tvSetting(ip, "model"), model);
        m_devices.insert(ip, webosDevice(ip, tv->secure()));
        emit devicesChanged();
        emit currentIndexChanged();
        webosUpdateStatus();
    });
    webosRefresh();
}

void Backend::webosRefresh()
{
    if (m_tv->state() == WebosTv::State::Off) {
        m_tv->connectToTv();
        return;
    }
    if (!tvReady())
        return;
    WebosTv *tv = m_tv;

    tv->request("ssap://com.webos.service.tvpower/power/getPowerState", {}, [this, tv](bool ok, const QJsonObject &payload) {
        if (tv != m_tv)
            return;
        // A set too old to say is on if it is answering at all.
        const bool on = !ok || WebosTv::isOn(payload.value("state").toString());
        if (on != m_tvOn) {
            m_tvOn = on;
            webosUpdateStatus();
        }
    });
    tv->request("ssap://com.webos.applicationManager/getForegroundAppInfo", {}, [this, tv](bool ok, const QJsonObject &payload) {
        if (tv != m_tv || !ok)
            return;
        const QString id = payload.value("appId").toString();
        QString name;
        for (const auto &app : std::as_const(m_apps))
            if (app.toMap().value("id").toString() == id)
                name = app.toMap().value("name").toString();
        setActiveApp(id, name);
    });
    if (m_appsLoadedFor != m_currentIp)
        webosLoadApps();
}

void Backend::webosLoadApps()
{
    WebosTv *tv = m_tv;
    m_appsLoadedFor = m_currentIp;
    tv->request("ssap://com.webos.applicationManager/listLaunchPoints", {}, [this, tv](bool ok, const QJsonObject &payload) {
        if (tv != m_tv)
            return;
        const QVariantList apps = ok ? WebosTv::parseApps(payload) : QVariantList();
        if (apps.isEmpty()) {
            if (!ok)
                m_appsLoadedFor.clear();   // the next status poll tries again
            m_apps.clear();
            m_appsMessage = ok ? tr("This TV reported no apps.") : tr("The TV would not list its apps.");
            emit appsChanged();
            return;
        }
        webosLoadIcons(apps);
    });
}

// The TV serves its icons over the same self-signed connection as everything
// else, which the window's image loader rightly refuses. So they are fetched
// here, from the TV's own address only, and handed over inline.
void Backend::webosLoadIcons(QVariantList apps)
{
    WebosTv *tv = m_tv;
    auto loaded = std::make_shared<QVariantList>(std::move(apps));
    auto waiting = std::make_shared<int>(loaded->size());
    auto oneDone = [this, tv, loaded, waiting] {
        if (--*waiting > 0 || tv != m_tv)
            return;
        m_apps = *loaded;
        m_appsMessage.clear();
        emit appsChanged();
    };

    for (int i = 0; i < loaded->size(); ++i) {
        QVariantMap app = loaded->at(i).toMap();
        const QUrl url = WebosTv::iconUrl(app.value("icon").toString(), tv->ip(), tv->secure());
        app["icon"] = QString();
        (*loaded)[i] = app;
        if (!url.isValid()) {
            QTimer::singleShot(0, this, oneDone);
            continue;
        }
        QNetworkRequest request(url);
        request.setTransferTimeout(4000);
        QNetworkReply *reply = m_network.get(request);
        reply->ignoreSslErrors();
        connect(reply, &QNetworkReply::finished, this, [=] {
            reply->deleteLater();
            const QByteArray image = reply->readAll();
            if (reply->error() == QNetworkReply::NoError && !image.isEmpty()) {
                QString type = reply->header(QNetworkRequest::ContentTypeHeader).toString().section(';', 0, 0).trimmed();
                if (!type.startsWith("image/"))
                    type = "image/png";
                QVariantMap withIcon = loaded->at(i).toMap();
                withIcon["icon"] = QString("data:%1;base64,%2").arg(type, QString::fromLatin1(image.toBase64()));
                (*loaded)[i] = withIcon;
            }
            oneDone();
        });
    }
}

void Backend::webosKey(const QString &name)
{
    if (name == "Power") {
        if (tvReady() && m_tvOn)
            m_tv->request("ssap://system/turnOff");
        else
            webosWake();
        return;
    }
    if (!tvReady()) {
        emit failed(tr("The TV is not connected."));
        return;
    }
    if (name == "Backspace") {
        m_tv->request("ssap://com.webos.service.ime/deleteCharacters", {{"count", 1}});
        return;
    }
    // The TV has separate Play and Pause; the one key takes turns.
    QString key = name;
    if (name == "PlayPause") {
        key = m_tvPaused ? "Play" : "Pause";
        m_tvPaused = !m_tvPaused;
    } else if (name == "Play" || name == "Pause") {
        m_tvPaused = name == "Pause";
    }
    const QString button = WebosTv::buttonFor(key);
    if (!button.isEmpty())
        m_tv->button(button);
}

// A TV that is off has closed its control socket, so the only way in is a
// Wake-on-LAN packet to the hardware address noted while it was on.
void Backend::webosWake()
{
    const QByteArray packet = WebosTv::magicPacket(QSettings().value(tvSetting(m_currentIp, "mac")).toString());
    if (packet.isEmpty()) {
        emit failed(tr("This TV can only be switched on from here after it has been connected once while on."));
        return;
    }
    QUdpSocket socket;
    const QHostAddress subnet((ipNumber(m_currentIp) & 0xFFFFFF00u) | 0xFFu);
    for (const auto &to : {subnet, QHostAddress(QHostAddress::Broadcast)})
        for (const quint16 port : {quint16(9), quint16(7)})
            socket.writeDatagram(packet, to, port);
    m_tv->connectToTv();
}
