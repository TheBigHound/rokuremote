#pragma once

#include <QByteArray>
#include <QHostAddress>
#include <QObject>
#include <QString>
#include <QTcpServer>

class QTcpSocket;

// Serves video from this machine over plain HTTP so a TV on the same network
// can play it: one file, and one folder holding a live stream. Only what was
// last handed to share() and shareFolder() is reachable, and only at addresses
// carrying a random token, so nothing else on disk is.
class MediaServer : public QObject {
    Q_OBJECT

public:
    // Fixed, so a firewall can be opened for it once.
    static constexpr quint16 defaultPort = 8642;

    explicit MediaServer(QObject *parent = nullptr);

    // Makes `file` the one thing served, listening first if need be. Returns
    // the path to ask for ("/media/<token>/<name>"), or nothing with `error`
    // saying why not.
    QString share(const QString &file, QString *error, quint16 port = defaultPort);
    // Offers the files directly inside `folder`, where a live stream's
    // playlist and segments are written. Returns the path they are under
    // ("/live/<token>/"), or nothing with `error` saying why not.
    QString shareFolder(const QString &folder, QString *error, quint16 port = defaultPort);
    void stopSharingFolder();
    quint16 port() const { return m_server.serverPort(); }

    // Reads a "Range: bytes=..." value against a file of `size` bytes. False
    // when the range cannot be met; without a range the whole file is meant.
    static bool parseRange(const QByteArray &header, qint64 size, qint64 *first, qint64 *last);
    static QByteArray contentType(const QString &name);
    // The name a Roku's player uses for this kind of file, or "" to let it guess.
    static QString streamFormat(const QString &name);
    // True when ufw is on and has no rule letting the network in on `port`.
    static bool firewallBlocks(const QString &ufwConf, const QString &userRules, quint16 port);
    // The same, read from this machine's own ufw files.
    static bool firewallBlocks(quint16 port);
    // This machine's address on the same network as `peer`, the one a TV there
    // can reach. Null when there is none.
    static QHostAddress addressFacing(const QHostAddress &peer);

private:
    void accept();
    void answer(QTcpSocket *socket, const QByteArray &request);
    bool listen(quint16 port, QString *error);
    // The file on disk a request path stands for, or nothing.
    QString fileFor(const QByteArray &path) const;

    QTcpServer m_server;
    QString m_file, m_token;
    QString m_folder, m_folderToken;
};
