#ifndef PI_COMPAT_WIN32_FNMATCH_H
#define PI_COMPAT_WIN32_FNMATCH_H

#include "pi/base/pi_compat.h"

#define FNM_NOMATCH 1
#define FNM_PATHNAME 0x01
#define FNM_NOESCAPE 0x02
#define FNM_PERIOD 0x04
#define FNM_CASEFOLD 0x08

#define fnmatch(pattern, text, flags) pi_win32_fnmatch(pattern, text, flags)

#endif
