/**
 * @file pith_platform.h
 * @brief Platform abstraction header
 */

#ifndef PITH_PLATFORM_H
#define PITH_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#include <windows.h>
typedef HANDLE pith_pid_t;
#else
#include <sys/types.h>
typedef pid_t pith_pid_t;
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Platform Detection
 * ============================================================================ */

#ifdef _WIN32
#define PITH_PLATFORM_WINDOWS
#else
#define PITH_PLATFORM_POSIX
#endif

/* ============================================================================
 * Process Handle
 * ============================================================================ */

/**
 * @brief Process handle
 */
typedef struct pith_process {
    pith_pid_t child_pid;
    int stdin_fd;
    int stdout_fd;
    int stderr_fd;
    char *cwd;
    char *env;
} pith_process_t;

/* ============================================================================
 * Environment Variables
 * ============================================================================ */

int pith_platform_set_env(const char *key, const char *value);
int pith_platform_get_env(const char *key, char *value, size_t value_size);

/* ============================================================================
 * File Operations
 * ============================================================================ */

int pith_platform_file_exists(const char *path);
int pith_platform_file_is_directory(const char *path);
int pith_platform_create_directory(const char *path);
int pith_platform_remove_file(const char *path);

/* ============================================================================
 * Process Management
 * ============================================================================ */

pith_process_t *pith_process_create(void);
void pith_process_free(pith_process_t *proc);
int pith_process_execute(pith_process_t *proc, const char *command,
                         int *status);
int pith_process_write(pith_process_t *proc, const char *data, size_t len);
int pith_process_read(pith_process_t *proc, char *buffer, size_t size);
int pith_process_wait(pith_process_t *proc);
int pith_process_kill(pith_process_t *proc, int signal);

/* ============================================================================
 * Thread Safety
 * ============================================================================ */

int pith_platform_lock(void);
int pith_platform_unlock(void);

/* ============================================================================
 * Memory Management
 * ============================================================================ */

void *pith_platform_malloc(size_t size);
void *pith_platform_calloc(size_t nmemb, size_t size);
void *pith_platform_realloc(void *ptr, size_t size);
void pith_platform_free(void *ptr);

#ifdef __cplusplus
}
#endif

#endif /* PITH_PLATFORM_H */
