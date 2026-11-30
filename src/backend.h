#pragma once

#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

class MediaServer;
class QNetworkReply;
class WebosTv;

// Finds the Rokus and LG webOS TVs on the local network and drives one of
// them: a Roku over its External Control Protocol (plain HTTP on port 8060),
// an LG through WebosTv. It only ever talks to addresses on this machine's own
// LAN that answered as one or the other.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(QString currentIp READ currentIp NOTIFY currentIpChanged)
    Q_PROPERTY(int currentIndex READ currentIndex NOTIFY currentIndexChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(QVariantMap status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool locked READ locked NOTIFY statusChanged)
    Q_PROPERTY(QVariantList apps READ apps NOTIFY appsChanged)
    Q_PROPERTY(QString appsMessage READ appsMessage NOTIFY appsChanged)
    Q_PROPERTY(QString activeAppId READ activeAppId NOTIFY activeAppChanged)
    Q_PROPERTY(QString activeAppName READ activeAppName NOTIFY activeAppChanged)
    Q_PROPERTY(bool typing READ typing NOTIFY typingChanged)

public:
    explicit Backend(QObject *parent = nullptr);

    QVariantList devices() const;
    QString currentIp() const { return m_currentIp; }
    int currentIndex() const;
    bool scanning() const { return m_scanning; }
    QVariantMap status() const { return m_status; }
    bool locked() const;
    QVariantList apps() const { return m_apps; }
    QString appsMessage() const { return m_appsMessage; }
    QString activeAppId() const { return m_activeAppId; }
    QString activeAppName() const { return m_activeAppName; }
    bool typing() const { return !m_typeQueue.isEmpty(); }

    // Begins the first scan and the status poll. Kept out of the constructor
    // so tests can build a Backend without touching the network.
    void start();

    Q_INVOKABLE void rescan();
    Q_INVOKABLE void select(const QString &ip);
    Q_INVOKABLE void key(const QString &name);
    Q_INVOKABLE void launch(const QString &appId);
    Q_INVOKABLE void typeText(const QString &text);
    Q_INVOKABLE void refresh();
    // Asks the selected LG TV to show its "allow this device?" prompt.
    Q_INVOKABLE void pair();
    // Plays a video file from this machine on the selected Roku, through the
    // Roku Remote Player channel (roku-channel/, installed by bin/install-channel).
    Q_INVOKABLE void playFile(const QUrl &file);
    // What offers this machine's video to the TV; made when first asked for.
    MediaServer *media();

    static bool isValidKey(const QString &name);
    static QVariantMap parseDeviceInfo(const QByteArray &xml, const QString &ip);
    static QVariantList parseApps(const QByteArray &xml, const QString &ip);
    static QVariantMap parseActiveApp(const QByteArray &xml);
    static bool isLanInterface(const QString &name, const QString &address);
    static QStringList hostsAround(const QString &address);
    static QStringList scanTargets();

signals:
    void devicesChanged();
    void currentIpChanged();
    void currentIndexChanged();
    void scanningChanged();
    void statusChanged();
    void appsChanged();
    void activeAppChanged();
    void typingChanged();
    // Something the user asked for did not happen; shown in the window.
    void failed(const QString &message);
    // Something the user asked for did happen and is worth saying so.
    void done(const QString &message);

private:
    QNetworkReply *get(const QString &ip, const QString &path, int timeoutMs);
    QNetworkReply *post(const QString &ip, const QString &path);
    void probe(const QString &ip, int attempt, int generation);
    void probeWebos(const QString &ip, bool secure, int generation);
    void found(const QString &ip, const QVariantMap &info);
    QVariantMap webosDevice(const QString &ip, bool secure) const;
    bool isWebos(const QString &ip) const;
    bool tvReady() const;
    void webosStateChanged();
    void webosUpdateStatus();
    void webosRefresh();
    void webosLoadApps();
    void webosLoadIcons(QVariantList apps);
    void webosKey(const QString &name);
    void webosWake();
    void probeDone(int generation);
    void loadApps();
    void sendNextCharacter();
    void setActiveApp(const QString &id, const QString &name);
    QString describeFailure(QNetworkReply *reply) const;

    QNetworkAccessManager m_network;
    QHash<QString, QVariantMap> m_devices;   // ip -> device info
    QString m_currentIp;
    QString m_preferredIp;                   // last used, restored on launch
    bool m_scanning = false;
    int m_generation = 0;
    int m_pendingProbes = 0;
    QSet<QString> m_seen;                    // answered during this scan
    QVariantMap m_status;
    QVariantList m_apps;
    QString m_appsMessage;
    QString m_appsLoadedFor;
    QString m_activeAppId, m_activeAppName;
    QStringList m_typeQueue;
    QTimer m_poll;

    MediaServer *m_media = nullptr;          // see media()
    WebosTv *m_tv = nullptr;                 // the selected device, when it is an LG
    bool m_tvOn = true;                      // connected, and not in standby
    bool m_tvPaused = false;                 // which way Play / Pause goes next
    bool m_tvWasAsking = false;
};
