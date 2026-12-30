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
#include <sys/wait.h>
#include <unistd.h>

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
