#pragma once
#include "../protocol.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>

namespace uba::engine {
using Json=QJsonObject;
using Array=QJsonArray;
// Bump the metric revision when identical UBA bytes can produce different results.
inline Json analysisVersion(){return {{"engine","scope-engine-2"},{"metrics",3}};}
inline QString compact(Json j){return QString::fromUtf8(QJsonDocument(j).toJson(QJsonDocument::Compact));}
inline QString required(Json j,QString key){
    auto s=j.value(key).toString();
    require(!s.trimmed().isEmpty(),"缺少 "+key);
    return s;
}
inline u64 number(Json j,QString key,u64 fallback=0){
    if(!j.contains(key))return fallback;
    const double v=j.value(key).toDouble(-1);
    require(v>=0 && v<=9007199254740991. && v==double(u64(v)),"无效整数 "+key);
    return u64(v);
}
struct Range {
    u64 first,last,begin,end;
    int address,endpoint;
    QString direction;
    explicit Range(Json);
    bool contains(u64 seq,u64 tick)const{return seq>=first && seq<=last && tick>=begin && tick<=end;}
    bool accepts(int addr,int ep,int token)const;
};
inline Range::Range(Json j):first(number(j,"first")),last(number(j,"last",UINT64_MAX)),
    begin(number(j,"start_tick")),end(number(j,"end_tick",UINT64_MAX)),
    address(j.value("address").toInt(-1)),endpoint(j.value("endpoint").toInt(-1)),
    direction(j.value("direction").toString()){
    require(first<=last && begin<=end,"起点不能晚于终点");
    require(address>=-1 && address<=127 && endpoint>=-1 && endpoint<=15,"地址或端点越界");
    require(direction.isEmpty() || direction=="IN" || direction=="OUT","方向应为 IN 或 OUT");
}
inline bool Range::accepts(int addr,int ep,int token)const{
    return (address<0 || address==addr) && (endpoint<0 || (ep>=0 && endpoint==(ep&15))) &&
        (direction.isEmpty() || (direction=="IN"?token==In:token==Out || token==Ping || token==Setup));
}
}
