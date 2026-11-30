// rokuremote — a remote control for the Rokus on your network.

#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QUrl>

#include "backend.h"
#include "mirror.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("rokuremote");
    app.setOrganizationName("rokuremote");
    app.setApplicationVersion("0.1.0");

    // Matches the window to rokuremote.desktop, so the compositor (Wayland
    // app_id) and the launcher pick up the installed icon.
    app.setDesktopFileName("rokuremote");
    app.setWindowIcon(QIcon::fromTheme("rokuremote"));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;
    // Shares the Backend's server: the stream and a played file use one port.
    Mirror mirror(backend.media());

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("mirror", &mirror);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    // `rokuremote film.mp4` plays that file as soon as a Roku is in hand.
    const QStringList arguments = app.arguments();
    if (arguments.size() > 1) {
        const QUrl file = QUrl::fromLocalFile(QFileInfo(arguments.at(1)).absoluteFilePath());
        auto *once = new QObject(&app);
        QObject::connect(&backend, &Backend::currentIpChanged, once, [&backend, file, once] {
            if (backend.currentIp().isEmpty())
                return;
            once->deleteLater();
            backend.playFile(file);
        });
    }

    backend.start();
    return app.exec();
}
