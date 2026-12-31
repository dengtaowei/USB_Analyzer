#include "workspaceactions.h"
namespace review {
void WorkspaceActions::bind(Agent &driver)const{
    for(QString key:{"workspace","aiFollow","aiCharts"}){
        QAbstractButton *b=key=="aiCharts"?charts:mode;
        if(key=="aiFollow")b=follow;
        driver.controls[key]=b;
        driver.commands[key]=[=](QString arg,const QJsonObject &){
            check(arg=="on" || arg=="off","请选择 on 或 off");
            bool on=arg=="on";
            Plan p;p.target=key;p.label=b->text();p.expected={{key,on}};
            p.apply=[=]{
                if(b->isChecked()!=on)b->click();
                else if(b==charts && on && back->isVisible())back->click();
            };
            if(on && key=="aiFollow"){
                p.timeoutMs=180000;
                p.settled=[](const QJsonObject &s){return !s["aiPackets"].toBool() || !s["aiLoading"].toBool();};
            }
            return p;
        };
    }
    for(QString key:{"aiSession","aiTask","aiEvidence"}){
        auto box=key=="aiTask"?tasks:key=="aiSession"?sessions:evidence;
        driver.controls[key]=box;
        driver.commands[key]=[=](QString arg,const QJsonObject &){
            int i=box->findData(arg);
            if(i<0)i=arg.toInt()-1;
            check(i>=0 && i<box->count(),"请选择有效的 ID 或从 1 开始的行号");
            QString id=box->itemData(i).toString();
            Plan p;p.target=key;p.label=box->itemText(i);p.expected={{key,id}};
            p.apply=[=]{auto n=box->findData(id);check(n>=0,"记录已变化");box->setCurrentIndex(n);};
            return p;
        };
    }
    for(QString key:{"aiJump","aiOriginal","aiBack"}){
        auto b=key=="aiJump"?jump:key=="aiOriginal"?original:back;
        driver.controls[key]=b;
        driver.commands[key]=[=](QString,const QJsonObject &){
            Plan p;p.target=key;p.label=b->text();p.expected={{"aiPackets",b!=back}};
            p.resultTarget=b==back?(charts->isChecked()?"aiCharts":"aiTask"):"aiBack";
            if(b!=back){
                const auto ref=b==jump?evidence->currentData(Qt::UserRole+1).toJsonObject()
                                       :original->property("target").toJsonObject();
                p.expected["aiArchive"]=ref["archive_id"];
                const auto seq=ref[b==jump?"seq":"first"].toDouble();
                if(seq>0)p.expected["aiSeq"]=QString::number(quint64(seq));
            }
            p.apply=[=]{b->click();};
            p.settled=[=](const QJsonObject &s){
                if(b==back)return true;
                check(s["aiError"].toString().isEmpty(),s["aiError"].toString());
                return !s["aiLoading"].toBool();
            };
            p.timeoutMs=180000;return p;
        };
    }
}
}
