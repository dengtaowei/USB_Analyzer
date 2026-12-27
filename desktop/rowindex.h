#pragma once
#include "protocol.h"
#include <QDataStream>
#include <QFile>
#include <QTemporaryDir>
#include <memory>
#include <algorithm>

namespace uba {
// Descriptor history has no time range.
template<class T> auto rowTime(const T &r,int)->decltype(r.tick){return r.tick;}
template<class T> u64 rowTime(const T &,long){return UINT64_MAX;}
template<class T> auto rowEnd(const T &r,int)->decltype(r.tick){return r.tick+r.span;}
template<class T> u64 rowEnd(const T &,long){return 0;}
// Append-only scratch file. Completed blocks never change underneath live
// snapshots. Readers open independent file handles and see committed offsets.
class IndexFile {
    QTemporaryDir folder;
    QString path;
public:
    IndexFile():path(folder.filePath("rows")){
        require(folder.isValid(),"无法创建临时协议索引");
    }
    qint64 write(const QByteArray &raw){
        QFile file(path);
        require(file.open(QIODevice::WriteOnly|QIODevice::Append),"无法打开协议索引");
        const auto pos=file.size();
        require(file.write(raw)==raw.size() && file.flush(),"协议索引写入失败，请检查临时盘空间");
        return pos;
    }
    QByteArray read(qint64 pos,int size) const{
        QFile file(path);
        require(file.open(QIODevice::ReadOnly) && file.seek(pos),"无法读取临时协议索引");
        auto bytes=file.read(size);
        require(bytes.size()==size,"协议索引不完整");
        return bytes;
    }
};

template<class T,int N=2048> class RowIndex {
    struct Block { qint64 offset; int length; u64 low,high,begin,end; };
    std::shared_ptr<IndexFile> file;
    QVector<Block> directory;
    QVector<T> tail;
    Block store(const QVector<T> &rows){
        if(!file)file=std::make_shared<IndexFile>();
        QByteArray bytes;
        bytes.reserve(N*48);
        QDataStream stream(&bytes,QIODevice::WriteOnly);
        stream.setByteOrder(QDataStream::LittleEndian);
        u64 low=UINT64_MAX,high=0,begin=UINT64_MAX,end=0;
        for(const T &r:rows){
            low=qMin(low,r.first);high=qMax(high,r.last);
            auto tick=rowTime(r,0);
            if(tick!=UINT64_MAX){begin=qMin(begin,tick);end=qMax(end,rowEnd(r,0));}
            stream<<r;
        }
        require(stream.status()==QDataStream::Ok,"协议索引序列化失败");
        return {file->write(bytes),bytes.size(),low,high,begin,end};
    }
public:
    static constexpr int capacity=N;
    u64 size()const{return u64(directory.size())*N+tail.size();}
    int blocks()const{return directory.size()+!tail.isEmpty();}
    void append(T row){
        tail.append(std::move(row));
        if(tail.size()==N){directory.append(store(tail));tail.clear();}
    }
    QVector<T> block(int i)const{
        require(i>=0 && i<blocks(),"协议索引页越界");
        if(i==directory.size())return tail;
        const auto &b=directory.at(i);
        QDataStream stream(file->read(b.offset,b.length));
        stream.setByteOrder(QDataStream::LittleEndian);
        QVector<T> rows(N);
        for(auto &r:rows)stream>>r;
        require(stream.status()==QDataStream::Ok,"协议索引解码失败");
        return rows;
    }
    T at(u64 i)const{
        require(i<size(),"协议记录越界");
        return block(int(i/N)).at(int(i%N));
    }
    bool overlaps(int i,u64 low,u64 high)const{
        return i==directory.size() || (directory.at(i).high>=low && directory.at(i).low<=high);
    }
    bool inTime(int i,u64 begin,u64 end)const{
        return i==directory.size() || (directory.at(i).begin<=end && directory.at(i).end>=begin);
    }
    // Only for indices in wire order (transactions).
    int firstBlock(u64 seq)const{
        return int(std::lower_bound(directory.cbegin(),directory.cend(),seq,
            [](const Block &b,u64 key){return b.high<key;})-directory.cbegin());
    }
    template<class Test> qint64 find(u64 seq,Test test)const{
        for(int i=blocks()-1;i>=0;--i){
            if(!overlaps(i,seq,seq))continue;
            auto rows=block(i);
            for(int j=rows.size()-1;j>=0;--j)
                if(test(rows.at(j)))return qint64(i)*N+j;
        }
        return -1;
    }
    // A later REQUEST SENSE can annotate a previously sealed block.
    template<class Change> void amend(u64 index,Change change){
        require(index<size(),"协议记录越界");
        int i=int(index/N),j=int(index%N);
        if(i==directory.size())change(tail[j]);
        else{
            auto rows=block(i);
            change(rows[j]);
            directory[i]=store(rows);
        }
    }
};
}
