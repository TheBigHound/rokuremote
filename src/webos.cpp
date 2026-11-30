#include "webos.h"

#include "webos_manifest.h"

#include <QJsonArray>
#include <QJsonDocument>

namespace {

const char registerId[] = "register_0";

QByteArray json(const QJsonObject &object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

} // namespace

WebosTv::WebosTv(const QString &ip, const QString &clientKey, QObject *parent)
    : QObject(parent), m_ip(ip), m_clientKey(clientKey)
{
    // The TV's certificate is signed by LG's own private authority and names
    // no host, so there is nothing to check it against. Both sockets only
    // ever go to this one address on the local network.
    connect(&m_socket, &QWebSocket::sslErrors, &m_socket, [this] { m_socket.ignoreSslErrors(); });
    connect(&m_pointer, &QWebSocket::sslErrors, &m_pointer, [this] { m_pointer.ignoreSslErrors(); });

    connect(&m_socket, &QWebSocket::connected, this, [this] {
        m_socket.sendTextMessage(QString::fromUtf8(registerMessage(m_clientKey)));
    });
    connect(&m_socket, &QWebSocket::textMessageReceived, this, &WebosTv::handleMessage);
    connect(&m_socket, &QWebSocket::disconnected, this, &WebosTv::handleClosed);
    connect(&m_socket, &QWebSocket::errorOccurred, this, &WebosTv::handleClosed);

    connect(&m_pointer, &QWebSocket::connected, this, [this] {
        for (const auto &name : std::as_const(m_buttonQueue))
            m_pointer.sendTextMessage(QString::fromUtf8(buttonMessage(name)));
        m_buttonQueue.clear();
    });
    auto pointerGone = [this] {
        m_pointerWanted = false;
        m_buttonQueue.clear();
    };
    connect(&m_pointer, &QWebSocket::disconnected, this, pointerGone);
    connect(&m_pointer, &QWebSocket::errorOccurred, this, pointerGone);

    m_connectTimeout.setSingleShot(true);
    m_connectTimeout.setInterval(6000);
    connect(&m_connectTimeout, &QTimer::timeout, this, [this] {
        if (m_state != State::Connecting)
            return;
        m_socket.abort();
        handleClosed();
    });
}

// ---------------------------------------------------------------- connection

void WebosTv::setState(State state)
{
    if (state == m_state)
        return;
    m_state = state;
    emit stateChanged();
}

void WebosTv::open(bool secure)
{
    m_secure = secure;
    m_open = true;
    m_connectTimeout.start();
    m_socket.open(controlUrl(m_ip, secure));
}

void WebosTv::connectToTv()
{
    if (m_open || m_state == State::Refused)
        return;
    if (m_clientKey.isEmpty()) {
        // Connecting would make the TV pop up its prompt, which should only
        // happen when someone asked for it.
        setState(State::NeedsPairing);
        return;
    }
    setState(State::Connecting);
    open(m_secure);
}

void WebosTv::pair()
{
    if (m_open) {
        m_open = false;
        m_socket.abort();
    }
    m_clientKey.clear();
    m_pairRequested = true;
    setState(State::Connecting);
    open(m_secure);
}

void WebosTv::shutdown()
{
    m_open = false;
    m_pending.clear();
    m_buttonQueue.clear();
    m_connectTimeout.stop();
    m_socket.abort();
    m_pointer.abort();
}

void WebosTv::handleClosed()
{
    if (!m_open)
        return;
    m_open = false;
    m_connectTimeout.stop();

    // Sets from before 2022 or so only listen on the plain port.
    if (m_state == State::Connecting && m_secure
        && m_socket.error() == QAbstractSocket::ConnectionRefusedError) {
        m_open = true;   // holds the place until the retry below starts
        QTimer::singleShot(0, this, [this] {
            if (m_open && m_state == State::Connecting)
                open(false);
        });
        return;
    }

    m_pointer.abort();
    m_pointerWanted = false;
    m_buttonQueue.clear();
    const auto pending = std::exchange(m_pending, {});
    for (const auto &done : pending)
        if (done)
            done(false, {});

    const bool asking = m_state == State::WaitingForAccept;
    m_pairRequested = false;
    if (asking)
        setState(State::Refused);
    else if (m_state != State::Refused)
        setState(m_clientKey.isEmpty() ? State::NeedsPairing : State::Off);
}

void WebosTv::handleMessage(const QString &text)
{
    const QJsonObject message = QJsonDocument::fromJson(text.toUtf8()).object();
    const QString type = message.value("type").toString(), id = message.value("id").toString();
    const QJsonObject payload = message.value("payload").toObject();

    if (id == QLatin1String(registerId)) {
        if (type == "registered") {
            m_clientKey = payload.value("client-key").toString();
            m_pairRequested = false;
            m_connectTimeout.stop();
            emit paired(m_clientKey);
            setState(State::Ready);
        } else if (type == "response") {
            // The key was missing or no longer good, so the TV is asking.
            m_connectTimeout.stop();
            setState(State::WaitingForAccept);
        } else if (type == "error") {
            m_open = false;
            m_pairRequested = false;
            m_connectTimeout.stop();
            m_clientKey.clear();
            m_socket.abort();
            setState(State::Refused);
        }
        return;
    }

    if (const Reply done = m_pending.take(id))
        done(type == "response" && payload.value("returnValue").toBool(true), payload);
}

// ---------------------------------------------------------------- control

void WebosTv::request(const QString &uri, const QJsonObject &payload, Reply done)
{
    if (m_state != State::Ready) {
        if (done)
            done(false, {});
        return;
    }
    const QString id = QString("req_%1").arg(++m_nextId);
    m_pending.insert(id, std::move(done));
    m_socket.sendTextMessage(QString::fromUtf8(requestMessage(id, uri, payload)));
}

void WebosTv::button(const QString &name)
{
    if (m_state != State::Ready)
        return;
    if (m_pointer.state() == QAbstractSocket::ConnectedState) {
        m_pointer.sendTextMessage(QString::fromUtf8(buttonMessage(name)));
        return;
    }
    if (m_buttonQueue.size() < 16)
        m_buttonQueue.append(name);
    openPointer();
}

void WebosTv::openPointer()
{
    if (m_pointerWanted)
        return;
    m_pointerWanted = true;
    request("ssap://com.webos.service.networkinput/getPointerInputSocket", {}, [this](bool ok, const QJsonObject &payload) {
        QUrl url(payload.value("socketPath").toString());
        if (!ok || !url.isValid() || !url.scheme().startsWith("ws")) {
            m_pointerWanted = false;
            m_buttonQueue.clear();
            return;
        }
        url.setHost(m_ip);   // the TV may name itself; only ever dial its address
        m_pointer.open(url);
    });
}

// ---------------------------------------------------------------- messages

QUrl WebosTv::controlUrl(const QString &ip, bool secure)
{
    return QUrl(secure ? QString("wss://%1:3001").arg(ip) : QString("ws://%1:3000").arg(ip));
}

QByteArray WebosTv::helloMessage()
{
    return json({{"type", "hello"}, {"id", "hello_0"}});
}

// A TV answers "hello" before any pairing, which is how the scan tells a
// webOS set from whatever else might be listening on the same port.
bool WebosTv::isWebosHello(const QByteArray &message)
{
    const QJsonObject object = QJsonDocument::fromJson(message).object();
    return object.value("type").toString() == "hello"
        && object.value("payload").toObject().value("deviceOS").toString().compare("webOS", Qt::CaseInsensitive) == 0;
}

QByteArray WebosTv::registerMessage(const QString &clientKey)
{
    QJsonObject payload = QJsonDocument::fromJson(webosPairingJson).object();
    if (!clientKey.isEmpty())
        payload.insert("client-key", clientKey);
    return json({{"type", "register"}, {"id", registerId}, {"payload", payload}});
}

QByteArray WebosTv::requestMessage(const QString &id, const QString &uri, const QJsonObject &payload)
{
    return json({{"type", "request"}, {"id", id}, {"uri", uri}, {"payload", payload}});
}

QByteArray WebosTv::buttonMessage(const QString &name)
{
    return "type:button\nname:" + name.toLatin1() + "\n\n";
}

QString WebosTv::buttonFor(const QString &key)
{
    static const QHash<QString, QString> buttons{
        {"Home", "HOME"}, {"Back", "BACK"}, {"Select", "ENTER"},
        {"Up", "UP"}, {"Down", "DOWN"}, {"Left", "LEFT"}, {"Right", "RIGHT"},
        {"Rev", "REWIND"}, {"Fwd", "FASTFORWARD"}, {"Play", "PLAY"}, {"Pause", "PAUSE"},
        {"VolumeUp", "VOLUMEUP"}, {"VolumeDown", "VOLUMEDOWN"}, {"VolumeMute", "MUTE"},
        {"Info", "INFO"}, {"Menu", "MENU"}, {"Exit", "EXIT"}};
    return buttons.value(key);
}

QVariantList WebosTv::parseApps(const QJsonObject &payload)
{
    QVariantList apps;
    const QJsonArray points = payload.value("launchPoints").toArray();
    for (const auto &value : points) {
        const QJsonObject point = value.toObject();
        const QString id = point.value("id").toString();
        if (id.isEmpty())
            continue;
        QString icon = point.value("largeIcon").toString();
        if (icon.isEmpty())
            icon = point.value("icon").toString();
        apps.append(QVariantMap{
            {"id", id},
            {"name", point.value("title").toString()},
            {"icon", icon},
            {"color", point.value("bgColor").toString()},
        });
    }
    return apps;
}

QUrl WebosTv::iconUrl(const QString &icon, const QString &ip, bool secure)
{
    const QUrl given(icon);
    if (!given.scheme().startsWith("http") || given.path().isEmpty())
        return {};
    QUrl url;
    url.setScheme(secure ? "https" : "http");
    url.setHost(ip);
    url.setPort(secure ? 3001 : 3000);
    url.setPath(given.path());
    return url;
}

bool WebosTv::isOn(const QString &powerState)
{
    static const QStringList off{"Power Off", "Suspend", "Active Standby"};
    return !off.contains(powerState);
}

// Wake-on-LAN: six FF bytes, then the TV's hardware address sixteen times.
QByteArray WebosTv::magicPacket(const QString &mac)
{
    const QByteArray address = QByteArray::fromHex(QString(mac).remove(':').remove('-').toLatin1());
    if (address.size() != 6)
        return {};
    QByteArray packet(6, '\xFF');
    for (int i = 0; i < 16; ++i)
        packet += address;
    return packet;
}

// `table` is /proc/net/arp: one line per neighbour, address first and
// hardware address fourth.
QString WebosTv::macFromArpTable(const QByteArray &table, const QString &ip)
{
    for (const auto &line : table.split('\n')) {
        const QList<QByteArray> columns = line.simplified().split(' ');
        if (columns.size() >= 4 && columns.at(0) == ip.toLatin1() && columns.at(3) != "00:00:00:00:00:00")
            return QString::fromLatin1(columns.at(3));
    }
    return {};
}
