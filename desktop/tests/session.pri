QT = core gui widgets
CONFIG += console c++17
CONFIG -= app_bundle
TEMPLATE = app
INCLUDEPATH += ..
SOURCES += ../descriptors.cpp ../trafficreport.cpp
SOURCES += ../protocolquery.cpp ../protocolbrowse.cpp
SOURCES += ../theme/theme.cpp ../session.cpp ../analysis.cpp ../protocol.cpp ../captureclient.cpp ../hardware.cpp ../metadata.cpp ../analysisworker.cpp ../filter.cpp
msvc:QMAKE_CXXFLAGS += /utf-8
RESOURCES += ../views.qrc
include(../control/core.pri)
SOURCES += ../controlpipe.cpp ../traffic.cpp ../bot.cpp
SOURCES += ../policy/draft.cpp
