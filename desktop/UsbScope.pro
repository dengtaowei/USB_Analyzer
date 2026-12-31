include(engine.pri)
QT += core gui widgets network concurrent
qtHaveModule(multimedia) {
    QT += multimedia
    DEFINES += USB_AUDIO_OUTPUT
}
TARGET = UsbScope
HEADERS += hardware.h captureclient.h analysis.h timeline.h
OBJECTS_DIR = $$OUT_PWD/obj
HEADERS += protocol.h transport.h session.h filter.h scope.h agent.h
SOURCES += scope.cpp agent.cpp main.cpp
HEADERS += scopeagent.h packetview.h agent/endpoint.h agent/marker.h agent/observation.h agent/journal.h
SOURCES += scopeagent.cpp agent/endpoint.cpp agent/observation.cpp agent/journal.cpp
HEADERS += iso/iso.h iso/control.h iso/track.h
HEADERS += iso/audiocontroller.h iso/audioaction.h agent/audioactions.h
SOURCES += iso/audiocontroller.cpp agent/audioactions.cpp
HEADERS += iso/waveplot.h
SOURCES += iso/waveplot.cpp
HEADERS += iso/waveform.h iso/wav.h
HEADERS += iso/format.h iso/pcm.h iso/audiostate.h
HEADERS += iso/audition.h iso/wave.h
SOURCES += iso/audition.cpp iso/wave.cpp
HEADERS += iso/view.h iso/profile.h iso/survey.h iso/profileeditor.h
SOURCES += iso/profileeditor.cpp
SOURCES += iso/view.cpp
HEADERS += theme/theme.h failure.h transport/backend.h transport/usb/usb.h transport/usb/devices.h
SOURCES += theme/theme.cpp
HEADERS += busview.h policy/watcheditor.h
SOURCES += busview.cpp policy/watcheditor.cpp
HEADERS += uba_contract.h metadata.h analysisworker.h services.h
HEADERS += controlpipe.h traffic.h bot.h
HEADERS += trafficview.h
SOURCES += trafficview.cpp
HEADERS += rowindex.h descriptors.h
HEADERS += protocolquery.h
SOURCES += protocolbrowse.cpp
HEADERS += timeplot.h
SOURCES += timeplot.cpp

HEADERS += preview.h policy/retentioneditor.h
SOURCES += policy/retentioneditor.cpp
HEADERS += control/editor.h control/evidence.h control/panel.h
SOURCES += control/editor.cpp control/evidence.cpp control/panel.cpp
HEADERS += control/compare.h
SOURCES += control/compare.cpp
HEADERS += agent/controlactions.h
SOURCES += agent/controlactions.cpp

HEADERS += policy/draft.h policy/policyeditor.h policy/management.h
SOURCES += policy/policyeditor.cpp policy/management.cpp
HEADERS += agent/policyactions.h
SOURCES += agent/policyactions.cpp
HEADERS += workspace/packets.h workspace/view.h agent/workspaceactions.h
SOURCES += workspace/packets.cpp workspace/workspace.cpp agent/workspaceactions.cpp
HEADERS += workspace/chartboard.h workspace/plot.h
SOURCES += workspace/chartboard.cpp workspace/plot.cpp
HEADERS += engine/workspaceformat.h workspace/reader.h workspace/controlport.h
SOURCES += workspace/reader.cpp workspace/controlport.cpp
