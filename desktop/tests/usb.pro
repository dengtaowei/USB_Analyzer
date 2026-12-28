QT = core
CONFIG += console c++17 link_pkgconfig
PKGCONFIG += libusb-1.0
TARGET = test_usb
TEMPLATE = app
INCLUDEPATH += ..
SOURCES += usb_test.cpp ../transport/backend.cpp ../transport/usb/linux_discovery.cpp ../transport/usb/libusb.cpp
