#pragma once

// MinGW уже даёт struct timeval / timezone; не хватает только settimeofday.
#include_next <sys/time.h>

#ifdef __cplusplus
extern "C" {
#endif
int settimeofday(const struct timeval* tv, const struct timezone* tz);
#ifdef __cplusplus
}
#endif
