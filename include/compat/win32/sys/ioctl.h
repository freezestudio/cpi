#ifndef PI_COMPAT_WIN32_SYS_IOCTL_H
#define PI_COMPAT_WIN32_SYS_IOCTL_H

#include "pi/base/pi_compat.h"

#ifndef PI_WIN32_WINSIZE_DEFINED
#define PI_WIN32_WINSIZE_DEFINED
struct winsize {
    unsigned short ws_row;
    unsigned short ws_col;
    unsigned short ws_xpixel;
    unsigned short ws_ypixel;
};
#endif

#define TIOCGWINSZ 0x5413

#ifdef __cplusplus
extern "C" {
#endif

int ioctl(int fd, unsigned long request, ...);

#ifdef __cplusplus
}
#endif

#endif
