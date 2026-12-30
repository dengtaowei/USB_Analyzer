#include "control/hid.h"
#include "descriptors.h"
#include <QtEndian>
#include <QJsonArray>
#include <QStringList>

namespace uba {
QJsonObject DescriptorNode::json()const{
    QJsonArray nested;
    for(const auto &child:children)nested.append(child.json());
    return {{"label",label},{"value",value},{"packet",QString::number(seq)},{"children",nested}};
}
QDataStream &operator<<(QDataStream &s,const DeviceDescriptors &d){
    s<<d.address<<d.speed<<d.first<<d.last<<d.reads.size();
    for(auto it=d.reads.cbegin();it!=d.reads.cend();++it)
        s<<it.key()<<it->setup<<it->value<<it->index<<it->config<<it->alt<<it->bytes<<it->packets;
    return s;
}
QDataStream &operator>>(QDataStream &s,DeviceDescriptors &d){
    int n=0;
    s>>d.address>>d.speed>>d.first>>d.last>>n;
    for(int i=0;i<n && s.status()==QDataStream::Ok;++i){
        u64 key=0;s>>key;
        auto &r=d.reads[key];
        s>>r.setup>>r.value>>r.index>>r.config>>r.alt>>r.bytes>>r.packets;
    }
    return s;
}
u64 DescriptorRead::packet(int off)const{
    auto it=packets.upperBound(off);
    return it==packets.cbegin()?setup:(--it).value();
}
void DeviceDescriptors::observe(int addr,int rate,const Request &r,int config,int alt){
    if((r.type!=0x80 && r.type!=0x81) || r.request!=6 || r.body.isEmpty())return;
    if(!first)first=r.first;
    last=r.last;address=addr;speed=rate;
    if(r.type==0x80)config=alt=0;
    u64 key=(u64(r.value)<<40)|(u64(r.index)<<24)|(u64(config)<<16)|(u64(alt)<<8)|r.type;
    const auto old=reads.constFind(key);
    if(old!=reads.cend() && old->bytes.size()>=r.body.size() && old->bytes.startsWith(r.body))return;
    reads[key]={r.first,r.value,r.index,config,alt,r.body,r.packets};
}

namespace {
int byte(const QByteArray &b,int i){return quint8(b.at(i));}
int word(const QByteArray &b,int i){return qFromLittleEndian<quint16>(b.constData()+i);}
QString raw(const QByteArray &b){return QString::fromLatin1(b.toHex(' ').toUpper());}
QString usbString(const QByteArray &b){
    QString result;
    for(int i=2;i+1<b.size();i+=2){
        auto v=word(b,i);
        if(v>=32)result+=QChar(ushort(v));
    }
    return result;
}
QString typeName(int type){
    switch(type){
    case 1:return "设备 Device";
    case 2:return "配置 Configuration";
    case 3:return "字符串 String";
    case 4:return "接口 Interface";
    case 5:return "端点 Endpoint";
    case 6:return "设备限定 Device Qualifier";
    case 7:return "其他速率 Other Speed";
    case 8:return "Interface Power";
    case 9:return "OTG";
    case 11:return "接口关联 IAD";
    case 15:return "BOS";
    case 16:return "Device Capability";
    case 0x21:return "HID / Class";
    case 0x22:return "HID Report";
    case 0x24:return "Class Interface";
    case 0x25:return "Class Endpoint";
    default:return "描述符 0x"+hex(type,2);
    }
}
QString className(int c){
    switch(c){
    case 0:return "按接口定义";
    case 1:return "Audio";
    case 2:return "CDC";
    case 3:return "HID";
    case 8:return "Mass Storage";
    case 9:return "Hub";
    case 10:return "CDC Data";
    case 14:return "Video";
    case 255:return "Vendor";
    default:return {};
    }
}
using Node=DescriptorNode;
Node decode(const DescriptorRead &r,int off,const QByteArray &b,const QMap<int,QString> &strings,int speed,int cls){
    const int type=byte(b,1);
    Node node{typeName(type),{},r.packet(off),{}};
    auto field=[&](int i,QString key,int width=1,QString hint=QString()){
        if(i+width>b.size())return;
        int n=width==2?word(b,i):byte(b,i);
        node.children.append({key,QString("%1  ·  0x%2  %3").arg(n).arg(hex(n,2*width),hint),r.packet(off+i),{}});
    };
    auto str=[&](int i,QString key){if(i<b.size())field(i,key,1,strings.value(byte(b,i)));};
    auto group=[&](int i,QString prefix){
        if(i<b.size())field(i,prefix+"Class",1,className(byte(b,i)));
        field(i+1,prefix+"SubClass");field(i+2,prefix+"Protocol");
    };
    field(0,"bLength");field(1,"bDescriptorType");
    if(type==1 || type==6){
        field(2,"bcdUSB",2);group(4,"bDevice");field(7,"bMaxPacketSize0");
        if(type==1){
            field(8,"idVendor",2);field(10,"idProduct",2);field(12,"bcdDevice",2);
            str(14,"iManufacturer");str(15,"iProduct");str(16,"iSerialNumber");field(17,"bNumConfigurations");
            if(b.size()>=12)node.value=hex(word(b,8),4)+":"+hex(word(b,10),4);
        }else{field(8,"bNumConfigurations");field(9,"bReserved");}
    }else if(type==2 || type==7){
        field(2,"wTotalLength",2);field(4,"bNumInterfaces");field(5,"bConfigurationValue");str(6,"iConfiguration");
        if(b.size()>=9){
            node.label+=" "+QString::number(byte(b,5));
            node.value=QString("%1 个接口 · %2 mA").arg(byte(b,4)).arg(byte(b,8)*2);
            field(7,"bmAttributes",1,QString(byte(b,7)&64?"自供电":"总线供电")+(byte(b,7)&32?" · 远程唤醒":""));
            field(8,"bMaxPower",1,QString::number(byte(b,8)*2)+" mA");
        }
    }else if(type==4){
        field(2,"bInterfaceNumber");field(3,"bAlternateSetting");field(4,"bNumEndpoints");
        group(5,"bInterface");str(8,"iInterface");
        if(b.size()>=9){
            node.label=QString("接口 IF%1 · Alt %2").arg(byte(b,2)).arg(byte(b,3));
            node.value=className(byte(b,5))+QString(" · %1 个端点").arg(byte(b,4));
        }
    }else if(type==5 && b.size()>=7){
        const int id=byte(b,2),attr=byte(b,3)&3,size=word(b,4),interval=byte(b,6);
        auto kind=QStringList{"Control","ISO","Bulk","Interrupt"}[attr];
        node.label=QString("端点 EP%1 %2").arg(id&15).arg(id&128?"IN":"OUT");
        node.value=QString("%1 · %2 B").arg(kind).arg(size&2047);
        QString period;
        if((attr==1 || attr==3) && interval){
            if(speed==2 && interval<=16)period=QString::number(125*(1<<(interval-1)))+" µs";
            if(speed==1 && attr==3)period=QString::number(interval)+" ms";
            if(speed==1 && attr==1 && interval<=16)period=QString::number(1<<(interval-1))+" ms";
        }
        if(!period.isEmpty())node.value+=" · "+period;
        field(2,"bEndpointAddress");field(3,"bmAttributes",1,kind);
        field(4,"wMaxPacketSize",2,QString("%1 B × %2").arg(size&2047).arg(1+((size>>11)&3)));
        field(6,"bInterval",1,period);field(7,"bRefresh");field(8,"bSynchAddress");
    }else if(type==11){
        field(2,"bFirstInterface");field(3,"bInterfaceCount");group(4,"bFunction");str(7,"iFunction");
    }else if(type==0x21 && cls==3){
        field(2,"bcdHID",2);field(4,"bCountryCode");field(5,"bNumDescriptors");
        for(int i=6;i+2<b.size();i+=3){field(i,"bDescriptorType");field(i+1,"wDescriptorLength",2);}
    }else if(type==15){field(2,"wTotalLength",2);field(4,"bNumDeviceCaps");}
    else if(type==16)field(2,"bDevCapabilityType");
    else if(type==9){field(2,"bmAttributes");field(3,"bcdOTG",2);}
    else if(type==0x24 || type==0x25)field(2,"bDescriptorSubtype");
    node.children.append({"原始字节",raw(b),node.seq,{}});
    return node;
}
}
QString DeviceDescriptors::name()const{
    QString title=QString("设备 %1 · %2 · #%3").arg(address).arg(speed==2?"HS":"FS").arg(first);
    for(const auto &r:reads)
        if(r.value==0x100 && r.bytes.size()>=12 && byte(r.bytes,1)==1)
            return title+" · "+hex(word(r.bytes,8),4)+":"+hex(word(r.bytes,10),4);
    return title;
}
DescriptorNode DeviceDescriptors::tree()const{
    Node root{name(),{},first,{}};
    QMap<int,QString> strings;
    for(const auto &r:reads)
        if((r.value>>8)==3 && (r.value&255) && !strings.contains(r.value&255))
            strings.insert(r.value&255,usbString(r.bytes));
    for(const auto &r:reads){
        auto &b=r.bytes;
        int type=r.value>>8;
        Node top{typeName(type),{},r.packet(0),{}};
        if(type==0x22){
            top.label+=QString(" · IF%1 · Alt %2").arg(r.index).arg(r.alt);
            top.value=QString("%1 B").arg(b.size());
            const auto layout=control::HidLayout::parse(b);
            if(!layout.error.isEmpty())top.children.append({"解析提示",layout.error,r.packet(0),{}});
            for(auto it=layout.reports.cbegin();it!=layout.reports.cend();++it){
                top.children.append({control::HidLayout::label(it.key()),
                    QString("%1 bit · %2 B（含填充及 ID）").arg(it->bits).arg(it->bytes(it.key()&255)),r.packet(it->offset),{}});
            }
            for(int off=0;off<b.size();off+=32)
                top.children.append({"+"+QString::number(off),raw(b.mid(off,32)),r.packet(off),{}});
        }else if(b.size()<2 || byte(b,1)!=type || byte(b,0)<2 || byte(b,0)>b.size()){
            top.value="部分或非法响应 · "+raw(b.left(64));
        }else{
            const int len=byte(b,0);
            top=decode(r,0,b.left(len),strings,speed,-1);
            if(type==3){
                top.label+=QString(" %1 · LANG 0x%2").arg(r.value&255).arg(hex(r.index,4));
                top.value=(r.value&255)?usbString(b.left(len)):raw(b.mid(2,len-2));
            }
            if(type==2 || type==7 || type==15){
                if(len<4 || word(b,2)!=b.size())top.value+=" · 长度不完整";
                int iface=-1,ep=-1,cls=-1;
                for(int off=len;off<b.size();){
                    int n=byte(b,off);
                    if(n<2 || n>b.size()-off){
                        top.children.append({"长度异常",raw(b.mid(off,64)),r.packet(off),{}});break;
                    }
                    const int t=byte(b,off+1);
                    auto child=decode(r,off,b.mid(off,n),strings,type==7?(speed==1?2:1):speed,cls);
                    if(t==4 || t==11){
                        iface=t==4?top.children.size():-1;ep=-1;
                        cls=t==4 && n>=9?byte(b,off+5):-1;
                        top.children.append(std::move(child));
                    }else if(iface>=0){
                        auto &rows=top.children[iface].children;
                        if(t==5)ep=rows.size();
                        if(t==0x25 && ep>=0)rows[ep].children.append(std::move(child));
                        else rows.append(std::move(child));
                    }else top.children.append(std::move(child));
                    off+=n;
                }
            }
        }
        top.children.append({"GET_DESCRIPTOR",QString("wValue 0x%1 · wIndex 0x%2").arg(hex(r.value,4),hex(r.index,4)),r.setup,{}});
        root.children.append(std::move(top));
    }
    return root;
}
}
