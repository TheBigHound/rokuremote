#include "mediaserver.h"

#include <QFile>
#include <QFileInfo>
#include <QNetworkInterface>
#include <QPointer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QUrl>

namespace {

const qint64 chunkSize = 256 * 1024;
const int requestLimit = 16 * 1024;

void reply(QTcpSocket *socket, const QByteArray &status, const QByteArray &extraHeaders = {})
{
    socket->write("HTTP/1.1 " + status + "\r\n" + extraHeaders + "Content-Length: 0\r\nConnection: close\r\n\r\n");
    socket->disconnectFromHost();
}

}  // namespace

MediaServer::MediaServer(QObject *parent) : QObject(parent)
{
    connect(&m_server, &QTcpServer::newConnection, this, &MediaServer::accept);
}

QString MediaServer::share(const QString &file, QString *error, quint16 port)
{
    const QFileInfo info(file);
    if (!info.isFile() || !info.isReadable()) {
        if (error)
            *error = tr("That file cannot be read.");
        return {};
    }
    if (!m_server.isListening() && !m_server.listen(QHostAddress::AnyIPv4, port)) {
        if (error)
            *error = tr("Port %1 is in use, so the video cannot be offered to the TV.").arg(port);
        return {};
    }
    m_file = info.absoluteFilePath();
    m_token = QString::number(QRandomGenerator::system()->generate64(), 16);
    return QString("/media/%1/%2").arg(m_token, QString::fromLatin1(QUrl::toPercentEncoding(info.fileName())));
}

bool MediaServer::parseRange(const QByteArray &header, qint64 size, qint64 *first, qint64 *last)
{
    *first = 0;
    *last = size - 1;
    const QByteArray value = header.trimmed();
    if (value.isEmpty())
        return size > 0;

    static const QRegularExpression pattern("^bytes=(\\d*)-(\\d*)$");
    const auto match = pattern.match(QString::fromLatin1(value));
    if (!match.hasMatch() || size <= 0)
        return false;
    const QString from = match.captured(1), to = match.captured(2);
    if (from.isEmpty() && to.isEmpty())
        return false;
    if (from.isEmpty()) {
        // "-N": the last N bytes.
        const qint64 count = to.toLongLong();
        if (count <= 0)
            return false;
        *first = qMax<qint64>(0, size - count);
        return true;
    }
    *first = from.toLongLong();
    if (!to.isEmpty())
        *last = qMin(to.toLongLong(), size - 1);
    return *first <= *last;
}

QByteArray MediaServer::contentType(const QString &name)
{
    const QString suffix = QFileInfo(name).suffix().toLower();
    if (suffix == "mp4" || suffix == "m4v")
        return "video/mp4";
    if (suffix == "mov")
        return "video/quicktime";
    if (suffix == "mkv")
        return "video/x-matroska";
    if (suffix == "webm")
        return "video/webm";
    if (suffix == "ts")
        return "video/mp2t";
    if (suffix == "m3u8")
        return "application/vnd.apple.mpegurl";
    return "application/octet-stream";
}

QString MediaServer::streamFormat(const QString &name)
{
    const QString suffix = QFileInfo(name).suffix().toLower();
    if (suffix == "mp4" || suffix == "m4v" || suffix == "mov")
        return "mp4";
    if (suffix == "mkv" || suffix == "webm")
        return "mkv";
    if (suffix == "m3u8")
        return "hls";
    return {};
}

bool MediaServer::firewallBlocks(const QString &ufwConf, const QString &userRules, quint16 port)
{
    static const QRegularExpression enabled("^ENABLED=yes", QRegularExpression::MultilineOption);
    if (!enabled.match(ufwConf).hasMatch())
        return false;
    const QRegularExpression allowed(
        QString("^-A ufw-user-input\\b.*--dports? \\S*\\b%1\\b.*-j ACCEPT").arg(port),
        QRegularExpression::MultilineOption);
    return !allowed.match(userRules).hasMatch();
}

QHostAddress MediaServer::addressFacing(const QHostAddress &peer)
{
    for (const QNetworkInterface &interface : QNetworkInterface::allInterfaces()) {
        if (!(interface.flags() & QNetworkInterface::IsUp))
            continue;
        for (const QNetworkAddressEntry &entry : interface.addressEntries())
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol
                && peer.isInSubnet(entry.ip(), entry.prefixLength()))
                return entry.ip();
    }
    return {};
}

void MediaServer::accept()
{
    while (QTcpSocket *socket = m_server.nextPendingConnection()) {
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
            // Only the request head matters; anything after it is ignored.
            if (socket->property("answered").toBool())
                return;
            const QByteArray head = socket->peek(requestLimit);
            const int end = head.indexOf("\r\n\r\n");
            if (end < 0) {
                if (head.size() >= requestLimit)
                    reply(socket, "431 Request Header Fields Too Large");
                return;
            }
            socket->setProperty("answered", true);
            answer(socket, head.left(end));
        });
    }
}

void MediaServer::answer(QTcpSocket *socket, const QByteArray &request)
{
    const QList<QByteArray> lines = request.split('\n');
    const QList<QByteArray> start = lines.value(0).trimmed().split(' ');
    const QByteArray method = start.value(0);
    if (start.size() < 3 || (method != "GET" && method != "HEAD")) {
        reply(socket, "405 Method Not Allowed", "Allow: GET, HEAD\r\n");
        return;
    }
    // The token is the whole check: the name after it is only for show.
    const QByteArray wanted = "/media/" + m_token.toLatin1() + "/";
    if (m_token.isEmpty() || !start.value(1).startsWith(wanted)) {
        reply(socket, "404 Not Found");
        return;
    }

    QByteArray range;
    for (const QByteArray &line : lines.mid(1))
        if (line.toLower().startsWith("range:"))
            range = line.mid(6);

    auto *file = new QFile(m_file, socket);
    if (!file->open(QIODevice::ReadOnly)) {
        reply(socket, "404 Not Found");
        return;
    }
    const qint64 size = file->size();
    qint64 first = 0, last = 0;
    if (!parseRange(range, size, &first, &last)) {
        reply(socket, "416 Range Not Satisfiable", "Content-Range: bytes */" + QByteArray::number(size) + "\r\n");
        return;
    }

    const bool partial = !range.trimmed().isEmpty();
    QByteArray head = partial ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n";
    head += "Content-Type: " + contentType(m_file) + "\r\n";
    head += "Content-Length: " + QByteArray::number(last - first + 1) + "\r\n";
    head += "Accept-Ranges: bytes\r\n";
    if (partial)
        head += "Content-Range: bytes " + QByteArray::number(first) + "-" + QByteArray::number(last)
                + "/" + QByteArray::number(size) + "\r\n";
    head += "Connection: close\r\n\r\n";
    socket->write(head);
    if (method == "HEAD") {
        socket->disconnectFromHost();
        return;
    }

    // Feeds the socket a chunk at a time, waiting for it to drain, so a large
    // film is never held in memory.
    file->seek(first);
    auto remaining = std::make_shared<qint64>(last - first + 1);
    auto feed = [socket, file, remaining] {
        while (*remaining > 0 && socket->bytesToWrite() < chunkSize) {
            const QByteArray chunk = file->read(qMin(chunkSize, *remaining));
            if (chunk.isEmpty()) {
                *remaining = 0;
                break;
            }
            *remaining -= chunk.size();
            socket->write(chunk);
        }
        if (*remaining <= 0)
            socket->disconnectFromHost();
    };
    connect(socket, &QTcpSocket::bytesWritten, socket, feed);
    feed();
}
