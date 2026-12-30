#include "evidence.h"
#include <QtGui>

namespace scopeui {
using namespace uba;
using namespace uba::control;
namespace {
QString result(const Record &row){
    if(row.status=="OK")return "<b style='color:#06796b'>成功</b>";
    if(row.status=="STALL")return "<b style='color:#ba3044'>STALL</b>";
    return "<b style='color:#9c5709'>未观察到完成 · "+row.status+"</b>";
}
QString readback(const Record &row){
    if(!(row.fields.type&128) || row.preview.isEmpty())return {};
    return " · 读回 "+QString::fromLatin1(row.preview.toHex(' ').toUpper())+(row.confirmed>row.preview.size()?" …":"");
}
}
QString evidenceHtml(const Detail &d,bool links){
    const auto &r=d.row;
    auto packet=[links](u64 n)->QString{
        if(!n)return {};
        if(!links)return "#"+QString::number(n);
        return QString("<a href='packet:%1' style='color:#2163a7;text-decoration:none'>#%1</a>").arg(n);
    };
    QString html="<table width='100%' cellspacing='0' cellpadding='2'>";
    auto line=[&](QString title,QString value,QString bg="#ffffff"){
        html+="<tr bgcolor='"+bg+"'><td width='94' style='color:#506783'><b>"+title+"</b></td><td>"+value+"</td></tr>";
    };
    auto &diagnosis=r.diagnosis;
    QStringList sources;
    for(auto n:diagnosis.sources.mid(0,8))sources<<packet(n);
    if(diagnosis.sources.size()>8)sources<<"…";
    line("请求判定",diagnosis.message+" &nbsp; "+sources.join(" "),diagnosis.warning?"#fff2df":"#edf5fb");
    line("控制请求",QString("<b>%1</b> &nbsp; 设备 %2 · EP0 &nbsp; %3 &nbsp; 请求 <b>%4 B</b> · 尝试 %5 B（含重发） · 已确认 <b>%6 B</b>")
        .arg(diagnosis.name()).arg(r.address).arg(r.fields.description()).arg(r.fields.size).arg(d.attempted).arg(r.confirmed));
    const QStringList labels{"SETUP","数据阶段","状态阶段"};
    for(int stage=0;stage<3;++stage){
        QStringList entries;
        if(stage==0)entries<<QString("%1 &nbsp; DATA0 %2 &nbsp; <b>%3</b>").arg(packet(r.first),packet(r.seq),Pattern{r.fields}.text().replace(" ","&nbsp;"));
        for(int i=0;i<d.runs.size();++i){
            const auto &run=d.runs[i];
            if(run.stage!=stage)continue;
            if(i==12 && d.omitted)entries<<QString("… 省略 %1 笔，见关联事务 …").arg(d.omitted);
            QString item;
            if(stage){
                item=packet(run.first)+" "+pidName(run.token);
                if(run.data!=Invalid)item+=QString(" %1 B").arg(run.bytes);
                if(run.count>1)item+=QString(" × %1").arg(run.count);
            }
            item+=" → "+(run.reply==Invalid?"未见握手":pidName(run.reply))+" "+packet(run.last);
            entries<<item;
        }
        auto body=entries.isEmpty()?(stage==1 && !r.fields.size?"无数据阶段":r.status=="STALL"?"未进入":"未观察到"):
                  entries.join(stage?" &nbsp; · &nbsp; ":" ");
        if(stage==1)body+=readback(r);
        line(labels.at(stage),body,stage%2?"#ffffff":"#f4f8fc");
    }
    auto response=d.lastResponse?labels.value(d.lastStage)+" "+pidName(d.lastReply)+" "+packet(d.lastResponse):"无";
    line("总线结果",QString("%1 &nbsp; 最后应答 %2 &nbsp; NAK %3 · 重试 %4 &nbsp; 总线耗时 <b>%5 µs</b>（首末包起点差）")
         .arg(result(r),response).arg(d.naks).arg(d.retries).arg(QString::number(d.hz?r.span*1e6/d.hz:0,'f',3)));
    if(d.longestNakRun>=100 && d.hz){
        auto text=QString("连续 NAK 最多 %1 次").arg(d.longestNakRun);
        if(d.pings>1)text+=QString(" · PING 平均间隔 %1 µs").arg(QString::number(
            (d.lastPing-d.firstPing)*1e6/d.hz/(d.pings-1),'f',3));
        line("轮询",text);
    }
    auto subsequent=[&](const Record &x){
        return QString("%1 &nbsp; %2 · 请求 %3 B · 已确认 %4 B%5 &nbsp; %6 %7")
            .arg(packet(x.seq),x.diagnosis.name()).arg(x.fields.size).arg(x.confirmed).arg(readback(x),result(x),packet(x.last));
    };
    const auto missing=d.interrupted?"上下文中断 · 复位、断开或采集缺口":"未观察到后续请求";
    line("下一笔",d.next?subsequent(*d.next):missing,"#ecf7f6");
    if(d.next && d.next->status!="OK")line("后续成功",d.success?subsequent(*d.success):d.interrupted?missing:"未观察到后续成功请求");
    return html+"</table>";
}
void exportEvidence(const Detail &d,const QString &archive,const QString &path){
    require(QDir::isAbsolutePath(path) && !path.startsWith(':') && !QDir::fromNativeSeparators(path).startsWith("//") &&
            path.endsWith(".png",Qt::CaseInsensitive) && !path.contains(QChar::Null),"请指定本地 PNG 文件的绝对路径");
    QTextDocument doc;
    doc.setDefaultStyleSheet("body{font-size:15px;color:#213752}td{padding:9px}h2{color:#163752}");
    doc.setHtml("<body><h2>USB Scope &nbsp; / &nbsp; 控制传输 &nbsp; · &nbsp; "+QFileInfo(archive).fileName().toHtmlEscaped()+
                "</h2>"+evidenceHtml(d,false)+"</body>");
    doc.setTextWidth(1180);
    QImage image(2464,2*(qCeil(doc.size().height())+52),QImage::Format_RGB32);
    require(!image.isNull(),"图片过大");
    image.fill(Qt::white);
    QPainter painter(&image);painter.scale(2,2);painter.translate(26,26);
    doc.drawContents(&painter);painter.end();
    QFile file(path);
    require(file.open(QIODevice::WriteOnly|QIODevice::NewOnly),"无法创建图片，请使用新的文件名");
    if(!image.save(&file,"PNG") || !file.flush()){file.remove();throw Failure{"图片写入失败"};}
}
}
