#pragma once
#include "traffic.h"
#include "iso/iso.h"
#include <functional>
namespace uba {
class Session;
struct QueryOptions {
    QString text;
    bool fold=false;
    u64 owner=0,first=0,last=UINT64_MAX;
};
// Runs against immutable snapshots. Callers choose between a paged result
// index (desktop), streamed consumption (CLI) and a drawing accumulator.
using Visitor=std::function<void(const Observation &)>;
using Cancel=std::function<bool()>;
void query(const TrafficReport &,const iso::Report *,const Session *,const QueryOptions &,
           Visitor,Cancel cancelled=[](){return false;});
QString durationText(u64 ticks,u64 hz);
QStringList queryExamples();
Observation periodRow(const iso::Period &);
// The same transaction can overlap a CBW/CSW row by just its DATA packet.
struct TxRange {
    u64 first=0,last=UINT64_MAX,owner=0;
    bool includes(const Transaction &t)const{
        return t.last>=first && t.first<=last && (!owner || t.owner==owner);
    }
};
// Lists use a sparse block directory. Unfiltered pages need no scan;
// filtered pages store offsets, never a second copy of every transaction.
enum class Category { All, Endpoints, Controls, Scsi, Data, Problems };
struct BrowseOptions {
    bool transactions=false,hideNak=false;
    Category category=Category::All;
    QString text;
    TxRange bounds;
    bool filtered()const{
        return hideNak || category!=Category::All || !text.isEmpty() ||
               bounds.first || bounds.last!=UINT64_MAX || bounds.owner;
    }
};
QStringList displayFields(const Observation &);
class ProtocolPages {
    struct Block {int id;u64 end;};
    TrafficSnapshot report;
    BrowseOptions opt;
    QVector<Block> matches;
    u64 count=0;
    int read(int id,int skip,int limit,QVector<Observation> *out)const;
public:
    ProtocolPages(TrafficSnapshot,BrowseOptions,Cancel cancelled=[](){return false;});
    u64 size()const{return count;}
    QVector<Observation> page(u64 start,int limit)const;
};

// One representative per horizontal pixel. Values stay in capture ticks;
// pixel numbers are relative to the start of the requested time window.
struct TimeMark {Observation row;int rank=0;};
struct TimeLane {QString name;QMap<int,TimeMark> marks;};
using TimeLanes=QMap<int,TimeLane>;
TimeLanes timeWindow(const TrafficReport &,const iso::Report *,u64 left,u64 right,int width,
                     Cancel cancelled=[](){return false;});
QVector<u64> busEdges(const TrafficReport &,Cancel,u64 left=0,u64 right=UINT64_MAX);
class NakRuns {
    QVector<u64> edges;
    Visitor consume;
    Observation pending;
    int token=-1;
public:
    NakRuns(const QVector<u64> &edges,Visitor out):edges(edges),consume(std::move(out)){}
    void push(const Transaction &t,u64 hz);
    void flush();
};
}
