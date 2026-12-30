#include "hid.h"
#include <QStringList>
#include <QVector>

namespace uba::control {
QString HidLayout::label(int key){
    return QStringList{"","Input","Output","Feature"}.value(key>>8)+
           (key&255?QString(" · Report ID %1").arg(key&255):" · 无 ID");
}
HidLayout HidLayout::parse(const QByteArray &b){
    struct Globals {quint32 width=0,count=0,id=0;};
    Globals g;
    QVector<Globals> stack;
    HidLayout layout;
    auto invalid=[](QString why){return HidLayout{{},why};};
    int depth=0;
    bool numbered=false;
    for(int i=0;i<b.size();){
        const int offset=i,prefix=quint8(b[i++]);
        if(prefix==254)return invalid("含未支持的 HID 长项目");
        int n=prefix&3;
        if(n==3)n=4;
        if(n>b.size()-i)return invalid("HID 项目截断");
        quint32 v=0;
        for(int k=0;k<n;++k)v|=quint32(quint8(b[i++]))<<(k*8);
        switch(prefix&252){
        case 0x74:g.width=v;break;
        case 0x94:g.count=v;break;
        case 0x84:
            if(!v || v>255 || (!numbered && !layout.reports.isEmpty()))return invalid("Report ID 冲突");
            numbered=true;g.id=v;break;
        case 0xa4:stack.append(g);break;
        case 0xb4:
            if(stack.isEmpty())return invalid("HID Pop 缺少 Push");
            g=stack.takeLast();break;
        case 0xa0:++depth;break;
        case 0xc0:if(--depth<0)return invalid("HID Collection 不匹配");break;
        case 0x80:case 0x90:case 0xb0:{
            // Constant fields also occupy bits. Round only after all collections.
            const int type=(prefix&252)==0x80?1:(prefix&252)==0x90?2:3;
            if(!depth || !g.width || !g.count || (numbered && !g.id))return invalid("HID 报告缺少上下文");
            auto &r=layout.reports[(type<<8)|int(g.id)];
            auto bits=quint64(g.width)*g.count;
            if(bits>quint64(65535*8-r.bits))return invalid("HID 报告长度越界");
            r.bits+=int(bits);r.offset=offset;
            break;
        }
        default:break;
        }
    }
    if(depth || !stack.isEmpty() || layout.reports.isEmpty())return invalid("HID 报告描述符不完整");
    return layout;
}
}
