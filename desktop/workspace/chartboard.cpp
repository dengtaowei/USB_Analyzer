#include "chartboard.h"
#include "plot.h"
#include "reader.h"

namespace scopeui {
namespace {
using Json=QJsonObject;
using Array=QJsonArray;
QLabel *plain(QString text){
    auto label=new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setText(text);
    label->setToolTip("<p>"+text.toHtmlEscaped()+"</p>");
    label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    return label;
}
QString alignment(QString s){
    if(s=="first_success")return "各自首个成功事务";
    if(s=="first_transaction")return "各自首个事务";
    return s;
}
const QString help="悬停读数   ·   左键框选缩放   ·   右键拖动平移   ·   单击样本查看报文";
}
ChartBoard::ChartBoard(){
    auto layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(scroll,1);
    layout->addWidget(readout);layout->addWidget(matches);
    readout->setTextFormat(Qt::PlainText);
    readout->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    matches->setFixedHeight(94);
    auto open=[this](QListWidgetItem *item){locate(item->data(Qt::UserRole).toJsonObject());};
    connect(matches,&QListWidget::itemClicked,this,open);
    connect(matches,&QListWidget::itemActivated,this,open);
}
void ChartBoard::inspect(QString text,Array refs,bool pick){
    if(pick){
        selection=text;
        matches->clear();
        matches->setVisible(refs.size()>1);
        if(refs.isEmpty())selection+="    ·    无关联报文";
        if(refs.size()>1){
            selection+=QString("    ·    %1 条匹配").arg(refs.size());
            for(auto v:refs){
                auto ref=v.toObject();
                auto label=ref["archive_id"].toString().left(8)+"    #"+QString::number(qint64(ref["seq"].toDouble()));
                if(ref["last"]!=ref["seq"])label+=" – #"+QString::number(qint64(ref["last"].toDouble()));
                auto item=new QListWidgetItem("查看原始报文    ·    "+label,matches);
                item->setData(Qt::UserRole,ref);
                item->setToolTip(ref["archive_id"].toString());
            }
        }
        if(refs.size()==1)locate(refs.first().toObject());
    }
    readout->setText(pick || text.isEmpty()?(selection.isEmpty()?help:selection):text);
}
QWidget *ChartBoard::card(Json chart){
    auto frame=new QFrame;
    frame->setObjectName("chartCard");
    frame->setStyleSheet("QFrame#chartCard{background:white;border:1px solid #d4e1ef;border-radius:7px;}");
    auto layout=new QVBoxLayout(frame);
    layout->setSpacing(5);layout->setContentsMargins(13,10,13,10);
    const auto spec=chart["spec"].toObject();
    auto header=new QHBoxLayout;
    auto title=plain(spec["title"].toString());
    title->setStyleSheet("font-size:16px;font-weight:bold;color:#132e49");
    header->addWidget(title,1);
    auto reset=new QPushButton("复位");
    header->addWidget(reset);layout->addLayout(header);
    auto plot=new Plot(chart);
    plots.append(plot);
    plot->setProperty("version",chart["version"].toInt());
    plot->inspect=[this](QString text,Array refs,bool pick){inspect(text,refs,pick);};
    connect(reset,&QPushButton::clicked,plot,&Plot::reset);
    QStringList tags,methods,warnings;
    auto align=alignment(spec["x_axis"].toObject()["alignment"].toString());
    if(!align.isEmpty())tags<<"零点  "+align;
    if(spec.contains("experiment"))tags<<"实验标签  "+spec["experiment"].toString();
    if(!tags.isEmpty())layout->addWidget(plain(tags.join("    ·    ")));
    auto legend=new QGridLayout;
    int i=0;
    for(auto v:chart["series"].toArray()){
        auto s=v.toObject();
        QString name=s["name"].toString();
        bool ai=s["source"]=="ai";
        auto box=new QCheckBox;
        box->setStyleSheet("QCheckBox {color:"+QColor(s["color"].toString()).name()+";font-weight:bold;}");
        box->setText((ai?"AI 计算   ":"引擎统计   ")+name.replace("&","&&"));
        box->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        box->setChecked(true);
        if(ai)methods<<s["name"].toString()+"  "+s["method"].toString();
        box->setToolTip((s["name"].toString()+"    "+(ai?s["method"]:s["task_id"]).toString()).toHtmlEscaped());
        connect(box,&QCheckBox::toggled,plot,[plot,i](bool show){plot->showSeries(i,show);});
        legend->addWidget(box,i/2,i%2);++i;
    }
    layout->addLayout(legend);layout->addWidget(plot,1);
    if(!methods.isEmpty())layout->addWidget(plain("计算方法    "+methods.join("    ·    ")));
    if(spec.contains("hypothesis"))layout->addWidget(plain("推测    "+spec["hypothesis"].toString()));
    for(auto v:chart["warnings"].toArray())warnings<<v.toString();
    if(!warnings.isEmpty()){
        auto label=plain("注意    "+warnings.join("    ·    "));
        label->setWordWrap(true);
        label->setStyleSheet("color:#a54b18;");
        layout->addWidget(label);
    }
    return frame;
}
void ChartBoard::load(const ChartView &view){
    ids={};
    for(const auto &chart:view.charts)ids.append(chart["chart_id"]);
    compare=view.columns;
    cards.clear();plots.clear();columns=0;
    selection.clear();matches->clear();matches->hide();
    readout->setText(ids.isEmpty()?"所选会话暂无已保存图表":help);
    auto content=new QWidget;
    grid=new QGridLayout(content);
    grid->setContentsMargins(0,0,0,0);grid->setSpacing(10);
    for(const auto &chart:view.charts)cards.append(card(chart));
    scroll->setWidget(content);
    arrange();
}
void ChartBoard::resizeEvent(QResizeEvent *e){QWidget::resizeEvent(e);arrange();}
void ChartBoard::arrange(){
    const int count=compare && width()>=1200 && cards.size()>1?2:1;
    if(count==columns || !grid)return;
    columns=count;
    for(auto card:cards)grid->removeWidget(card);
    for(int i=0;i<cards.size();++i)grid->addWidget(cards[i],i/count,i%count);
}
Json ChartBoard::state()const{
    auto center=[this](QWidget *w,QPoint point){
        auto pos=w->mapTo(window(),point);
        return Array{pos.x(),pos.y()};
    };
    Array rows,items;
    for(int i=0;i<matches->count() && i<8;++i)
        items.append(center(matches->viewport(),matches->visualItemRect(matches->item(i)).center()));
    for(int i=0;i<plots.size();++i){
        auto j=plots.at(i)->state();
        j["chart_id"]=ids.at(i);j["version"]=plots.at(i)->property("version").toInt();
        Array legend;
        for(auto box:cards.at(i)->findChildren<QCheckBox*>())
            legend.append(center(box,QPoint(7,box->height()/2)));
        j["legend"]=legend;
        auto reset=cards.at(i)->findChild<QPushButton*>();
        j["reset"]=center(reset,reset->rect().center());
        rows.append(j);
    }
    return {{"aiPlots",rows},{"aiColumns",columns},{"aiChartReading",readout->text()},
            {"aiMatches",matches->count()},{"aiMatchPositions",items}};
}
}
