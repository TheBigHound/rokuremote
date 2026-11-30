QT += core gui quick quickcontrols2 testlib network websockets
CONFIG += c++20 testcase
TARGET = rokuremote_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/backend.h ../src/mirror.h ../src/mediaserver.h ../src/webos.h ../src/webos_manifest.h ../src/theme.h ../src/translator.h
SOURCES += rokuremote_tests.cpp ../src/backend.cpp ../src/mirror.cpp ../src/mediaserver.cpp ../src/webos.cpp ../src/theme.cpp ../src/translator.cpp
