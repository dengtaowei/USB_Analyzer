#include "policy/policyeditor.h"
#include "control/compare.h"
#include "theme/theme.h"
#include <cstdio>

using namespace uba;
using namespace uba::control;
using namespace scopeui;
namespace {
void waitFor(std::function<bool()> ready){
    QElapsedTimer clock;clock.start();
    while(!ready()){
        require(clock.elapsed()<15000,"UI test timed out");
        qApp->processEvents();QThread::msleep(10);
    }
    qApp->processEvents();
}
TrafficSnapshot analyze(const QString &file){
    auto traffic=std::make_shared<Traffic>();
    Session session({file},{traffic});
    Update u;
    waitFor([&]{return session.take(u) && u.finished;});
    require(u.error.isEmpty() && bool(traffic->latest()),"Cannot read control fixture");
    return traffic->latest();
}
void run(){
    const auto path=qEnvironmentVariable("USB_SCOPE_CONTROL_DIR");
    auto save=[](QWidget &dialog,QString name){
        auto dir=qEnvironmentVariable("USB_SCOPE_SCREENSHOTS");
        if(!dir.isEmpty())require(dialog.grab().save(dir+"/"+name+".png"),"Screenshot failed");
    };
    auto snapshot=path.isEmpty()?TrafficSnapshot{}:analyze(path+"/captures/hid.uba");
    policy::Draft initial;
    initial.setSetup(Pattern::parse("21 09 00 02 00 00 41 00"));
    PolicyEditor editor;
    editor.resize(1100,510);
    editor.begin(initial,false,snapshot,{},Stats{},snapshot?lookup(*snapshot,1335):std::optional<Record>{});
    editor.setup->locate=[](u64){};
    editor.show();qApp->processEvents();
    auto box=editor.setup->findChild<QComboBox*>();
    auto wire=editor.setup->findChild<QLineEdit*>("expr");
    require(wire && wire->text()==initial.pattern.text(),"Wire display");
    if(snapshot)waitFor([&]{return box->count()==1;});
    save(editor,"trigger");
    for(auto check:editor.setup->findChildren<QCheckBox*>())if(check->text()=="wLength")check->click();
    require(wire->text().endsWith("?? ??"),"Deselect both wLength bytes");
    if(snapshot){
        waitFor([&]{return box->count()==3;});
        box->setCurrentIndex(2);
        auto selected=box->currentData();
        editor.hide();editor.show();
        QEventLoop loop;
        QTimer::singleShot(350,&loop,&QEventLoop::quit);loop.exec();
        require(box->currentData()==selected,"Returning to the same SETUP preview keeps the selected packet");
    }
    wire->setText("A1 02 00 00 ?? 00 01 00");wire->textEdited(wire->text());
    require(editor.setup->pattern().enabled==0xef && editor.setup->findChild<QSpinBox*>("wLength")->value()==1,
            "Paste updates fields and mask");
    editor.setup->findChild<QSpinBox*>("wLength")->setValue(35);
    require(wire->text()=="A1 02 00 00 ?? 00 23 00","Edit updates wire");
    auto edited=editor.json();
    wire->setText("21 09");wire->textEdited(wire->text());
    require(!editor.apply->isEnabled() && editor.draftJson().isEmpty(),"Invalid wire must block commit");
    editor.kind->setCurrentIndex(int(policy::Source::Bus));
    require(editor.apply->isEnabled() && !editor.json().contains("setup"),"Ignore inactive source");
    editor.kind->setCurrentIndex(int(policy::Source::Setup));
    require(!editor.apply->isEnabled(),"Switching must preserve invalid input");
    editor.management->load(edited);
    require(editor.json()==edited,"Reimport SETUP");
    try{editor.management->load("{bad}");require(false,"Accepted invalid import");}
    catch(const Failure &e){require(e.text.contains("JSON") && editor.json()==edited,"Invalid import preserved");}
    for(int i=0;i<editor.presets->count()-1;++i){
        auto text=editor.presets->itemData(i).toString();
        editor.management->load(text);
        require(editor.presetId(editor.json())==editor.presets->itemData(i,Qt::UserRole+1).toString(),"Preset identity");
        require(policy::compile(text,false).registers()==policy::compile(editor.json(),false).registers(),
                "Preset changed "+editor.presets->itemText(i));
    }
    const auto mixed=QStringLiteral(R"({"rules":[{"action":"keep","direction":"in","endpoints":[1]},{"action":"trigger","direction":"out","endpoints":[2]},{"action":"slice","endpoints":[3],"min_payload":64}],"steps":[{"event":"nak","actions":["mark"]}],"post_ms":250})");
    editor.management->load(mixed);
    require(policy::compile(mixed,false).registers()==policy::compile(editor.json(),false).registers(),
            "Shared DATA slot order and mark-only event");
    editor.kind->setCurrentIndex(int(policy::Source::Bus));
    auto bus=policy::Draft::parse(editor.json());
    require(bus.source==policy::Source::Bus && bus.filters[0]["action"]=="keep" &&
            bus.filters[1]["action"]=="slice" && bus.post==250,"Switch only replaces trigger conditions");
    editor.kind->setCurrentIndex(int(policy::Source::Data));
    require(policy::compile(mixed,false).registers()==policy::compile(editor.json(),false).registers(),
            "Restore DATA draft");
    editor.hide();
    if(path.isEmpty())return;
    auto file=path+"/captures/windowsRaw.uba";
    auto before=analyze(file);
    ControlCompare compare(nullptr,before,file,detail(*before,23995).row);
    compare.show();compare.readArchive(path+"/captures/fixReport.uba");
    auto pages=compare.findChildren<QTextBrowser*>();
    waitFor([&]{return pages.size()==2 && pages.last()->toPlainText().contains("#3928");});
    require(pages.first()->toPlainText().contains("142484"),"NAKs visible before fix");
    save(compare,"comparison");
}
}
int main(int argc,char **argv){
    QApplication app(argc,argv);Theme::apply(app);
    try{run();return 0;}
    catch(const Failure &e){std::fprintf(stderr,"%s\n",qPrintable(e.text));return 1;}
}
