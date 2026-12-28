QT += core gui widgets network concurrent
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
HEADERS += iso/view.h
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
HEADERS += busview.h watcheditor.h
SOURCES += busview.cpp watcheditor.cpp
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

HEADERS += preview.h retentioneditor.h
SOURCES += preview.cpp retentioneditor.cpp
