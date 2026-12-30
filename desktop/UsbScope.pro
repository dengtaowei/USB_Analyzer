QT += core gui widgets network concurrent
qtHaveModule(multimedia) {
    QT += multimedia
    DEFINES += USB_AUDIO_OUTPUT
}
CONFIG += c++17 release
CONFIG -= debug
TARGET = UsbScope
TEMPLATE = app
HEADERS += hardware.h captureclient.h analysis.h timeline.h
SOURCES += hardware.cpp captureclient.cpp analysis.cpp
DESTDIR = $$OUT_PWD/bin
OBJECTS_DIR = $$OUT_PWD/obj
HEADERS += protocol.h transport.h session.h filter.h scope.h agent.h
SOURCES += protocol.cpp session.cpp filter.cpp scope.cpp agent.cpp main.cpp
HEADERS += scopeagent.h packetview.h agent/endpoint.h agent/marker.h agent/observation.h agent/journal.h
SOURCES += scopeagent.cpp agent/endpoint.cpp agent/observation.cpp agent/journal.cpp
RESOURCES += views.qrc
HEADERS += iso/iso.h iso/control.h iso/track.h
HEADERS += iso/audiocontroller.h iso/audioaction.h agent/audioactions.h
SOURCES += iso/audiocontroller.cpp agent/audioactions.cpp
HEADERS += iso/waveplot.h
SOURCES += iso/waveplot.cpp
HEADERS += iso/waveform.h iso/wav.h
SOURCES += iso/waveform.cpp
HEADERS += iso/format.h iso/pcm.h iso/audiostate.h
SOURCES += iso/format.cpp iso/audiostate.cpp
HEADERS += iso/audition.h iso/wave.h
SOURCES += iso/audition.cpp iso/wave.cpp
SOURCES += iso/pcm.cpp iso/wav.cpp iso/audiocontrol.cpp
HEADERS += iso/view.h iso/profile.h iso/survey.h iso/profileeditor.h
SOURCES += iso/profile.cpp iso/survey.cpp iso/profileeditor.cpp
SOURCES += iso/engine.cpp iso/control.cpp iso/track.cpp iso/report.cpp iso/view.cpp
HEADERS += theme/theme.h failure.h transport/backend.h transport/usb/usb.h transport/usb/devices.h
SOURCES += theme/theme.cpp transport/backend.cpp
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
msvc:QMAKE_CXXFLAGS += /utf-8
HEADERS += busview.h policy/watcheditor.h
SOURCES += busview.cpp policy/watcheditor.cpp
HEADERS += uba_contract.h metadata.h analysisworker.h services.h
SOURCES += metadata.cpp analysisworker.cpp services.cpp
HEADERS += controlpipe.h traffic.h bot.h
SOURCES += controlpipe.cpp traffic.cpp bot.cpp
HEADERS += trafficview.h
SOURCES += trafficview.cpp
HEADERS += rowindex.h descriptors.h
SOURCES += descriptors.cpp trafficreport.cpp
HEADERS += protocolquery.h
SOURCES += protocolquery.cpp protocolbrowse.cpp
HEADERS += timeplot.h
SOURCES += timeplot.cpp

HEADERS += preview.h policy/retentioneditor.h
SOURCES += preview.cpp policy/retentioneditor.cpp
include(control/core.pri)
HEADERS += control/editor.h control/evidence.h control/panel.h
SOURCES += control/editor.cpp control/evidence.cpp control/panel.cpp
HEADERS += control/compare.h
SOURCES += control/compare.cpp
HEADERS += agent/controlactions.h
SOURCES += agent/controlactions.cpp

HEADERS += policy/draft.h policy/policyeditor.h policy/management.h
SOURCES += policy/draft.cpp policy/policyeditor.cpp policy/management.cpp
HEADERS += agent/policyactions.h
SOURCES += agent/policyactions.cpp
