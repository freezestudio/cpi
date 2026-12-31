#ifndef PI_COMPAT_WIN32_POLL_H
#define PI_COMPAT_WIN32_POLL_H

#include "pi/base/pi_compat.h"

#ifndef PI_WIN32_POLL_DEFINED
#define PI_WIN32_POLL_DEFINED
typedef unsigned long nfds_t;
struct pollfd {
    int fd;
    short events;
    short revents;
};
#endif

#define POLLIN 0x0001
#define POLLOUT 0x0004
#define POLLERR 0x0008
#define POLLHUP 0x0010
#define POLLNVAL 0x0020

int poll(struct pollfd *fds, nfds_t nfds, int timeout_ms);

#endif
