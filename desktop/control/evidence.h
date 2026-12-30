#pragma once
#include "detail.h"

namespace scopeui {
QString evidenceHtml(const uba::control::Detail &,bool links=true);
void exportEvidence(const uba::control::Detail &,const QString &archive,const QString &path);
}
