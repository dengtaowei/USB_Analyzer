#include "controlport.h"
#include "../engine/channel.h"

namespace scopeui {
using namespace uba::channel;
bool ControlPort::online()const{return QFile::exists(file("engine.lock"));}
void ControlPort::send(QString op,QString task){
    uba::require(online(),"引擎未运行");
    auto id=uuid()+".json";
    write("in/"+id,{{"op",op},{"client","@workspace"},{"created",now()},{"args",QJsonObject{{"task_id",task}}}});
    sent=qint64(now());receipt="out/"+id;
}
QString ControlPort::takeReceipt(){
    if(receipt.isEmpty())return {};
    if(QFile::exists(file(receipt))){
        auto response=read(receipt);
        QFile::remove(file(receipt));receipt.clear();
        return response.value("error").toString("引擎已确认操作，采集停止后释放硬件");
    }
    if(now()-sent<=5000)return {};
    receipt.clear();return "未收到确认，请检查引擎状态";
}
void ControlPort::serveScreenshot(std::function<QPixmap()> grab){
    if(!QFile::exists(file("screenshot.request")))return;
    auto req=read("screenshot.request");
    if(!QFile::remove(file("screenshot.request")))return;
    auto id=req["id"].toString();
    if(now()-req["created"].toDouble()<4000 && QUuid(id).toString(QUuid::WithoutBraces)==id){
        QSaveFile dest(file("out/"+id+".png"));
        if(dest.open(QIODevice::WriteOnly) && grab().save(&dest,"PNG"))dest.commit();
    }
}
}
