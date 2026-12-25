#include "transport.h"
#include <QStringList>
#ifdef Q_OS_WIN
#include <windows.h>
#include <cfgmgr32.h>
#include <winusb.h>
#include <vector>
namespace uba {
static QStringList devices() {
    GUID ids[]={{0x4eb65f27,0x7d29,0x4556,{0xa7,0x19,0x95,0x9f,0xb0,0xc8,0x1e,0xf6}},
                {0xa5dcbf10,0x6530,0x11d2,{0x90,0x1f,0,0xc0,0x4f,0xb9,0x51,0xed}}};
    QStringList found;
    for(auto &id:ids) {
        ULONG size=0;
        if(CM_Get_Device_Interface_List_SizeW(&size,&id,nullptr,0)!=CR_SUCCESS || !size) continue;
        std::vector<wchar_t> names(size+2);
        if(CM_Get_Device_Interface_ListW(&id,nullptr,names.data(),size,0)!=CR_SUCCESS) continue;
        for(auto p=names.data();*p;p+=wcslen(p)+1) {
            auto s=QString::fromWCharArray(p);
            if(s.contains("usb#vid_1d6b&pid_0105#nav7020uba01#",Qt::CaseInsensitive)) found<<s;
        }
        if(!found.isEmpty()) break;
    }
    return found;
}
int deviceCount(){return devices().size();}
static void check(bool ok,const char *action) {
    if(!ok) {
        DWORD err=GetLastError();
        throw Failure{QString("WinUSB %1 失败 (%2)。请检查 Type-C 连接，关闭其他采集程序。").arg(action).arg(err)};
    }
}
struct Usb final: Stream {
    HANDLE file=INVALID_HANDLE_VALUE;
    WINUSB_INTERFACE_HANDLE usb=nullptr;
    UCHAR in=0,out=0;
    ~Usb() override {
        if(usb) WinUsb_Free(usb);
        if(file!=INVALID_HANDLE_VALUE) CloseHandle(file);
    }
    void open(const QString &path) {
        file=CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()),GENERIC_READ|GENERIC_WRITE,
                         0,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr);
        check(file!=INVALID_HANDLE_VALUE,"打开设备");
        check(WinUsb_Initialize(file,&usb),"初始化");
        for(int i=0;i<2;i++) {
            WINUSB_PIPE_INFORMATION pipe{};
            check(WinUsb_QueryPipe(usb,0,i,&pipe),"查询端点");
            require(pipe.PipeType==UsbdPipeTypeBulk && (pipe.MaximumPacketSize==512 || pipe.MaximumPacketSize==64),"上传端点不匹配");
            ULONG ms=5000;
            check(WinUsb_SetPipePolicy(usb,pipe.PipeId,3,sizeof(ms),&ms),"设置超时");
            if(pipe.PipeId&128) in=pipe.PipeId; else out=pipe.PipeId;
        }
        require(in && out,"缺少上传端点");
    }
    void send(const QByteArray &b) override {
        ULONG n=0;
        check(WinUsb_WritePipe(usb,out,(PUCHAR)b.constData(),b.size(),&n,nullptr),"发送命令");
        require(n==ULONG(b.size()),"命令发送不完整");
    }
    QByteArray read(int n) override {
        QByteArray b(n,Qt::Uninitialized);
        int pos=0;
        while(pos<n){
            ULONG got=0;
            check(WinUsb_ReadPipe(usb,in,reinterpret_cast<PUCHAR>(b.data()+pos),n-pos,&got,nullptr),"接收");
            require(got && int(got)<=n-pos,"USB 数据不完整");
            pos+=int(got);
        }
        return b;
    }
};
std::unique_ptr<Stream> connectUsb(){
    auto paths=devices();
    require(paths.size()==1,"需要一台已连接的 NAV7020UBA01");
    auto usb=std::make_unique<Usb>();
    usb->open(paths.first());
    return usb;
}
}
#else
namespace uba {
int deviceCount(){return 0;}
std::unique_ptr<Stream> connectUsb(){throw Failure{"当前平台仅支持离线文件"};}
}
#endif
