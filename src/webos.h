#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QWebSocket>
#include <functional>

// One LG webOS TV, driven over its local control socket (SSAP: JSON over a
// WebSocket on port 3001, or 3000 on older sets). Unlike a Roku, the TV must
// agree once, on its own screen, before it takes orders; the key it hands
// back is what lets this computer in afterwards.
class WebosTv : public QObject {
    Q_OBJECT

public:
    enum class State {
        Off,                // no connection; the TV is off or unreachable
        Connecting,
        NeedsPairing,       // never paired, and nobody has asked the TV yet
        WaitingForAccept,   // the TV is showing its prompt
        Refused,            // the prompt was declined or timed out
        Ready,
    };
    using Reply = std::function<void(bool ok, const QJsonObject &payload)>;

    WebosTv(const QString &ip, const QString &clientKey, QObject *parent = nullptr);

    State state() const { return m_state; }
    QString ip() const { return m_ip; }

    // Connects if there is a key to connect with; otherwise waits for pair().
    void connectToTv();
    // Makes the TV show its "allow this device?" prompt.
    void pair();
    void request(const QString &uri, const QJsonObject &payload = {}, Reply done = {});
    void button(const QString &name);
    // Drops everything in flight without telling anyone; call before deleting.
    void shutdown();

    static QUrl controlUrl(const QString &ip, bool secure);
    static QByteArray helloMessage();
    static bool isWebosHello(const QByteArray &message);
    static QByteArray registerMessage(const QString &clientKey);
    static QByteArray requestMessage(const QString &id, const QString &uri, const QJsonObject &payload);
    static QByteArray buttonMessage(const QString &name);
    // The TV's name for one of the remote's keys, or "" when it has none.
    static QString buttonFor(const QString &key);
    static QVariantList parseApps(const QJsonObject &payload);
    // Where on the TV an app's icon lives, whatever host name the TV put in it.
    static QUrl iconUrl(const QString &icon, const QString &ip, bool secure);
    static bool isOn(const QString &powerState);
    static QByteArray magicPacket(const QString &mac);
    static QString macFromArpTable(const QByteArray &table, const QString &ip);

    bool secure() const { return m_secure; }

signals:
    void stateChanged();
    void paired(const QString &clientKey);

private:
    void open(bool secure);
    void setState(State state);
    void handleMessage(const QString &message);
    void handleClosed();
    void openPointer();

    QString m_ip;
    QString m_clientKey;
    State m_state = State::Off;
    bool m_secure = true;
    bool m_open = false;         // the control socket is in use
    bool m_pairRequested = false;
    int m_nextId = 0;
    QWebSocket m_socket;
    QWebSocket m_pointer;        // remote buttons go over their own socket
    bool m_pointerWanted = false;
    QStringList m_buttonQueue;   // pressed before that socket was up
    QHash<QString, Reply> m_pending;
    QTimer m_connectTimeout;
};
