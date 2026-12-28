#include "linux_usb.h"
#include <libusb.h>

namespace uba::usb {
namespace {
void check(int status,const char *action){
    if(status>=0)return;
    QString hint;
    switch(status){
    case LIBUSB_ERROR_ACCESS: hint="请安装 USB Scope 的 udev 规则并重新插拔设备。";break;
    case LIBUSB_ERROR_BUSY: hint="请关闭其他占用分析仪的采集程序。";break;
    case LIBUSB_ERROR_NO_DEVICE: hint="设备已断开，请检查 Type-C 连接。";break;
    case LIBUSB_ERROR_TIMEOUT: hint="传输超时，请检查板端服务。";break;
    }
    throw Failure{QString("libusb %1失败 (%2)。%3").arg(action,libusb_error_name(status),hint)};
}

struct DeviceList {
    libusb_device **list=nullptr;
    ~DeviceList(){if(list)libusb_free_device_list(list,1);}
};
struct Usb final:Stream {
    libusb_context *ctx=nullptr;
    libusb_device_handle *handle=nullptr;
    int claimed=-1;
    BulkEndpoints pipes;
    unsigned timeoutMs;
    explicit Usb(unsigned timeout):timeoutMs(timeout){}
    ~Usb() override {
        if(claimed>=0)libusb_release_interface(handle,claimed);
        if(handle)libusb_close(handle);
        if(ctx)libusb_exit(ctx);
    }
    void open(DeviceSpec spec,Location target){
        check(libusb_init(&ctx),"初始化");
        DeviceList devices;
        check(libusb_get_device_list(ctx,&devices.list),"枚举设备");
        for(auto p=devices.list;*p;++p){
            auto dev=*p;
            if(libusb_get_bus_number(dev)!=target.bus || libusb_get_device_address(dev)!=target.address)continue;
            // Recheck identity in case the device was unplugged and its address reused.
            libusb_device_descriptor desc{};
            check(libusb_get_device_descriptor(dev,&desc),"读取设备描述符");
            require(desc.idVendor==spec.vid && desc.idProduct==spec.pid && desc.iSerialNumber,"设备标识不匹配");
            check(libusb_open(dev,&handle),"打开设备");
            unsigned char serial[256];
            int n=libusb_get_string_descriptor_ascii(handle,desc.iSerialNumber,serial,sizeof(serial));
            check(n,"读取序列号");
            require(QByteArray(reinterpret_cast<char *>(serial),n)==spec.serial,"设备序列号不匹配");
            libusb_config_descriptor *raw=nullptr;
            check(libusb_get_active_config_descriptor(dev,&raw),"读取配置描述符");
            std::unique_ptr<libusb_config_descriptor,decltype(&libusb_free_config_descriptor)>
                config(raw,libusb_free_config_descriptor);
            require(config->bNumInterfaces==1 && config->interface[0].num_altsetting==1,"上传接口不匹配");
            const auto &iface=config->interface[0].altsetting[0];
            require(iface.bInterfaceClass==LIBUSB_CLASS_VENDOR_SPEC && iface.bNumEndpoints==2,"上传接口不匹配");
            for(int i=0;i<2;i++){
                const auto &ep=iface.endpoint[i];
                pipes.add(ep.bEndpointAddress,
                          (ep.bmAttributes & LIBUSB_TRANSFER_TYPE_MASK)==LIBUSB_TRANSFER_TYPE_BULK,
                          ep.wMaxPacketSize);
            }
            check(libusb_claim_interface(handle,iface.bInterfaceNumber),"占用接口");
            claimed=iface.bInterfaceNumber;
            return;
        }
        throw Failure{"分析仪已断开，请检查 Type-C 连接"};
    }
    void send(const QByteArray &data) override {
        // FunctionFS treats one OUT transfer as one command. Never retry a short write.
        int sent=0;
        auto ptr=reinterpret_cast<unsigned char *>(const_cast<char *>(data.constData()));
        check(libusb_bulk_transfer(handle,pipes.out,ptr,data.size(),&sent,timeoutMs),"发送命令");
        require(sent==data.size(),"命令发送不完整");
    }
    QByteArray read(int n) override {
        QByteArray data(n,Qt::Uninitialized);
        int pos=0;
        while(pos<n){
            int got=0;
            auto ptr=reinterpret_cast<unsigned char *>(data.data()+pos);
            check(libusb_bulk_transfer(handle,pipes.in,ptr,n-pos,&got,timeoutMs),"接收数据");
            require(got>0 && got<=n-pos,"USB 数据不完整");
            pos+=got;
        }
        return data;
    }
};
}

std::unique_ptr<Stream> openLinux(DeviceSpec spec,Location target){
    auto link=std::make_unique<Usb>(spec.timeoutMs);
    link->open(spec,target);
    return link;
}
}
