/**
 * @file pith_platform.c
 * @brief Platform abstraction implementation
 *
 * Note: file/dir utilities live in pith.c; this file only provides the
 * platform-specific process, environment, thread and memory helpers.
 */

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pith/pith.h"
#include "pith/pith_platform.h"
#include "pith/pith_util.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#else
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <signal.h>
#include <pthread.h>
#endif

/* ============================================================================
 * Thread Safety
 * ============================================================================ */

#ifndef _WIN32
static pthread_mutex_t g_mutex = PTHREAD_MUTEX_INITIALIZER;

int pith_platform_lock(void) {
    return pthread_mutex_lock(&g_mutex);
}

int pith_platform_unlock(void) {
    return pthread_mutex_unlock(&g_mutex);
}
#else
int pith_platform_lock(void) {
    return 0;
}

int pith_platform_unlock(void) {
    return 0;
}
#endif

/* ============================================================================
 * Memory Management
 * ============================================================================ */

void *pith_platform_malloc(size_t size) {
    return malloc(size);
}

void *pith_platform_calloc(size_t nmemb, size_t size) {
    return calloc(nmemb, size);
}

void *pith_platform_realloc(void *ptr, size_t size) {
    return realloc(ptr, size);
}

void pith_platform_free(void *ptr) {
    free(ptr);
}

/* ============================================================================
 * Environment Variables
 * ============================================================================ */

int pith_platform_set_env(const char *key, const char *value) {
    if (key == NULL || value == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }

#ifdef _WIN32
    if (_putenv_s(key, value) != 0) {
        return PITH_ERR_INTERNAL_ERROR;
    }
#else
    if (setenv(key, value, 1) != 0) {
        return PITH_ERR_INTERNAL_ERROR;
    }
#endif

    return PITH_OK;
}

int pith_platform_get_env(const char *key, char *value, size_t value_size) {
    const char *env;

    if (key == NULL || value == NULL || value_size == 0) {
        return PITH_ERR_INVALID_ARGS;
    }

    env = getenv(key);
    if (env == NULL) {
        return PITH_ERR_FILE_NOT_FOUND;
    }

    strncpy(value, env, value_size - 1);
    value[value_size - 1] = '\0';

    return PITH_OK;
}

/* ============================================================================
 * File Operations (platform-level checks)
 * ============================================================================ */

int pith_platform_file_exists(const char *path) {
    struct stat st;

    if (path == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }

    if (stat(path, &st) != 0) {
        return PITH_ERR_FILE_NOT_FOUND;
    }

    return PITH_OK;
}

int pith_platform_file_is_directory(const char *path) {
    struct stat st;

    if (path == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }

    if (stat(path, &st) != 0) {
        return PITH_ERR_FILE_NOT_FOUND;
    }

    return S_ISDIR(st.st_mode) ? PITH_OK : PITH_ERR_INVALID_ARGS;
}

int pith_platform_create_directory(const char *path) {
    if (path == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }

#ifdef _WIN32
    if (_mkdir(path) != 0) {
        return PITH_ERR_INTERNAL_ERROR;
    }
#else
    if (mkdir(path, 0755) != 0) {
        return PITH_ERR_INTERNAL_ERROR;
    }
#endif

    return PITH_OK;
}

int pith_platform_remove_file(const char *path) {
    if (path == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }

    if (remove(path) != 0) {
        return PITH_ERR_INTERNAL_ERROR;
    }

    return PITH_OK;
}

/* ============================================================================
 * Process Operations
 * ============================================================================ */

pith_process_t *pith_process_create(void) {
    pith_process_t *proc = (pith_process_t *)malloc(sizeof(pith_process_t));
    if (proc == NULL) {
        return NULL;
    }

    proc->child_pid = (pith_pid_t)-1;
    proc->stdin_fd = -1;
    proc->stdout_fd = -1;
    proc->stderr_fd = -1;
    proc->cwd = NULL;
    proc->env = NULL;

    return proc;
}

void pith_process_free(pith_process_t *proc) {
    if (proc == NULL) {
        return;
    }

    pith_platform_free(proc->cwd);
    pith_platform_free(proc->env);
    pith_platform_free(proc);
}

int pith_process_execute(pith_process_t *proc, const char *command,
                         int *status) {
    if (proc == NULL || command == NULL || status == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }

    *status = 0;

#ifdef _WIN32
    {
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        ZeroMemory(&si, sizeof(si));
        si.cb = sizeof(si);
        ZeroMemory(&pi, sizeof(pi));

        if (!CreateProcessA(NULL, (LPSTR)command, NULL, NULL, FALSE, 0,
                            NULL, NULL, &si, &pi)) {
            return PITH_ERR_INTERNAL_ERROR;
        }

        proc->child_pid = pi.hProcess;
        CloseHandle(pi.hThread);
        *status = 0;
        return PITH_OK;
    }
#else
    {
        pid_t pid = fork();
        if (pid < 0) {
            return PITH_ERR_INTERNAL_ERROR;
        }

        if (pid == 0) {
            /* Child process */
            execl("/bin/sh", "sh", "-c", command, (char *)NULL);
            _exit(127);
        }

        /* Parent process */
        proc->child_pid = pid;

        int wait_status = 0;
        waitpid(pid, &wait_status, 0);
        *status = wait_status;

        return PITH_OK;
    }
#endif
}

int pith_process_write(pith_process_t *proc, const char *data, size_t len) {
    if (proc == NULL || data == NULL || len == 0) {
        return PITH_ERR_INVALID_ARGS;
    }

#ifndef _WIN32
    ssize_t written = write(proc->stdin_fd, data, len);
    return (written == (ssize_t)len) ? PITH_OK : PITH_ERR_INTERNAL_ERROR;
#else
    (void)proc;
    (void)data;
    (void)len;
    return PITH_ERR_INTERNAL_ERROR;
#endif
}

int pith_process_read(pith_process_t *proc, char *buffer, size_t size) {
    if (proc == NULL || buffer == NULL || size == 0) {
        return PITH_ERR_INVALID_ARGS;
    }

#ifndef _WIN32
    ssize_t read_size = read(proc->stdout_fd, buffer, size);
    return (read_size > 0) ? PITH_OK : PITH_ERR_INTERNAL_ERROR;
#else
    (void)proc;
    (void)buffer;
    (void)size;
    return PITH_ERR_INTERNAL_ERROR;
#endif
}

int pith_process_wait(pith_process_t *proc) {
    if (proc == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }

#ifndef _WIN32
    int status = 0;
    waitpid(proc->child_pid, &status, 0);
    return (status == 0) ? PITH_OK : PITH_ERR_INTERNAL_ERROR;
#else
    WaitForSingleObject(proc->child_pid, INFINITE);
    return PITH_OK;
#endif
}

int pith_process_kill(pith_process_t *proc, int signal) {
    if (proc == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }

#ifndef _WIN32
    if (kill(proc->child_pid, signal) != 0) {
        return PITH_ERR_INTERNAL_ERROR;
    }
    return PITH_OK;
#else
    (void)signal;
    TerminateProcess(proc->child_pid, 1);
    return PITH_OK;
#endif
}
