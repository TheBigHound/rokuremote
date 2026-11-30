#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "backend.h"
#include "webos.h"
#include "theme.h"
#include "translator.h"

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
};

QTEST_MAIN(RokuRemoteTests)
#include "rokuremote_tests.moc"
