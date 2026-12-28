#include "windows_usb.h"
#include <windows.h>
#include <cfgmgr32.h>
#include <vector>

namespace uba::usb {
static QVector<DeviceInfo> discoverWindows(DeviceSpec spec){
    const auto instance=QString("usb#vid_%1&pid_%2#%3#").arg(spec.vendorHex(),spec.productHex(),spec.serial);
    GUID ids[]={{0x4eb65f27,0x7d29,0x4556,{0xa7,0x19,0x95,0x9f,0xb0,0xc8,0x1e,0xf6}},
                {0xa5dcbf10,0x6530,0x11d2,{0x90,0x1f,0,0xc0,0x4f,0xb9,0x51,0xed}}};
    QVector<DeviceInfo> found;
    for(auto &id:ids) {
        ULONG size=0;
        if(CM_Get_Device_Interface_List_SizeW(&size,&id,nullptr,0)!=CR_SUCCESS || !size) continue;
        std::vector<wchar_t> names(size+2);
        if(CM_Get_Device_Interface_ListW(&id,nullptr,names.data(),size,0)!=CR_SUCCESS) continue;
        for(auto p=names.data();*p;p+=wcslen(p)+1) {
            auto s=QString::fromWCharArray(p);
            if(s.contains(instance,Qt::CaseInsensitive))
                found.append(DeviceInfo{s,[spec,s]{return openWindows(spec,s);}});
        }
        if(!found.isEmpty()) break;
    }
    return found;
}

TransportBackend backend(DeviceSpec spec){
    return {spec.label,[spec]{return discoverWindows(spec);}};
}
}
