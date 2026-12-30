#pragma once
#include "traffic.h"
#include "control/panel.h"
#include "timeplot.h"
#include <QtWidgets>
#include <functional>
#include <optional>

class TrafficView final : public QWidget {
    static constexpr int PageSize=256;
    uba::TrafficSnapshot report;
    uba::iso::Snapshot media;
    std::shared_ptr<const uba::Session> archive;
    TimePlot *plot=new TimePlot;
    QWidget *chart=new QWidget;
    QLabel *cursor=new QLabel;
    QTimer debounce;
    using Results=uba::RowIndex<uba::Observation,PageSize>;
    std::shared_ptr<Results> results;
    std::shared_ptr<std::atomic_bool> cancelled;
    QToolButton *saved=new QToolButton;
    QPushButton *star=new QPushButton("☆");
    QCompleter *complete=new QCompleter;
    QStringList recent;
    void beginQuery();
    void stopQuery();
    void updateMenu();
    void syncChart();
    void applyQuery(const QString &);
    void context(QPoint);
    QLabel *counts=new QLabel,*quality=new QLabel,*total=new QLabel,*focus=new QLabel;
    QComboBox *category=new QComboBox;
    QTreeWidget *tree=new QTreeWidget;
    QTableWidget *grid=new QTableWidget;
    QPushButton *prev=new QPushButton("上一页"),*next=new QPushButton("下一页");
    QVector<uba::Observation> shown;
    std::shared_ptr<const uba::ProtocolPages> pages;
    uba::BrowseOptions browseOptions()const;
    std::optional<uba::Observation> parentRow;
    struct Origin {
        int mode,page,row;
        QString text;
        std::optional<uba::Observation> parent;
    };
    std::optional<Origin> origin;
    qint64 returnRow=-1;
    bool ready=false;
    int mode() const{return view->currentIndex();}
    int pageSize() const{return mode()==2?1:PageSize;}
    void restart();
    void render(int target=-1);
    void turn(int n);
    void buttons();
    void failure(const QString &);
    void describe(uba::u64 index);
    void navigate(int tab,uba::u64 index);
    void follow();
    void showEvent(QShowEvent *e) override{
        QWidget::showEvent(e);
        if(!ready || (!pages && !results))restart();
    }
    void hideEvent(QHideEvent *e) override{stopQuery();QWidget::hideEvent(e);}
public:
    QLineEdit *search=new QLineEdit;
    QCheckBox *omitNak=new QCheckBox("隐藏 NAK 事务");
    QCheckBox *fold=new QCheckBox("折叠 NAK");
    QPushButton *timing=new QPushButton("时序图"),*fit=new QPushButton("全程"),*zoom=new QPushButton("聚焦所选");
    QPushButton *jump=new QPushButton("定位首包"),*end=new QPushButton("定位末包");
    QPushButton *related=new QPushButton("关联事务"),*all=new QPushButton("解除关联");
    QComboBox *view=new QComboBox;
    QSpinBox *page=new QSpinBox;
    std::function<void(uba::u64)> locate;
    TrafficView();
    ~TrafficView()override{stopQuery();}
    void display(uba::TrafficSnapshot snapshot,bool done,uba::iso::Snapshot streams={},
                 std::shared_ptr<const uba::Session> session={});
    scopeui::ControlPanel *panel=new scopeui::ControlPanel;
    void selectControl(uba::u64 packet);
    void fromPacket(uba::u64 seq);
    bool searching()const{return debounce.isActive() || bool(cancelled) || plot->loading();}
    uba::u64 plotSpan()const{return plot->span();}
    int relatedMode() const;
    QTableWidget *table()const{return grid;}
    uba::u64 selected(bool last=false) const;
};
