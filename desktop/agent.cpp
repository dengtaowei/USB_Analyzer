#include "agent.h"
#include "agent/marker.h"
#include <QApplication>
#include <QTimer>
#include <QJsonArray>

namespace review {
Agent::Agent(QWidget *owner):QObject(owner),window(owner),highlight(new Marker(owner)){
    server.received=[this](Endpoint::Id id,const QJsonObject &request){process(id,request);};
    server.cancelled=[this](Endpoint::Id id){
        if(current && current->id==id) {
            cancel();
            announce("客户端已断开，未执行的动作已取消");
        }
    };
}
bool Agent::start(){
    serial=0;
    return journal.open() && server.listen();
}
void Agent::cancel(){
    current.reset();
    highlight->hide();
}
void Agent::disable(){
    cancel();
    server.close();
}
QJsonObject Agent::info() const{
    auto state=status();
    if(inspect)inspect(state);
    state["animating"]=bool(current);
    state["protocol"]=2;
    state["reviewDir"]=journal.path();
    state["steps"]=serial;
    return state;
}
QString Agent::obstruction() const{
    if(!window->isVisible() || window->isMinimized())return "请保持联调窗口可见";
    if(QApplication::activeModalWidget() || QApplication::activePopupWidget())return "请先处理当前对话框";
    return {};
}
void Agent::validate(const QJsonObject &state) const{
    const auto &step=*current;
    auto errors=mismatches(state,step.request["guard"].toObject());
    check(errors.isEmpty(),"前置状态已变化 "+errors.join("，"));
    auto *w=controls.value(step.plan.target).data();
    check(w && w->isEnabled() && w->isVisible(),"目标控件当前不可操作");
}
void Agent::process(Endpoint::Id id,const QJsonObject &req){
    const QString op=req["op"].toString();
    auto result=info();
    if(op=="status" || op=="snapshot" || op=="observe"){
        if(op!="status"){
            auto obs=observe(window,controls,result);
            result["png"]=QString::fromLatin1(obs.png().toBase64());
            result["controls"]=obs.controls;
            result["commands"]=QJsonArray::fromStringList(commands.keys()+arrayCommands.keys());
        }
        server.reply(id,result);return;
    }
    const bool known=commands.contains(op) || arrayCommands.contains(op);
    if(current || !obstruction().isEmpty() || !known){
        result["error"]=current?"另一操作正在执行":!known?"不支持的操作":obstruction();
        server.reply(id,result);return;
    }
    current=std::make_unique<Step>();
    auto &step=*current;
    step.clock.start();
    step.id=id;step.request=req;
    step.name=QString("%1").arg(++serial,4,10,QChar('0'));
    step.before=observe(window,controls,status());
    try{
        const auto value=req["value"];
        if(arrayCommands.contains(op)){
            check(value.isArray(),op+" 的 value 应为 JSON 数组");
            step.plan=arrayCommands[op](value.toArray(),step.before.state);
        }else{
            check(!value.isArray(),op+" 的 value 应为字符串");
            step.plan=commands[op](value.toString(),step.before.state);
        }
        auto &plan=step.plan;
        validate(step.before.state);
        auto ctrl=step.before.controls[plan.target].toObject();
        check(ctrl["hit"].toBool() && !ctrl["clipped"].toBool(),"目标控件中心不可见");
        if(plan.prepare)plan.prepare();
        announce("#"+step.name+"   "+plan.label);
        static_cast<Marker*>(highlight)->point(controls[plan.target],plan.bounds?plan.bounds():QRect());
        later(400,[this]{
            validate(status());
            auto &p=current->plan;
            if(p.editor) {
                check(p.editor->text()==current->before.controls[p.target].toObject()["text"].toString(),
                      "输入框已被手动修改");
                p.editor->clear();type(0);
            } else {
                check(bool(p.apply),"缺少执行函数");
                p.apply();
                later(45,[this]{settle();});
            }
        });
    }catch(const QString &e){finish(e);}
}
void Agent::later(int ms,std::function<void()> task){
    auto id=current->id;
    QTimer::singleShot(ms,this,[this,id,task]{
        if(!current || current->id!=id)return;
        if(!obstruction().isEmpty()){finish(obstruction());return;}
        try{task();}catch(const QString &e){finish(e);}
    });
}
void Agent::type(int n){
    const auto &plan=current->plan;
    auto *edit=plan.editor.data();
    check(edit && edit->text()==plan.input.left(n),"输入框已被手动修改");
    if(n==plan.input.size()){settle();return;}
    int end=qMin(n+qMax(1,plan.input.size()/64),plan.input.size());
    edit->setText(plan.input.left(end));
    later(50,[this,end]{type(end);});
}
void Agent::settle(){
    auto &step=*current;
    const auto elapsed=int(step.clock.elapsed());
    auto state=status();
    bool ready=!step.plan.settled || step.plan.settled(state);
    if(ready){
        if(step.settledAt<0)step.settledAt=elapsed;
        // Allow the GUI event loop to present the settled state. Never use a
        // fixed delay as proof that I/O, loading or debounced filtering ended.
        if(elapsed-step.settledAt>=125 && elapsed>=720){finish();return;}
    }else step.settledAt=-1;
    if(elapsed>step.plan.timeoutMs){finish("等待界面完成超时，请先读取当前状态");return;}
    later(50,[this]{settle();});
}
void Agent::finish(QString error){
    auto step=std::move(current);
    highlight->hide();
    auto &plan=step->plan;
    const auto &request=step->request;
    const QString op=request["op"].toString(),label=plan.label.isEmpty()?op:plan.label;
    auto after=observe(window,controls,status());
    auto extra=request["expect"].toObject();
    for(auto it=plan.defaults.constBegin();it!=plan.defaults.constEnd();++it){
        if(plan.expected.contains(it.key()))continue;
        const auto custom=extra.value(it.key());
        plan.expected.insert(it.key(),custom.type()==it.value().type()?extra.take(it.key()):it.value());
    }
    QStringList failures;
    if(!error.isEmpty())failures<<error;
    else {
        failures+=mismatches(after.state,plan.expected);
        failures+=mismatches(after.state,extra);
    }
    auto visibleTarget=plan.resultTarget.isEmpty() || !error.isEmpty()?plan.target:plan.resultTarget;
    auto visual=compare(step->before,after,visibleTarget,plan.requirePixels && error.isEmpty(),failures);
    const auto first=step->before.png(),last=after.png();
    QJsonObject trace{{"id",step->name},{"op",op},{"label",label},{"ms",int(step->clock.elapsed())},
        {"before",step->before.state},{"after",after.state},{"visual",visual},
        {"expected",plan.expected},{"guard",request["guard"].toObject()},{"expect",request["expect"].toObject()},
        {"passed",failures.isEmpty()},{"failures",QJsonArray::fromStringList(failures)}};
    auto disk=trace;
    disk["controlsBefore"]=step->before.controls;
    disk["controlsAfter"]=after.controls;
    if(!journal.append(disk,first,last)){
        failures<<"联调记录保存失败";
        trace["passed"]=false;
        trace["failures"]=QJsonArray::fromStringList(failures);
    }
    announce("#"+step->name+"   "+label+(failures.isEmpty()?QString("    ✓ 已验证"):"    × "+failures.first()));
    auto result=info();
    result["checked"]=failures.isEmpty();
    result["review"]=trace;
    if(!failures.isEmpty())result["error"]=failures.join("，");
    if(request["frames"].toBool()){
        result["controls"]=after.controls;
        result["beforePng"]=QString::fromLatin1(first.toBase64());
        result["afterPng"]=QString::fromLatin1(last.toBase64());
    }
    server.reply(step->id,result);
}
}
