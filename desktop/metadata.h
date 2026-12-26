#pragma once
#include "protocol.h"
namespace uba {
class CapturePolicy;
// Archive invariants apply to both replay and live sessions. Policy checks
// additionally require the matching request and must not be used on replay.
bool readMetadata(Stats &,u64 seq,u64 tick,u64 expected,const QByteArray &body);
void validateMetadata(const Stats &,const CapturePolicy &);
}
