#include "journal.h"
#include <QCoreApplication>
#include <QStandardPaths>
#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

namespace review {
static bool save(const QString &file,const QByteArray &data){
    QSaveFile out(file);
    return !data.isEmpty() && out.open(QIODevice::WriteOnly) &&
           out.write(data)==data.size() && out.commit();
}
bool Journal::open(){
    const auto base=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if(base.isEmpty())return false;
    root=base+"/reviews/"+QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz")+
         "-"+QString::number(QCoreApplication::applicationPid());
    entries.clear();
    return !QDir(root).exists() && QDir().mkpath(root);
}
bool Journal::append(const QJsonObject &r,const QByteArray &before,const QByteArray &after){
    const auto name=r["id"].toString(),dir=root+"/"+name;
    if(!QDir().mkdir(dir) || !save(dir+"/before.png",before) || !save(dir+"/after.png",after) ||
       !save(dir+"/step.json",QJsonDocument(r).toJson()))return false;
    const bool ok=r["passed"].toBool();
    const auto visual=r["visual"].toObject();
    QString errors;
    for(auto e:r["failures"].toArray())errors+="<p>"+e.toString().toHtmlEscaped()+"</p>";
    QString fields;
    for(auto field:visual["changedFields"].toArray())fields+=field.toString().toHtmlEscaped()+"  ";
    QString html=QString("<article id='s%1'><h2><b class='%2'>%3</b> %1　%4</h2>"
        "<div>%5 ms · 目标像素变化 %6 · <a href='%1/step.json'>查看状态与检查项</a></div>"
        "<p>%7</p>%8<section>")
        .arg(name,ok?"pass":"fail",ok?"通过":"需检查",r["label"].toString().toHtmlEscaped(),
             QString::number(r["ms"].toInt()),QString::number(visual["changedPixels"].toInt()),fields,errors);
    for(auto stage:{"before","after"}){
        html+="<a href='"+name+"/"+stage+".png'>"+(QString(stage)=="before"?"操作前":"操作后")+
              "<img loading='lazy' src='"+name+"/"+stage+".png'></a>";
    }
    entries<<html+"</section></article>";
    const auto body=QStringLiteral(R"HTML(<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<title>USB Scope · 联调报告</title><style>
body{background:#eef3f9;color:#193451;margin:2em auto;width:94%;font:15px "Microsoft YaHei UI",sans-serif}
article{padding:20px;background:white;border-radius:12px;margin:20px 0}section{display:flex;gap:14px}
section a{flex:1;min-width:0}a{color:#2761a4;text-decoration:none}img{width:100%;margin-top:7px}
h2{font-size:18px;margin-top:0}.pass{color:#007965}.fail,p{color:#ab3449}p:first-of-type{color:#4b647e}
</style><h1>USB Scope　·　联调报告</h1>点击图片放大。状态和像素检查通过后，仍可人工复核布局和内容。
)HTML")+entries.join("\n")+"</html>";
    return save(root+"/index.html",body.toUtf8());
}
}
