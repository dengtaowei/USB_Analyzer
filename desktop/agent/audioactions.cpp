#include "audioactions.h"
#include "../agent.h"

namespace review {
using namespace uba;
using namespace uba::iso;
using scopeui::AudioAction;

AudioAction audioAction(const QString &name,const QString &value,const QJsonObject &s,QJsonObject &expected){
    using Type=AudioAction::Type;
    using Target=AudioAction::Target;
    AudioAction action{};
    const auto fields=value.split(':');
    auto integer=[](const QString &text){
        bool ok=false;
        int n=text.toInt(&ok);
        check(ok,"请输入整数");
        return n;
    };
    if(name=="audioRange" || name=="audioViewport"){
        action.type=name=="audioRange"?Type::Select:Type::Viewport;
        const auto frames=u64(s["audio"].toObject()["frames"].toDouble());
        const auto input=action.type==Type::Viewport && value=="selection"?s["audioRange"].toString():value;
        try{action.range=FrameRange::parse(input,frames);}
        catch(const Failure &e){throw e.text;}
        expected[name]=action.range.text();
    }else if(name=="audioChannel" || name=="audioGain"){
        action.type=name=="audioChannel"?Type::Channel:Type::Gain;
        action.value=action.type==Type::Channel && value=="all"?0:integer(value);
        expected[name]=action.value;
    }else if(name=="audioOrigin"){
        check(value=="first" || value=="capture","时间基准应为 capture 或 first");
        action.type=Type::Origin;action.value=value=="first";
        expected[name]=value;
    }else if(name=="audioLow"){
        check(fields.size()==2,"使用 dBFS:持续毫秒数");
        action.type=Type::Low;action.value=integer(fields[0]);action.duration=integer(fields[1]);
        expected[name]=QString("%1:%2").arg(action.value).arg(action.duration);
    }else if(name=="audioLoop" || name=="audioScale"){
        check(value=="on" || value=="off","需要 on 或 off");
        action.type=name=="audioLoop"?Type::Loop:Type::Scale;
        action.value=value=="on";
        expected[name]=bool(action.value);
    }else if(name=="audioPlay"){
        check(value=="play" || value=="pause" || value=="stop","需要 play、pause 或 stop");
        action.type=value=="play"?Type::Play:value=="pause"?Type::Pause:Type::Stop;
        if(value!="play")expected[name]=value; // short selections can already have finished
    }else if(name=="audioLocate"){
        static const QMap<QString,Target> targets{{"data",Target::Data},{"token",Target::Token},
            {"sof",Target::Sof},{"packet",Target::Packet},{"control",Target::Control}};
        check(targets.contains(fields.first()),"请选择 data、token、sof、packet 或 control");
        action.type=Type::Locate;action.target=targets.value(fields.first());
        if(fields.size()!=1 || action.target==Target::Control || action.target==Target::Packet){
            bool ok=false;
            action.offset=fields.value(1).toULongLong(&ok);
            check(fields.size()==2 && ok && !value.contains('-'),"请输入采样帧或包号");
        }
    }else{
        check(name=="exportWav" || name=="exportGainWav" || name=="exportFilledWav","未知音频操作");
        action.type=Type::Export;action.path=value;
        action.mode=name=="exportGainWav"?AudioAction::Export::Gain:
                    name=="exportFilledWav"?AudioAction::Export::Filled:AudioAction::Export::Original;
    }
    return action;
}
}
