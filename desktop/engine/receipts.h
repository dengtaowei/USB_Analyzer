#pragma once
#include "channel.h"
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>

namespace uba::engine {
// Only completed replies enter this queue. Retrying a write cannot run a
// command, append evidence or change a task's outcome.
class Receipts {
    struct Reply {
        QJsonObject body;
        qint64 due=0;
        int attempts=0;
    };
    QHash<QString,Reply> pending;
    QElapsedTimer clock;
    int dropped=0;
    QJsonObject lastFailure;
    bool deliver(const QString &path,Reply &r){
        try{channel::write(path,r.body);return true;}
        catch(const Failure &e){
            ++r.attempts;
            const bool exhausted=r.attempts>=12 || (!pending.contains(path) && pending.size()>=32);
            lastFailure={{"request_id",QFileInfo(path).baseName()},{"attempts",r.attempts},
                         {"error",e.text},{"exhausted",exhausted},{"time",channel::now()}};
            if(exhausted){++dropped;return true;}
            r.due=clock.elapsed()+qMin(500,50*r.attempts);
            return false;
        }
    }
public:
    Receipts(){clock.start();}
    void send(const QString &path,const QJsonObject &body){
        Reply r{body};
        if(!deliver(path,r))pending.insert(path,r);
        else pending.remove(path);
    }
    void retry(){
        int budget=4;
        for(auto i=pending.begin();i!=pending.end() && budget>0;){
            if(i->due>clock.elapsed()){++i;continue;}
            --budget;
            if(deliver(i.key(),i.value()))i=pending.erase(i);
            else ++i;
        }
    }
    QJsonObject status()const{
        return {{"pending",pending.size()},{"dropped",dropped},{"last_failure",lastFailure}};
    }
};
}
