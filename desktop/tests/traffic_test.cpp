#include "policy/draft.h"
#include "hardware.h"
#include "traffic.h"
#include "protocolquery.h"
#include "bot.h"
#include <QtEndian>
using namespace uba;
namespace {
struct Feed {
    Traffic engine;
    u64 seq=0;
    int address=3;
    void send(int token,int ep,int pid,const QByteArray &bytes={},int reply=Ack){
        Packet p;
        p.seq=++seq;p.tick=p.seq*10;p.speed=2;p.pid=p.token=token;p.tokenSeq=p.seq;
        p.ep=ep;p.addr=address;
        engine.accept(p,60000000);
        if(pid>=0){
            p.seq=++seq;p.pid=pid;p.raw=QByteArray(1,'x')+bytes+QByteArray(2,'x');
            engine.accept(p,60000000);
        }
        if(reply>=0){
            p.seq=++seq;p.pid=reply;p.raw="x";engine.accept(p,60000000);
        }
    }
    void control(const char *setup,const QByteArray &data={},int status=Ack){
        send(Setup,0,Data0,QByteArray::fromHex(setup));
        if(!data.isEmpty())send(In,0,Data1,data);
        send(data.isEmpty()?In:Out,0,status==Stall?-1:Data1,{},status);
    }
    void config(bool msc=true,int status=Ack){
        auto b=QByteArray::fromHex("0902200001010080320904000002080650000705810200020007050102000200");
        if(!msc)b[14]=char(255);
        control("8006000200002000",b);control("0009010000000000",{},status);
    }
    TrafficSnapshot snapshot(){engine.checkpoint();return engine.latest();}
    void bot(){
        auto cbw=QByteArray::fromHex("555342430100000000000000000006")+QByteArray(16,0);
        send(Out,1,Data0,cbw,Nyet);
        send(In,1,Data0,QByteArray::fromHex("55534253010000000000000000"));
    }
};
}
void trafficTests(){
    using namespace uba::control;
    policy::Draft trigger;trigger.setSetup({});
    trigger.pattern=Pattern::parse("21 09 00 02 00 00 41 00");
    auto expected=QStringLiteral(R"({"pre_ms":160,"post_ms":180,"steps":[{"event":"setup","endpoint":0,"combine":"all","windows":[{"offset":0,"mask":4294967295,"value":33556769},{"offset":4,"mask":4294967295,"value":4259840}],"actions":["trigger"]}]})");
    require(CapturePolicy::fromJson(expected).registers()==CapturePolicy::fromJson(trigger.json()).registers(),"Exact EP0 registers");
    for(int mask=0;mask<256;++mask){
        trigger.pattern.enabled=mask;trigger.pattern.address=mask%129-1;
        auto copy=policy::Draft::parse(trigger.json());
        require(copy.pattern.text()==trigger.pattern.text() && copy.pattern.address==trigger.pattern.address &&
                copy.json()==trigger.json(),"Byte masks and address round trip");
    }
    trigger.pattern=Pattern::parse("A1 02 00 00 ?? 00 01 00");
    auto copy=policy::Draft::parse(trigger.json());
    require(copy.pattern.text()=="A1 02 00 00 ?? 00 01 00" && copy.pattern.matches({0xa1,2,0,99,1},17)
            && !copy.pattern.matches({0xa1,2,0,256,1},17),"Little endian byte wildcard");
    auto advanced=policy::Draft::parse(expected.replace("all","any"));
    require(advanced.source==policy::Source::Advanced &&
            policy::compile(expected,false).registers()==policy::compile(advanced.json(),false).registers(),"Preserve OR policy");
    {
        auto d=policy::Draft::parse(R"({"rules":[{"action":"keep","endpoints":[2]}]})");
        Packet data;data.pid=Data1;data.token=In;data.addr=3;data.ep=4;
        data.raw=QByteArray::fromHex("4b8006aaff990000");
        d.addData(data);
        auto encoded=policy::compile(d.json(),false);
        require(encoded.rules().size()==2 && encoded.allowsTrigger(2) && !encoded.allowsTrigger(1) &&
                encoded.rules()[1].value==0xffaa0680 && encoded.rules()[1].mask==0xffffffff,"DATA shortcut priority and prefix");
        data.raw=QByteArray::fromHex("4b0000");
        d.addData(data);
        require(policy::compile(d.json(),false).rules()[2].maxBytes==0,"Zero payload trigger");
        const auto before=d.json();
        bool rejected=false;
        try{d.setSetup({});}catch(const Failure &){rejected=true;}
        require(rejected && before==d.json(),"No implicit trigger replacement");
        data.token=Setup;rejected=false;
        try{d.addData(data);}catch(const Failure &){rejected=true;}
        require(rejected && before==d.json(),"SETUP must use the field editor");
    }
    auto layout=HidLayout::parse(QByteArray::fromHex("a1018501750395039102a4750195019103b48102c0"));
    require(layout.error.isEmpty() && layout.reports[0x201].bits==10 && layout.reports[0x201].bytes(1)==3 &&
            layout.reports[0x101].bits==9,"HID constants, rounding, Push/Pop and Report ID");
    require(!HidLayout::parse(QByteArray::fromHex("a101750895409102")).error.isEmpty(),"Incomplete collection");
    require(requestCode({0xa1,2},{0,0,3})=="HID_GET_IDLE" && requestCode({0x21,2},{0,0,3})=="REQUEST_0X02"
            && requestCode({0x21,10},{0,0,255})=="REQUEST_0X0A" && requestCode({0xa1,33},{0,0,2,2})=="CDC_GET_LINE_CODING"
            && requestCode({0x21,0},{0,0,224,1,3})=="RNDIS_SEND_ENCAPSULATED_COMMAND","Direction, recipient and class");
    Feed hid;
    hid.control("8106002200000900",QByteArray::fromHex("a101750895409102c0"));
    const auto rejectedSetup=hid.seq+1;
    hid.send(Setup,0,Data0,QByteArray::fromHex("2109000200004100"));
    hid.send(Out,0,Data1,QByteArray(64,0),Nak);
    for(int i=0;i<5000;++i)hid.send(Ping,0,-1,{},Nak);
    hid.send(Ping,0,-1,{},Stall);
    hid.address=7;hid.control("8008000000000100","x");
    hid.address=3;
    auto nextToken=hid.seq+1;
    hid.send(Setup,0,Data0,QByteArray::fromHex("2109000200004000"));
    hid.send(Out,0,Data1,QByteArray(64,0));hid.send(In,0,Data1);
    auto fault=detail(*hid.snapshot(),rejectedSetup+1);
    require(fault.pingNaks==5000 && fault.outNaks==1 && fault.attempted==64 && fault.row.confirmed==0 &&
            fault.runs.size()==4 && fault.lastStage==DataStage && fault.lastReply==Stall && fault.row.diagnosis.warning &&
            fault.row.diagnosis.sources==QVector<u64>{5} && fault.next && fault.next->first==nextToken &&
            fault.success && fault.success->confirmed==64,"NAK folding, evidence and same-device next transfer");
    for(int boundary:{1,2}){
        hid.engine.boundary(hid.seq+1,0,boundary);
        auto after=hid.seq+1;
        hid.send(Setup,0,Data0,QByteArray::fromHex("2109000200004100"));
        hid.send(Out,0,-1,{},Stall);
        auto previous=detail(*hid.snapshot(),nextToken);
        require(!previous.next && previous.interrupted && !detail(*hid.snapshot(),after).row.diagnosis.warning,
                "No next request or descriptor reuse across reset or loss");
        nextToken=after;
    }
    Feed history;
    for(int i=0;i<270;++i)history.control("8008000000000100","x");
    auto read=detail(*history.snapshot(),1);
    require(read.next && read.next->seq==11 && read.row.preview=="x","Control records survive paging");
    auto search=[](const TrafficSnapshot &s,QString text,bool fold=false){
        QVector<Observation> hits;
        query(*s,nullptr,nullptr,{text,fold},[&](const Observation &e){hits<<e;});
        return hits;
    };
    Feed polling;
    for(int i=0;i<4100;++i)polling.send(In,1,-1,{},Nak);
    polling.engine.boundary(polling.seq+1,0,1);
    polling.send(In,1,-1,{},Nak);
    polling.send(In,2,-1,{},Nak);
    polling.send(In,1,-1,{},Nak);
    polling.send(In,1,Data0,"OK");
    polling.send(In,1,-1,{},Nak);
    auto runs=search(polling.snapshot(),"transaction.reply == NAK && ep == 1",true);
    require(runs.size()==4 && runs.first().naks==4100 && runs.first().first==1 &&
            runs.first().last==8200 && runs.first().span==81980 && runs.last().naks==1,
            "Fold across disk blocks, never across loss, another endpoint or a filtered success");
    require(search(polling.snapshot(),"transaction.reply == NAK").size()==4104,"Folding is reversible");
    BrowseOptions tx;
    tx.transactions=true;
    ProtocolPages direct(polling.snapshot(),tx);
    require(direct.size()==4105 && direct.page(2047,2).last().first==4097 &&
            direct.page(direct.size(),4).isEmpty(),"Direct pages cross disk blocks");
    tx.hideNak=true;
    ProtocolPages successes(polling.snapshot(),tx);
    require(successes.size()==1 && successes.page(0,1).first().bytes==2,"Hide NAK across blocks");
    tx.hideNak=false;tx.text="NAK";
    ProtocolPages selected(polling.snapshot(),tx);
    require(selected.size()==4104 && selected.page(4095,10).size()==9 &&
            selected.page(4095,10).last().first==8210,"Sparse filter pages span partial blocks");
    Feed slow;slow.config();
    slow.send(Out,1,Data0,QByteArray::fromHex("555342430100000000000000000006")+QByteArray(16,0));
    slow.send(In,1,-1,{},Nak);
    slow.send(Setup,0,Data0,QByteArray::fromHex("0201000081000000"));
    slow.send(In,0,-1,{},Nak);
    slow.send(In,0,Data1);
    slow.send(In,1,-1,{},Nak);
    slow.send(In,1,Data0,QByteArray::fromHex("55534253010000000000000001"));
    auto slowView=slow.snapshot();
    auto commands=search(slowView,"scsi.status==FAILED && transfer.nak_count >= 2 && transfer.duration > 2us");
    require(commands.size()==1 && commands.first().naks==2 && commands.first().span==150,
            "BOT elapsed time includes EP0 wall time, but not its NAK");
    auto polls=search(slowView,"scsi.status==FAILED && transaction.reply==NAK",true);
    require(polls.size()==2 && polls.first().endpoint==129 && polls.first().naks==1,"Owner join excludes EP0");
    require(search(slowView,"control.request==CLEAR_FEATURE && transfer.nak_count==1").size()==1,
            "Control transfer timing and counts");
    iso::Report media;
    media.periods.append({12,15,200,100,3,129,"FRAME_ERROR",1234});
    media.periods.append({16,19,400,100,3,129,"FRAME_PARTIAL",60});
    media.periods.append({21,35,800,100,4,2,"AUDIO_WINDOW",48000});
    for(auto expr:{"uvc.frame.error == true","uac.sample_rate==48000 && direction==OUT"}){
        int hits=0;
        query(*slowView,&media,nullptr,{expr},[&](const Observation &){++hits;});
        require(hits==1,"Indexed media fields");
    }
    Feed ok;ok.config();ok.bot();
    auto r=ok.snapshot();
    require(r->controls==2 && r->commands==1 && r->accepted==2 && r->nyets==1,"Committed BOT");
    require(r->transactions.size()==7 && r->transactionAt(16)==5 &&
            r->transactions.at(5).owner==17 && r->transactions.at(6).owner==17 &&
            r->transferAt(17)==2 && r->transferAt(0)==-1,"CBW token and CSW link to same command");
    ok.engine.boundary(30,0,1);ok.bot();
    require(ok.snapshot()->commands==1 && ok.snapshot()->gaps==1,"No class across gap");
    require(!r->gaps && r->accepted==2,"Immutable snapshot");
    Feed split;
    auto config=QByteArray::fromHex("0902200001010080320904000002080650000705810200020007050102000200");
    split.send(Setup,0,Data0,QByteArray::fromHex("8006000200002000"));
    split.send(In,0,Data1,config.left(16));
    split.send(In,2,-1,{},Nak);
    split.send(In,0,Data0,config.mid(16));
    split.send(Out,0,Data1,{});
    r=split.snapshot();
    require(r->transactionAt(10)==3 && r->transactions.at(2).owner==0 &&
            r->transactions.at(3).owner==1 && r->transactions.at(4).owner==1 &&
            r->transferAt(1)==0 && r->events.at(0).last==14,"Interleaved transfers keep their own transactions");
    require(r->devices.size()==1 && r->devices.at(0).reads.first().packet(18)==10,
            "Second packet of configuration descriptor");
    auto configNode=r->devices.at(0).tree().children.first();
    require(configNode.children.size()>1 && configNode.children.last().label=="GET_DESCRIPTOR" &&
            configNode.children.at(configNode.children.size()-2).children.last().seq==10,
            "Endpoint source follows data packet");
    split.engine.boundary(split.seq+1,150,2);
    split.config();
    auto again=split.snapshot();
    require(again->history.size()==1 && again->history.at(0).first==1 &&
            again->devices.size()==1 && again->devices.first().first==15 &&
            r->history.size()==0,"Reset separates enumeration generations");
    Feed sliced;
    sliced.send(Setup,0,Data0,QByteArray::fromHex("8006000200002000"));
    Packet clipped;clipped.seq=++sliced.seq;clipped.addr=3;clipped.ep=0;clipped.pid=clipped.token=In;
    clipped.tokenSeq=clipped.seq;sliced.engine.accept(clipped,60000000);
    clipped.seq=++sliced.seq;clipped.pid=Data1;clipped.raw=QByteArray(15,'x');clipped.original=35;
    sliced.engine.accept(clipped,60000000);
    clipped.seq=++sliced.seq;clipped.pid=Ack;clipped.original=0;sliced.engine.accept(clipped,60000000);
    sliced.send(Out,0,Data1,{});
    require(!sliced.snapshot()->controls && sliced.snapshot()->devices.isEmpty(),"No descriptors from omitted bytes");
    Feed denied;denied.config(true,Stall);denied.bot();
    require(denied.snapshot()->commands==0 && denied.snapshot()->controls==1,"Rejected SET_CONFIGURATION");
    Feed write;write.config();
    write.send(Out,1,Data0,QByteArray::fromHex("55534243010000000300000000000a2a")+QByteArray(15,0));
    write.send(Out,1,Data1,"abc");
    write.send(In,1,Data0,QByteArray::fromHex("55534253010000000300000001"));
    write.send(Out,1,Data0,QByteArray::fromHex("55534243020000001200000080000603")+QByteArray(15,0));
    write.send(In,1,Data1,QByteArray::fromHex("700007000000000a00000000270000000000"));
    write.send(In,1,Data0,QByteArray::fromHex("55534253020000000000000000"));
    r=write.snapshot();
    require(r->commands==2 && r->failedCommands==1 && r->events.at(2).endpoint==1 &&
            r->events.at(2).summary.contains("07/27/00") && r->events.at(3).endpoint==129,
            "BOT data endpoint and same-LUN sense correlation");
    Feed fake;fake.config(false);fake.bot();
    require(fake.snapshot()->commands==0,"No BOT signature on vendor interface");
    Feed reset;reset.config();reset.engine.boundary(reset.seq+1,160,2);reset.bot();
    require(!reset.snapshot()->commands,"Address reuse after reset");
    for(int position=0;position<3;++position){
        Feed capture;
        auto marker=[&](int at){
            if(at==position)capture.engine.busInterval({BusInterval::Reset,BusInterval::Candidate,1,8,4});
        };
        marker(0);capture.config();marker(1);capture.bot();marker(2);
        auto snap=capture.snapshot();
        require(snap->commands==1 && snap->bus.size()==1 && !snap->history.size(),
                "BUS metadata delivery order must not reset the device");
    }
    Feed late;
    for(int i=0;i<4;++i)late.send(In,1,-1,{},Nak);
    auto prior=late.snapshot();
    late.engine.busInterval({BusInterval::Suspend,0,35,45,40});
    auto groups=search(late.snapshot(),"transaction.reply==NAK",true);
    require(groups.size()==2 && groups.first().naks==2 && groups.last().naks==2 &&
            search(prior,"transaction.reply==NAK",true).size()==1,"Fold uses BUS ticks even on late delivery");
    const auto lanes=timeWindow(*late.snapshot(),nullptr,0,80,12);
    const auto pollLane=lanes.constFind(1000+3*256+129);
    require(pollLane!=lanes.cend() && pollLane->marks.size()==2 &&
            pollLane->marks.first().row.naks==2 && pollLane->marks.last().row.naks==2 &&
            lanes.first().marks.first().row.tick==35,"Plot and fold share timestamp boundaries");
    Feed bulk;bulk.config(false);
    bulk.send(In,1,Data0,QByteArray(512,'x'));
    bulk.send(In,1,-1,{},Nak);
    bulk.engine.finish();
    const auto partial=search(bulk.snapshot(),"transfer.nak_count>=1");
    require(partial.size()==1 && partial.first().first==16 && partial.first().last==20 &&
            partial.first().span==30 && partial.first().bytes==512,"Partial bulk includes last observed NAK");
    auto joined=search(bulk.snapshot(),"transfer.nak_count>=1 && transaction.reply==NAK");
    require(joined.size()==1 && joined.first().owner==16,"Incomplete bulk owner join");
    tx.text.clear();tx.bounds={16,20,16};
    ProtocolPages linked(bulk.snapshot(),tx);
    require(linked.size()==2 && linked.page(0,2).last().first==joined.first().first,
            "List and typed query agree on the trailing NAK");
    tx.bounds.last=18;
    require(ProtocolPages(bulk.snapshot(),tx).size()==1,"Respect row bounds inside an index block");
    Feed halted;halted.config(false);halted.send(In,1,Data0,QByteArray(512,'x'));
    halted.send(In,1,-1,{},Stall);
    require(search(halted.snapshot(),"transfer.bytes==512 && transaction.reply==STALL").size()==1,
            "HALT is part of the interrupted bulk transfer");
    Feed cleared;cleared.config(false);cleared.send(In,1,Data0,QByteArray(512,'x'));
    cleared.send(In,1,-1,{},Nak);cleared.control("0201000081000000");
    require(search(cleared.snapshot(),"transfer.bytes==512 && transaction.reply==NAK").size()==1,
            "Clear halt seals the previous bulk transfer");
    Feed rejected;
    rejected.send(Setup,0,Data0,QByteArray::fromHex("8006000100001200"));
    rejected.send(In,0,-1,{},Stall);
    const auto stalled=search(rejected.snapshot(),"control.request==GET_DESCRIPTOR");
    require(stalled.size()==1 && stalled.first().result=="STALL" && stalled.first().last==5 &&
            rejected.snapshot()->transferAt(1)>=0 && !rejected.snapshot()->controls,
            "Rejected control remains searchable without committing it");
    require(search(rejected.snapshot(),"control.status==STALL && transaction.reply==STALL").size()==1,
            "STALL links back to failed control");
    BrowseOptions failures;
    failures.category=Category::Problems;
    const auto failed=ProtocolPages(rejected.snapshot(),failures).page(0,2);
    const auto plot=timeWindow(*rejected.snapshot(),nullptr,0,100,80);
    require(failed.size()==1 && failed.first().kind==EventKind::Control &&
            plot.contains(1) && plot[1].marks.first().rank==5 && plot[1].marks.first().row.owner==1,
            "Failed requests appear in both problem list and control timeline");
    Feed noData;
    noData.send(Setup,0,Data0,QByteArray::fromHex("8006000100001200"));
    noData.send(Out,0,Data1);
    require(!noData.snapshot()->controls && noData.snapshot()->failedControls==1,
            "Missing control IN data stage cannot commit a request");
    Feed disrupted;
    for(int i=0;i<4;++i){
        disrupted.send(Setup,0,Data0,QByteArray::fromHex("0009010000000000"));
        if(i==1)disrupted.engine.boundary(disrupted.seq+1,0,1);
        if(i==2)disrupted.engine.boundary(disrupted.seq+1,0,2);
    }
    disrupted.engine.finish();
    require(search(disrupted.snapshot(),"control.status==INTERRUPTED").size()==2 &&
            search(disrupted.snapshot(),"control.status==GAP").size()==1 &&
            search(disrupted.snapshot(),"control.status==INCOMPLETE").size()==1 &&
            !disrupted.snapshot()->controls,"Superseded, missing, reset and unfinished requests");
    require(search(denied.snapshot(),"control.request==SET_CONFIGURATION && control.status==STALL").size()==1 &&
            !denied.snapshot()->commands,"Failed SET_CONFIGURATION leaves endpoints unbound");
    Feed toggle;toggle.config(false);
    toggle.send(In,1,-1,{},Nak);
    toggle.send(Out,1,Data0,"abc",-1);
    toggle.send(Out,1,Data0,"abc",Ack);
    toggle.send(Out,1,Data0,"abc",Ack);
    toggle.send(Out,1,Data1,"next",Nyet);
    toggle.send(Ping,1,-1,{},Ack);
    r=toggle.snapshot();
    require(r->accepted==2 && r->bytes==7 && r->naks==1 && r->duplicates==1 &&
            r->retries==1 && r->unresolved==1,"Retries, toggle and PING");
    toggle.control("0201000001000000");
    toggle.send(Out,1,Data0,"x");
    require(toggle.snapshot()->accepted==3,"Clear halt resets toggle");
    Feed iso;
    iso.control("8006000200001900",QByteArray::fromHex("09021900010100803209040000010e02000007058101000101"));
    iso.control("0009010000000000");
    iso.send(In,1,Data0,"abc",-1);iso.engine.finish();
    require(iso.snapshot()->iso==1 && !iso.snapshot()->unresolved,"ISO needs no ACK");
    Feed bad;
    for(int i=0;i<5100;i++){Packet p;p.rx=true;p.seq=i+1;bad.engine.accept(p,60000000);}
    r=bad.snapshot();
    require(r->errors==5100 && r->events.size()==5100 && r->events.at(0).first==1 &&
            r->events.at(4096).first==4097 && r->events.at(5099).first==5100,"Full paged history");
    bad.engine.failed();require(!bad.engine.latest(),"Discard failed snapshot");
    RowIndex<Observation,2> rows;
    rows.append({1,2,0,0,0,EventKind::Data,"first",1});
    rows.append({3,4,0,0,0,EventKind::Data,"last",3});
    const auto before=rows;
    rows.amend(0,[](Observation &e){e.summary="updated";});
    require(before.at(0).summary=="first" && rows.at(0).summary=="updated",
            "Amending a stored block leaves published snapshots intact");
}
