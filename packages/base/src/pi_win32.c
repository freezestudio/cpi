/*
 * Win32 compatibility implementations for the POSIX interfaces used by cpi.
 *
 * This file is only compiled on MSVC. It provides small, dependency-free
 * fallbacks for CRT calls, process-to-process polling, threads, directory
 * iteration, console raw mode, and extended regular expressions.
 */

#include "pi/base/pi_compat.h"
#include "pi/base/pi_util.h"
#include "pi/base/pi_process.h"

#if defined(_WIN32) && defined(_MSC_VER)

#include <sys/time.h>
#include <poll.h>
#include <fnmatch.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <regex.h>
#include <dirent.h>
#include <pthread.h>

#include <ctype.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* ===================================================================== */
/* CRT wrappers                                                          */
/* ===================================================================== */

int pi_win32_open(const char *path, int flags, ...) {
    int mode = _S_IREAD | _S_IWRITE;
    if (flags & _O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        (void)va_arg(ap, int);
        va_end(ap);
    }
    /* Always use binary mode so byte counts and newlines match POSIX. */
    return _open(path, flags | _O_BINARY, mode);
}

int pi_win32_unlink(const char *path) {
    if (_unlink(path) == 0) return 0;
    /* Read-only files cannot be removed on Windows; clear the flag and retry. */
    _chmod(path, _S_IREAD | _S_IWRITE);
    return _unlink(path);
}

int pi_win32_fcntl(int fd, int cmd, ...) {
    (void)fd;
    if (cmd == F_SETFL) {
        va_list ap;
        va_start(ap, cmd);
        (void)va_arg(ap, int);
        va_end(ap);
    }
    /*
     * Windows CRT pipes have no O_NONBLOCK. Reads are only issued after poll()
     * reports readiness (via PeekNamedPipe / console event counts), which
     * provides the same non-blocking behaviour for this code base.
     */
    return 0;
}

char *pi_win32_strndup(const char *text, size_t len) {
    if (text == NULL) return NULL;
    size_t actual = 0;
    while (actual < len && text[actual] != '\0') actual++;
    char *copy = (char *)malloc(actual + 1);
    if (copy == NULL) return NULL;
    if (actual > 0) memcpy(copy, text, actual);
    copy[actual] = '\0';
    return copy;
}

int pi_win32_setenv(const char *name, const char *value, int overwrite) {
    (void)overwrite;
    if (name == NULL || name[0] == '\0') {
        errno = EINVAL;
        return -1;
    }
    if (value == NULL) value = "";
    if (_putenv_s(name, value) != 0) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

int pi_win32_unsetenv(const char *name) {
    if (name == NULL || name[0] == '\0') return -1;
    return _putenv_s(name, "") == 0 ? 0 : -1;
}

ssize_t getline(char **lineptr, size_t *size, FILE *stream) {
    if (lineptr == NULL || size == NULL || stream == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (*lineptr == NULL || *size == 0) {
        *size = 256;
        *lineptr = (char *)malloc(*size);
        if (*lineptr == NULL) return -1;
    }
    size_t len = 0;
    int ch;
    while ((ch = fgetc(stream)) != EOF) {
        if (len + 2 > *size) {
            size_t next = *size * 2;
            char *grown = (char *)realloc(*lineptr, next);
            if (grown == NULL) return -1;
            *lineptr = grown;
            *size = next;
        }
        (*lineptr)[len++] = (char)ch;
        if (ch == '\n') break;
    }
    if (len == 0 && ch == EOF) return -1;
    (*lineptr)[len] = '\0';
    return (ssize_t)len;
}

/* ===================================================================== */
/* Time                                                                  */
/* ===================================================================== */

int pi_win32_gettimeofday(struct timeval *tv, void *tz) {
    (void)tz;
    if (tv == NULL) {
        errno = EINVAL;
        return -1;
    }
    FILETIME ft;
    GetSystemTimePreciseAsFileTime(&ft);
    ULARGE_INTEGER value;
    value.LowPart = ft.dwLowDateTime;
    value.HighPart = ft.dwHighDateTime;
    /* 100ns intervals since 1601-01-01 -> microseconds since 1970-01-01 */
    const ULONGLONG epoch_diff = 116444736000000000ULL;
    ULONGLONG micros = (value.QuadPart - epoch_diff) / 10ULL;
    tv->tv_sec = (long)(micros / 1000000ULL);
    tv->tv_usec = (long)(micros % 1000000ULL);
    return 0;
}

int pi_win32_clock_gettime(int clock_id, struct timespec *ts) {
    if (ts == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (clock_id == CLOCK_MONOTONIC) {
        LARGE_INTEGER freq, counter;
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&counter);
        if (freq.QuadPart <= 0) return -1;
        unsigned long long ns = (unsigned long long)counter.QuadPart * 1000000000ULL / (unsigned long long)freq.QuadPart;
        ts->tv_sec = (time_t)(ns / 1000000000ULL);
        ts->tv_nsec = (long)(ns % 1000000000ULL);
        return 0;
    }
    struct timespec now;
    if (timespec_get(&now, TIME_UTC) == TIME_UTC) {
        *ts = now;
        return 0;
    }
    return -1;
}

int pi_win32_nanosleep(const struct timespec *req, struct timespec *rem) {
    if (rem != NULL) {
        rem->tv_sec = 0;
        rem->tv_nsec = 0;
    }
    if (req == NULL) return -1;
    unsigned long long ms = (unsigned long long)req->tv_sec * 1000ULL +
                            ((unsigned long long)req->tv_nsec + 999999ULL) / 1000000ULL;
    if (ms > 0) Sleep((DWORD)ms);
    return 0;
}

unsigned int sleep(unsigned int seconds) {
    Sleep((DWORD)seconds * 1000U);
    return 0;
}

struct tm *pi_win32_gmtime_r(const time_t *timep, struct tm *result) {
    if (timep == NULL || result == NULL) return NULL;
    return gmtime_s(result, timep) == 0 ? result : NULL;
}

struct tm *pi_win32_localtime_r(const time_t *timep, struct tm *result) {
    if (timep == NULL || result == NULL) return NULL;
    return localtime_s(result, timep) == 0 ? result : NULL;
}

int pi_win32_truncate(const char *path, off_t length) {
    if (path == NULL || length < 0) {
        errno = EINVAL;
        return -1;
    }
    int fd = _open(path, _O_RDWR | _O_BINARY);
    if (fd < 0) return -1;
    int rc = _chsize_s(fd, (__int64)length) == 0 ? 0 : -1;
    int saved = errno;
    _close(fd);
    errno = saved;
    return rc;
}

/* ===================================================================== */
/* Temporary files and paths                                             */
/* ===================================================================== */

static unsigned long pi_win32_rand_state = 0;

static unsigned long pi_win32_rand_next(void) {
    if (pi_win32_rand_state == 0) {
        pi_win32_rand_state = (unsigned long)(GetTickCount64() * 2654435761ULL) ^
                              (unsigned long)GetCurrentProcessId() ^
                              (unsigned long)(uintptr_t)&pi_win32_rand_state;
        if (pi_win32_rand_state == 0) pi_win32_rand_state = 0x9E3779B9UL;
    }
    pi_win32_rand_state = pi_win32_rand_state * 1664525UL + 1013904223UL;
    return (pi_win32_rand_state >> 16) & 0x7FFFFFFFUL;
}

static void pi_win32_fill_template(char *slot) {
    static const char chars[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    for (int i = 0; i < 6; ++i) slot[i] = chars[pi_win32_rand_next() % (sizeof(chars) - 1)];
}

int pi_win32_mkstemp(char *template_name) {
    if (template_name == NULL) return -1;
    size_t len = strlen(template_name);
    if (len < 6 || strcmp(template_name + len - 6, "XXXXXX") != 0) {
        errno = EINVAL;
        return -1;
    }
    char *slot = template_name + len - 6;
    char saved[7];
    memcpy(saved, slot, 7);
    for (int attempt = 0; attempt < 1000; ++attempt) {
        pi_win32_fill_template(slot);
        int fd = _open(template_name, _O_RDWR | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE);
        if (fd >= 0) return fd;
        if (errno != EEXIST) break;
    }
    memcpy(slot, saved, 7);
    return -1;
}

char *pi_win32_mkdtemp(char *template_name) {
    if (template_name == NULL) return NULL;
    size_t len = strlen(template_name);
    if (len < 6 || strcmp(template_name + len - 6, "XXXXXX") != 0) {
        errno = EINVAL;
        return NULL;
    }
    char *slot = template_name + len - 6;
    char saved[7];
    memcpy(saved, slot, 7);
    for (int attempt = 0; attempt < 1000; ++attempt) {
        pi_win32_fill_template(slot);
        if (_mkdir(template_name) == 0) return template_name;
        if (errno != EEXIST) break;
    }
    memcpy(slot, saved, 7);
    return NULL;
}

char *pi_win32_realpath(const char *path, char *resolved) {
    if (path == NULL) return NULL;
    char *buffer = resolved != NULL ? resolved : (char *)malloc(PATH_MAX + 1);
    if (buffer == NULL) return NULL;
    if (_fullpath(buffer, path, PATH_MAX) == NULL) {
        if (resolved == NULL) free(buffer);
        return NULL;
    }
    for (char *p = buffer; *p != '\0'; ++p) {
        if (*p == '\\') *p = '/';
    }
    return buffer;
}

ssize_t pi_win32_readlink(const char *path, char *buffer, size_t size) {
    if (path == NULL || buffer == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (strcmp(path, "/proc/self/exe") != 0 && strcmp(path, "/proc/curproc/exe") != 0) {
        errno = ENOENT;
        return -1;
    }
    char temp[MAX_PATH + 1];
    DWORD len = GetModuleFileNameA(NULL, temp, (DWORD)sizeof(temp));
    if (len == 0 || len >= sizeof(temp)) {
        errno = ENOENT;
        return -1;
    }
    for (DWORD i = 0; i < len; ++i) {
        if (temp[i] == '\\') temp[i] = '/';
    }
    if (size == 0) return -1;
    size_t copy = len < size ? len : size - 1;
    memcpy(buffer, temp, copy);
    buffer[copy] = '\0';
    return (ssize_t)copy;
}

/* ===================================================================== */
/* fnmatch (subset; not used by the core tools but kept for parity)       */
/* ===================================================================== */

static int pi_win32_fnmatch_impl(const char *pattern, const char *text, int flags) {
    while (*pattern != '\0') {
        if (*pattern == '*') {
            while (*pattern == '*') pattern++;
            if (*pattern == '\0') return 0;
            for (const char *t = text;; ++t) {
                if (pi_win32_fnmatch_impl(pattern, t, flags) == 0) return 0;
                if (*t == '\0') break;
                if ((flags & FNM_PATHNAME) && *t == '/') break;
            }
            return FNM_NOMATCH;
        }
        if (*text == '\0') return FNM_NOMATCH;
        if (*pattern == '?') {
            if ((flags & FNM_PATHNAME) && *text == '/') return FNM_NOMATCH;
            pattern++;
            text++;
            continue;
        }
        if (*pattern == '[') {
            const char *p = pattern + 1;
            int negate = 0;
            if (*p == '!' || *p == '^') { negate = 1; p++; }
            int matched = 0;
            int first = 1;
            while (*p != '\0' && (*p != ']' || first)) {
                first = 0;
                unsigned char lo = (unsigned char)*p++;
                if (*p == '-' && p[1] != '\0' && p[1] != ']') {
                    p++;
                    unsigned char hi = (unsigned char)*p++;
                    if ((unsigned char)*text >= lo && (unsigned char)*text <= hi) matched = 1;
                } else if ((unsigned char)*text == lo) {
                    matched = 1;
                }
            }
            if (*p != ']') return FNM_NOMATCH;
            if (matched == negate) return FNM_NOMATCH;
            if ((flags & FNM_PATHNAME) && *text == '/') return FNM_NOMATCH;
            pattern = p + 1;
            text++;
            continue;
        }
        char pc = *pattern;
        char tc = *text;
        if (!(flags & FNM_NOESCAPE) && pc == '\\' && pattern[1] != '\0') {
            pc = *++pattern;
        } else if (!(flags & FNM_NOESCAPE) && pc == '\\' && pattern[1] == '\0') {
            return FNM_NOMATCH;
        }
        if (flags & FNM_CASEFOLD) {
            pc = (char)tolower((unsigned char)pc);
            tc = (char)tolower((unsigned char)tc);
        }
        if (pc != tc) return FNM_NOMATCH;
        pattern++;
        text++;
    }
    return *text == '\0' ? 0 : FNM_NOMATCH;
}

int pi_win32_fnmatch(const char *pattern, const char *text, int flags) {
    if (pattern == NULL || text == NULL) return FNM_NOMATCH;
    return pi_win32_fnmatch_impl(pattern, text, flags);
}

/* ===================================================================== */
/* poll over CRT file descriptors                                        */
/* ===================================================================== */

static short pi_win32_poll_one(int fd, short events) {
    intptr_t raw = _get_osfhandle(fd);
    if (raw == -1) return POLLNVAL;
    HANDLE h = (HANDLE)raw;
    DWORD type = GetFileType(h);
    short rev = 0;
    if (type == FILE_TYPE_PIPE) {
        if (events & POLLIN) {
            DWORD available = 0;
            if (PeekNamedPipe(h, NULL, 0, NULL, &available, NULL)) {
                if (available > 0) rev |= POLLIN;
            } else {
                DWORD err = GetLastError();
                if (err == ERROR_BROKEN_PIPE || err == ERROR_PIPE_NOT_CONNECTED) {
                    /* No more writers: readable EOF. */
                    rev |= POLLIN | POLLHUP;
                }
            }
        }
        if (events & POLLOUT) rev |= POLLOUT;
    } else if (type == FILE_TYPE_CHAR) {
        DWORD mode = 0;
        if (GetConsoleMode(h, &mode)) {
            if (events & POLLIN) {
                DWORD pending = 0;
                if (GetNumberOfConsoleInputEvents(h, &pending)) {
                    if (pending > 0) rev |= POLLIN;
                    else if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) rev |= POLLIN;
                } else {
                    rev |= POLLIN | POLLHUP;
                }
            }
            if (events & POLLOUT) rev |= POLLOUT;
        } else {
            rev |= (short)(events & (POLLIN | POLLOUT));
        }
    } else if (type == FILE_TYPE_DISK) {
        rev |= (short)(events & (POLLIN | POLLOUT));
    } else {
        if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) rev |= (short)(events & (POLLIN | POLLOUT));
    }
    return rev;
}

int poll(struct pollfd *fds, nfds_t nfds, int timeout_ms) {
    ULONGLONG start = GetTickCount64();
    for (;;) {
        int ready = 0;
        for (nfds_t i = 0; i < nfds; ++i) {
            fds[i].revents = 0;
            if (fds[i].fd < 0) continue;
            fds[i].revents = pi_win32_poll_one(fds[i].fd, fds[i].events);
            if (fds[i].revents != 0) ready++;
        }
        if (ready > 0) return ready;
        if (timeout_ms == 0) return 0;
        if (timeout_ms > 0 && (int)(GetTickCount64() - start) >= timeout_ms) return 0;
        Sleep(2);
    }
}

/* ===================================================================== */
/* pthread subset                                                        */
/* ===================================================================== */

typedef struct pi_win32_thread_start {
    void *(*routine)(void *);
    void *arg;
} pi_win32_thread_start_t;

static unsigned __stdcall pi_win32_thread_trampoline(void *param) {
    pi_win32_thread_start_t start = *(pi_win32_thread_start_t *)param;
    free(param);
    start.routine(start.arg);
    return 0;
}

int pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                   void *(*start_routine)(void *), void *arg) {
    if (start_routine == NULL) return -1;
    pi_win32_thread_start_t *start = (pi_win32_thread_start_t *)malloc(sizeof(*start));
    if (start == NULL) return -1;
    start->routine = start_routine;
    start->arg = arg;
    uintptr_t handle = _beginthreadex(NULL, 0, pi_win32_thread_trampoline, start, 0, NULL);
    if (handle == 0) {
        free(start);
        return -1;
    }
    int detached = attr != NULL && attr->detachstate == PTHREAD_CREATE_DETACHED;
    if (detached) {
        CloseHandle((HANDLE)handle);
        if (thread != NULL) *thread = NULL;
    } else if (thread != NULL) {
        *thread = (HANDLE)handle;
    } else {
        CloseHandle((HANDLE)handle);
    }
    return 0;
}

int pthread_join(pthread_t thread, void **retval) {
    if (thread == NULL) return -1;
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    if (retval != NULL) *retval = NULL;
    return 0;
}

int pthread_detach(pthread_t thread) {
    if (thread != NULL) CloseHandle(thread);
    return 0;
}

int pthread_attr_init(pthread_attr_t *attr) {
    if (attr == NULL) return -1;
    attr->detachstate = PTHREAD_CREATE_JOINABLE;
    return 0;
}

int pthread_attr_destroy(pthread_attr_t *attr) {
    (void)attr;
    return 0;
}

int pthread_attr_setdetachstate(pthread_attr_t *attr, int detachstate) {
    if (attr == NULL) return -1;
    attr->detachstate = detachstate;
    return 0;
}

int pthread_mutex_init(pthread_mutex_t *mutex, const void *attr) {
    (void)attr;
    if (mutex == NULL) return -1;
    InitializeSRWLock(mutex);
    return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *mutex) {
    (void)mutex;
    return 0;
}

int pthread_mutex_lock(pthread_mutex_t *mutex) {
    AcquireSRWLockExclusive(mutex);
    return 0;
}

int pthread_mutex_unlock(pthread_mutex_t *mutex) {
    ReleaseSRWLockExclusive(mutex);
    return 0;
}

int pthread_cond_init(pthread_cond_t *cond, const void *attr) {
    (void)attr;
    if (cond == NULL) return -1;
    InitializeConditionVariable(cond);
    return 0;
}

int pthread_cond_destroy(pthread_cond_t *cond) {
    (void)cond;
    return 0;
}

int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex) {
    if (!SleepConditionVariableSRW(cond, mutex, INFINITE, 0)) return -1;
    return 0;
}

int pthread_cond_signal(pthread_cond_t *cond) {
    WakeConditionVariable(cond);
    return 0;
}

int pthread_cond_broadcast(pthread_cond_t *cond) {
    WakeAllConditionVariable(cond);
    return 0;
}

/* ===================================================================== */
/* dirent                                                                */
/* ===================================================================== */

struct pi_win32_dir {
    HANDLE handle;
    WIN32_FIND_DATAA data;
    struct dirent entry;
    int first;
    int finished;
};

DIR *opendir(const char *path) {
    if (path == NULL) return NULL;
    size_t len = strlen(path);
    pi_buf_t pattern;
    pi_buf_init(&pattern);
    pi_buf_append(&pattern, path);
    if (len > 0 && path[len - 1] != '/' && path[len - 1] != '\\') pi_buf_append_char(&pattern, '/');
    pi_buf_append_char(&pattern, '*');
    WIN32_FIND_DATAA data;
    HANDLE handle = FindFirstFileA(pi_buf_cstr(&pattern), &data);
    DWORD error = GetLastError();
    pi_buf_free(&pattern);
    DIR *dir = (DIR *)calloc(1, sizeof(*dir));
    if (dir == NULL) {
        if (handle != INVALID_HANDLE_VALUE) FindClose(handle);
        return NULL;
    }
    if (handle == INVALID_HANDLE_VALUE) {
        if (error == ERROR_FILE_NOT_FOUND) {
            /* Empty directory: valid, but no entries. */
            dir->handle = INVALID_HANDLE_VALUE;
            dir->finished = 1;
            return dir;
        }
        free(dir);
        return NULL;
    }
    dir->handle = handle;
    dir->data = data;
    dir->first = 1;
    return dir;
}

struct dirent *readdir(DIR *dir) {
    if (dir == NULL || dir->finished) return NULL;
    if (dir->first) {
        dir->first = 0;
    } else if (!FindNextFileA(dir->handle, &dir->data)) {
        dir->finished = 1;
        return NULL;
    }
    size_t len = strlen(dir->data.cFileName);
    if (len >= sizeof(dir->entry.d_name)) len = sizeof(dir->entry.d_name) - 1;
    memcpy(dir->entry.d_name, dir->data.cFileName, len);
    dir->entry.d_name[len] = '\0';
    dir->entry.d_type = (unsigned char)((dir->data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 4 : 8);
    return &dir->entry;
}

int closedir(DIR *dir) {
    if (dir == NULL) return -1;
    if (dir->handle != INVALID_HANDLE_VALUE) FindClose(dir->handle);
    free(dir);
    return 0;
}

/* ===================================================================== */
/* Console termios / ioctl                                               */
/* ===================================================================== */

#ifndef ENABLE_VIRTUAL_TERMINAL_INPUT
#define ENABLE_VIRTUAL_TERMINAL_INPUT 0x0200
#endif
#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif
#ifndef DISABLE_NEWLINE_AUTO_RETURN
#define DISABLE_NEWLINE_AUTO_RETURN 0x0008
#endif

static int pi_win32_fd_handle(int fd, HANDLE *out) {
    if (fd < 0) return -1;
    intptr_t raw = _get_osfhandle(fd);
    if (raw == -1) return -1;
    *out = (HANDLE)raw;
    return 0;
}

int tcgetattr(int fd, struct termios *termios_p) {
    if (termios_p == NULL) return -1;
    memset(termios_p, 0, sizeof(*termios_p));
    HANDLE in_handle = INVALID_HANDLE_VALUE;
    int in_ok = 0;
    if (pi_win32_fd_handle(fd, &in_handle) == 0) {
        DWORD mode = 0;
        if (GetConsoleMode(in_handle, &mode)) {
            termios_p->win_in_mode = mode;
            termios_p->has_in_mode = 1;
            in_ok = 1;
        }
    }
    HANDLE out_handle = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD out_mode = 0;
    int out_ok = 0;
    if (out_handle != NULL && out_handle != INVALID_HANDLE_VALUE && GetConsoleMode(out_handle, &out_mode)) {
        termios_p->win_out_mode = out_mode;
        termios_p->has_out_mode = 1;
        out_ok = 1;
    }
    if (!in_ok && !out_ok) {
        errno = ENOTTY;
        return -1;
    }
    termios_p->win_in_cp = (unsigned int)GetConsoleCP();
    termios_p->win_out_cp = (unsigned int)GetConsoleOutputCP();
    termios_p->has_cps = 1;
    /* Canonical flag defaults let tcsetattr tell "saved" from "raw". */
    termios_p->c_iflag = BRKINT | ICRNL | INPCK | ISTRIP | IXON;
    termios_p->c_oflag = OPOST;
    termios_p->c_cflag = CS8;
    termios_p->c_lflag = ECHO | ICANON | IEXTEN | ISIG;
    return 0;
}

int tcsetattr(int fd, int optional_actions, const struct termios *termios_p) {
    (void)optional_actions;
    if (termios_p == NULL) return -1;
    int canonical = (termios_p->c_lflag & (ECHO | ICANON)) != 0;
    int changed = 0;
    HANDLE in_handle = INVALID_HANDLE_VALUE;
    int have_in = pi_win32_fd_handle(fd, &in_handle) == 0 && termios_p->has_in_mode;
    if (have_in) {
        if (canonical) {
            if (SetConsoleMode(in_handle, (DWORD)termios_p->win_in_mode)) changed = 1;
        } else {
            DWORD mode = (DWORD)termios_p->win_in_mode;
            mode &= ~(DWORD)(ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT | ENABLE_MOUSE_INPUT);
            DWORD raw = mode | ENABLE_VIRTUAL_TERMINAL_INPUT | ENABLE_EXTENDED_FLAGS;
            if (SetConsoleMode(in_handle, raw)) changed = 1;
        }
    }
    HANDLE out_handle = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD current_out = 0;
    int have_out = termios_p->has_out_mode && out_handle != NULL && out_handle != INVALID_HANDLE_VALUE &&
                   GetConsoleMode(out_handle, &current_out);
    if (have_out) {
        if (canonical) {
            if (SetConsoleMode(out_handle, (DWORD)termios_p->win_out_mode)) changed = 1;
        } else {
            DWORD raw = current_out | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING |
                         DISABLE_NEWLINE_AUTO_RETURN;
            if (SetConsoleMode(out_handle, raw)) changed = 1;
        }
    }
    if (have_in && termios_p->has_cps) {
        if (canonical) {
            SetConsoleCP((UINT)termios_p->win_in_cp);
            SetConsoleOutputCP((UINT)termios_p->win_out_cp);
        } else {
            SetConsoleCP(CP_UTF8);
            SetConsoleOutputCP(CP_UTF8);
        }
    }
    if (!changed) {
        errno = ENOTTY;
        return -1;
    }
    return 0;
}

int ioctl(int fd, unsigned long request, ...) {
    va_list ap;
    va_start(ap, request);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    if (request == TIOCGWINSZ && arg != NULL) {
        HANDLE handle = INVALID_HANDLE_VALUE;
        if (pi_win32_fd_handle(fd, &handle) == 0) {
            CONSOLE_SCREEN_BUFFER_INFO info;
            if (GetConsoleScreenBufferInfo(handle, &info)) {
                struct winsize *ws = (struct winsize *)arg;
                ws->ws_col = (unsigned short)(info.srWindow.Right - info.srWindow.Left + 1);
                ws->ws_row = (unsigned short)(info.srWindow.Bottom - info.srWindow.Top + 1);
                ws->ws_xpixel = 0;
                ws->ws_ypixel = 0;
                return 0;
            }
        }
    }
    errno = ENOTTY;
    return -1;
}

/* ===================================================================== */
/* Extended regular expressions (POSIX ERE subset)                       */
/* ===================================================================== */

enum {
    REI_CHAR = 1,
    REI_ANY,
    REI_CLASS,
    REI_SPLIT,
    REI_JMP,
    REI_BOL,
    REI_EOL,
    REI_BOUNDARY,
    REI_MATCH
};

typedef struct {
    unsigned char op;
    unsigned char ch;
    unsigned char cls[32];
    int x;
    int y;
} re_inst_t;

typedef enum {
    RN_EMPTY,
    RN_CHAR,
    RN_ANY,
    RN_CLASS,
    RN_BOL,
    RN_EOL,
    RN_BOUNDARY,
    RN_CAT,
    RN_ALT,
    RN_STAR,
    RN_PLUS,
    RN_QUEST,
    RN_REPEAT,
    RN_GROUP
} re_kind_t;

typedef struct re_node {
    re_kind_t kind;
    unsigned char ch;
    unsigned char cls[32];
    int min;
    int max; /* -1 = unbounded */
    struct re_node *left;
    struct re_node *right;
} re_node_t;

typedef struct {
    const char *p;
    int cflags;
    int error;
    int depth;
} re_parser_t;

static void re_cls_set(unsigned char cls[32], unsigned char c) {
    cls[c >> 3] |= (unsigned char)(1u << (c & 7));
}

static int re_cls_test(const unsigned char cls[32], unsigned char c) {
    return (cls[c >> 3] & (unsigned char)(1u << (c & 7))) != 0;
}

static void re_cls_add_raw(unsigned char cls[32], unsigned char c, int icase) {
    re_cls_set(cls, c);
    if (icase) {
        if (c >= 'a' && c <= 'z') re_cls_set(cls, (unsigned char)(c - 'a' + 'A'));
        if (c >= 'A' && c <= 'Z') re_cls_set(cls, (unsigned char)(c - 'A' + 'a'));
    }
}

static void re_cls_add_range(unsigned char cls[32], unsigned char lo, unsigned char hi, int icase) {
    if (hi < lo) {
        unsigned char t = lo;
        lo = hi;
        hi = t;
    }
    for (int c = lo; c <= hi; ++c) re_cls_add_raw(cls, (unsigned char)c, icase);
}

static void re_cls_negate(unsigned char cls[32]) {
    for (int c = 0; c < 256; ++c) {
        if (re_cls_test(cls, (unsigned char)c)) {
            cls[c >> 3] &= (unsigned char)~(1u << (c & 7));
        } else {
            cls[c >> 3] |= (unsigned char)(1u << (c & 7));
        }
    }
}

static int re_is_word(unsigned char c) {
    return isalnum(c) || c == '_';
}

static re_node_t *re_node_new(re_kind_t kind) {
    re_node_t *node = (re_node_t *)calloc(1, sizeof(*node));
    if (node == NULL) return NULL;
    node->kind = kind;
    return node;
}

static void re_node_free(re_node_t *node) {
    if (node == NULL) return;
    re_node_free(node->left);
    re_node_free(node->right);
    free(node);
}

static void re_add_posix_class(unsigned char cls[32], const char *name, size_t len, int icase) {
    for (int c = 0; c < 256; ++c) {
        int match = 0;
        unsigned char uc = (unsigned char)c;
        if (len == 5 && strncmp(name, "alpha", 5) == 0) match = isalpha(uc);
        else if (len == 5 && strncmp(name, "digit", 5) == 0) match = isdigit(uc);
        else if (len == 5 && strncmp(name, "alnum", 5) == 0) match = isalnum(uc);
        else if (len == 5 && strncmp(name, "space", 5) == 0) match = isspace(uc);
        else if (len == 5 && strncmp(name, "upper", 5) == 0) match = isupper(uc);
        else if (len == 5 && strncmp(name, "lower", 5) == 0) match = islower(uc);
        else if (len == 6 && strncmp(name, "xdigit", 6) == 0) match = isxdigit(uc);
        else if (len == 5 && strncmp(name, "punct", 5) == 0) match = ispunct(uc);
        else if (len == 5 && strncmp(name, "print", 5) == 0) match = isprint(uc);
        else if (len == 5 && strncmp(name, "graph", 5) == 0) match = isgraph(uc);
        else if (len == 5 && strncmp(name, "cntrl", 5) == 0) match = iscntrl(uc);
        else if (len == 5 && strncmp(name, "blank", 5) == 0) match = (uc == ' ' || uc == '\t');
        else if (len == 4 && strncmp(name, "word", 4) == 0) match = re_is_word(uc);
        if (match) re_cls_set(cls, uc);
    }
    if (icase) {
        /* Classes such as [[:upper:]] become case-insensitive when requested. */
        if (len == 5 && (strncmp(name, "upper", 5) == 0 || strncmp(name, "lower", 5) == 0)) {
            re_cls_add_range(cls, 'a', 'z', 1);
            re_cls_add_range(cls, 'A', 'Z', 1);
        }
    }
}

static int re_escape_class(unsigned char cls[32], char code, int negate, int icase) {
    memset(cls, 0, 32);
    switch (code) {
        case 'd': re_cls_add_range(cls, '0', '9', 0); break;
        case 'w': re_cls_add_raw(cls, '_', 0); re_cls_add_range(cls, '0', '9', 0);
                  re_cls_add_range(cls, 'a', 'z', icase); re_cls_add_range(cls, 'A', 'Z', icase); break;
        case 's': re_cls_add_raw(cls, ' ', 0); re_cls_add_raw(cls, '\t', 0); re_cls_add_raw(cls, '\n', 0);
                  re_cls_add_raw(cls, '\r', 0); re_cls_add_raw(cls, '\f', 0); re_cls_add_raw(cls, '\v', 0); break;
        default: return 0;
    }
    if (negate) re_cls_negate(cls);
    return 1;
}

static char re_unescape_char(char c) {
    switch (c) {
        case 'n': return '\n';
        case 'r': return '\r';
        case 't': return '\t';
        case 'f': return '\f';
        case 'v': return '\v';
        case 'a': return '\a';
        default: return c;
    }
}

static int re_parse_class(re_parser_t *ps, unsigned char cls[32]) {
    const char *p = ps->p; /* points at '[' */
    p++;
    int negate = 0;
    if (*p == '^') {
        negate = 1;
        p++;
    }
    int first = 1;
    while (*p != '\0') {
        if (*p == ']' && !first) {
            p++;
            if (negate) re_cls_negate(cls);
            ps->p = p;
            return 1;
        }
        first = 0;
        if (p[0] == '[' && p[1] == ':') {
            const char *end = strstr(p + 2, ":]");
            if (end != NULL) {
                re_add_posix_class(cls, p + 2, (size_t)(end - (p + 2)), (ps->cflags & REG_ICASE) != 0);
                p = end + 2;
                continue;
            }
        }
        unsigned char lo;
        if (*p == '\\' && p[1] != '\0') {
            char code = p[1];
            if (code == 'd' || code == 'D' || code == 'w' || code == 'W' || code == 's' || code == 'S') {
                unsigned char extra[32];
                re_escape_class(extra, (char)tolower((unsigned char)code), isupper((unsigned char)code),
                                (ps->cflags & REG_ICASE) != 0);
                for (int i = 0; i < 32; ++i) cls[i] |= extra[i];
                p += 2;
                continue;
            }
            lo = (unsigned char)re_unescape_char(code);
            p += 2;
        } else {
            lo = (unsigned char)*p++;
        }
        if (*p == '-' && p[1] != '\0' && p[1] != ']') {
            p++;
            unsigned char hi;
            if (*p == '\\' && p[1] != '\0') {
                hi = (unsigned char)re_unescape_char(p[1]);
                p += 2;
            } else {
                hi = (unsigned char)*p++;
            }
            re_cls_add_range(cls, lo, hi, (ps->cflags & REG_ICASE) != 0);
        } else {
            re_cls_add_raw(cls, lo, (ps->cflags & REG_ICASE) != 0);
        }
    }
    ps->error = 1;
    return 0;
}

static re_node_t *re_parse_alt(re_parser_t *ps, int depth);

static re_node_t *re_parse_atom(re_parser_t *ps, int depth) {
    char c = *ps->p;
    if (c == '\0') return NULL;
    if (c == '(') {
        if (depth > 64) {
            ps->error = 1;
            return NULL;
        }
        ps->p++;
        re_node_t *inner = re_parse_alt(ps, depth + 1);
        if (inner == NULL) return NULL;
        if (*ps->p != ')') {
            ps->error = 1;
            re_node_free(inner);
            return NULL;
        }
        ps->p++;
        re_node_t *group = re_node_new(RN_GROUP);
        if (group == NULL) {
            re_node_free(inner);
            return NULL;
        }
        group->left = inner;
        return group;
    }
    if (c == '[') {
        re_node_t *node = re_node_new(RN_CLASS);
        if (node == NULL) return NULL;
        if (!re_parse_class(ps, node->cls)) {
            re_node_free(node);
            return NULL;
        }
        return node;
    }
    if (c == '.') {
        ps->p++;
        return re_node_new(RN_ANY);
    }
    if (c == '^') {
        ps->p++;
        return re_node_new(RN_BOL);
    }
    if (c == '$') {
        ps->p++;
        return re_node_new(RN_EOL);
    }
    if (c == '\\') {
        ps->p++;
        char code = *ps->p;
        if (code == '\0') {
            ps->error = 1;
            return NULL;
        }
        ps->p++;
        if (code == 'd' || code == 'D' || code == 'w' || code == 'W' || code == 's' || code == 'S') {
            re_node_t *node = re_node_new(RN_CLASS);
            if (node == NULL) return NULL;
            re_escape_class(node->cls, (char)tolower((unsigned char)code), isupper((unsigned char)code),
                            (ps->cflags & REG_ICASE) != 0);
            return node;
        }
        if (code == 'b' || code == 'B') {
            re_node_t *node = re_node_new(RN_BOUNDARY);
            if (node == NULL) return NULL;
            if (code == 'B') {
                node->min = 1; /* negated boundary */
            }
            return node;
        }
        re_node_t *node = re_node_new(RN_CHAR);
        if (node == NULL) return NULL;
        node->ch = (unsigned char)re_unescape_char(code);
        return node;
    }
    ps->p++;
    re_node_t *node = re_node_new(RN_CHAR);
    if (node == NULL) return NULL;
    node->ch = (unsigned char)c;
    return node;
}

static re_node_t *re_parse_repeat(re_parser_t *ps, int depth) {
    re_node_t *atom = re_parse_atom(ps, depth);
    if (atom == NULL) return NULL;
    for (;;) {
        char c = *ps->p;
        re_kind_t kind;
        if (c == '*') kind = RN_STAR;
        else if (c == '+') kind = RN_PLUS;
        else if (c == '?') kind = RN_QUEST;
        else if (c == '{') {
            const char *save = ps->p;
            const char *q = ps->p + 1;
            int min = 0, max = 0, has_min = 0, has_max = 0;
            while (isdigit((unsigned char)*q)) { min = min * 10 + (*q - '0'); q++; has_min = 1; }
            if (has_min) {
                if (*q == ',') {
                    q++;
                    while (isdigit((unsigned char)*q)) { max = max * 10 + (*q - '0'); q++; has_max = 1; }
                    if (!has_max) max = -1;
                } else {
                    max = min;
                    has_max = 1;
                }
                if (*q == '}' && min <= 1000 && (max == -1 || max <= 1000) && (max == -1 || max >= min)) {
                    ps->p = q + 1;
                    re_node_t *rep = re_node_new(RN_REPEAT);
                    if (rep == NULL) { re_node_free(atom); return NULL; }
                    rep->left = atom;
                    rep->min = min;
                    rep->max = max;
                    atom = rep;
                    if (*ps->p == '?') ps->p++; /* non-greedy marker: existence is unaffected */
                    continue;
                }
            }
            ps->p = save;
            break;
        } else {
            break;
        }
        ps->p++;
        re_node_t *quant = re_node_new(kind);
        if (quant == NULL) { re_node_free(atom); return NULL; }
        quant->left = atom;
        atom = quant;
        if (*ps->p == '?') ps->p++; /* non-greedy marker */
    }
    return atom;
}

static re_node_t *re_parse_concat(re_parser_t *ps, int depth) {
    re_node_t *result = NULL;
    for (;;) {
        char c = *ps->p;
        if (c == '\0' || c == '|') break;
        if (c == ')') {
            if (depth == 0) {
                ps->error = 1;
                re_node_free(result);
                return NULL;
            }
            break;
        }
        re_node_t *atom = re_parse_repeat(ps, depth);
        if (atom == NULL) {
            re_node_free(result);
            return NULL;
        }
        if (result == NULL) {
            result = atom;
        } else {
            re_node_t *cat = re_node_new(RN_CAT);
            if (cat == NULL) {
                re_node_free(result);
                re_node_free(atom);
                return NULL;
            }
            cat->left = result;
            cat->right = atom;
            result = cat;
        }
    }
    if (result == NULL) result = re_node_new(RN_EMPTY);
    return result;
}

static re_node_t *re_parse_alt(re_parser_t *ps, int depth) {
    re_node_t *left = re_parse_concat(ps, depth);
    if (left == NULL) return NULL;
    while (*ps->p == '|') {
        ps->p++;
        re_node_t *right = re_parse_concat(ps, depth);
        if (right == NULL) {
            re_node_free(left);
            return NULL;
        }
        re_node_t *alt = re_node_new(RN_ALT);
        if (alt == NULL) {
            re_node_free(left);
            re_node_free(right);
            return NULL;
        }
        alt->left = left;
        alt->right = right;
        left = alt;
    }
    return left;
}

typedef struct {
    re_inst_t *inst;
    size_t count;
    size_t cap;
    int error;
} re_prog_t;

static int re_emit(re_prog_t *prog, re_inst_t inst) {
    if (prog->count == prog->cap) {
        size_t cap = prog->cap == 0 ? 64 : prog->cap * 2;
        re_inst_t *grown = (re_inst_t *)realloc(prog->inst, cap * sizeof(*grown));
        if (grown == NULL) {
            prog->error = 1;
            return -1;
        }
        prog->inst = grown;
        prog->cap = cap;
    }
    prog->inst[prog->count] = inst;
    return (int)prog->count++;
}

static void re_compile(re_prog_t *prog, re_node_t *node) {
    if (node == NULL || prog->error) return;
    re_inst_t inst;
    memset(&inst, 0, sizeof(inst));
    switch (node->kind) {
        case RN_EMPTY:
            break;
        case RN_CHAR:
            inst.op = REI_CHAR;
            inst.ch = node->ch;
            re_emit(prog, inst);
            break;
        case RN_ANY:
            inst.op = REI_ANY;
            re_emit(prog, inst);
            break;
        case RN_CLASS:
            inst.op = REI_CLASS;
            memcpy(inst.cls, node->cls, 32);
            re_emit(prog, inst);
            break;
        case RN_BOL:
            inst.op = REI_BOL;
            re_emit(prog, inst);
            break;
        case RN_EOL:
            inst.op = REI_EOL;
            re_emit(prog, inst);
            break;
        case RN_BOUNDARY:
            inst.op = REI_BOUNDARY;
            inst.ch = node->min != 0 ? 1 : 0;
            re_emit(prog, inst);
            break;
        case RN_CAT:
            re_compile(prog, node->left);
            re_compile(prog, node->right);
            break;
        case RN_ALT: {
            inst.op = REI_SPLIT;
            int split = re_emit(prog, inst);
            int left_start = (int)prog->count;
            re_compile(prog, node->left);
            inst.op = REI_JMP;
            inst.x = 0;
            int jump = re_emit(prog, inst);
            int right_start = (int)prog->count;
            re_compile(prog, node->right);
            int end = (int)prog->count;
            if (split >= 0) { prog->inst[split].x = left_start; prog->inst[split].y = right_start; }
            if (jump >= 0) prog->inst[jump].x = end;
            break;
        }
        case RN_STAR: {
            int start = (int)prog->count;
            inst.op = REI_SPLIT;
            int split = re_emit(prog, inst);
            int body = (int)prog->count;
            re_compile(prog, node->left);
            inst.op = REI_JMP;
            inst.x = start;
            re_emit(prog, inst);
            int end = (int)prog->count;
            if (split >= 0) { prog->inst[split].x = body; prog->inst[split].y = end; }
            break;
        }
        case RN_PLUS: {
            int start = (int)prog->count;
            re_compile(prog, node->left);
            inst.op = REI_SPLIT;
            int split = re_emit(prog, inst);
            int end = (int)prog->count;
            if (split >= 0) { prog->inst[split].x = start; prog->inst[split].y = end; }
            break;
        }
        case RN_QUEST: {
            inst.op = REI_SPLIT;
            int split = re_emit(prog, inst);
            int body = (int)prog->count;
            re_compile(prog, node->left);
            int end = (int)prog->count;
            if (split >= 0) { prog->inst[split].x = body; prog->inst[split].y = end; }
            break;
        }
        case RN_REPEAT: {
            for (int i = 0; i < node->min && !prog->error; ++i) re_compile(prog, node->left);
            if (node->max < 0) {
                re_node_t star = *node;
                star.kind = RN_STAR;
                re_compile(prog, &star);
            } else {
                for (int i = node->min; i < node->max && !prog->error; ++i) {
                    re_node_t quest = *node;
                    quest.kind = RN_QUEST;
                    re_compile(prog, &quest);
                }
            }
            break;
        }
        case RN_GROUP:
            re_compile(prog, node->left);
            break;
    }
}

typedef struct {
    const re_inst_t *inst;
    size_t count;
    const char *text;
    size_t len;
    int icase;
    unsigned char *visited;
    size_t stride;
    int depth;
    int max_depth;
} re_vm_t;

static int re_char_eq(unsigned char a, unsigned char b, int icase) {
    if (a == b) return 1;
    if (!icase) return 0;
    return tolower(a) == tolower(b);
}

static int re_exec_at(re_vm_t *vm, size_t pc, size_t pos) {
    if (vm->depth > vm->max_depth) return 0;
    size_t index = pc * vm->stride + pos;
    if (vm->visited[index]) return 0;
    vm->visited[index] = 1;
    for (;;) {
        const re_inst_t *in = &vm->inst[pc];
        switch (in->op) {
            case REI_CHAR:
                if (pos < vm->len && re_char_eq((unsigned char)vm->text[pos], in->ch, vm->icase)) {
                    pos++;
                    pc++;
                    continue;
                }
                return 0;
            case REI_ANY:
                if (pos < vm->len) {
                    pos++;
                    pc++;
                    continue;
                }
                return 0;
            case REI_CLASS:
                if (pos < vm->len && re_cls_test(in->cls, (unsigned char)vm->text[pos])) {
                    pos++;
                    pc++;
                    continue;
                }
                return 0;
            case REI_BOL:
                if (pos == 0) {
                    pc++;
                    continue;
                }
                return 0;
            case REI_EOL:
                if (pos == vm->len) {
                    pc++;
                    continue;
                }
                return 0;
            case REI_BOUNDARY: {
                int before = pos > 0 && re_is_word((unsigned char)vm->text[pos - 1]);
                int after = pos < vm->len && re_is_word((unsigned char)vm->text[pos]);
                int boundary = before != after;
                if (in->ch ? !boundary : boundary) {
                    pc++;
                    continue;
                }
                return 0;
            }
            case REI_JMP:
                pc = (size_t)in->x;
                continue;
            case REI_SPLIT: {
                vm->depth++;
                int matched = re_exec_at(vm, (size_t)in->x, pos);
                vm->depth--;
                if (matched) return 1;
                pc = (size_t)in->y;
                continue;
            }
            case REI_MATCH:
                return 1;
            default:
                return 0;
        }
    }
}

typedef struct {
    re_inst_t *inst;
    size_t count;
    int icase;
} re_impl_t;

int regcomp(regex_t *preg, const char *pattern, int cflags) {
    if (preg == NULL || pattern == NULL) return REG_BADPAT;
    memset(preg, 0, sizeof(*preg));
    preg->flags = cflags;
    re_parser_t parser;
    memset(&parser, 0, sizeof(parser));
    parser.p = pattern;
    parser.cflags = cflags;
    re_node_t *root = re_parse_alt(&parser, 0);
    if (root == NULL || parser.error || *parser.p != '\0') {
        re_node_free(root);
        return REG_BADPAT;
    }
    re_prog_t prog;
    memset(&prog, 0, sizeof(prog));
    re_compile(&prog, root);
    re_node_free(root);
    if (prog.error) {
        free(prog.inst);
        return REG_ESPACE;
    }
    re_inst_t match;
    memset(&match, 0, sizeof(match));
    match.op = REI_MATCH;
    if (re_emit(&prog, match) < 0) {
        free(prog.inst);
        return REG_ESPACE;
    }
    re_impl_t *impl = (re_impl_t *)malloc(sizeof(*impl));
    if (impl == NULL) {
        free(prog.inst);
        return REG_ESPACE;
    }
    impl->inst = prog.inst;
    impl->count = prog.count;
    impl->icase = (cflags & REG_ICASE) != 0;
    preg->impl = impl;
    return 0;
}

int regexec(const regex_t *preg, const char *text, size_t nmatch,
            regmatch_t pmatch[], int eflags) {
    (void)eflags;
    if (preg == NULL || preg->impl == NULL || text == NULL) return REG_NOMATCH;
    const re_impl_t *impl = (const re_impl_t *)preg->impl;
    size_t len = strlen(text);
    size_t stride = len + 1;
    unsigned char *visited = (unsigned char *)malloc(impl->count * stride);
    if (visited == NULL) return REG_ESPACE;
    re_vm_t vm;
    memset(&vm, 0, sizeof(vm));
    vm.inst = impl->inst;
    vm.count = impl->count;
    vm.text = text;
    vm.len = len;
    vm.icase = impl->icase;
    vm.visited = visited;
    vm.stride = stride;
    vm.max_depth = (int)(len * 4 + 4096);
    int matched = 0;
    for (size_t start = 0; start <= len && !matched; ++start) {
        memset(visited, 0, impl->count * stride);
        vm.depth = 0;
        if (re_exec_at(&vm, 0, start)) {
            matched = 1;
            if (nmatch > 0 && pmatch != NULL) {
                memset(pmatch, 0, nmatch * sizeof(regmatch_t));
                pmatch[0].rm_so = (regoff_t)start;
                pmatch[0].rm_eo = (regoff_t)len;
            }
        }
    }
    free(visited);
    return matched ? 0 : REG_NOMATCH;
}

void regfree(regex_t *preg) {
    if (preg == NULL) return;
    re_impl_t *impl = (re_impl_t *)preg->impl;
    if (impl != NULL) {
        free(impl->inst);
        free(impl);
    }
    preg->impl = NULL;
}

#endif /* _WIN32 && _MSC_VER */
