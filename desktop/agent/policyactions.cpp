#include "policyactions.h"

namespace review {
namespace {
const QStringList pages={"filter","trigger","window","manage"};
using State=QJsonObject;
}
void PolicyActions::describe(State &s)const{
    s["preset"]=preset();s["hardware"]=hardware();
    s["policyPage"]=pages.value(page());
    s["policyDraft"]=page()<0?QString():draft();
    s["policyError"]=page()<0?QString():draftError();
    s["triggerSource"]=page()<0?QString():kind->currentData().toString();
    s["watchEvent"]=event->currentData().toString();
    s["policyPreview"]=previewResult();
    s["estimate"]=page()<0?QString():estimate->text();
}
void PolicyActions::bind(Agent &driver)const{
    driver.controls["backToPolicy"]=back;
    driver.controls["hardware"]=open;driver.controls["applyPolicy"]=apply;
    driver.controls["cancelPolicy"]=cancel;driver.controls["preview"]=preview;
    driver.controls["triggerSource"]=kind;driver.controls["watchEvent"]=event;
    for(int i=0;i<tabs.size();++i)driver.controls["policy."+pages[i]]=tabs[i];
    driver.commands["policy"]=[this](QString arg,const State &s){
        int index=pages.indexOf(arg);
        check(!s["busy"].toBool(),"请等待采集或分析结束");
        check(page()>=0 || s["mode"]=="filter","请先选择 FILTER 模式以打开采集策略");
        const bool inspecting=back->isVisible();
        Plan p;
        if(arg=="cancel"){
            check(page()>=0,"未编辑策略");
            p.target=inspecting?"backToPolicy":"cancelPolicy";
            p.resultTarget=s["mode"]=="raw"?"mode":"hardware";p.label="取消策略编辑";
            p.expected={{"policyPage",""},{"mode",s["mode"]},{"hardware",s["hardware"]}};
            p.apply=[this,inspecting]{if(inspecting)back->click();cancel->click();};
        }else{
            check(index>=0,"策略页支持 filter / trigger / window / manage / cancel");
            p.resultTarget="policy."+arg;p.target=inspecting?"backToPolicy":page()<0?"hardware":p.resultTarget;
            p.label=tabs[index]->text();p.expected={{"policyPage",arg}};
            p.apply=[this,index,inspecting]{
                if(inspecting)back->click();
                else if(page()<0)open->click();
                tabs[index]->click();
            };
        }
        return p;
    };
    driver.commands["applyPolicy"]=[this](QString,const State &s){
        check(s["policyError"].toString().isEmpty(),s["policyError"].toString());
        check(!s["busy"].toBool() && page()>=0 && apply->isEnabled(),"请先完成有效的策略草稿");
        Plan p;p.target="applyPolicy";p.resultTarget="hardware";p.label="应用采集策略";
        p.expected={{"policyPage",""},{"hardware",s["policyDraft"]}};p.apply=[this]{apply->click();};return p;
    };
    for(QString key:{"triggerSource","watchEvent"}){
        auto box=key=="triggerSource"?kind:event;
        driver.commands[key]=[box,key](QString arg,const State &s){
            int idx=box->findData(arg);
            check(idx>=0 && s["policyPage"]=="trigger" && box->isVisible(),"触发选项无效或当前不可用");
            Plan p;p.target=key;p.label="选择 "+box->itemText(idx);p.expected={{key,arg}};
            p.apply=[box,idx]{box->setCurrentIndex(idx);};p.requirePixels=s[key]!=arg;return p;
        };
    }
    driver.commands["preview"]=[this](QString,const State &s){
        check(s["policyPage"]=="manage" && preview->isEnabled(),"请打开 RAW 归档，在策略管理页预演有效草稿");
        Plan p;p.target="preview";p.label="RAW 预演";p.apply=[this]{preview->click();};
        p.settled=[s](const State &x){
            check(x["policyPage"]=="manage" && x["policyDraft"]==s["policyDraft"],"预演策略或页面已改变");
            const auto result=x["policyPreview"].toObject();
            if(result.contains("error"))throw result.value("error").toString();
            return result.contains("estimatedBytes");
        };
        p.timeoutMs=60000;return p;
    };
    for(QString key:{"preset","hardware"}){
        driver.commands[key]=[this,key](QString arg,const State &s){
            check(!s["busy"].toBool() && s["mode"]=="filter" && page()<0,"请退出策略编辑并选择 FILTER 模式");
            auto text=arg;
            if(key=="preset"){
                int i=presets->findData(arg,Qt::UserRole+1);
                check(i>=0 && presets->itemData(i).isValid(),"未知策略预设");
                text=presets->itemData(i).toString();
            }
            Plan p;p.target="hardware";p.label="应用采集策略";p.expected={{key,arg},{"hardware",text}};
            p.apply=[this,text]{submit(text);};return p;
        };
    }
}
}
