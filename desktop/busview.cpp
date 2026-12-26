#include "busview.h"
#include <QtWidgets>
#include <algorithm>

using namespace uba;
BusView::BusView(QWidget *parent):QWidget(parent) {
    auto layout=new QVBoxLayout(this);
    summary=new QLabel;
    layout->addWidget(summary);
    table=new QTableWidget(0,7);
    table->setHorizontalHeaderLabels({"总线事件","起点 ms","终点 ms","持续 ms","持续 ticks","判定 ms","观测说明"});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAlternatingRowColors(true);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(table,1);
    auto note=new QLabel("按起点排列最近 512 条记录。挂起时长包含前 3 ms 空闲，恢复时长取连续 K。"
                         "长 SE0 也可能是断开。高速探测期间无法接收高速包，盲区与其他事件可重叠。");
    note->setWordWrap(true);
    layout->addWidget(note);
}
void BusView::display(const Stats &s){
    if(shown==s.busTotal && pending==s.pendingBus.last && run==s.run)return;
    shown=s.busTotal;pending=s.pendingBus.last;run=s.run;
    const auto &c=s.busCounts;
    auto ms=[&](u64 t){return s.hz?QString::number(1000.*t/s.hz,'f',6):QString("—");};
    summary->setText(!shown && !pending ? QString("暂无总线事件记录。需使用支持 BUS1 的 PL 与 PS 采集。") :
        QString("%1     Reset 候选  %2      Suspend  %3      Resume  %4      高速盲区  %5 次 · %6 ms")
        .arg(s.linkSpeed==1?"FS":"HS").arg(c[1]).arg(c[2]).arg(c[3]).arg(c[4]).arg(ms(s.blindTicks)));
    QVector<BusInterval> rows=s.intervals;
    if(s.pendingBus.kind)rows.append(s.pendingBus);
    std::stable_sort(rows.begin(),rows.end(),[](const BusInterval &a,const BusInterval &b){return a.first<b.first;});
    table->setRowCount(rows.size());
    const QStringList names{"","Reset ?","Suspend","Resume","HS 盲区"};
    int index=0;
    for(auto &r:rows){
        const bool open=r.flags&BusInterval::Open;
        QStringList notes;
        if(open)notes<<"等待结束";
        if(r.flags&BusInterval::Cut)notes<<"采集结束时仍在持续";
        if(r.flags&BusInterval::Left)notes<<"采集开始前状态未知";
        if(r.kind==BusInterval::Blind)notes<<"切换至 FS 观察线态";
        else if(r.kind==BusInterval::Reset)
            notes<<(r.flags&BusInterval::Estimate?"估计至首个后续包或采集结束":"连续 SE0，可能断开");
        else {
            if(r.flags&BusInterval::Estimate)notes<<"高速回退观测";
            if(r.flags&BusInterval::Candidate)notes<<"候选";
            if(notes.isEmpty())notes<<(r.kind==BusInterval::Resume?"持续 K":"连续 J 空闲");
        }
        if(!open && !(r.flags&(BusInterval::Cut|BusInterval::Estimate)) &&
           r.kind==BusInterval::Reset && (r.last-r.first)*100<s.hz)notes<<"短于 10 ms";
        auto duration=r.last-r.first;
        QStringList cells{names[r.kind],ms(r.first),open?"—":ms(r.last),open?"—":ms(duration),
            open?"—":QString::number(duration),r.kind==BusInterval::Blind?"—":ms(open?r.last:r.qualified),notes.join(" · ")};
        for(int i=0;i<cells.size();i++){
            auto cell=new QTableWidgetItem(cells[i]);
            if(i>=1 && i<=5)cell->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
            if(!i)cell->setForeground(QColor(r.kind==BusInterval::Blind || r.flags&BusInterval::Candidate?"#aa5200":"#087c74"));
            cell->setToolTip(QString("起点 %1 ticks   终点 %2").arg(r.first).arg(open?"—":QString::number(r.last)));
            table->setItem(index,i,cell);
        }
        ++index;
    }
}
