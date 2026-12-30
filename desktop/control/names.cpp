#include "context.h"

namespace uba::control {
QString requestCode(const Fields &q,const Function &fn){
    const int key=(q.type<<8)|q.request;
    switch(key){
    case 0x8000:case 0x8100:case 0x8200:return "GET_STATUS";
    case 0x0001:case 0x0101:case 0x0201:return "CLEAR_FEATURE";
    case 0x0003:case 0x0103:case 0x0203:return "SET_FEATURE";
    case 0x0005:return "SET_ADDRESS";
    case 0x8006:case 0x8106:return "GET_DESCRIPTOR";
    case 0x0007:case 0x0107:return "SET_DESCRIPTOR";
    case 0x8008:return "GET_CONFIGURATION";
    case 0x0009:return "SET_CONFIGURATION";
    case 0x810a:return "GET_INTERFACE";
    case 0x010b:return "SET_INTERFACE";
    case 0x820c:return "SYNCH_FRAME";
    }
    if(fn.storage() && key==0x21ff)return "BULK_ONLY_RESET";
    if(fn.storage() && key==0xa1fe)return "GET_MAX_LUN";
    if(fn.cls==3){
        switch(key){
        case 0xa101:return "HID_GET_REPORT";
        case 0xa102:return "HID_GET_IDLE";
        case 0xa103:return "HID_GET_PROTOCOL";
        case 0x2109:return "HID_SET_REPORT";
        case 0x210a:return "HID_SET_IDLE";
        case 0x210b:return "HID_SET_PROTOCOL";
        }
    }
    const bool rndis=fn.cls==0xe0 && fn.sub==1 && fn.protocol==3;
    if(fn.cls==2 || rndis){
        if(key==0x2100)return rndis?"RNDIS_SEND_ENCAPSULATED_COMMAND":"CDC_SEND_ENCAPSULATED_COMMAND";
        if(key==0xa101)return rndis?"RNDIS_GET_ENCAPSULATED_RESPONSE":"CDC_GET_ENCAPSULATED_RESPONSE";
        if(fn.cls==2 && fn.sub==2){
            switch(key){
            case 0x2120:return "CDC_SET_LINE_CODING";
            case 0xa121:return "CDC_GET_LINE_CODING";
            case 0x2122:return "CDC_SET_CONTROL_LINE_STATE";
            case 0x2123:return "CDC_SEND_BREAK";
            }
        }
    }
    return "REQUEST_0X"+hex(q.request,2);
}
}
