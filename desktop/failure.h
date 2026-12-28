#pragma once
#include <QString>

namespace uba {
struct Failure { QString text; };
inline void require(bool ok, const char *msg) { if (!ok) throw Failure{QString::fromUtf8(msg)}; }
inline void require(bool ok, const QString &msg) { if (!ok) throw Failure{msg}; }
}
