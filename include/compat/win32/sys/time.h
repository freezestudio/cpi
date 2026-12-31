#ifndef PI_COMPAT_WIN32_SYS_TIME_H
#define PI_COMPAT_WIN32_SYS_TIME_H

#include "pi/base/pi_compat.h"

#ifndef PI_WIN32_TIMEVAL_DEFINED
#define PI_WIN32_TIMEVAL_DEFINED
struct timeval {
    long tv_sec;
    long tv_usec;
};
#endif

#endif
