QT = core concurrent
CONFIG += console c++17
CONFIG -= app_bundle
TARGET = test_audio
TEMPLATE = app
INCLUDEPATH += ..
SOURCES += audio_test.cpp ../iso/pcm.cpp ../iso/audiocontroller.cpp ../iso/audiostate.cpp ../iso/waveform.cpp
msvc:QMAKE_CXXFLAGS += /utf-8
