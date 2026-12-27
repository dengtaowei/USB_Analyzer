#include "filter.h"
#include <QRegularExpression>
#include <QSet>

namespace uba {
bool Filter::accepts(const QVector<Packet> &page,int index,u64 trailingNak) const {
    const auto &p=page.at(index);
    if(hideNak && !p.bad()){
        if(trailingNak && p.seq>=trailingNak)return false;
        // Look at unfiltered neighbours, even if the PID selector excludes NAK.
        for(int j=index;j<page.size() && j<=index+2;++j){
            auto start=page[j].nakStart();
            if(start && start<=p.seq)return false;
        }
    }
    if((hideSof && p.pid==Sof) || (errors && !p.bad()) || (pid!=-1 && p.pid!=pid) ||
       (addr!=-1 && p.addr!=addr) || (ep!=-1 && p.ep!=ep)) return false;
    for(const auto &term:tests) if(!term(p)) return false;
    return true;
}
void Filter::parse(QString input) {
    tests.clear();
    input=input.simplified().toUpper();
    if(input.isEmpty()) return;
    const QRegularExpression bytes("^([0-9A-F]{2}|\\?\\?)([ :\\-]?([0-9A-F]{2}|\\?\\?))*$");
    if(bytes.match(input).hasMatch()) input="HEX="+input.remove(' ');
    input.replace(QRegularExpression("\\s*(==|!=|>=|<=|=|>|<)\\s*"),"\\1");
    input.replace("&&"," ");
    const QRegularExpression expr("^([A-Z]+)(==|!=|>=|<=|=|>|<)(.+)$");
    for(QString term:input.split(' ',Qt::SkipEmptyParts)) {
        if(term=="INFERRED"){tests.append([](const Packet&p){return p.inferred;});continue;}
        if(term=="TRIGGER"){tests.append([](const Packet&p){return p.triggerRule!=0;});continue;}
        if(term=="ERROR"){tests.append([](const Packet&p){return p.bad();});continue;}
        if(!term.contains(QRegularExpression("[=<>]"))) term="PID="+term;
        auto m=expr.match(term);
        require(m.hasMatch(),"无法识别条件 "+term);
        auto key=m.captured(1),op=m.captured(2),val=m.captured(3);
        bool ne=op=="!=";
        if(key=="DIRECTION"){
            require((op=="=" || op=="==" || ne) && (val=="IN" || val=="OUT"),"方向应为 IN 或 OUT");
            tests.append([=](const Packet &p){
                return p.token>=0 && ((p.token==In)==(val=="IN"))!=ne;
            });
            continue;
        }
        if(key=="PID" || key=="TOKEN" || key=="HEX" || key=="DATA" || key=="REQ" || key=="CHECK"){
            require(op=="=" || op=="==" || ne,"此字段只支持 = 或 !=");
            if(key=="PID" || key=="TOKEN"){
                QSet<int> ids;
                for(auto atom:val.split(QRegularExpression("[,|]"))){
                    int n=0;
                    while(n<PidCount && pidName(n)!=atom) n++;
                    require(n<PidCount,"未知 PID "+atom);
                    ids.insert(n);
                }
                tests.append([=](const Packet&p){
                    int n=key=="PID"?p.pid:p.token;
                    return n>=0 && (ids.contains(n)!=ne);
                });
            }else if(key=="REQ" || key=="CHECK"){
                tests.append([=](const Packet&p){
                    QString v=key=="REQ"?p.request():p.status();
                    return !v.isEmpty() && (v==val)!=ne;
                });
            }else{
                require(val.size()<=384 && bytes.match(val).hasMatch(),"十六进制示例  80:06:??:01");
                val.remove(':').remove('-');
                QVector<int> mask;
                for(int j=0;j<val.size();j+=2){
                    auto pair=val.mid(j,2);
                    mask.append(pair=="??"?-1:pair.toInt(nullptr,16));
                }
                bool payload=key=="DATA";
                tests.append([=](const Packet&p){
                    if(payload && (!p.data() || p.raw.size()<3)) return false;
                    auto contains=[&](const QByteArray &part,int from,int trim){
                        const int end=part.size()-trim-mask.size();
                        for(int i=from;i<=end;i++){
                            int k=0;
                            for(;k<mask.size();k++)
                                if(mask[k]!=-1 && mask[k]!=quint8(part.at(i+k))) break;
                            if(k==mask.size()) return true;
                        }
                        return false;
                    };
                    if(contains(p.raw,payload?1:0,payload && !p.original?2:0) ||
                       (p.original && contains(p.suffix,0,0)))return !ne;
                    return ne && !p.original;
                });
            }
        }else{
            bool ok=false;
            auto n=val.toULongLong(&ok,val.startsWith("0X")?16:10);
            require(ok,"数值无效 "+term);
            require(key=="ADDR" || key=="EP" || key=="LEN" || key=="BYTES" || key=="SEQ" || key=="FRAME","未知字段 "+key);
            require(!(key=="ADDR" && n>127) && !(key=="EP" && n>15) && !(key=="FRAME" && n>2047),"数值超出范围");
            tests.append([=](const Packet&p){
                qint64 value=key=="ADDR"?p.addr:key=="EP"?p.ep:key=="FRAME"?p.frame:key=="BYTES"?p.wireSize():
                    p.payloadSize();
                if(key!="SEQ" && value<0) return false;
                u64 x=key=="SEQ"?p.seq:u64(value);
                if(op==">=") return x>=n;
                if(op=="<=") return x<=n;
                if(op=="<") return x<n;
                if(op==">") return x>n;
                return (x==n)!=ne;
            });
        }
    }
}
}
