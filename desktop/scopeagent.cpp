#include "scopeagent.h"
using review::Plan;
using review::check;
using State=QJsonObject;
namespace {
Plan action(QString target,QString label,State expected,std::function<void()> apply){
    Plan p;
    p.target=target;p.label=label;p.expected=expected;p.apply=apply;
    return p;
}
bool filtered(const State &s){return !s["filterPending"].toBool();}
bool idle(const State &s){return !s["busy"].toBool();}
bool ready(const State &s){return filtered(s) && idle(s);}
const State defaults{{"filter",""},{"pid","*"},{"addr",-1},{"ep",-1},
                     {"hideSof",true},{"errorsOnly",false},{"valid",true}};
}

ScopeAgent::ScopeAgent(QWidget *owner,const ScopeControls &controls)
        :QObject(owner), c(controls), driver(owner){
    driver.controls={{"packets",c.packets->viewport()},{"details",c.details->viewport()},
        {"bytes",c.bytes->viewport()},{"matches",c.matchLabel},{"start",c.start},{"stop",c.stop},
        {"open",c.open},{"duration",c.duration},{"reset",c.reset},{"filter",c.filter},
        {"next",c.next},{"prev",c.previous}};
    driver.announce=[this](const QString &text){
        c.banner->setText("●   AI 联调   "+text);
        c.banner->setToolTip(text);
        c.report->setEnabled(QFileInfo::exists(driver.report()));
    };
    c.report->hide();
    connect(c.report,&QPushButton::clicked,this,[this]{
        QDesktopServices::openUrl(QUrl::fromLocalFile(driver.report()));
    });
    driver.status=[this]{return state();};
    c.banner->setTextFormat(Qt::PlainText);
    c.toggle->setCheckable(true);
    c.toggle->setToolTip("只操作本窗口。每步记录前后截图及状态，点击退出或按 Esc 立即接管。");
    connect(c.toggle,&QPushButton::toggled,this,[this](bool enabled){
        if(enabled && !driver.start()){
            c.toggle->setChecked(false);
            c.banner->setText("联调启动失败，请检查本地报告目录和管道");return;
        }
        if(!enabled){owned.clear();driver.disable();}
        c.report->setVisible(enabled);
        c.report->setEnabled(false);
        c.report->setToolTip(driver.report());
        c.toggle->setText(enabled?"退出联调  Esc":"AI 联调");
        c.banner->setText(enabled?"●   AI 联调已启用   ·   本地记录每步窗口截图":"");
    });
    connect(new QShortcut(QKeySequence(Qt::Key_Escape),owner),&QShortcut::activated,
            this,[this]{c.toggle->setChecked(false);});
    bindFilters(); bindCapture(); bindNavigation();
}

State ScopeAgent::state() const{
    State j=c.session();
    j["canStart"]=c.start->isEnabled();
    j["canStop"]=c.stop->isEnabled();
    j["agentOwned"]=j["busy"].toBool() && !owned.isEmpty() && j["file"].toString()==owned;
    j["speed"]=c.speed->currentData().toString();
    j["mode"]=c.mode->currentIndex()?"filter":"raw";
    j["preset"]=c.presets->currentData(Qt::UserRole+1).toString();
    j["hardware"]=c.hardware->text();
    j["editor"]=c.editor->isChecked();j["stats"]=c.stats->isChecked();j["bus"]=c.bus->isChecked();
    j["watchEvent"]=c.event->currentData().toString();
    j["duration"]=c.duration->value();j["filter"]=c.filter->text();
    j["pid"]=c.pid->currentIndex()?c.pid->currentText():"*";
    j["addr"]=c.address->currentIndex()-1;j["ep"]=c.endpoint->currentIndex()-1;
    j["hideSof"]=c.hideSof->isChecked();j["errorsOnly"]=c.errors->isChecked();
    j["follow"]=c.follow->isChecked();j["action"]=c.banner->text();
    j["detailsOverflow"]=c.details->verticalScrollBar()->maximum()>0;
    j["hexOverflow"]=c.bytes->horizontalScrollBar()->maximum()>0;
    return j;
}
void ScopeAgent::bindFilters(){
    for(QString key:{"editor","stats","bus"}){
        auto b=key=="editor"?c.editor:key=="stats"?c.stats:c.bus;
        driver.controls[key]=b;
        driver.commands[key]=[=](QString arg,const State &s){
            check(idle(s) && (arg=="on" || arg=="off"),"需要空闲状态，选项为 on/off");
            bool on=arg=="on";
            auto p=action(key,b->text(),{{key,on}},[=]{if(b->isChecked()!=on)b->click();});
            p.requirePixels=s[key].toBool()!=on;return p;
        };
    }
    driver.controls["applyEvent"]=c.applyEvent;driver.controls["watchEvent"]=c.event;
    driver.commands["applyEvent"]=[this](QString,const State &s){
        check(idle(s) && s["editor"].toBool(),"请先打开事件编辑器");
        auto p=action("applyEvent","应用事件策略",{{"editor",false}},[this]{c.applyEvent->click();});
        p.resultTarget="hardware";return p;
    };
    driver.commands["watchEvent"]=[this](QString arg,const State &s){
        int idx=c.event->findData(arg);
        check(idx>=0 && idle(s) && s["editor"].toBool(),"无法选择该事件");
        auto p=action("watchEvent","选择 "+c.event->itemText(idx),{{"watchEvent",arg}},[=]{c.event->setCurrentIndex(idx);});
        p.requirePixels=s["watchEvent"]!=arg;return p;
    };
    driver.controls["hardware"]=c.hardware;
    driver.commands["hardware"]=[this](const QString &arg,const State &s){
        check(idle(s) && c.mode->currentIndex()==1 && arg.size()<=c.hardware->maxLength()
              && !arg.contains('\n') && !arg.contains('\r'),"需要空闲的 FILTER 模式和单行硬件策略");
        auto p=action("hardware","编辑采集前硬件策略",{{"hardware",arg}},{});
        p.editor=c.hardware;p.input=arg;p.requirePixels=s["hardware"]!=arg;return p;
    };
    driver.commands["filter"]=[this](const QString &arg,const State &s){
        check(arg.size()<=c.filter->maxLength() && !arg.contains('\n') && !arg.contains('\r'),"无效的单行过滤条件");
        auto p=action("filter",arg.isEmpty()?"清空过滤框":"输入 Filter 条件",{{"filter",arg},{"valid",true}},{});
        p.editor=c.filter;p.input=arg;p.settled=filtered;p.requirePixels=s["filter"]!=arg;
        return p;
    };
    driver.commands["reset"]=[this](QString,const State &){
        auto p=action("reset","重置显示过滤",defaults,[this]{c.reset->click();});
        p.settled=filtered;return p;
    };
    auto checkbox=[this](QString key,QCheckBox *box,QString property){
        driver.controls[key]=box;
        driver.commands[key]=[=](QString value,const State &s){
            check(value=="on" || value=="off","需要 on 或 off");
            bool on=value=="on";
            auto p=action(key,(on?"勾选 ":"取消勾选 ")+box->text(),{{property,on}},[=]{
                if(box->isChecked()!=on)box->click();
            });
            p.settled=filtered;p.requirePixels=s[property].toBool()!=on;return p;
        };
    };
    checkbox("sof",c.hideSof,"hideSof");checkbox("errors",c.errors,"errorsOnly");checkbox("follow",c.follow,"follow");
    auto combo=[this](QString key,QComboBox *box){
        driver.controls[key]=box;
        driver.commands[key]=[=](QString value,const State &s){
            const int idx=key=="mode"?(value=="raw"?0:value=="filter"?1:-1):
                key=="speed"?box->findData(value):
                key=="preset"?box->findData(value,Qt::UserRole+1):
                value=="*"?0:box->findText(value,Qt::MatchFixedString);
            check(idx>=0,"无效的下拉选项");
            QJsonValue expected=idx?box->itemText(idx):QString("*");
            if(key=="mode" || key=="preset" || key=="speed")expected=value;
            if(key=="preset")check(idle(s) && c.mode->currentIndex()==1,"需要空闲的 FILTER 模式");
            if(key=="addr" || key=="ep")expected=idx-1;
            auto p=action(key,"选择 "+box->itemText(idx),{{key,expected}},[=]{
                box->setCurrentIndex(idx);
                if(key=="preset")box->activated(idx);
            });
            p.settled=filtered;p.requirePixels=expected!=s[key];return p;
        };
    };
    combo("speed",c.speed);combo("mode",c.mode);combo("preset",c.presets);combo("pid",c.pid);combo("addr",c.address);combo("ep",c.endpoint);
}
void ScopeAgent::bindCapture(){
    driver.commands["duration"]=[this](QString value,const State &s){
        bool ok=false;int n=value.toInt(&ok);
        check(ok && n>=1 && n<=c.duration->maximum(),"时长超出范围");
        auto p=action("duration","设置时长上限 "+value+" 秒",{{"duration",n}},[=]{c.duration->setValue(n);});
        p.requirePixels=s["duration"].toInt()!=n;return p;
    };
    driver.commands["start"]=[this](QString,const State &s){
        check(idle(s),"已有任务运行");
        auto p=action("start","开始采集",{{"busy",true},{"agentOwned",true},{"receiving",true}},[this]{
            check(idle(state()),"已有任务运行");
            c.start->click();
            auto s=state();
            if(s["busy"].toBool() && s["live"].toBool())owned=s["file"].toString();
        });
        p.settled=[](const State &s){return idle(s) || s["receiving"].toBool();};
        p.requirePixels=true;return p;
    };
    driver.commands["stop"]=[this](QString,const State &s){
        check(s["agentOwned"].toBool(),"仅可停止当前联调发起的采集");
        auto p=action("stop","停止采集并检查归档",{{"busy",false},{"ok",true},{"file",owned},{"last",true}},[this]{
            check(state()["agentOwned"].toBool(),"采集归属已改变");
            c.stop->click();
        });
        p.settled=ready;p.requirePixels=true;p.timeoutMs=20000;return p;
    };
}
void ScopeAgent::bindNavigation(){
    driver.controls["streams"]=c.streams;driver.controls["stream"]=c.stream;
    driver.controls["warnings"]=c.warnings;driver.controls["events"]=c.events->viewport();
    driver.controls["locate"]=c.locate;
    driver.controls["trigger"]=c.trigger;
    driver.commands["trigger"]=[this](QString,const State &s){
        check(idle(s) && s["ok"].toBool() && s["triggerRule"].toInt()>0 && s["triggerSeq"]!="0","当前归档没有硬件触发");
        auto p=action("trigger","定位首次触发",{{"seq",s["triggerSeq"]}},[this]{c.trigger->click();});
        p.settled=filtered;return p;
    };
    for(QString name:{"streams","warnings"}){
        QAbstractButton *box=name=="streams"?static_cast<QAbstractButton*>(c.streams):c.warnings;
        driver.commands[name]=[=](QString value,const State &){
            check(value=="on" || value=="off","需要 on 或 off");
            bool on=value=="on";
            return action(name,box->text(),{{name,on}},[=]{if(box->isChecked()!=on)box->click();});
        };
    }
    for(QString name:{"stream","metric"}){
        auto box=name=="stream"?c.stream:c.metric;
        driver.controls[name]=box;
        driver.commands[name]=[=](QString value,const State &){
            int n=value.toInt();
            check(n>0 && n<=box->count(),"选项编号越界");
            return action(name,"选择 "+box->itemText(n-1),{{name,n}},[=]{box->setCurrentIndex(n-1);});
        };
    }
    driver.commands["event"]=[this](QString value,const State &s){
        int n=value.toInt();
        check(idle(s) && n>0 && n<=c.events->model()->rowCount(),"事件行不可用");
        return action("events","查看等时事件 "+value,{{"eventRow",n}},[=]{c.events->selectRow(n-1);});
    };
    driver.commands["locate"]=[this](QString,const State &s){
        check(idle(s) && s.contains("eventSeq"),"请先选中事件");
        auto p=action("locate","定位原始包",{{"streams",false},{"seq",s["eventSeq"]}},[=]{
            check(state()["eventSeq"]==s["eventSeq"],"已更改事件");c.locate->click();
        });
        p.resultTarget="packets";p.settled=ready;return p;
    };
    driver.commands["open"]=[this](QString arg,const State &s){
        QString f=QDir::fromNativeSeparators(arg);
        check(idle(s) && QDir::isAbsolutePath(f) && !f.startsWith("//") &&
              f.endsWith(".uba",Qt::CaseInsensitive) && QFileInfo(f).isFile(),"需要本地 .uba 文件的绝对路径");
        f=QFileInfo(f).absoluteFilePath();
        auto p=action("open","打开归档 "+QFileInfo(f).fileName(),{{"ok",true},{"file",f},{"last",true}},[this,f]{
            check(idle(state()),"已有任务运行");c.load(f);
        });
        p.settled=ready;p.timeoutMs=120000;return p;
    };
    for(int offset:{-1,1}){
        QString key=offset==1?"next":"prev";
        driver.commands[key]=[=](QString,const State &s){
            int page=s["page"].toInt()+offset;
            return action(key,QString("跳转第 %1 页").arg(page),{{"page",page}},
                          [=]{(offset==1?c.next:c.previous)->click();});
        };
    }
    driver.commands["row"]=[this](QString arg,const State &s){
        bool ok=false;const int number=arg.toInt(&ok);
        check(ok && number>=1 && number<=s["matches"].toInt() && filtered(s),"行号超出结果或过滤未完成");
        int i=number-1;
        auto seq=c.sequence(i);
        auto p=action("packets","查看包 #"+QString::number(seq),
                      {{"seq",QString::number(seq)},{"row",i+1},{"follow",false}},[=]{
            check(i<c.packets->model()->rowCount() && c.sequence(i)==seq,"数据页已改变");c.select(i);
        });
        p.prepare=[=]{
            c.follow->setChecked(false);
            c.packets->scrollTo(c.packets->model()->index(i,0),QAbstractItemView::PositionAtCenter);
        };
        p.bounds=[=]{return c.packets->visualRect(c.packets->model()->index(i,3));};
        p.requirePixels=s["row"].toInt()!=i+1;
        return p;
    };
}
