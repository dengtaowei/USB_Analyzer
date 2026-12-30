#include "controlactions.h"
#include "../failure.h"

namespace review {
void ControlActions::bind(Agent &driver)const{
    driver.controls["setupTrigger"]=setup;
    driver.controls["exportControl"]=save;
    for(QString op:{"controlTransfer","controlStage","nextControl","setupTrigger","previewSetup","exportControl"}){
        driver.commands[op]=[this,op](const QString &arg,const QJsonObject &state){
            check(!state["busy"].toBool() && !state["protocolSearching"].toBool() && state["ok"].toBool(),
                  "请先打开归档并等待分析完成");
            const auto item=selected();
            Plan plan;
            plan.target=state["traffic"].toBool() && state["protocolMode"].toInt()!=2?"protocolRow":"traffic";
            auto run=[&](std::function<void()> action){
                plan.apply=[action]{try{action();}catch(const uba::Failure &e){throw e.text;}};
            };
            try{
                if(op=="controlTransfer" || op=="nextControl"){
                    auto seq=arg.toULongLong();
                    if(op=="nextControl"){
                        check(arg.isEmpty() || arg=="success","下一笔可留空或指定 success");
                        seq=quint64(item[arg=="success"?"nextSuccess":"next"].toObject()["data0"].toDouble());
                    }
                    check(seq && !arg.startsWith('-'),"缺少有效的 SETUP 或 DATA0 包号");
                    plan.label="查看控制传输 #"+QString::number(seq);
                    plan.expected={{"traffic",true},{"protocolMode",0}};
                    plan.resultTarget="setupTrigger";
                    run([this,seq]{
                        select(seq);
                        auto row=selected();
                        check(row["data0"].toDouble()==seq || row["token"].toDouble()==seq,"控制传输选择未生效");
                    });
                }else if(op=="setupTrigger"){
                    auto text=trigger(arg);
                    plan.label="应用 SETUP 触发条件";plan.resultTarget="hardware";
                    plan.expected={{"mode","filter"},{"hardware",text}};
                    run([this,text]{apply(text);});
                }else if(op=="previewSetup"){
                    auto result=preview(arg);
                    plan.label="预览归档内 SETUP 匹配";
                    plan.expected={{"setupPreview",result}};
                    run([this,result]{showPreview(result);});
                }else{
                    check(!item.isEmpty(),"请先选中控制传输");
                    if(op=="exportControl"){
                        plan.label="导出控制传输证据";plan.target="exportControl";
                        run([this,arg]{saveImage(arg);});
                    }else{
                        quint64 seq=0;
                        if(arg=="last")seq=item["last"].toDouble();
                        else if(arg=="source")seq=item["sources"].toArray().at(0).toDouble();
                        else for(auto x:item["stages"].toArray()){
                            auto stage=x.toObject();
                            if(stage["stage"]==arg){seq=stage["first"].toDouble();break;}
                        }
                        check(seq,"未观察到该阶段或证据，请选择 setup、data、status、last 或 source");
                        plan.label="定位控制传输 #"+QString::number(seq);
                        plan.resultTarget="packets";plan.expected={{"traffic",false},{"seq",QString::number(seq)}};
                        run([this,seq]{locate(seq);});
                    }
                }
            }catch(const uba::Failure &e){throw e.text;}
            return plan;
        };
    }
}
}
