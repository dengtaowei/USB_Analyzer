#pragma once
#include "failure.h"
#include <QDir>
#include <QFileDevice>
#include <QFileInfo>

namespace uba {
// Call after the failed operation. Argument evaluation order cannot guarantee
// that require(file.open(...), file.errorString()) reads the new error.
inline Failure fileFailure(const QFileDevice &file,const QString &action){
    const auto reason=file.errorString();
    const auto path=file.fileName();
    QString message=action+" "+path;
    if(!QFileInfo(path).dir().exists())message+="，父目录不存在或不可访问";
    return {message+"（"+reason+"）"};
}
}
