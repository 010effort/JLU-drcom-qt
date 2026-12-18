# 吉林大学校园网认证客户端 (Dr.COM) — 跨平台 qmake 工程
#
# Windows: qmake Drcom.pro && nmake            (MSVC)
#          qmake Drcom.pro && mingw32-make     (MinGW)
# macOS:   qmake Drcom.pro && make
# Linux:   qmake6 Drcom.pro && make

QT += core gui widgets network

CONFIG += c++17

TARGET = DrcomJLU
TEMPLATE = app

DEFINES += QT_DEPRECATED_WARNINGS

SOURCES += \
    main.cpp \
    Drcom.cpp \
    DrcomClient.cpp \
    NavDialog.cpp \
    Platform.cpp \
    SecretStore.cpp

HEADERS += \
    Drcom.h \
    DrcomClient.h \
    NavDialog.h \
    Platform.h \
    SecretStore.h

FORMS += \
    Drcom.ui

RESOURCES += \
    Drcom.qrc

win32 {
    RC_ICONS = app.ico
    LIBS += -ladvapi32 -lcrypt32
}

macx {
    CONFIG += app_bundle
    QMAKE_TARGET_BUNDLE_PREFIX = com.jlu
    QMAKE_BUNDLE = drcomjlu
}