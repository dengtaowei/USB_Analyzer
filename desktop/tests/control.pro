include(session.pri)
TARGET = test_control
SOURCES += control_test.cpp ../control/editor.cpp ../control/compare.cpp ../control/evidence.cpp
QT += concurrent
SOURCES += ../policy/policyeditor.cpp ../policy/management.cpp ../policy/retentioneditor.cpp ../policy/watcheditor.cpp ../preview.cpp
