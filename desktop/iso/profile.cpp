#include "profile.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace uba::iso {
QJsonArray profileJson(const QVector<Format> &formats){
    QJsonArray array;
    for(const auto &f:formats){
        QJsonObject o{{"kind",f.name()},{"address",f.addr},{"endpoint",f.endpoint},
            {"speed",f.speed==2?"HS":"FS"},{"interval",f.interval},{"max_packet",f.maxPacket},
            {"transactions",f.transactions}};
        if(f.iface>=0){o["interface"]=f.iface;o["alt"]=f.alt;}
        if(f.kind==Kind::Audio){
            o["channels"]=f.channels;o["slot_bytes"]=f.slot;o["bits"]=f.bits;o["sample_rate"]=f.rate;
        }else if(f.kind==Kind::Video){
            o["width"]=f.width;o["height"]=f.height;o["encoding"]=f.encoding;
            o["frame_interval_100ns"]=int(f.frame100ns);
        }
        array.append(o);
    }
    return array;
}

QVector<Format> readProfile(const QString &path){
    QFile file(path);
    require(file.open(QIODevice::ReadOnly),"无法读取等时端点配置 "+path);
    require(file.size()<=65536,"等时端点配置不能超过 64 KiB");
    QJsonParseError error;
    const auto bytes=file.read(65537);
    require(file.error()==QFile::NoError && bytes.size()<=65536,"无法读取完整的等时端点配置");
    auto array=QJsonDocument::fromJson(bytes,&error).array();
    require(error.error==QJsonParseError::NoError,
            QString("等时端点 JSON 格式错误（字节偏移 %1）%2").arg(error.offset).arg(error.errorString()));
    return parseProfile(array);
}

QVector<Format> parseProfile(const QJsonArray &array){
    require(!array.isEmpty() && array.size()<=32,"配置应为 1 至 32 个端点的 JSON 数组");
    require(QJsonDocument(array).toJson(QJsonDocument::Compact).size()<=65536,"等时端点配置不能超过 64 KiB");
    QSet<int> used;
    QVector<Format> result;
    for(auto v:array){
        const auto prefix=QString("第 %1 个端点").arg(result.size()+1);
        require(v.isObject(),prefix+"应为 JSON 对象");
        auto o=v.toObject();
        Format f;f.manual=true;
        auto read=[&](QString key,int min,int max,int fallback=-1){
            int n=o.contains(key)?o[key].toInt(-1):fallback;
            require(n>=min && n<=max,prefix+QString("配置字段无效 %1，应为 %2 至 %3 的整数").arg(key).arg(min).arg(max));
            return n;
        };
        f.iface=f.alt=f.sync=-1;
        if(o.contains("interface") || o.contains("alt")){
            f.iface=read("interface",0,255);f.alt=read("alt",0,255);
        }
        f.addr=read("address",1,127);f.endpoint=read("endpoint",1,143);
        require(!(f.endpoint&112) && (f.endpoint&15),prefix+"编号应为 1 至 15，方向由最高位表示");
        require(!used.contains(f.key()),prefix+"与已有端点的设备地址、编号和方向重复");
        used.insert(f.key());
        auto speed=o.contains("speed")?o["speed"].toString():QString("HS");
        require(speed=="HS" || speed=="FS",prefix+"速度应为 HS 或 FS");f.speed=speed=="HS"?2:1;
        f.interval=read("interval",1,16);f.maxPacket=read("max_packet",1,f.speed==2?1024:1023);
        f.transactions=read("transactions",1,f.speed==2?3:1,1);
        QString kind=o["kind"].toString();
        if(kind=="UVC"){
            require(!o.contains("encoding") || o["encoding"].isString(),prefix+"视频格式 encoding 应为字符串");
            f.kind=Kind::Video;f.encoding=o["encoding"].toString();
            f.frame100ns=read("frame_interval_100ns",0,100000000,0);
            f.width=read("width",0,65535,0);f.height=read("height",0,65535,0);
        }else if(kind=="UAC1" || kind=="UAC2"){
            f.kind=Kind::Audio;f.pcm=true;f.version=kind=="UAC2"?2:1;
            f.channels=read("channels",1,255);f.slot=read("slot_bytes",1,8);
            f.bits=read("bits",1,f.slot*8,f.slot*8);f.rate=read("sample_rate",0,10000000,0);
        }else if(kind=="Feedback")f.kind=Kind::Feedback;
        else require(kind=="ISO",prefix+"的 kind 应为 UAC1、UAC2、UVC、Feedback 或 ISO");
        result.append(f);
    }
    return result;
}
}
