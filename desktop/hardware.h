#pragma once
#include <QByteArray>
#include "uba_contract.h"
#include <QString>

namespace uba {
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
    bool packsNak() const {return nak;}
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
    bool cut=false,sof=false,lpm=false,nak=false;
    bool stats=false;
    int armed=0,monitor=-1,period=-1;
    QByteArray bank;
};
}
