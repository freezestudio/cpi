#ifndef PI_BASE_PROCESS_H
#define PI_BASE_PROCESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pi_exec_result {
    char *output;
    char *error;
    size_t output_len;
    size_t error_len;
    int exit_code;
    bool timed_out;
    bool signalled;
} pi_exec_result_t;

void pi_exec_result_init(pi_exec_result_t *result);
void pi_exec_result_free(pi_exec_result_t *result);

int pi_exec_run(const char *const argv[], const char *cwd,
                const char *input, size_t input_len,
                uint64_t timeout_ms, pi_exec_result_t *result);
int pi_shell_run(const char *command, const char *cwd,
                 uint64_t timeout_ms, pi_exec_result_t *result);
int pi_process_spawn(const char *const argv[], const char *cwd,
                     int *stdin_fd, int *stdout_fd, int *stderr_fd, pid_t *pid);
int pi_process_wait(pid_t pid, int *exit_code);

#ifdef __cplusplus
}
#endif

#endif
