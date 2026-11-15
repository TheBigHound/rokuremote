QT += core gui quick quickcontrols2 testlib network
CONFIG += c++20 testcase
TARGET = rokuremote_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/backend.h ../src/theme.h ../src/translator.h
SOURCES += rokuremote_tests.cpp ../src/backend.cpp ../src/theme.cpp ../src/translator.cpp
