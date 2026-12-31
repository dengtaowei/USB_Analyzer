CONFIG += c++17 release
CONFIG -= debug
TEMPLATE = app
DESTDIR = $$OUT_PWD/bin
msvc:QMAKE_CXXFLAGS += /utf-8
RESOURCES += views.qrc
HEADERS += fileerror.h
SOURCES += hardware.cpp captureclient.cpp analysis.cpp protocol.cpp session.cpp filter.cpp \
    transport/backend.cpp metadata.cpp analysisworker.cpp services.cpp controlpipe.cpp \
    traffic.cpp bot.cpp descriptors.cpp trafficreport.cpp protocolquery.cpp preview.cpp policy/draft.cpp \
    iso/waveform.cpp iso/format.cpp iso/audiostate.cpp iso/pcm.cpp iso/wav.cpp iso/audiocontrol.cpp \
    iso/profile.cpp iso/survey.cpp iso/engine.cpp iso/control.cpp iso/track.cpp iso/report.cpp
include(control/core.pri)
usb_offline {
    SOURCES += transport/usb/offline.cpp
} else:win32 {
    HEADERS += transport/usb/windows_usb.h
    SOURCES += transport/usb/windows_discovery.cpp transport/usb/winusb.cpp
    LIBS += -lwinusb -lcfgmgr32
} else:linux:!android {
    CONFIG += link_pkgconfig
    PKGCONFIG += libusb-1.0
    HEADERS += transport/usb/linux_usb.h
    SOURCES += transport/usb/linux_discovery.cpp transport/usb/libusb.cpp
} else {
    SOURCES += transport/usb/offline.cpp
}
