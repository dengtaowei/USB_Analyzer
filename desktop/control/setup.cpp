#include "setup.h"
#include <QtEndian>
#include <QJsonDocument>
#include <QJsonArray>
#include <QRegularExpression>

namespace uba::control {
Fields Fields::decode(const QByteArray &b){
    require(b.size()==8,"SETUP 必须包含 8 字节");
    auto word=[&](int i){return int(qFromLittleEndian<quint16>(b.constData()+i));};
    return {quint8(b[0]),quint8(b[1]),word(2),word(4),word(6)};
}
QByteArray Fields::bytes()const{
    QByteArray b(8,0);
    b[0]=char(type);b[1]=char(request);
    qToLittleEndian<quint16>(value,b.data()+2);
    qToLittleEndian<quint16>(index,b.data()+4);
    qToLittleEndian<quint16>(size,b.data()+6);
    return b;
}
QString Fields::description()const{
    return QString(type&128?"设备 → 主机":"主机 → 设备")+" · "+
        QStringList{"标准","类请求","厂商","保留"}.at(type>>5&3)+" · "+
        QStringList{"设备","接口","端点","其他"}.value(type&31,"保留");
}
Pattern Pattern::parse(QString s){
    s.remove(QRegularExpression("[\\s,]+"));
    require(s.size()==16,"请输入 8 个十六进制字节，任意字节使用 ??");
    quint8 mask=0;
    QByteArray b(8,0);
    for(int i=0;i<8;++i){
        auto pair=s.mid(i*2,2);
        if(pair=="??")continue;
        require(!pair.contains(QRegularExpression("[^A-Fa-f0-9]")),
                "每个字节应为 00 至 FF 或 ??");
        b[i]=char(pair.toInt(nullptr,16));mask|=1<<i;
    }
    return {Fields::decode(b),mask};
}
QString Pattern::text()const{
    const auto b=fields.bytes();
    QStringList list;
    for(int i=0;i<8;++i)list<<(enabled&(1<<i)?hex(quint8(b[i]),2):"??");
    return list.join(' ');
}
bool Pattern::matches(const Fields &other,int addr)const{
    if(address>=0 && address!=addr)return false;
    auto accepts=[this](int mask,int a,int b){
        return (!(enabled&mask) || (a&255)==(b&255)) &&
               (!(enabled&(mask<<1)) || (a>>8)==(b>>8));
    };
    return (!(enabled&1) || fields.type==other.type) && (!(enabled&2) || fields.request==other.request)
        && accepts(4,fields.value,other.value) && accepts(16,fields.index,other.index)
        && accepts(64,fields.size,other.size);
}
Pattern Pattern::fromStep(QJsonObject s){
    Pattern result;
    require(s.take("event")=="setup" && s.take("endpoint").toInt(-1)==0 &&
            s.take("combine").toString("all")=="all" && (!s.contains("actions") || s.take("actions").toArray()==QJsonArray{"trigger"}),
            "仅支持单步 EP0 SETUP、全部匹配、仅触发。其他条件请用高级事件序列");
    result.address=s.take("address").toInt(-1);
    QByteArray b(8,0);
    result.enabled=0;
    for(auto item:s.take("windows").toArray()){
        auto w=item.toObject();
        require(!w["not"].toBool(),"反向窗口请用高级事件序列");
        int off=w["offset"].toInt();
        u32 mask=u32(w["mask"].toDouble()),value=u32(w["value"].toDouble());
        for(int j=off;mask;++j,mask>>=8,value>>=8){
            if(!(mask&255))continue;
            require(j>=0 && j<8 && (mask&255)==255 && !(result.enabled&(1<<j)),"字段编辑不支持位掩码或重叠窗口");
            result.enabled|=1<<j;b[j]=char(value);
        }
    }
    require(s.isEmpty(),"附加条件请使用高级事件序列 · "+s.keys().join(", "));
    result.fields=Fields::decode(b);
    return result;
}
QJsonObject Pattern::step()const{
    QJsonArray windows;
    const auto b=fields.bytes();
    for(int offset:{0,4}){
        u32 m=0;
        for(int i=0;i<4;++i)if(enabled&(1<<(offset+i)))m|=0xffu<<(8*i);
        if(!m)continue;
        auto value=qFromLittleEndian<u32>(b.constData()+offset)&m;
        windows.append(QJsonObject{{"offset",offset},{"value",double(value)},{"mask",double(m)}});
    }
    QJsonObject step{{"event","setup"},{"endpoint",0},{"combine","all"},{"actions",QJsonArray{"trigger"}}};
    if(address>=0)step["address"]=address;
    if(!windows.isEmpty())step["windows"]=windows;
    return step;
}
}
