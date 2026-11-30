#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "backend.h"
#include "mediaserver.h"
#include "mirror.h"
#include "webos.h"
#include "theme.h"
#include "translator.h"

// Stands in for a Roku's control port: notes what it is asked, takes a launch,
// and says which app is showing.
struct FakeRoku {
    QTcpServer server;
    QList<QByteArray> requests;
    QByteArray launchStatus = "200 OK";
    QByteArray activeApp = "<app id=\"dev\" type=\"appl\" version=\"1.0.1\">Roku Remote Player</app>";

    FakeRoku()
    {
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
            while (QTcpSocket *socket = server.nextPendingConnection()) {
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                    if (!socket->peek(16384).contains("\r\n\r\n"))
                        return;
                    const QByteArray line = socket->readAll().split('\r').first();
                    requests << line;
                    const bool asking = line.startsWith("GET /query/active-app ");
                    const QByteArray body = asking ? "<active-app>" + activeApp + "</active-app>" : QByteArray();
                    socket->write("HTTP/1.1 " + (asking ? QByteArray("200 OK") : launchStatus)
                                  + "\r\nContent-Length: " + QByteArray::number(body.size())
                                  + "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
            }
        });
        server.listen(QHostAddress::LocalHost);
    }
};

class RokuRemoteTests : public QObject {
    Q_OBJECT

private slots:
    void keysAreChecked()
    {
        QVERIFY(Backend::isValidKey("Home"));
        QVERIFY(Backend::isValidKey("FindRemote"));
        QVERIFY(Backend::isValidKey("Lit_a"));
        QVERIFY(Backend::isValidKey(QString::fromUtf8("Lit_\xF0\x9F\x98\x80")));
        QVERIFY(!Backend::isValidKey("Lit_ab"));
        QVERIFY(!Backend::isValidKey("Lit_"));
        QVERIFY(!Backend::isValidKey("../launch/12"));
    }

    void deviceInfoIsParsed()
    {
        const QByteArray xml = R"(<?xml version="1.0" encoding="UTF-8" ?>
<device-info>
    <model-name>Streaming Stick 4K</model-name>
    <user-device-name>Den</user-device-name>
    <friendly-device-name>Other name</friendly-device-name>
    <power-mode>PowerOn</power-mode>
    <supports-find-remote>true</supports-find-remote>
    <ecp-setting-mode>limited</ecp-setting-mode>
</device-info>)";
        const QVariantMap info = Backend::parseDeviceInfo(xml, "192.168.1.39");
        QCOMPARE(info.value("name").toString(), QString("Den"));
        QCOMPARE(info.value("model").toString(), QString("Streaming Stick 4K"));
        QCOMPARE(info.value("ip").toString(), QString("192.168.1.39"));
        QCOMPARE(info.value("on").toBool(), true);
        QCOMPARE(info.value("supportsFindRemote").toBool(), true);
        QCOMPARE(info.value("ecpMode").toString(), QString("limited"));
    }

    void somethingElseOnThePortIsNotARoku()
    {
        QVERIFY(Backend::parseDeviceInfo("<html><body>hello</body></html>", "192.168.1.5").isEmpty());
        QVERIFY(Backend::parseDeviceInfo("", "192.168.1.5").isEmpty());
    }

    void appsAreParsed()
    {
        const QByteArray xml = R"(<apps>
    <app id="12" type="appl" version="5.1">Netflix</app>
    <app id="837" type="appl" version="2.2">YouTube</app>
</apps>)";
        const QVariantList apps = Backend::parseApps(xml, "192.168.1.39");
        QCOMPARE(apps.size(), 2);
        QCOMPARE(apps.at(1).toMap().value("name").toString(), QString("YouTube"));
        QCOMPARE(apps.at(0).toMap().value("icon").toString(), QString("http://192.168.1.39:8060/query/icon/12"));
    }

    void activeAppIsParsed()
    {
        const QVariantMap app = Backend::parseActiveApp(R"(<active-app><app id="12" type="appl">Netflix</app></active-app>)");
        QCOMPARE(app.value("id").toString(), QString("12"));
        QCOMPARE(app.value("name").toString(), QString("Netflix"));
        // The home screen has no id.
        QCOMPARE(Backend::parseActiveApp("<active-app><app>Roku</app></active-app>").value("id").toString(), QString());
    }

    void onlyTheRealLanIsScanned()
    {
        QVERIFY(Backend::isLanInterface("wlo1", "192.168.1.145"));
        QVERIFY(Backend::isLanInterface("enp3s0", "10.0.0.12"));
        QVERIFY(!Backend::isLanInterface("nordlynx", "10.5.0.2"));
        QVERIFY(!Backend::isLanInterface("tailscale0", "100.103.47.24"));
        QVERIFY(!Backend::isLanInterface("wlo1", "100.64.0.9"));
        QVERIFY(!Backend::isLanInterface("wlo1", "8.8.8.8"));
        QVERIFY(!Backend::isLanInterface("lo", "127.0.0.1"));

        const QStringList hosts = Backend::hostsAround("192.168.1.145");
        QCOMPARE(hosts.size(), 253);
        QVERIFY(hosts.contains("192.168.1.1"));
        QVERIFY(hosts.contains("192.168.1.254"));
        QVERIFY(!hosts.contains("192.168.1.145"));
        QVERIFY(!hosts.contains("192.168.1.255"));
    }

    void nothingHappensWithoutARoku()
    {
        Backend backend;
        QSignalSpy failures(&backend, &Backend::failed);
        backend.key("Home");
        backend.typeText("hello");
        QCOMPARE(failures.count(), 2);
        QVERIFY(!backend.typing());
        QCOMPARE(backend.currentIndex(), -1);
    }

    void rokuDevicesSayWhatTheyAre()
    {
        const QVariantMap info = Backend::parseDeviceInfo("<device-info><model-name>Ultra</model-name></device-info>", "192.168.1.39");
        QCOMPARE(info.value("kind").toString(), QString("roku"));
        QVERIFY(Backend::isValidKey("PlayPause"));
        // LG-only keys never reach a Roku.
        QVERIFY(!Backend::isValidKey("Exit"));
    }

    void webosTvIsToldFromOtherThings()
    {
        QVERIFY(WebosTv::isWebosHello(R"({"type":"hello","payload":{"protocolVersion":1,"deviceType":"tv","deviceOS":"webOS","deviceOSVersion":"4.1.0"}})"));
        QVERIFY(!WebosTv::isWebosHello(R"({"type":"hello","payload":{"deviceOS":"other"}})"));
        QVERIFY(!WebosTv::isWebosHello(R"({"type":"error","payload":{"deviceOS":"webOS"}})"));
        QVERIFY(!WebosTv::isWebosHello("<html>dev server</html>"));
        QVERIFY(!WebosTv::isWebosHello(""));

        QCOMPARE(WebosTv::controlUrl("192.168.1.50", true), QUrl("wss://192.168.1.50:3001"));
        QCOMPARE(WebosTv::controlUrl("192.168.1.50", false), QUrl("ws://192.168.1.50:3000"));
    }

    void webosRegistrationCarriesTheKey()
    {
        const QJsonObject first = QJsonDocument::fromJson(WebosTv::registerMessage({})).object();
        QCOMPARE(first.value("type").toString(), QString("register"));
        const QJsonObject payload = first.value("payload").toObject();
        QCOMPARE(payload.value("pairingType").toString(), QString("PROMPT"));
        QVERIFY(!payload.contains("client-key"));
        // The signed block is what earns the button and typing permissions.
        const QJsonObject manifest = payload.value("manifest").toObject();
        QVERIFY(manifest.value("signed").toObject().value("permissions").toArray().contains("CONTROL_MOUSE_AND_KEYBOARD"));
        QVERIFY(!manifest.value("signatures").toArray().at(0).toObject().value("signature").toString().isEmpty());

        const QJsonObject again = QJsonDocument::fromJson(WebosTv::registerMessage("abc123")).object();
        QCOMPARE(again.value("payload").toObject().value("client-key").toString(), QString("abc123"));
    }

    void webosMessagesAreBuilt()
    {
        const QJsonObject request = QJsonDocument::fromJson(
            WebosTv::requestMessage("req_7", "ssap://system.launcher/launch", {{"id", "netflix"}})).object();
        QCOMPARE(request.value("type").toString(), QString("request"));
        QCOMPARE(request.value("id").toString(), QString("req_7"));
        QCOMPARE(request.value("uri").toString(), QString("ssap://system.launcher/launch"));
        QCOMPARE(request.value("payload").toObject().value("id").toString(), QString("netflix"));

        QCOMPARE(WebosTv::buttonMessage("HOME"), QByteArray("type:button\nname:HOME\n\n"));
    }

    void webosKeysAreMapped()
    {
        QCOMPARE(WebosTv::buttonFor("Select"), QString("ENTER"));
        QCOMPARE(WebosTv::buttonFor("Fwd"), QString("FASTFORWARD"));
        QCOMPARE(WebosTv::buttonFor("VolumeMute"), QString("MUTE"));
        QCOMPARE(WebosTv::buttonFor("Exit"), QString("EXIT"));
        // Roku-only keys have no LG button.
        QCOMPARE(WebosTv::buttonFor("InstantReplay"), QString());
        QCOMPARE(WebosTv::buttonFor("FindRemote"), QString());
        QCOMPARE(WebosTv::buttonFor("../x"), QString());
    }

    void webosAppsAreParsed()
    {
        // Built by hand rather than from a raw string: moc reads the "//" of a
        // URL inside one as the start of a comment.
        const QJsonObject payload{{"returnValue", true}, {"launchPoints", QJsonArray{
            QJsonObject{{"id", "netflix"}, {"title", "Netflix"}, {"bgColor", "#000000"},
                        {"icon", "http://lgsmarttv.lan:3000/resources/aa/icon.png"},
                        {"largeIcon", "http://lgsmarttv.lan:3000/resources/aa/large.png"}},
            QJsonObject{{"id", "com.webos.app.hdmi1"}, {"title", "HDMI 1"}, {"largeIcon", ""},
                        {"icon", "https://192.168.1.50:3001/resources/bb/hdmi.png"}},
            QJsonObject{{"title", "No id"}},
        }}};
        const QVariantList apps = WebosTv::parseApps(payload);
        QCOMPARE(apps.size(), 2);
        QCOMPARE(apps.at(0).toMap().value("name").toString(), QString("Netflix"));
        QCOMPARE(apps.at(0).toMap().value("icon").toString(), QString("http://lgsmarttv.lan:3000/resources/aa/large.png"));
        QCOMPARE(apps.at(0).toMap().value("color").toString(), QString("#000000"));
        QCOMPARE(apps.at(1).toMap().value("id").toString(), QString("com.webos.app.hdmi1"));
        QCOMPARE(apps.at(1).toMap().value("icon").toString(), QString("https://192.168.1.50:3001/resources/bb/hdmi.png"));
        QVERIFY(WebosTv::parseApps({}).isEmpty());
    }

    void webosIconsOnlyComeFromTheTv()
    {
        // Whatever host the TV wrote, the icon is fetched from the TV's address.
        QCOMPARE(WebosTv::iconUrl("http://lgsmarttv.lan:3000/resources/aa/icon.png", "192.168.1.50", true),
                 QUrl("https://192.168.1.50:3001/resources/aa/icon.png"));
        QCOMPARE(WebosTv::iconUrl("https://elsewhere.example/x.png", "192.168.1.50", false),
                 QUrl("http://192.168.1.50:3000/x.png"));
        QVERIFY(!WebosTv::iconUrl("/usr/palm/applications/x/icon.png", "192.168.1.50", true).isValid());
        QVERIFY(!WebosTv::iconUrl("", "192.168.1.50", true).isValid());
    }

    void webosPowerStatesAreRead()
    {
        QVERIFY(WebosTv::isOn("Active"));
        QVERIFY(WebosTv::isOn("Screen Off"));
        QVERIFY(!WebosTv::isOn("Active Standby"));
        QVERIFY(!WebosTv::isOn("Suspend"));
    }

    void wakePacketIsBuilt()
    {
        const QByteArray packet = WebosTv::magicPacket("a8:23:fe:01:02:03");
        QCOMPARE(packet.size(), 102);
        QCOMPARE(packet.left(6), QByteArray(6, '\xFF'));
        QCOMPARE(packet.mid(6, 6).toHex(), QByteArray("a823fe010203"));
        QCOMPARE(packet.right(6).toHex(), QByteArray("a823fe010203"));
        QCOMPARE(WebosTv::magicPacket("A8-23-FE-01-02-03"), packet);
        QVERIFY(WebosTv::magicPacket("").isEmpty());
        QVERIFY(WebosTv::magicPacket("a8:23:fe").isEmpty());
    }

    void hardwareAddressIsFoundInTheArpTable()
    {
        const QByteArray table =
            "IP address       HW type     Flags       HW address            Mask     Device\n"
            "192.168.1.1      0x1         0x2         11:22:33:44:55:66     *        wlo1\n"
            "192.168.1.50     0x1         0x2         a8:23:fe:01:02:03     *        wlo1\n"
            "192.168.1.51     0x1         0x0         00:00:00:00:00:00     *        wlo1\n";
        QCOMPARE(WebosTv::macFromArpTable(table, "192.168.1.50"), QString("a8:23:fe:01:02:03"));
        QCOMPARE(WebosTv::macFromArpTable(table, "192.168.1.5"), QString());
        QCOMPARE(WebosTv::macFromArpTable(table, "192.168.1.51"), QString());
    }

    void unpairedTvWaitsToBeAsked()
    {
        // Connecting without a key would put a prompt on the TV unasked.
        WebosTv tv("192.168.1.50", {});
        tv.connectToTv();
        QCOMPARE(tv.state(), WebosTv::State::NeedsPairing);
        bool answered = false;
        tv.request("ssap://system/turnOff", {}, [&](bool ok, const QJsonObject &) { answered = !ok; });
        QVERIFY(answered);
    }

    void byteRangesAreRead()
    {
        qint64 first = -1, last = -1;
        QVERIFY(MediaServer::parseRange("", 1000, &first, &last));
        QCOMPARE(first, 0); QCOMPARE(last, 999);
        QVERIFY(MediaServer::parseRange(" bytes=200-299\r", 1000, &first, &last));
        QCOMPARE(first, 200); QCOMPARE(last, 299);
        QVERIFY(MediaServer::parseRange("bytes=900-", 1000, &first, &last));
        QCOMPARE(first, 900); QCOMPARE(last, 999);
        // The last 100 bytes, and an end past the file is cut to it.
        QVERIFY(MediaServer::parseRange("bytes=-100", 1000, &first, &last));
        QCOMPARE(first, 900); QCOMPARE(last, 999);
        QVERIFY(MediaServer::parseRange("bytes=990-5000", 1000, &first, &last));
        QCOMPARE(last, 999);

        QVERIFY(!MediaServer::parseRange("bytes=1000-", 1000, &first, &last));
        QVERIFY(!MediaServer::parseRange("bytes=5-2", 1000, &first, &last));
        QVERIFY(!MediaServer::parseRange("bytes=-", 1000, &first, &last));
        QVERIFY(!MediaServer::parseRange("lines=1-2", 1000, &first, &last));
    }

    void videoKindsAreNamed()
    {
        QCOMPARE(MediaServer::contentType("/films/A Film.MP4"), QByteArray("video/mp4"));
        QCOMPARE(MediaServer::contentType("a.mkv"), QByteArray("video/x-matroska"));
        QCOMPARE(MediaServer::contentType("notes.txt"), QByteArray("application/octet-stream"));
        QCOMPARE(MediaServer::streamFormat("a.m4v"), QString("mp4"));
        QCOMPARE(MediaServer::streamFormat("a.mkv"), QString("mkv"));
        QCOMPARE(MediaServer::streamFormat("a.bin"), QString());
    }

    void firewallIsReadForTheMediaPort()
    {
        const QString on = "# comment\nENABLED=yes\nLOGLEVEL=low\n";
        const QString other = "-A ufw-user-input -p tcp --dport 7236 -s 192.168.0.0/16 -j ACCEPT\n";
        const QString ours = other + "-A ufw-user-input -p tcp --dport 8642 -s 192.168.0.0/16 -j ACCEPT\n";
        QVERIFY(MediaServer::firewallBlocks(on, other, 8642));
        QVERIFY(!MediaServer::firewallBlocks(on, ours, 8642));
        QVERIFY(!MediaServer::firewallBlocks("ENABLED=no\n", other, 8642));
        // Unreadable files are no evidence of a block.
        QVERIFY(!MediaServer::firewallBlocks("", "", 8642));
    }

    void onlyTheSharedFileIsServed()
    {
        QTemporaryDir dir;
        const QString film = dir.path() + "/A Film.mp4";
        QByteArray contents;
        for (int i = 0; i < 700 * 1024; ++i)
            contents.append(char('a' + i % 26));
        write(film, contents);

        MediaServer server;
        QString error;
        QVERIFY(server.share(dir.path() + "/missing.mp4", &error, 0).isEmpty());
        QVERIFY(!error.isEmpty());

        const QString path = server.share(film, &error, 0);
        QVERIFY(path.startsWith("/media/"));
        QVERIFY(path.endsWith("/A%20Film.mp4"));

        const auto ask = [&](const QByteArray &request) { return fetch(server.port(), request); };

        QByteArray answer = ask("GET " + path.toLatin1() + " HTTP/1.1\r\nHost: x\r\n\r\n");
        QVERIFY(answer.startsWith("HTTP/1.1 200 OK\r\n"));
        QVERIFY(answer.contains("Content-Type: video/mp4\r\n"));
        QVERIFY(answer.contains("Accept-Ranges: bytes\r\n"));
        QCOMPARE(answer.mid(answer.indexOf("\r\n\r\n") + 4), contents);

        answer = ask("GET " + path.toLatin1() + " HTTP/1.1\r\nRange: bytes=26-51\r\n\r\n");
        QVERIFY(answer.startsWith("HTTP/1.1 206 Partial Content\r\n"));
        QVERIFY(answer.contains("Content-Range: bytes 26-51/716800\r\n"));
        QCOMPARE(answer.mid(answer.indexOf("\r\n\r\n") + 4), QByteArray("abcdefghijklmnopqrstuvwxyz"));

        answer = ask("HEAD " + path.toLatin1() + " HTTP/1.1\r\n\r\n");
        QVERIFY(answer.contains("Content-Length: 716800\r\n"));
        QVERIFY(answer.endsWith("\r\n\r\n"));

        answer = ask("GET " + path.toLatin1() + " HTTP/1.1\r\nRange: bytes=716800-\r\n\r\n");
        QVERIFY(answer.startsWith("HTTP/1.1 416 "));

        // Nothing else on disk is reachable, with or without a guess at the token.
        QVERIFY(ask("GET /media/0/A%20Film.mp4 HTTP/1.1\r\n\r\n").startsWith("HTTP/1.1 404 "));
        QVERIFY(ask("GET /etc/passwd HTTP/1.1\r\n\r\n").startsWith("HTTP/1.1 404 "));
        QVERIFY(ask("POST " + path.toLatin1() + " HTTP/1.1\r\n\r\n").startsWith("HTTP/1.1 405 "));

        // Sharing another file retires the first address.
        write(dir.path() + "/b.mkv", "second");
        const QString second = server.share(dir.path() + "/b.mkv", &error, 0);
        QVERIFY(ask("GET " + path.toLatin1() + " HTTP/1.1\r\n\r\n").startsWith("HTTP/1.1 404 "));
        QVERIFY(ask("GET " + second.toLatin1() + " HTTP/1.1\r\n\r\n").endsWith("\r\n\r\nsecond"));
    }

    void playingAFileNeedsARoku()
    {
        Backend backend;
        QSignalSpy failures(&backend, &Backend::failed);
        backend.playFile(QUrl::fromLocalFile("/tmp/film.mp4"));
        QCOMPARE(failures.count(), 1);
    }

    void aSharedFolderServesOnlyItsOwnFiles()
    {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("live/inner"));
        write(dir.path() + "/live/stream.m3u8", "#EXTM3U\n");
        write(dir.path() + "/live/stream0.ts", "picture");
        write(dir.path() + "/live/.hidden", "hidden");
        write(dir.path() + "/live/inner/deep.ts", "deep");
        write(dir.path() + "/outside.ts", "outside");

        MediaServer server;
        QString error;
        QVERIFY(server.shareFolder(dir.path() + "/missing", &error, 0).isEmpty());
        QVERIFY(!error.isEmpty());
        const QByteArray base = server.shareFolder(dir.path() + "/live", &error, 0).toLatin1();
        QVERIFY(base.startsWith("/live/"));
        const auto get = [&](const QByteArray &path) {
            return fetch(server.port(), "GET " + path + " HTTP/1.1\r\n\r\n");
        };

        QByteArray answer = get(base + "stream.m3u8");
        QVERIFY(answer.startsWith("HTTP/1.1 200 OK\r\n"));
        QVERIFY(answer.contains("Content-Type: application/vnd.apple.mpegurl\r\n"));
        // A live playlist must be fetched afresh every time.
        QVERIFY(answer.contains("Cache-Control: no-store\r\n"));
        QVERIFY(answer.endsWith("\r\n\r\n#EXTM3U\n"));
        QVERIFY(get(base + "stream0.ts").endsWith("\r\n\r\npicture"));

        // Nothing but the plain files directly inside the folder.
        QVERIFY(get(base + "missing.ts").startsWith("HTTP/1.1 404 "));
        QVERIFY(get(base + ".hidden").startsWith("HTTP/1.1 404 "));
        QVERIFY(get(base + "inner/deep.ts").startsWith("HTTP/1.1 404 "));
        QVERIFY(get(base + "../outside.ts").startsWith("HTTP/1.1 404 "));
        QVERIFY(get(base + "%2e%2e/outside.ts").startsWith("HTTP/1.1 404 "));
        QVERIFY(get("/live/0/stream.m3u8").startsWith("HTTP/1.1 404 "));
        QVERIFY(get("/live//stream.m3u8").startsWith("HTTP/1.1 404 "));

        // A file can be shared alongside it without disturbing it.
        write(dir.path() + "/film.mkv", "film");
        const QByteArray film = server.share(dir.path() + "/film.mkv", &error, 0).toLatin1();
        QVERIFY(get(film).endsWith("\r\n\r\nfilm"));
        QVERIFY(get(base + "stream0.ts").endsWith("\r\n\r\npicture"));

        server.stopSharingFolder();
        QVERIFY(get(base + "stream.m3u8").startsWith("HTTP/1.1 404 "));
        QVERIFY(get(film).endsWith("\r\n\r\nfilm"));
    }

    void mirrorPicksTheMonitorInUse()
    {
        const QByteArray listed = "eDP-2|1920x1080\nHDMI-A-1|3840x2160\n";
        QCOMPARE(Mirror::chooseMonitor(listed, R"({"id": 3, "monitor": "HDMI-A-1"})"), QString("HDMI-A-1"));
        // Without Hyprland, or on a monitor the recorder cannot see, the first.
        QCOMPARE(Mirror::chooseMonitor(listed, ""), QString("eDP-2"));
        QCOMPARE(Mirror::chooseMonitor(listed, R"({"monitor": "ROKU"})"), QString("eDP-2"));
        // And when the recorder lists none, its own word for "the first one".
        QCOMPARE(Mirror::chooseMonitor("", ""), QString("screen"));

        const QStringList arguments = Mirror::recorderArguments("eDP-2", "/run/x/stream.m3u8");
        QCOMPARE(arguments.value(arguments.indexOf("-w") + 1), QString("eDP-2"));
        QCOMPARE(arguments.value(arguments.indexOf("-a") + 1), QString("default_output"));
        QCOMPARE(arguments.last(), QString("/run/x/stream.m3u8"));
    }

    void livePlaylistPiecesAreCounted()
    {
        QCOMPARE(Mirror::segmentsIn(""), 0);
        QCOMPARE(Mirror::segmentsIn("#EXTM3U\n#EXT-X-TARGETDURATION:1\n"), 0);
        QCOMPARE(Mirror::segmentsIn("#EXTM3U\n#EXTINF:1.000000,\nstream0.ts\n#EXTINF:1.000000,\nstream1.ts\n"), 2);
    }

    void mirroringRecordsTheScreenAndTellsTheRoku()
    {
        QTemporaryDir dir;
        FakeRoku roku;
        MediaServer server;
        const Mirror::Setup setup = fakeSetup(dir.path(), roku);
        Mirror mirror(&server, setup);
        QSignalSpy failures(&mirror, &Mirror::failed);
        QSignalSpy told(&mirror, &Mirror::done);
        QVERIFY(mirror.available());

        mirror.toggle("127.0.0.1");
        QVERIFY(mirror.busy());
        QTRY_VERIFY(mirror.active());
        QVERIFY(!mirror.busy());
        QCOMPARE(told.count(), 1);

        // The recorder was pointed at the monitor it listed and at the sound
        // going to the speakers, which were muted.
        const QString recorded = QString::fromUtf8(read(setup.recorder + ".args"));
        QVERIFY(recorded.startsWith("-w FAKE-1 "));
        QVERIFY(recorded.contains(" -a default_output "));
        QVERIFY(recorded.trimmed().endsWith(setup.folder + "/stream.m3u8"));
        QVERIFY(read(setup.pactl + ".calls").endsWith("set-sink-mute speakers 1\n"));

        // The Roku was handed an address on this machine, and the stream is there.
        const QByteArray launch = roku.requests.value(0);
        const QByteArray lead = "POST /launch/dev?url=http%3A%2F%2F127.0.0.1%3A" + QByteArray::number(server.port()) + "%2Flive%2F";
        QVERIFY2(launch.startsWith(lead), launch.constData());
        QVERIFY(launch.contains("%2Fstream.m3u8&"));
        QVERIFY(launch.contains("&format=hls"));
        const QByteArray address = QByteArray::fromPercentEncoding(launch.mid(launch.indexOf("url=") + 4).split('&').first());
        const QByteArray playlist = "GET " + address.mid(address.indexOf("/live/")) + " HTTP/1.1\r\n\r\n";
        QVERIFY(fetch(server.port(), playlist).contains("#EXTM3U"));

        // Stopping interrupts the recorder, which ends the stream; the ended
        // stream stays offered for the Roku to see, and the sound comes back.
        mirror.toggle("127.0.0.1");
        QVERIFY(mirror.busy());
        QTRY_VERIFY(!mirror.busy());
        QVERIFY(!mirror.active());
        QVERIFY(fetch(server.port(), playlist).contains("#EXT-X-ENDLIST"));
        QVERIFY(read(setup.pactl + ".calls").endsWith("set-sink-mute speakers 0\n"));
        QCOMPARE(failures.count(), 0);
    }

    void mirroringStopsWhenTheTvLeavesTheStream()
    {
        QTemporaryDir dir;
        FakeRoku roku;
        MediaServer server;
        Mirror::Setup setup = fakeSetup(dir.path(), roku);
        setup.watchMs = 50;
        Mirror mirror(&server, setup);
        QSignalSpy failures(&mirror, &Mirror::failed);

        mirror.toggle("127.0.0.1");
        QTRY_VERIFY(mirror.active());
        // Still on the stream after a few looks.
        QTest::qWait(250);
        QVERIFY(mirror.active());

        // Someone presses Home on the TV's own remote.
        roku.activeApp = "<app>Roku</app>";
        QTRY_VERIFY(!mirror.active() && !mirror.busy());
        QVERIFY(read(setup.pactl + ".calls").endsWith("set-sink-mute speakers 0\n"));
        QCOMPARE(failures.count(), 0);
    }

    void mirroringSaysWhyItStopped()
    {
        QTemporaryDir dir;
        FakeRoku roku;
        MediaServer server;
        Mirror::Setup setup = fakeSetup(dir.path(), roku);

        {
            // The Roku has no player channel: the recorder is stopped again.
            roku.launchStatus = "404 Not Found";
            Mirror mirror(&server, setup);
            QSignalSpy failures(&mirror, &Mirror::failed);
            mirror.toggle("127.0.0.1");
            QTRY_COMPARE(failures.count(), 1);
            QVERIFY(failures.first().first().toString().contains("bin/install-channel 127.0.0.1"));
            QTRY_VERIFY(!mirror.busy());
            QVERIFY(!mirror.active());
            QVERIFY(read(setup.pactl + ".calls").endsWith("set-sink-mute speakers 0\n"));
            QVERIFY(QDir(setup.folder).exists());
        }
        // A Mirror that goes away takes its stream with it.
        QVERIFY(!QDir(setup.folder).exists());
        {
            // The recorder gives up: its last words are passed on.
            write(setup.recorder, "#!/bin/sh\n[ \"$1\" = --list-monitors ] && exit 0\n"
                                  "echo 'starting' >&2\necho 'gsr error: no monitor to record' >&2\nexit 1\n");
            Mirror mirror(&server, setup);
            QSignalSpy failures(&mirror, &Mirror::failed);
            mirror.toggle("127.0.0.1");
            QTRY_COMPARE(failures.count(), 1);
            QCOMPARE(failures.first().first().toString(), QString("The screen recorder stopped: gsr error: no monitor to record"));
            QVERIFY(!mirror.busy());
            QVERIFY(!mirror.active());
            QVERIFY(read(setup.pactl + ".calls").endsWith("set-sink-mute speakers 0\n"));
        }
        {
            // No TV, or no recorder on this machine.
            Mirror mirror(&server, setup);
            QSignalSpy failures(&mirror, &Mirror::failed);
            mirror.toggle("");
            QCOMPARE(failures.count(), 1);
            setup.recorder.clear();
            Mirror without(&server, setup);
            QSignalSpy missing(&without, &Mirror::failed);
            QVERIFY(!without.available());
            without.toggle("127.0.0.1");
            QCOMPARE(missing.count(), 1);
            QVERIFY(!without.busy());
        }
    }

    void themeFallsBack()
    {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QString("black"));
    }

    void themeReadsAccent()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("theme");
        QFile colors(dir.path() + "/theme/colors.toml");
        QVERIFY(colors.open(QIODevice::WriteOnly));
        colors.write("accent = \"#112233\"\n");
        colors.close();

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#112233"));
        QCOMPARE(theme.accentForeground(), QString("white"));
    }

    void themeFollowsHyprlandRounding()
    {
        QTemporaryDir dir;
        const QString response = dir.filePath("response.json"), command = dir.filePath("hyprctl");
        auto write = [](const QString &path, const QByteArray &data) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
        };
        QVERIFY(write(command, "#!/bin/sh\ncat '" + response.toUtf8() + "'\n"));
        QVERIFY(QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        QVERIFY(write(response, "{\"int\":0}"));

        Theme theme(dir.path(), nullptr, command);
        QCOMPARE(theme.radius(), 0);
        QVERIFY(write(response, "{\"int\":6}"));
        QTRY_COMPARE(theme.radius(), 6);
    }

    void translatorFallsBackToEnglish()
    {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile()
    {
        QTemporaryDir dir;
        write(dir.path() + "/language", "pt-BR\n");
        write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})");
        write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})");

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorPicksPluralForms()
    {
        QTemporaryDir dir;
        write(dir.path() + "/language", "ru\n");
        write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"}})");
        write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})");

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        QCOMPARE(Translator::pluralCategory("ar", 11), QString("many"));
        QCOMPARE(Translator::pluralCategory("ja", 1), QString("other"));
    }

private:
    static void write(const QString &path, const QByteArray &contents)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(contents);
    }

    static QByteArray read(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    // One request to a server on this machine. The servers under test run on
    // this thread's event loop, so the wait spins it rather than blocking.
    static QByteArray fetch(quint16 port, const QByteArray &request)
    {
        QTcpSocket socket;
        QSignalSpy closed(&socket, &QTcpSocket::disconnected);
        QObject::connect(&socket, &QTcpSocket::connected, &socket, [&] { socket.write(request); });
        socket.connectToHost(QHostAddress::LocalHost, port);
        if (!closed.wait(5000))
            return QByteArray("no answer");
        return socket.readAll();
    }

    // A Mirror's surroundings, with scripts standing in for the recorder and
    // for pactl, and `roku` for the TV.
    static Mirror::Setup fakeSetup(const QString &dir, const FakeRoku &roku)
    {
        Mirror::Setup setup;
        setup.recorder = dir + "/gpu-screen-recorder";
        // Writes a playlist with pieces to play, then runs until interrupted,
        // when it ends the stream as the real one does.
        write(setup.recorder, "#!/bin/sh\n[ \"$1\" = --list-monitors ] && { echo 'FAKE-1|1920x1080'; exit 0; }\n"
                              "echo \"$@\" > \"$0.args\"\nfor list; do :; done\n"
                              "printf '#EXTM3U\\n#EXTINF:1,\\nstream0.ts\\n#EXTINF:1,\\nstream1.ts\\n#EXTINF:1,\\nstream2.ts\\n' > \"$list\"\n"
                              "sleep 30 &\ntrap 'echo \"#EXT-X-ENDLIST\" >> \"$list\"; kill $!; exit 0' INT\nwait\n");
        setup.pactl = dir + "/pactl";
        write(setup.pactl, "#!/bin/sh\necho \"$@\" >> \"$0.calls\"\n"
                           "case \"$1\" in get-default-sink) echo speakers;; get-sink-mute) echo 'Mute: no';; esac\n");
        for (const QString &script : {setup.recorder, setup.pactl})
            QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        setup.folder = dir + "/stream";
        setup.rokuPort = roku.server.serverPort();
        setup.mediaPort = 0;
        setup.lingerMs = 60000;
        return setup;
    }
};

QTEST_MAIN(RokuRemoteTests)
#include "rokuremote_tests.moc"
