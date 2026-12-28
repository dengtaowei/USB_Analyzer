#include "linux_usb.h"
#include <QDir>
#include <QFile>

namespace uba::usb {
// GUI polling reads cached sysfs attributes without USB control transfers.
QVector<DeviceInfo> discoverLinux(DeviceSpec spec,const QString &sysfs){
    QDir root(sysfs);
    const auto vid=spec.vendorHex().toLatin1(),pid=spec.productHex().toLatin1();
    QVector<DeviceInfo> result;
    for(const auto &entry:root.entryList({"*-*"},QDir::Dirs)){
        if(entry.contains(':'))continue; // interface
        auto attr=[&](const QString &key){
            QFile file(root.filePath(entry+"/"+key));
            return file.open(QIODevice::ReadOnly)?file.readLine().trimmed():QByteArray();
        };
        if(attr("idVendor")!=vid || attr("idProduct")!=pid || attr("serial")!=spec.serial)continue;
        Location target{attr("busnum").toInt(),attr("devnum").toInt()};
        if(target.bus>0 && target.address>0)
            result.append(DeviceInfo{entry,[spec,target]{return openLinux(spec,target);}});
    }
    return result;
}

TransportBackend backend(DeviceSpec spec){
    return {spec.label,[spec]{return discoverLinux(spec,"/sys/bus/usb/devices");}};
}
}
