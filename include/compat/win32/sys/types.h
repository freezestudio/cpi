#ifndef PI_COMPAT_WIN32_SYS_TYPES_H
#define PI_COMPAT_WIN32_SYS_TYPES_H

#include "pi/base/pi_compat.h"

/*
 * MSVC's <sys/stat.h> includes <sys/types.h> expecting these underscore
 * typedefs from the UCRT header. Our shim shadows that header on MSVC, so it
 * must provide them as well.
 */
#ifndef _INO_T_DEFINED
#define _INO_T_DEFINED
typedef unsigned short _ino_t;
#endif
#ifndef _DEV_T_DEFINED
#define _DEV_T_DEFINED
typedef unsigned int _dev_t;
#endif
#ifndef _OFF_T_DEFINED
#define _OFF_T_DEFINED
typedef long _off_t;
#endif

#endif
