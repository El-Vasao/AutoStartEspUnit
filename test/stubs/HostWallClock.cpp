#include <time.h>

#include "HostFakes.h"
#include "common/Constants.h"

namespace {
time_t gEpoch = TimeSync::MIN_SANE_EPOCH_UTC;
bool gSet = false;
} // namespace

void hostWallSetEpoch(time_t epoch) {
    gEpoch = epoch;
    gSet = true;
}

time_t hostWallGetEpoch() { return gSet ? gEpoch : time(nullptr); }

bool hostWallGmtime(time_t local, struct tm& out) {
#if defined(_WIN32)
    return gmtime_s(&out, &local) == 0;
#else
    return gmtime_r(&local, &out) != nullptr;
#endif
}

extern "C" int settimeofday(const struct timeval* tv, const struct timezone*) {
    if (!tv) return -1;
    hostWallSetEpoch(tv->tv_sec);
    return 0;
}
