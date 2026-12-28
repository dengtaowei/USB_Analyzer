#pragma once
#include "iso.h"
#include <QTimer>
#include <functional>
#ifdef USB_AUDIO_OUTPUT
#include <QAudioOutput>
#endif

namespace scopeui {
// Preview has its own conversion and volume. It never writes an audio file.
class Audition final:public QObject {
public:
    explicit Audition(QObject *parent);
    ~Audition();
    std::function<void(QString)> changed;
    bool loop=false;
    double gainDb=0;
    QString state="stop";
    void play(const uba::iso::Stream &,uba::u64 first,uba::u64 end,int channel);
    void pause();
    void stop();
private:
    QTimer timer;
#ifdef USB_AUDIO_OUTPUT
    std::unique_ptr<QAudioOutput> output;
    QIODevice *sink=nullptr;
    const uba::iso::Stream *source=nullptr;
    uba::u64 begin=0,end=0,cursor=0;
    int channel=0,block=0,row=0;
    QVector<uba::iso::Chunk> cache;
    QByteArray pending;
    void pump();
#endif
};
}
