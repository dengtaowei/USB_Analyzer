#include "iso/profileeditor.h"
#include <cstdio>

using namespace uba;
using namespace uba::iso;
using namespace scopeui;

namespace {
QPushButton *button(ProfileEditor &editor,const QString &name){
    for(auto b:editor.findChildren<QPushButton*>())if(b->text()==name)return b;
    throw Failure{"Missing button "+name};
}
QComboBox *combo(ProfileEditor &editor,const QString &item){
    for(auto box:editor.findChildren<QComboBox*>())if(box->findText(item)>=0)return box;
    throw Failure{"Missing option "+item};
}

SurveyResult survey(){
    EndpointSurvey scan;
    Packet p;
    p.addr=7;p.ep=3;p.speed=2;
    auto transfer=[&](int slot,int pid,int bytes){
        p.tick=slot*7500+p.seq*10;p.pid=p.token=pid;p.tokenSeq=++p.seq;
        scan.accept(p,slot,60000000);
        p.tick+=5;p.seq++;p.pid=Data0;p.raw=QByteArray(bytes+3,0);
        scan.accept(p,slot,60000000);
    };
    for(int slot:{1,9,17}){
        transfer(slot,In,700);
        transfer(slot,In,400);
        transfer(slot,Out,4);
    }
    scan.boundary();
    transfer(18,In,0);
    auto result=scan.finish(60000000);
    require(result.candidates.size()==2,"Keep both directions");
    auto in=result.candidates.first();
    require(in.endpoint==131 && in.interval==4 && in.transactions==2,"HS service grouping");
    require(in.lengths.value(700)==3 && in.lengths.value(0)==1 && in.maxPacket()==700,"Packet lengths");
    require(result.candidates.last().endpoint==3,"OUT address");
    return result;
}

void testEditor(){
    auto obs=survey();
    ProfileEditor editor(obs,{});
    auto list=editor.findChild<QListWidget*>();
    require(list && list->count()==1,"Initial candidate");
    combo(editor,"UAC2")->setCurrentText("UAC2");
    combo(editor,"48000")->setEditText("12345");
    button(editor,"添加端点")->click();
    combo(editor,"UVC")->setCurrentText("UVC");
    combo(editor,"MJPEG")->setCurrentText("YUY2");
    editor.findChild<QDoubleSpinBox*>()->setValue(25);
    list->setCurrentRow(0);
    require(combo(editor,"48000")->currentText()=="12345","Persist custom sample rate");
    combo(editor,"32")->setCurrentText("32");
    button(editor,"确定")->click();
    require(editor.result()!=QDialog::Accepted,"32 bits do not fit a two-byte slot");
    combo(editor,"32")->setCurrentText("16");
    button(editor,"确定")->click();
    require(editor.result()==QDialog::Accepted && editor.formats.size()==2,"Accept both endpoints");
    auto a=editor.formats.first(),v=editor.formats.last();
    require(a.version==2 && a.rate==12345 && a.in() && a.maxPacket==700 && a.interval==4 &&
            a.transactions==2 && a.speed==2,"Audio recommendations");
    require(!v.in() && v.kind==Kind::Video && v.encoding=="YUY2" && v.frame100ns==400000,"Video settings");
    auto config=profileJson(editor.formats);
    ProfileEditor reopened(obs,config);
    button(reopened,"确定")->click();
    require(profileJson(reopened.formats)==config,"Restore existing profile");
    ProfileEditor cancelled(obs,config);
    button(cancelled,"删除端点")->click();
    button(cancelled,"取消")->click();
    require(cancelled.result()==QDialog::Rejected && config.size()==2,"Cancel draft");
    ProfileEditor cleared(obs,config);
    button(cleared,"删除端点")->click();
    button(cleared,"删除端点")->click();
    button(cleared,"确定")->click();
    require(cleared.result()==QDialog::Accepted && cleared.formats.isEmpty(),"Return to automatic detection");
}
}
int main(int argc,char **argv){
    QApplication app(argc,argv);
    try{testEditor();}
    catch(const Failure &e){qCritical("%s",qPrintable(e.text));return 1;}
    puts("Qt endpoint editor PASS");
}
