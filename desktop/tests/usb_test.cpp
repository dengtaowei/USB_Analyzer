// Build the production Linux backend against a synthetic sysfs tree and
// test implementations of libusb calls. No physical USB devices are opened.
#include "transport/usb/devices.h"
#include "transport/usb/linux_usb.h"
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <libusb.h>
#include <cstdio>
#include <cstring>

using namespace uba;
using namespace uba::usb;

namespace {
struct Fixture {
    libusb_endpoint_descriptor endpoints[2]{};
    libusb_interface_descriptor iface{};
    libusb_interface interface{&iface,1};
    libusb_config_descriptor config{};
    QByteArray serial=nav7020.serial, input, output;
    int contexts=0,handles=0,claims=0,lists=0,configs=0;
    int claimError=0,transferError=0,shortWrite=0,writes=0,reads=0;
    Fixture(){
        config.interface=&interface;
        config.bNumInterfaces=1;
        iface.bInterfaceClass=LIBUSB_CLASS_VENDOR_SPEC;
        iface.bNumEndpoints=2;
        iface.endpoint=endpoints;
        endpoints[0].bEndpointAddress=0x81;
        endpoints[1].bEndpointAddress=0x01;
        for(auto &ep:endpoints){
            ep.bmAttributes=LIBUSB_TRANSFER_TYPE_BULK;
            ep.wMaxPacketSize=512;
        }
    }
    void released() const {
        require(!claims && !handles && !contexts && !lists && !configs,"leaked libusb resources");
    }
} fixture;
}

// libusb uses opaque pointers. Only the fake functions below handle them.
struct libusb_context {} context;
struct libusb_device {} device;
struct libusb_device_handle {} handle;
int libusb_init(libusb_context **out){*out=&context; ++fixture.contexts; return 0;}
void libusb_exit(libusb_context *){--fixture.contexts;}
ssize_t libusb_get_device_list(libusb_context *,libusb_device ***out){
    static libusb_device *list[]={&device,nullptr};
    *out=list; ++fixture.lists; return 1;
}
void libusb_free_device_list(libusb_device **,int){--fixture.lists;}
uint8_t libusb_get_bus_number(libusb_device *){return 1;}
uint8_t libusb_get_device_address(libusb_device *){return 2;}
int libusb_get_device_descriptor(libusb_device *,libusb_device_descriptor *d){
    d->idVendor=nav7020.vid; d->idProduct=nav7020.pid; d->iSerialNumber=1;
    return 0;
}
int libusb_open(libusb_device *,libusb_device_handle **out){*out=&handle; ++fixture.handles; return 0;}
void libusb_close(libusb_device_handle *){--fixture.handles;}
int libusb_get_string_descriptor_ascii(libusb_device_handle *,uint8_t,unsigned char *data,int size){
    int n=qMin(size,fixture.serial.size());
    memcpy(data,fixture.serial.constData(),n);
    return n;
}
int libusb_get_active_config_descriptor(libusb_device *,libusb_config_descriptor **out){
    *out=&fixture.config; ++fixture.configs; return 0;
}
void libusb_free_config_descriptor(libusb_config_descriptor *){--fixture.configs;}
int libusb_claim_interface(libusb_device_handle *,int number){
    if(number!=0)return LIBUSB_ERROR_NOT_FOUND;
    if(fixture.claimError)return fixture.claimError;
    ++fixture.claims; return 0;
}
int libusb_release_interface(libusb_device_handle *,int){--fixture.claims; return 0;}
int libusb_bulk_transfer(libusb_device_handle *,unsigned char ep,unsigned char *data,int n,int *done,unsigned ms){
    if(ms!=nav7020.timeoutMs || fixture.claims!=1)return LIBUSB_ERROR_INVALID_PARAM;
    if(fixture.transferError)return fixture.transferError;
    if(ep==1){
        ++fixture.writes;
        *done=n-fixture.shortWrite;
        fixture.output.append(reinterpret_cast<char *>(data),*done);
    }else if(ep==129){
        ++fixture.reads;
        *done=qMin(qMin(n,fixture.input.size()),7);
        memcpy(data,fixture.input.constData(),*done);
        fixture.input.remove(0,*done);
    }else return LIBUSB_ERROR_PIPE;
    return 0;
}

namespace {
template<class F> void fails(F fn,const QString &expected){
    try{fn();}
    catch(const Failure &e){require(e.text.contains(expected),e.text);return;}
    throw Failure{"expected failure: "+expected};
}

void addDevice(QDir root,QString entry,QByteArray serial){
    require(root.mkdir(entry) && root.cd(entry),"sysfs directory");
    auto attr=[&](QString key,QByteArray value){
        QFile file(root.filePath(key));
        require(file.open(QIODevice::WriteOnly) && file.write(value+"\n")==value.size()+1,"sysfs attribute");
    };
    attr("idVendor",nav7020.vendorHex().toLatin1());attr("idProduct",nav7020.productHex().toLatin1());
    attr("busnum","1");attr("devnum","2");attr("serial",serial);
}

void testDiscovery(){
    QTemporaryDir tmp;
    require(tmp.isValid(),"temporary directory");
    QDir root(tmp.path());
    TransportBackend backend{nav7020.label,[&]{return discoverLinux(nav7020,tmp.path());}};
    using Status=TransportBackend::Status;
    addDevice(root,"1-1","other");
    addDevice(root,"1-2:1.0",nav7020.serial);
    require(backend.status()==Status::Missing,"wrong serial or interface matched");
    addDevice(root,"1-2",nav7020.serial);
    require(backend.status()==Status::Ready && backend.discover().first().id=="1-2","device discovery");
    auto open=backend.opener();
    fixture.released();
    {auto link=open();require(fixture.claims==1,"open target");}
    addDevice(root,"1-3",nav7020.serial);
    require(backend.status()==Status::Multiple,"duplicates");
    fails(open,"需要一台");
    fixture.released();
}

void testOpen(){
    auto open=[](){return openLinux(nav7020,{1,2});};
    fails([]{openLinux(nav7020,{1,3});},"断开");
    fixture.claimError=LIBUSB_ERROR_BUSY;
    fails(open,"占用");fixture.claimError=0;
    fixture.serial="reused";
    fails(open,"序列号");fixture.serial=nav7020.serial;
    auto &ep=fixture.endpoints[0];
    ep.bmAttributes=3;
    fails(open,"端点");ep.bmAttributes=2;
    ep.bEndpointAddress=2;
    fails(open,"方向");ep.bEndpointAddress=129;
    fixture.released();
}

void testTransfer(int packet){
    for(auto &ep:fixture.endpoints)ep.wMaxPacketSize=packet;
    auto link=openLinux(nav7020,{1,2});
    fixture.reads=fixture.writes=0;
    fixture.output.clear();
    link->send("CAP2");
    require(fixture.output=="CAP2","command");
    fixture.input="0123456789abcdef";
    require(link->read(16)=="0123456789abcdef" && fixture.reads==3,"short reads");
    fails([&]{link->read(16);},"不完整");
    fixture.shortWrite=1;
    fails([&]{link->send("STOP");},"不完整");
    require(fixture.writes==2,"retried a partial command");
    fixture.shortWrite=0;
    fixture.transferError=LIBUSB_ERROR_TIMEOUT;
    fails([&]{link->read(16);},"超时");
    fixture.transferError=LIBUSB_ERROR_NO_DEVICE;
    fails([&]{link->read(16);},"断开");
    fixture.transferError=0;
}
}

int main(){
    try{
        testDiscovery();
        testOpen();
        for(int packet:{512,64}){testTransfer(packet);fixture.released();}
        puts("Linux USB transport PASS");
        return 0;
    }catch(const Failure &e){
        fprintf(stderr,"%s\n",qPrintable(e.text));
        return 1;
    }
}
