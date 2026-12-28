#include "windows_usb.h"
#include <windows.h>
#include <winusb.h>

namespace uba::usb {
namespace {
static void check(bool ok,const char *action) {
    if(!ok) {
        DWORD err=GetLastError();
        throw Failure{QString("WinUSB %1 失败 (%2)。请检查 Type-C 连接，关闭其他采集程序。").arg(action).arg(err)};
    }
}
struct Usb final: Stream {
    HANDLE file=INVALID_HANDLE_VALUE;
    WINUSB_INTERFACE_HANDLE usb=nullptr;
    BulkEndpoints pipes;
    ~Usb() override {
        if(usb) WinUsb_Free(usb);
        if(file!=INVALID_HANDLE_VALUE) CloseHandle(file);
    }
    void open(DeviceSpec spec,const QString &path) {
        file=CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()),GENERIC_READ|GENERIC_WRITE,
                         0,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr);
        check(file!=INVALID_HANDLE_VALUE,"打开设备");
        check(WinUsb_Initialize(file,&usb),"初始化");
        for(int i=0;i<2;i++) {
            WINUSB_PIPE_INFORMATION pipe{};
            check(WinUsb_QueryPipe(usb,0,i,&pipe),"查询端点");
            pipes.add(pipe.PipeId,pipe.PipeType==UsbdPipeTypeBulk,pipe.MaximumPacketSize);
            ULONG ms=spec.timeoutMs;
            check(WinUsb_SetPipePolicy(usb,pipe.PipeId,3,sizeof(ms),&ms),"设置超时");
        }
    }
    void send(const QByteArray &b) override {
        ULONG n=0;
        check(WinUsb_WritePipe(usb,pipes.out,(PUCHAR)b.constData(),b.size(),&n,nullptr),"发送命令");
        require(n==ULONG(b.size()),"命令发送不完整");
    }
    QByteArray read(int n) override {
        QByteArray b(n,Qt::Uninitialized);
        int pos=0;
        while(pos<n){
            ULONG got=0;
            check(WinUsb_ReadPipe(usb,pipes.in,reinterpret_cast<PUCHAR>(b.data()+pos),n-pos,&got,nullptr),"接收");
            require(got && int(got)<=n-pos,"USB 数据不完整");
            pos+=int(got);
        }
        return b;
    }
};
}

std::unique_ptr<Stream> openWindows(DeviceSpec spec,const QString &path){
    auto link=std::make_unique<Usb>();
    link->open(spec,path);
    return link;
}
}
