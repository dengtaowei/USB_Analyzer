include(engine.pri)
TARGET = UsbScopeEngine
QT = core concurrent
CONFIG += console
CONFIG -= app_bundle
OBJECTS_DIR = $$OUT_PWD/engine-obj
RCC_DIR = $$OUT_PWD/engine-obj
SOURCES += engine/main.cpp engine/archive.cpp engine/performance.cpp engine/server.cpp engine/state.cpp engine/results.cpp engine/charts.cpp
HEADERS += engine/archive.h engine/server.h engine/query.h engine/workspaceformat.h engine/receipts.h engine/state.h engine/results.h engine/charts.h
