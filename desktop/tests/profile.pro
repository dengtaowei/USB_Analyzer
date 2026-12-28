QT = core gui widgets
CONFIG += console c++17
CONFIG -= app_bundle
TARGET = test_profile
TEMPLATE = app
INCLUDEPATH += ..
SOURCES += profile_test.cpp ../iso/profileeditor.cpp ../iso/profile.cpp ../iso/format.cpp ../iso/survey.cpp
msvc:QMAKE_CXXFLAGS += /utf-8
