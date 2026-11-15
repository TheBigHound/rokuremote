#include "backend.h"

#include <QHostAddress>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSettings>
#include <QUrl>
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
        "FindRemote"};
    return keys;
}

quint32 ipNumber(const QString &ip) { return QHostAddress(ip).toIPv4Address(); }

int httpStatus(QNetworkReply *reply)
{
    return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

} // namespace

Backend::Backend(QObject *parent) : QObject(parent)
{
    m_poll.setInterval(4000);
    connect(&m_poll, &QTimer::timeout, this, &Backend::refresh);
}

void Backend::start()
{
    m_preferredIp = QSettings().value("lastIp").toString();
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
        emit failed(tr("This computer isn't on a local network, so there is nowhere to look for Rokus."));
        return;
    }
    ++m_generation;
    m_seen.clear();
    m_pendingProbes = targets.size();
    if (!m_scanning) {
        m_scanning = true;
        emit scanningChanged();
    }
    for (const auto &ip : targets)
        probe(ip, 0, m_generation);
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
            if (!info.isEmpty()) {
                m_seen.insert(ip);
                m_devices.insert(ip, info);
                emit devicesChanged();
                emit currentIndexChanged();
                if (m_currentIp.isEmpty() && ip == m_preferredIp)
                    select(ip);
            }
        } else if (attempt == 0 && (reply->error() == QNetworkReply::TimeoutError
                                    || reply->error() == QNetworkReply::OperationCanceledError)) {
            // A Roku in Wi-Fi power save can miss the first packet.
            probe(ip, 1, generation);
            return;
        }
        probeDone(generation);
    });
}

void Backend::probeDone(int generation)
{
    if (generation != m_generation || --m_pendingProbes > 0)
        return;

    // Forget Rokus that have gone, but keep the one in use: it may only be
    // asleep, and the status line already says when it isn't answering.
    bool removed = false;
    for (const auto &ip : m_devices.keys()) {
        if (!m_seen.contains(ip) && ip != m_currentIp) {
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
        emit failed(tr("No Roku selected."));
        return;
    }
    if (!isValidKey(name))
        return;

    QString path = "/keypress/" + name;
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

// Roku takes typed text one character per request, in order, so they are sent
// one after another rather than all at once.
void Backend::typeText(const QString &text)
{
    if (text.isEmpty())
        return;
    if (m_currentIp.isEmpty()) {
        emit failed(tr("No Roku selected."));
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
