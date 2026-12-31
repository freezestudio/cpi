#ifndef PI_COMPAT_WIN32_SYS_WAIT_H
#define PI_COMPAT_WIN32_SYS_WAIT_H

#include "pi/base/pi_compat.h"

/*
 * The Windows exit "status" is simply the process exit code. Negative values
 * are reserved for processes terminated by a signal-like exception.
 */
#define WIFEXITED(status) ((status) >= 0)
#define WEXITSTATUS(status) (status)
#define WIFSIGNALED(status) ((status) < 0)
#define WTERMSIG(status) (-(status))

pid_t waitpid(pid_t pid, int *status, int options);

#endif
