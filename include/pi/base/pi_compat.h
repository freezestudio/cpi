#ifndef PI_BASE_PI_COMPAT_H
#define PI_BASE_PI_COMPAT_H

/*
 * Windows (MSVC) compatibility layer for the POSIX-flavoured C sources.
 *
 * On POSIX systems this header expands to nothing. On MSVC the build adds
 * include/compat/win32 to the include path, which provides the missing
 * <unistd.h>, <poll.h>, <pthread.h>, <dirent.h>, <regex.h>, <termios.h>, ...
 * headers. Those headers all include this file.
 */

#if defined(_WIN32) && defined(_MSC_VER)

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS 1
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN 1
#endif
#ifndef NOMINMAX
#define NOMINMAX 1
#endif

#include <windows.h>
#include <io.h>
#include <direct.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <process.h>
#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef PI_WIN32_COMPAT_TYPES
#define PI_WIN32_COMPAT_TYPES
typedef intptr_t ssize_t;
typedef int pid_t;
typedef unsigned short mode_t;
typedef long long off_t;
#endif

#ifndef PI_WIN32_TIMEVAL_DEFINED
#define PI_WIN32_TIMEVAL_DEFINED
struct timeval {
    long tv_sec;
    long tv_usec;
};
#endif

/* Legacy Windows headers still define these as empty macros, which collide
 * with ordinary identifiers such as test helper functions named "near". */
#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif
#ifdef small
#undef small
#endif
#ifdef interface
#undef interface
#endif

#ifndef STDIN_FILENO
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#endif

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

/* Signal numbers that the MSVC CRT does not declare. The Win32 layer maps
 * kill() onto process termination and treats the rest as harmless no-ops. */
#ifndef SIGKILL
#define SIGKILL 9
#endif
#ifndef SIGPIPE
#define SIGPIPE 13
#endif
#ifndef SIGTSTP
#define SIGTSTP 18
#endif
#ifndef SIGCONT
#define SIGCONT 19
#endif
#ifndef SIGWINCH
#define SIGWINCH 20
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---- stat / file mode ---- */
#define stat _stat64
#define lstat _stat64
#define fstat _fstat64

#ifndef S_ISDIR
#define S_ISDIR(m) (((m) & _S_IFMT) == _S_IFDIR)
#define S_ISREG(m) (((m) & _S_IFMT) == _S_IFREG)
#define S_ISLNK(m) 0
#endif

/* ---- open flags ---- */
#ifndef O_RDONLY
#define O_RDONLY _O_RDONLY
#endif
#ifndef O_WRONLY
#define O_WRONLY _O_WRONLY
#endif
#ifndef O_RDWR
#define O_RDWR _O_RDWR
#endif
#ifndef O_CREAT
#define O_CREAT _O_CREAT
#endif
#ifndef O_TRUNC
#define O_TRUNC _O_TRUNC
#endif
#ifndef O_APPEND
#define O_APPEND _O_APPEND
#endif
#ifndef O_BINARY
#define O_BINARY _O_BINARY
#endif
#ifndef O_NONBLOCK
#define O_NONBLOCK 0
#endif
#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif
#ifndef F_GETFL
#define F_GETFL 3
#endif
#ifndef F_SETFL
#define F_SETFL 4
#endif
#ifndef X_OK
#define X_OK 0
#endif
#ifndef F_OK
#define F_OK 0
#endif
#ifndef W_OK
#define W_OK 2
#endif
#ifndef R_OK
#define R_OK 4
#endif
#ifndef S_IRUSR
#define S_IRUSR _S_IREAD
#define S_IWUSR _S_IWRITE
#endif

/* ---- POSIX file descriptor calls mapped onto the CRT ---- */
int pi_win32_open(const char *path, int flags, ...);
int pi_win32_unlink(const char *path);
int pi_win32_fcntl(int fd, int cmd, ...);

#define open(...) pi_win32_open(__VA_ARGS__)
#define close(fd) _close(fd)
#define read(fd, buf, count) _read(fd, buf, (unsigned int)(count))
#define write(fd, buf, count) _write(fd, buf, (unsigned int)(count))
#define unlink(path) pi_win32_unlink(path)
#define rmdir(path) _rmdir(path)
#define mkdir(path, mode) _mkdir(path)
#define access(path, mode) _access(path, mode)
#define chmod(path, mode) _chmod(path, _S_IREAD | _S_IWRITE)
#define isatty(fd) _isatty(fd)
#define getpid() _getpid()
#define chdir(path) _chdir(path)
#define getcwd(buf, size) _getcwd(buf, size)
#define dup(fd) _dup(fd)
#define dup2(oldfd, newfd) _dup2(oldfd, newfd)
#define fileno(stream) _fileno(stream)
#define fdopen(fd, mode) _fdopen(fd, mode)
#define popen(command, mode) _popen(command, mode)
#define pclose(stream) _pclose(stream)
#define fcntl(fd, cmd, ...) pi_win32_fcntl(fd, cmd, __VA_ARGS__)
#define fsync(fd) _commit(fd)
#define fseeko(stream, offset, whence) _fseeki64(stream, offset, whence)

/* ---- string helpers ---- */
char *pi_win32_strndup(const char *text, size_t len);
int pi_win32_setenv(const char *name, const char *value, int overwrite);
int pi_win32_unsetenv(const char *name);
#define strdup(text) _strdup(text)
#define strndup(text, len) pi_win32_strndup(text, len)
#define strcasecmp(a, b) _stricmp(a, b)
#define strncasecmp(a, b, n) _strnicmp(a, b, n)
#define strtok_r(str, delim, ctx) strtok_s(str, delim, ctx)
#define setenv(name, value, overwrite) pi_win32_setenv(name, value, overwrite)
#define unsetenv(name) pi_win32_unsetenv(name)

ssize_t getline(char **lineptr, size_t *size, FILE *stream);

/* ---- time ---- */
#ifndef CLOCK_REALTIME
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#endif
int pi_win32_gettimeofday(struct timeval *tv, void *tz);
int pi_win32_clock_gettime(int clock_id, struct timespec *ts);
int pi_win32_nanosleep(const struct timespec *req, struct timespec *rem);
unsigned int sleep(unsigned int seconds);
int pi_win32_truncate(const char *path, off_t length);
#define gettimeofday(tv, tz) pi_win32_gettimeofday((tv), (tz))
#define clock_gettime(clock_id, ts) pi_win32_clock_gettime((clock_id), (ts))
#define nanosleep(req, rem) pi_win32_nanosleep((req), (rem))
#define truncate(path, length) pi_win32_truncate((path), (length))

struct tm *pi_win32_gmtime_r(const time_t *timep, struct tm *result);
struct tm *pi_win32_localtime_r(const time_t *timep, struct tm *result);
#define gmtime_r(timep, result) pi_win32_gmtime_r((timep), (result))
#define localtime_r(timep, result) pi_win32_localtime_r((timep), (result))

/* ---- misc POSIX helpers ---- */
int pi_win32_mkstemp(char *template_name);
char *pi_win32_mkdtemp(char *template_name);
char *pi_win32_realpath(const char *path, char *resolved);
ssize_t pi_win32_readlink(const char *path, char *buffer, size_t size);
#define mkstemp(template_name) pi_win32_mkstemp(template_name)
#define mkdtemp(template_name) pi_win32_mkdtemp(template_name)
#define realpath(path, resolved) pi_win32_realpath(path, resolved)
#define readlink(path, buffer, size) pi_win32_readlink(path, buffer, size)

int pi_win32_fnmatch(const char *pattern, const char *text, int flags);

/* ---- process helpers implemented in process.c ---- */
int pi_process_terminate(pid_t pid);
int pi_win32_kill(int pid, int sig);
#define kill(pid, sig) pi_win32_kill(pid, sig)

#ifdef __cplusplus
}
#endif

#endif /* _WIN32 && _MSC_VER */

#endif /* PI_BASE_PI_COMPAT_H */
