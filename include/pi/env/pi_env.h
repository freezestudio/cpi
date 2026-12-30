#ifndef PI_ENV_H
#define PI_ENV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pi/base/json.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PI_ENV_PROTOCOL_VERSION 1
#define PI_ENV_MAX_FRAME (16U * 1024U * 1024U)

typedef struct pi_env_client pi_env_client_t;
typedef struct pi_env pi_env_t;

typedef struct pi_env_exec_result {
    char *stdout_data;
    size_t stdout_len;
    char *stderr_data;
    size_t stderr_len;
    int exit_code;
    bool timed_out;
    bool aborted;
} pi_env_exec_result_t;

typedef struct pi_env_entry {
    char *path;
    char *kind;
} pi_env_entry_t;

typedef struct pi_env_listing {
    pi_env_entry_t *entries;
    size_t count;
    size_t cap;
    bool truncated;
} pi_env_listing_t;

typedef struct pi_env_info {
    bool exists;
    bool is_file;
    bool is_dir;
    bool is_symlink;
    long long size;
    long long mtime_ms;
} pi_env_info_t;

typedef int (*pi_env_event_cb)(const char *event_json, const char *payload, size_t payload_len, void *user_data);

void pi_env_exec_result_init(pi_env_exec_result_t *result);
void pi_env_exec_result_free(pi_env_exec_result_t *result);
void pi_env_listing_init(pi_env_listing_t *listing);
void pi_env_listing_free(pi_env_listing_t *listing);

int pi_env_frame_encode(unsigned char **out, size_t *out_len, uint8_t type, uint32_t id,
                        const char *json, size_t json_len, const char *payload, size_t payload_len);
int pi_env_frame_decode(const unsigned char *data, size_t data_len,
                        uint8_t *type, uint32_t *id, char **json, char **payload,
                        size_t *payload_len, size_t *consumed);

pi_env_client_t *pi_env_client_connect(const char *const argv[], const char *token, char **error);
pi_env_client_t *pi_env_client_connect_ssh(const char *host, int port, const char *user,
                                           const char *known_hosts, const char *host_key_alias,
                                           const char *remote_daemon, char **error);
pi_env_client_t *pi_env_client_spawn_local(char **error);
void pi_env_client_close(pi_env_client_t *client);
int pi_env_client_request(pi_env_client_t *client, const char *operation,
                          const pi_json *params, const char *payload, size_t payload_len,
                          pi_env_event_cb on_event, void *user_data,
                          pi_json **result, char **result_payload,
                          size_t *result_payload_len, char **error);
int pi_env_client_hello(pi_env_client_t *client, pi_json **info, char **error);

pi_env_t *pi_env_local_new(const char *cwd);
pi_env_t *pi_env_remote_new(pi_env_client_t *client, const char *id, const char *cwd);
void pi_env_free(pi_env_t *env);
const char *pi_env_id(const pi_env_t *env);
const char *pi_env_cwd(const pi_env_t *env);
int pi_env_set_cwd(pi_env_t *env, const char *cwd);

int pi_env_stat(pi_env_t *env, const char *path, pi_env_info_t *info, char **error);
int pi_env_read_file(pi_env_t *env, const char *path, char **data, size_t *len, char **error);
int pi_env_write_file(pi_env_t *env, const char *path, const char *data, size_t len,
                      bool append, char **error);
int pi_env_mkdir(pi_env_t *env, const char *path, bool recursive, char **error);
int pi_env_remove(pi_env_t *env, const char *path, bool recursive, bool force, char **error);
int pi_env_rename(pi_env_t *env, const char *from, const char *to, char **error);
int pi_env_list_files(pi_env_t *env, const char *path, int max_entries,
                      const pi_json *exclude, pi_env_listing_t *listing, char **error);
int pi_env_exec(pi_env_t *env, const char *const argv[], const char *cwd,
                uint64_t timeout_ms, const char *input, size_t input_len,
                pi_env_exec_result_t *result, char **error);
int pi_env_shell(pi_env_t *env, const char *command, const char *cwd,
                 uint64_t timeout_ms, pi_env_exec_result_t *result, char **error);

int pi_env_daemon_main(int argc, char **argv);

#ifdef __cplusplus
}
#endif

#endif
