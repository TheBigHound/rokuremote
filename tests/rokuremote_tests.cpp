#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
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
