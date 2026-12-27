#pragma once
#include <QByteArray>
#include "uba_contract.h"
#include <QString>
#include <QVector>
#include <bitset>

namespace uba {
// Logical filters, independent of the packed register layout.
struct DataRule {
    enum class Action { Keep=1, Slice, Trigger };
    enum class Direction { In=1, Out, Both, Setup };
    Action action;
    Direction direction;
    quint32 endpoints,pids,address,minBytes,maxBytes,offset,mask,value;
};
struct PollPolicy {
    bool in=false,ping=false;
    int address=0,summaryMs=0;
    std::bitset<128> addresses(bool forPing) const {
        std::bitset<128> mask;
        if(forPing?ping:in){
            if(address)mask.set(address);
            else mask.set();
        }
        return mask;
    }
    quint64 epochTicks() const {return (summaryMs?summaryMs:1000)*60000ULL;}
};

// A validated per-run policy. A non-empty bank exists only for FILTER.
class CapturePolicy {
public:
    enum class Mode { Raw, Filter };
    CapturePolicy()=default;
    static CapturePolicy fromJson(const QString &json);
    bool fullSpeed() const {return fs;}
    void setFullSpeed(bool enabled);
    Mode mode() const {return kind;}
    static int maxMs(Mode mode) {return mode==Mode::Raw ? 3600000 : 43200000;}
    int maxMs() const {return maxMs(kind);}
    bool slices() const {return cut;}
    bool folds() const {return sof || lpm;}
    bool foldsSof() const {return sof;}
    bool foldsLpm() const {return lpm;}
    const QVector<DataRule> &rules() const {return dataRules;}
    const PollPolicy &polls() const {return poll;}
    int summaryMs() const {return poll.summaryMs;}
    bool packsNak() const {return poll.in || poll.ping;}
    bool allowsTrigger(int id) const {return id>0 && id<=4 && (armed&(1<<(id-1)));}
    bool triggers() const {return armed!=0 || watch;}
    bool hasWatch() const {return watch;}
    bool extended() const {return bank.size()==4*UBA_BANK_WORDS;}
    bool statistics() const {return stats;}
    int monitorPipe() const {return monitor;}
    bool allowsMonitor(int key,int interval) const {return key==monitor && interval==period;}
    bool statisticsOnly() const {return only;}
    bool buffered() const {return window;}
    const QByteArray &registers() const {return bank;}
private:
    Mode kind=Mode::Raw;
    bool fs=false,watch=false,only=false,window=false;
    bool cut=false,sof=false,lpm=false;
    bool stats=false;
    PollPolicy poll;
    QVector<DataRule> dataRules;
    int armed=0,monitor=-1,period=-1;
    QByteArray bank;
};
}
