#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pi/base/pi_process.h"
#include "pi/base/pi_util.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

void pi_exec_result_init(pi_exec_result_t *result) {
    memset(result, 0, sizeof(*result));
    result->exit_code = -1;
}

void pi_exec_result_free(pi_exec_result_t *result) {
    free(result->output);
    free(result->error);
    memset(result, 0, sizeof(*result));
    result->exit_code = -1;
}

#if defined(_WIN32) && defined(_MSC_VER)

/* ===================================================================== */
/* Windows process implementation                                        */
/* ===================================================================== */

typedef struct pi_win32_proc_entry {
    pid_t pid;
    HANDLE handle;
} pi_win32_proc_entry_t;

static SRWLOCK pi_win32_proc_lock = SRWLOCK_INIT;
static pi_win32_proc_entry_t *pi_win32_procs = NULL;
static size_t pi_win32_proc_count = 0;
static size_t pi_win32_proc_cap = 0;

static void pi_win32_proc_register(pid_t pid, HANDLE handle) {
    AcquireSRWLockExclusive(&pi_win32_proc_lock);
    if (pi_win32_proc_count == pi_win32_proc_cap) {
        size_t cap = pi_win32_proc_cap == 0 ? 16 : pi_win32_proc_cap * 2;
        pi_win32_proc_entry_t *grown = (pi_win32_proc_entry_t *)realloc(pi_win32_procs, cap * sizeof(*grown));
        if (grown == NULL) {
            ReleaseSRWLockExclusive(&pi_win32_proc_lock);
            CloseHandle(handle);
            return;
        }
        pi_win32_procs = grown;
        pi_win32_proc_cap = cap;
    }
    pi_win32_procs[pi_win32_proc_count].pid = pid;
    pi_win32_procs[pi_win32_proc_count].handle = handle;
    pi_win32_proc_count++;
    ReleaseSRWLockExclusive(&pi_win32_proc_lock);
}

static HANDLE pi_win32_proc_unregister(pid_t pid) {
    HANDLE handle = NULL;
    AcquireSRWLockExclusive(&pi_win32_proc_lock);
    for (size_t i = 0; i < pi_win32_proc_count; ++i) {
        if (pi_win32_procs[i].pid == pid) {
            handle = pi_win32_procs[i].handle;
            pi_win32_procs[i] = pi_win32_procs[--pi_win32_proc_count];
            break;
        }
    }
    ReleaseSRWLockExclusive(&pi_win32_proc_lock);
    return handle;
}

int pi_process_terminate(pid_t pid) {
    HANDLE handle = NULL;
    AcquireSRWLockShared(&pi_win32_proc_lock);
    for (size_t i = 0; i < pi_win32_proc_count; ++i) {
        if (pi_win32_procs[i].pid == pid) {
            handle = pi_win32_procs[i].handle;
            break;
        }
    }
    ReleaseSRWLockShared(&pi_win32_proc_lock);
    if (handle == NULL) return -1;
    return TerminateProcess(handle, 1) ? 0 : -1;
}

int pi_win32_kill(int pid, int sig) {
    (void)sig;
    if (pid < 0) pid = -pid;
    return pi_process_terminate((pid_t)pid);
}

pid_t waitpid(pid_t pid, int *status, int options) {
    (void)options;
    int code = -1;
    if (pi_process_wait(pid, &code) != 0) return -1;
    if (status != NULL) *status = code;
    return pid;
}

static int pi_win32_append_quoted_arg(pi_buf_t *buf, const char *arg) {
    if (arg == NULL) return 0;
    if (buf->len > 0) pi_buf_append_char(buf, ' ');
    int need_quotes = arg[0] == '\0' || strpbrk(arg, " \t\n\v\"") != NULL;
    if (!need_quotes) return pi_buf_append(buf, arg);
    pi_buf_append_char(buf, '"');
    size_t backslashes = 0;
    for (const char *p = arg;; ++p) {
        if (*p == '\\') {
            backslashes++;
            continue;
        }
        if (*p == '"') {
            for (size_t i = 0; i < backslashes * 2 + 1; ++i) pi_buf_append_char(buf, '\\');
            backslashes = 0;
            pi_buf_append_char(buf, '"');
            continue;
        }
        if (*p == '\0') {
            for (size_t i = 0; i < backslashes * 2; ++i) pi_buf_append_char(buf, '\\');
            break;
        }
        for (size_t i = 0; i < backslashes; ++i) pi_buf_append_char(buf, '\\');
        backslashes = 0;
        pi_buf_append_char(buf, *p);
    }
    pi_buf_append_char(buf, '"');
    return 1;
}

static int pi_win32_build_command_line(const char *const argv[], pi_buf_t *out) {
    if (argv == NULL || argv[0] == NULL) return -1;
    for (size_t i = 0; argv[i] != NULL; ++i) {
        pi_win32_append_quoted_arg(out, argv[i]);
    }
    return 0;
}

static int pi_win32_start_process(const char *cmdline, const char *cwd,
                                  HANDLE child_in, HANDLE child_out, HANDLE child_err,
                                  pid_t *pid_out) {
    if (child_in != NULL && child_in != INVALID_HANDLE_VALUE)
        SetHandleInformation(child_in, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    if (child_out != NULL && child_out != INVALID_HANDLE_VALUE)
        SetHandleInformation(child_out, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    if (child_err != NULL && child_err != INVALID_HANDLE_VALUE)
        SetHandleInformation(child_err, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    STARTUPINFOA si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = child_in;
    si.hStdOutput = child_out;
    si.hStdError = child_err;
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    char *mutable_cmdline = pi_strdup(cmdline);
    DWORD flags = CREATE_NO_WINDOW;
    BOOL ok = CreateProcessA(NULL, mutable_cmdline, NULL, NULL, TRUE, flags, NULL,
                             cwd != NULL && cwd[0] != '\0' ? cwd : NULL, &si, &pi);
    DWORD error = GetLastError();
    free(mutable_cmdline);
    if (child_in != NULL && child_in != INVALID_HANDLE_VALUE)
        SetHandleInformation(child_in, HANDLE_FLAG_INHERIT, 0);
    if (child_out != NULL && child_out != INVALID_HANDLE_VALUE)
        SetHandleInformation(child_out, HANDLE_FLAG_INHERIT, 0);
    if (child_err != NULL && child_err != INVALID_HANDLE_VALUE)
        SetHandleInformation(child_err, HANDLE_FLAG_INHERIT, 0);
    if (!ok) {
        errno = (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) ? ENOENT : EINVAL;
        return -1;
    }
    CloseHandle(pi.hThread);
    pi_win32_proc_register((pid_t)pi.dwProcessId, pi.hProcess);
    if (pid_out != NULL) *pid_out = (pid_t)pi.dwProcessId;
    return 0;
}

static void pi_win32_make_non_inheritable(int fd) {
    if (fd < 0) return;
    intptr_t raw = _get_osfhandle(fd);
    if (raw != -1) SetHandleInformation((HANDLE)raw, HANDLE_FLAG_INHERIT, 0);
}

int pi_process_spawn(const char *const argv[], const char *cwd,
                     int *stdin_fd, int *stdout_fd, int *stderr_fd, pid_t *pid) {
    if (argv == NULL || argv[0] == NULL) return -1;
    int in_pipe[2] = {-1, -1};
    int out_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    if (_pipe(in_pipe, 65536, _O_BINARY | _O_NOINHERIT) != 0) return -1;
    if (_pipe(out_pipe, 65536, _O_BINARY | _O_NOINHERIT) != 0) {
        _close(in_pipe[0]); _close(in_pipe[1]);
        return -1;
    }
    if (_pipe(err_pipe, 65536, _O_BINARY | _O_NOINHERIT) != 0) {
        _close(in_pipe[0]); _close(in_pipe[1]);
        _close(out_pipe[0]); _close(out_pipe[1]);
        return -1;
    }
    for (int i = 0; i < 2; ++i) {
        pi_win32_make_non_inheritable(in_pipe[i]);
        pi_win32_make_non_inheritable(out_pipe[i]);
        pi_win32_make_non_inheritable(err_pipe[i]);
    }
    pi_buf_t cmdline;
    pi_buf_init(&cmdline);
    pi_win32_build_command_line(argv, &cmdline);
    HANDLE child_in = (HANDLE)_get_osfhandle(in_pipe[0]);
    HANDLE child_out = (HANDLE)_get_osfhandle(out_pipe[1]);
    HANDLE child_err = (HANDLE)_get_osfhandle(err_pipe[1]);
    int rc = pi_win32_start_process(pi_buf_cstr(&cmdline), cwd, child_in, child_out, child_err, pid);
    pi_buf_free(&cmdline);
    /* Parent never uses the child sides of the pipes. */
    _close(in_pipe[0]);
    _close(out_pipe[1]);
    _close(err_pipe[1]);
    if (rc != 0) {
        _close(in_pipe[1]);
        _close(out_pipe[0]);
        _close(err_pipe[0]);
        return -1;
    }
    if (stdin_fd != NULL) *stdin_fd = in_pipe[1]; else _close(in_pipe[1]);
    if (stdout_fd != NULL) *stdout_fd = out_pipe[0]; else _close(out_pipe[0]);
    if (stderr_fd != NULL) *stderr_fd = err_pipe[0]; else _close(err_pipe[0]);
    return 0;
}

int pi_process_wait(pid_t pid, int *exit_code) {
    HANDLE handle = pi_win32_proc_unregister(pid);
    if (handle == NULL) return -1;
    WaitForSingleObject(handle, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(handle, &code);
    CloseHandle(handle);
    if (exit_code != NULL) *exit_code = (int)code;
    return 0;
}

static int pi_win32_exec_run_cmdline(const char *cmdline, const char *cwd,
                                     const char *input, size_t input_len,
                                     uint64_t timeout_ms, pi_exec_result_t *result) {
    pi_exec_result_init(result);
    char *input_path = NULL;
    HANDLE child_in = INVALID_HANDLE_VALUE;
    if (input != NULL && input_len > 0) {
        input_path = pi_make_temp_file("pi-stdin-");
        if (input_path == NULL) return -1;
        if (pi_write_file(input_path, input, input_len) != 0) {
            free(input_path);
            return -1;
        }
        child_in = CreateFileA(input_path, GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    } else {
        child_in = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    }
    if (child_in == INVALID_HANDLE_VALUE) {
        if (input_path != NULL) { _unlink(input_path); free(input_path); }
        return -1;
    }
    int out_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    if (_pipe(out_pipe, 65536, _O_BINARY | _O_NOINHERIT) != 0 ||
        _pipe(err_pipe, 65536, _O_BINARY | _O_NOINHERIT) != 0) {
        if (out_pipe[0] >= 0) { _close(out_pipe[0]); _close(out_pipe[1]); }
        if (err_pipe[0] >= 0) { _close(err_pipe[0]); _close(err_pipe[1]); }
        CloseHandle(child_in);
        if (input_path != NULL) { _unlink(input_path); free(input_path); }
        return -1;
    }
    for (int i = 0; i < 2; ++i) {
        pi_win32_make_non_inheritable(out_pipe[i]);
        pi_win32_make_non_inheritable(err_pipe[i]);
    }
    HANDLE child_out = (HANDLE)_get_osfhandle(out_pipe[1]);
    HANDLE child_err = (HANDLE)_get_osfhandle(err_pipe[1]);
    pid_t pid = -1;
    int rc = pi_win32_start_process(cmdline, cwd, child_in, child_out, child_err, &pid);
    CloseHandle(child_in);
    _close(out_pipe[1]);
    _close(err_pipe[1]);
    if (rc != 0) {
        _close(out_pipe[0]);
        _close(err_pipe[0]);
        if (input_path != NULL) { _unlink(input_path); free(input_path); }
        return -1;
    }
    int out_fd = out_pipe[0];
    int err_fd = err_pipe[0];
    pi_buf_t out_buf, err_buf;
    pi_buf_init(&out_buf);
    pi_buf_init(&err_buf);
    uint64_t start = pi_monotonic_ms();
    bool timed_out = false;
    int out_open = 1, err_open = 1;
    while (out_open || err_open) {
        uint64_t now = pi_monotonic_ms();
        if (timeout_ms > 0 && now - start > timeout_ms) {
            timed_out = true;
            pi_process_terminate(pid);
            break;
        }
        int slice = 100;
        if (timeout_ms > 0) {
            uint64_t remaining = timeout_ms > (now - start) ? timeout_ms - (now - start) : 0;
            if (remaining < (uint64_t)slice) slice = (int)remaining;
            if (slice < 1) slice = 1;
        }
        struct pollfd fds[2];
        int count = 0;
        if (out_open) { fds[count].fd = out_fd; fds[count].events = POLLIN; fds[count].revents = 0; count++; }
        if (err_open) { fds[count].fd = err_fd; fds[count].events = POLLIN; fds[count].revents = 0; count++; }
        int ready = poll(fds, (nfds_t)count, slice);
        if (ready < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (ready == 0) continue;
        int index = 0;
        if (out_open) {
            short rev = fds[index++].revents;
            if (rev & (POLLIN | POLLHUP | POLLERR)) {
                char chunk[8192];
                int n = _read(out_fd, chunk, sizeof(chunk));
                if (n > 0) pi_buf_append_n(&out_buf, chunk, (size_t)n);
                else if (n == 0 || (errno != EAGAIN && errno != EINTR)) { _close(out_fd); out_fd = -1; out_open = 0; }
            }
        }
        if (err_open) {
            short rev = fds[index++].revents;
            if (rev & (POLLIN | POLLHUP | POLLERR)) {
                char chunk[8192];
                int n = _read(err_fd, chunk, sizeof(chunk));
                if (n > 0) pi_buf_append_n(&err_buf, chunk, (size_t)n);
                else if (n == 0 || (errno != EAGAIN && errno != EINTR)) { _close(err_fd); err_fd = -1; err_open = 0; }
            }
        }
    }
    if (out_open && out_fd >= 0) _close(out_fd);
    if (err_open && err_fd >= 0) _close(err_fd);
    int exit_code = -1;
    pi_process_wait(pid, &exit_code);
    if (input_path != NULL) { _unlink(input_path); free(input_path); }
    result->output = pi_buf_steal(&out_buf);
    result->error = pi_buf_steal(&err_buf);
    result->output_len = strlen(result->output);
    result->error_len = strlen(result->error);
    result->timed_out = timed_out;
    if (timed_out) {
        result->exit_code = 128 + 9;
        result->signalled = true;
    } else {
        result->exit_code = exit_code;
    }
    return timed_out ? -2 : 0;
}

int pi_exec_run(const char *const argv[], const char *cwd,
                const char *input, size_t input_len,
                uint64_t timeout_ms, pi_exec_result_t *result) {
    pi_exec_result_init(result);
    if (argv == NULL || argv[0] == NULL) return -1;
    pi_buf_t cmdline;
    pi_buf_init(&cmdline);
    pi_win32_build_command_line(argv, &cmdline);
    int rc = pi_win32_exec_run_cmdline(pi_buf_cstr(&cmdline), cwd, input, input_len, timeout_ms, result);
    pi_buf_free(&cmdline);
    return rc;
}

int pi_shell_run(const char *command, const char *cwd,
                 uint64_t timeout_ms, pi_exec_result_t *result) {
    const char *shell = getenv("SHELL");
    if (shell != NULL && shell[0] != '\0') {
        const char *argv[] = {shell, "-c", command, NULL};
        return pi_exec_run(argv, cwd, NULL, 0, timeout_ms, result);
    }
    const char *comspec = getenv("ComSpec");
    if (comspec == NULL || comspec[0] == '\0') comspec = "cmd.exe";
    pi_buf_t cmdline;
    pi_buf_init(&cmdline);
    pi_win32_append_quoted_arg(&cmdline, comspec);
    pi_buf_append(&cmdline, " /d /s /c \"");
    pi_buf_append(&cmdline, command != NULL ? command : "");
    pi_buf_append_char(&cmdline, '"');
    int rc = pi_win32_exec_run_cmdline(pi_buf_cstr(&cmdline), cwd, NULL, 0, timeout_ms, result);
    pi_buf_free(&cmdline);
    return rc;
}

#else /* POSIX process implementation */

static void set_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

int pi_process_spawn(const char *const argv[], const char *cwd,
                     int *stdin_fd, int *stdout_fd, int *stderr_fd, pid_t *pid) {
    int in_pipe[2] = {-1, -1};
    int out_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    if (pipe(in_pipe) != 0) return -1;
    if (pipe(out_pipe) != 0) { close(in_pipe[0]); close(in_pipe[1]); return -1; }
    if (pipe(err_pipe) != 0) {
        close(in_pipe[0]); close(in_pipe[1]);
        close(out_pipe[0]); close(out_pipe[1]);
        return -1;
    }
    pid_t child = fork();
    if (child < 0) {
        close(in_pipe[0]); close(in_pipe[1]);
        close(out_pipe[0]); close(out_pipe[1]);
        close(err_pipe[0]); close(err_pipe[1]);
        return -1;
    }
    if (child == 0) {
        setpgid(0, 0);
        dup2(in_pipe[0], STDIN_FILENO);
        dup2(out_pipe[1], STDOUT_FILENO);
        dup2(err_pipe[1], STDERR_FILENO);
        close(in_pipe[0]); close(in_pipe[1]);
        close(out_pipe[0]); close(out_pipe[1]);
        close(err_pipe[0]); close(err_pipe[1]);
        if (cwd != NULL && chdir(cwd) != 0) _exit(126);
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    setpgid(child, child);
    close(in_pipe[0]);
    close(out_pipe[1]);
    close(err_pipe[1]);
    if (stdin_fd != NULL) *stdin_fd = in_pipe[1]; else close(in_pipe[1]);
    if (stdout_fd != NULL) *stdout_fd = out_pipe[0]; else close(out_pipe[0]);
    if (stderr_fd != NULL) *stderr_fd = err_pipe[0]; else close(err_pipe[0]);
    if (pid != NULL) *pid = child;
    return 0;
}

int pi_process_wait(pid_t pid, int *exit_code) {
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    if (exit_code != NULL) {
        if (WIFEXITED(status)) *exit_code = WEXITSTATUS(status);
        else if (WIFSIGNALED(status)) *exit_code = 128 + WTERMSIG(status);
        else *exit_code = -1;
    }
    return 0;
}

int pi_exec_run(const char *const argv[], const char *cwd,
                const char *input, size_t input_len,
                uint64_t timeout_ms, pi_exec_result_t *result) {
    pi_exec_result_init(result);
    int in_fd = -1, out_fd = -1, err_fd = -1;
    pid_t pid = -1;
    if (argv == NULL || argv[0] == NULL) return -1;
    if (pi_process_spawn(argv, cwd, &in_fd, &out_fd, &err_fd, &pid) != 0) return -1;
    set_nonblock(in_fd);
    set_nonblock(out_fd);
    set_nonblock(err_fd);
    pi_buf_t out_buf, err_buf;
    pi_buf_init(&out_buf);
    pi_buf_init(&err_buf);
    size_t written = 0;
    bool stdin_open = true;
    if (input == NULL || input_len == 0) {
        close(in_fd);
        in_fd = -1;
        stdin_open = false;
    }
    uint64_t start = pi_monotonic_ms();
    bool timed_out = false;
    int out_open = 1, err_open = 1;
    while (out_open || err_open || stdin_open) {
        if (timeout_ms > 0 && pi_monotonic_ms() - start > timeout_ms) {
            timed_out = true;
            kill(-pid, SIGKILL);
            break;
        }
        struct pollfd fds[3];
        int count = 0;
        if (out_open) { fds[count].fd = out_fd; fds[count].events = POLLIN; fds[count].revents = 0; count++; }
        if (err_open) { fds[count].fd = err_fd; fds[count].events = POLLIN; fds[count].revents = 0; count++; }
        if (stdin_open) { fds[count].fd = in_fd; fds[count].events = POLLOUT; fds[count].revents = 0; count++; }
        int ready = poll(fds, (nfds_t)count, 100);
        if (ready < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (ready == 0) continue;
        int index = 0;
        if (out_open) {
            short rev = fds[index++].revents;
            if (rev & (POLLIN | POLLHUP | POLLERR)) {
                char chunk[8192];
                ssize_t n = read(out_fd, chunk, sizeof(chunk));
                if (n > 0) pi_buf_append_n(&out_buf, chunk, (size_t)n);
                else if (n == 0 || (errno != EAGAIN && errno != EINTR)) { close(out_fd); out_fd = -1; out_open = 0; }
            }
        }
        if (err_open) {
            short rev = fds[index++].revents;
            if (rev & (POLLIN | POLLHUP | POLLERR)) {
                char chunk[8192];
                ssize_t n = read(err_fd, chunk, sizeof(chunk));
                if (n > 0) pi_buf_append_n(&err_buf, chunk, (size_t)n);
                else if (n == 0 || (errno != EAGAIN && errno != EINTR)) { close(err_fd); err_fd = -1; err_open = 0; }
            }
        }
        if (stdin_open) {
            short rev = fds[index].revents;
            if (rev & (POLLOUT | POLLERR | POLLHUP)) {
                ssize_t n = write(in_fd, input + written, input_len - written);
                if (n > 0) {
                    written += (size_t)n;
                    if (written >= input_len) { close(in_fd); in_fd = -1; stdin_open = false; }
                } else if (n < 0 && errno != EAGAIN && errno != EINTR) {
                    close(in_fd); in_fd = -1; stdin_open = false;
                }
            }
        }
    }
    if (out_open && out_fd >= 0) close(out_fd);
    if (err_open && err_fd >= 0) close(err_fd);
    if (stdin_open && in_fd >= 0) close(in_fd);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) break;
    }
    result->output = pi_buf_steal(&out_buf);
    result->error = pi_buf_steal(&err_buf);
    result->output_len = strlen(result->output);
    result->error_len = strlen(result->error);
    result->timed_out = timed_out;
    if (WIFEXITED(status)) result->exit_code = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) { result->exit_code = 128 + WTERMSIG(status); result->signalled = true; }
    return timed_out ? -2 : 0;
}

int pi_shell_run(const char *command, const char *cwd,
                 uint64_t timeout_ms, pi_exec_result_t *result) {
    const char *shell = getenv("SHELL");
    if (shell == NULL || shell[0] == '\0') shell = "/bin/sh";
    const char *argv[] = {shell, "-c", command, NULL};
    return pi_exec_run(argv, cwd, NULL, 0, timeout_ms, result);
}

#endif
