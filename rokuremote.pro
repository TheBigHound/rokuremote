QT += core gui qml quick quickcontrols2 network websockets

CONFIG += c++20 release
TARGET = rokuremote
TEMPLATE = app

HEADERS += \
    src/backend.h \
    src/mirror.h \
    src/mediaserver.h \
    src/webos.h \
    src/webos_manifest.h \
    src/theme.h \
    src/translator.h

SOURCES += \
    src/main.cpp \
    src/backend.cpp \
    src/mirror.cpp \
    src/mediaserver.cpp \
    src/webos.cpp \
    src/theme.cpp \
    src/translator.cpp

RESOURCES += src/resources.qrc
