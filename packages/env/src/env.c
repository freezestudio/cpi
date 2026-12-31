#if !defined(_WIN32)
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1
#endif
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "pi/env/pi_env.h"
#include "pi/base/pi_process.h"
#include "pi/base/pi_util.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

void pi_env_exec_result_init(pi_env_exec_result_t *result) {
    memset(result, 0, sizeof(*result));
    result->exit_code = -1;
}

void pi_env_exec_result_free(pi_env_exec_result_t *result) {
    if (result == NULL) return;
    free(result->stdout_data);
    free(result->stderr_data);
    memset(result, 0, sizeof(*result));
    result->exit_code = -1;
}

void pi_env_listing_init(pi_env_listing_t *listing) {
    memset(listing, 0, sizeof(*listing));
}

void pi_env_listing_free(pi_env_listing_t *listing) {
    if (listing == NULL) return;
    for (size_t i = 0; i < listing->count; ++i) {
        free(listing->entries[i].path);
        free(listing->entries[i].kind);
    }
    free(listing->entries);
    memset(listing, 0, sizeof(*listing));
}

static void put_u32(unsigned char *out, uint32_t value) {
    out[0] = (unsigned char)((value >> 24) & 0xFF);
    out[1] = (unsigned char)((value >> 16) & 0xFF);
    out[2] = (unsigned char)((value >> 8) & 0xFF);
    out[3] = (unsigned char)(value & 0xFF);
}

static uint32_t get_u32(const unsigned char *data) {
    return ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
           ((uint32_t)data[2] << 8) | (uint32_t)data[3];
}

int pi_env_frame_encode(unsigned char **out, size_t *out_len, uint8_t type, uint32_t id,
                        const char *json, size_t json_len, const char *payload, size_t payload_len) {
    size_t body_len = 9 + json_len + payload_len;
    if (body_len > PI_ENV_MAX_FRAME) return -1;
    unsigned char *frame = pi_malloc(4 + body_len);
    put_u32(frame, (uint32_t)body_len);
    frame[4] = type;
    put_u32(frame + 5, id);
    put_u32(frame + 9, (uint32_t)json_len);
    if (json_len > 0) memcpy(frame + 13, json, json_len);
    if (payload_len > 0) memcpy(frame + 13 + json_len, payload, payload_len);
    *out = frame;
    *out_len = 4 + body_len;
    return 0;
}

int pi_env_frame_decode(const unsigned char *data, size_t data_len,
                        uint8_t *type, uint32_t *id, char **json, char **payload,
                        size_t *payload_len, size_t *consumed) {
    if (data_len < 4) return 0;
    uint32_t body_len = get_u32(data);
    if (body_len > PI_ENV_MAX_FRAME || body_len < 9) return -1;
    if (data_len < (size_t)body_len + 4) return 0;
    uint32_t json_len = get_u32(data + 9);
    if ((size_t)json_len + 9 > body_len) return -1;
    if (type != NULL) *type = data[4];
    if (id != NULL) *id = get_u32(data + 5);
    if (json != NULL) {
        char *text = pi_malloc(json_len + 1);
        if (json_len > 0) memcpy(text, data + 13, json_len);
        text[json_len] = '\0';
        *json = text;
    }
    size_t payload_size = (size_t)body_len - 9 - json_len;
    if (payload != NULL) {
        char *bytes = pi_malloc(payload_size + 1);
        if (payload_size > 0) memcpy(bytes, data + 13 + json_len, payload_size);
        bytes[payload_size] = '\0';
        *payload = bytes;
    }
    if (payload_len != NULL) *payload_len = payload_size;
    if (consumed != NULL) *consumed = (size_t)body_len + 4;
    return 1;
}

typedef struct {
    unsigned char *buffer;
    size_t len;
    size_t cap;
} frame_buffer_t;

static int write_all_fd(int fd, const void *data, size_t len) {
    const unsigned char *bytes = data;
    size_t written = 0;
    while (written < len) {
        ssize_t n = write(fd, bytes + written, len - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        written += (size_t)n;
    }
    return 0;
}

static int read_exact_timeout(int fd, unsigned char *out, size_t len, int timeout_ms) {
    size_t got = 0;
    while (got < len) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int ready = poll(&pfd, 1, timeout_ms);
        if (ready <= 0) return ready == 0 ? -2 : -1;
        ssize_t n = read(fd, out + got, len - got);
        if (n == 0) return -1;
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        got += (size_t)n;
    }
    return 0;
}

static int send_frame(int fd, uint8_t type, uint32_t id, const pi_json *json_body,
                      const char *payload, size_t payload_len) {
    char *json = NULL;
    size_t json_len = 0;
    if (json_body != NULL) {
        json = pi_json_dump(json_body, -1, NULL);
        if (json == NULL) return -1;
        json_len = strlen(json);
    }
    unsigned char *frame = NULL;
    size_t frame_len = 0;
    int rc = pi_env_frame_encode(&frame, &frame_len, type, id, json, json_len, payload, payload_len);
    free(json);
    if (rc != 0) return -1;
    rc = write_all_fd(fd, frame, frame_len);
    free(frame);
    return rc;
}

struct pi_env_client {
    int stdin_fd;
    int stdout_fd;
    int stderr_fd;
    long long pid;
    uint32_t next_id;
    char *token;
    bool closed;
    frame_buffer_t pending;
};

static void append_pending(pi_env_client_t *client, const unsigned char *data, size_t len) {
    if (client->pending.len + len > client->pending.cap) {
        size_t cap = client->pending.cap == 0 ? 8192 : client->pending.cap;
        while (cap < client->pending.len + len) cap *= 2;
        client->pending.buffer = pi_realloc(client->pending.buffer, cap);
        client->pending.cap = cap;
    }
    memcpy(client->pending.buffer + client->pending.len, data, len);
    client->pending.len += len;
}

static int client_read_frame(pi_env_client_t *client, uint8_t *type, uint32_t *id,
                             char **json, char **payload, size_t *payload_len, int timeout_ms) {
    for (;;) {
        size_t consumed = 0;
        int rc = pi_env_frame_decode(client->pending.buffer, client->pending.len,
                                     type, id, json, payload, payload_len, &consumed);
        if (rc == 1) {
            if (consumed < client->pending.len) {
                memmove(client->pending.buffer, client->pending.buffer + consumed,
                        client->pending.len - consumed);
            }
            client->pending.len -= consumed;
            return 1;
        }
        if (rc < 0) return -1;
        unsigned char temp[8192];
        struct pollfd pfd;
        pfd.fd = client->stdout_fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int ready = poll(&pfd, 1, timeout_ms);
        if (ready <= 0) return ready == 0 ? -2 : -1;
        ssize_t n = read(client->stdout_fd, temp, sizeof(temp));
        if (n == 0) return -1;
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        append_pending(client, temp, (size_t)n);
    }
}

static int wait_sync_line(pi_env_client_t *client, const char *token, int timeout_ms) {
    pi_buf_t line;
    pi_buf_init(&line);
    for (;;) {
        char c = '\0';
        if (read_exact_timeout(client->stdout_fd, (unsigned char *)&c, 1, timeout_ms) != 0) {
            pi_buf_free(&line);
            return -1;
        }
        if (c == '\n') {
            if (line.len > 0 && line.data[line.len - 1] == '\r') {
                line.data[--line.len] = '\0';
            }
            const char *text = pi_buf_cstr(&line);
            if (pi_str_startswith(text, "PI-ENV ")) {
                const char *got = text + 7;
                int ok = (token == NULL || strcmp(got, token) == 0);
                pi_buf_free(&line);
                return ok ? 0 : -1;
            }
            pi_buf_reset(&line);
        } else {
            pi_buf_append_char(&line, c);
        }
    }
}

static pi_env_client_t *connect_argv(const char *const argv[], const char *token, char **error) {
    pi_env_client_t *client = pi_malloc(sizeof(*client));
    memset(client, 0, sizeof(*client));
    client->stdin_fd = -1;
    client->stdout_fd = -1;
    client->stderr_fd = -1;
    client->next_id = 1;
    client->token = token != NULL ? pi_strdup(token) : NULL;
    int in_fd = -1, out_fd = -1, err_fd = -1;
    pid_t pid = -1;
    if (pi_process_spawn(argv, NULL, &in_fd, &out_fd, &err_fd, &pid) != 0) {
        if (error != NULL) *error = pi_strdup("Failed to start pi-env daemon");
        pi_env_client_close(client);
        return NULL;
    }
    client->stdin_fd = in_fd;
    client->stdout_fd = out_fd;
    client->stderr_fd = err_fd;
    client->pid = (long long)pid;
    if (wait_sync_line(client, token, 30000) != 0) {
        if (error != NULL) *error = pi_strdup("pi-env daemon did not present expected sync line");
        pi_env_client_close(client);
        return NULL;
    }
    return client;
}

pi_env_client_t *pi_env_client_connect(const char *const argv[], const char *token, char **error) {
    if (argv == NULL || argv[0] == NULL) {
        if (error != NULL) *error = pi_strdup("Missing command");
        return NULL;
    }
    pi_strlist_t args;
    pi_strlist_init(&args);
    for (size_t i = 0; argv[i] != NULL; ++i) pi_strlist_push(&args, argv[i]);
    if (token != NULL) {
        pi_strlist_push(&args, "serve");
        pi_strlist_push(&args, "--token");
        pi_strlist_push(&args, token);
    }
    pi_strlist_push_owned(&args, NULL);
    pi_env_client_t *client = connect_argv((const char *const *)args.items, token, error);
    pi_strlist_free(&args);
    return client;
}

pi_env_client_t *pi_env_client_connect_ssh(const char *host, int port, const char *user,
                                           const char *known_hosts, const char *host_key_alias,
                                           const char *remote_daemon, char **error) {
    if (host == NULL) {
        if (error != NULL) *error = pi_strdup("Missing SSH host");
        return NULL;
    }
    char token[33];
    pi_random_hex(token, 16);
    pi_strlist_t args;
    pi_strlist_init(&args);
    pi_strlist_push(&args, "ssh");
    pi_strlist_push(&args, "-T");
    pi_strlist_push(&args, "-o");
    pi_strlist_push(&args, "BatchMode=yes");
    pi_strlist_push(&args, "-o");
    pi_strlist_push(&args, "ClearAllForwardings=yes");
    pi_strlist_push(&args, "-o");
    pi_strlist_push(&args, "ForwardAgent=no");
    pi_strlist_push(&args, "-o");
    pi_strlist_push(&args, "ForwardX11=no");
    if (known_hosts != NULL && known_hosts[0] != '\0') {
        pi_strlist_push(&args, "-o");
        pi_strlist_push_owned(&args, pi_asprintf("UserKnownHostsFile=%s", known_hosts));
        pi_strlist_push(&args, "-o");
        pi_strlist_push(&args, "StrictHostKeyChecking=yes");
    }
    if (host_key_alias != NULL && host_key_alias[0] != '\0') {
        pi_strlist_push(&args, "-o");
        pi_strlist_push_owned(&args, pi_asprintf("HostKeyAlias=%s", host_key_alias));
    }
    if (port > 0) {
        pi_strlist_push(&args, "-p");
        pi_strlist_push_owned(&args, pi_asprintf("%d", port));
    }
    if (user != NULL && user[0] != '\0') {
        pi_strlist_push_owned(&args, pi_asprintf("%s@%s", user, host));
    } else {
        pi_strlist_push(&args, host);
    }
    const char *daemon = remote_daemon != NULL && remote_daemon[0] != '\0' ? remote_daemon : "pi-env";
    pi_strlist_push_owned(&args, pi_asprintf("%s serve --token %s", daemon, token));
    pi_strlist_push_owned(&args, NULL);
    pi_env_client_t *client = connect_argv((const char *const *)args.items, token, error);
    pi_strlist_free(&args);
    return client;
}

pi_env_client_t *pi_env_client_spawn_local(char **error) {
    char token[33];
    pi_random_hex(token, 16);
    char exe[4096];
    ssize_t len = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (len <= 0) {
        if (error != NULL) *error = pi_strdup("Could not resolve current executable");
        return NULL;
    }
    exe[len] = '\0';
    const char *argv[] = {exe, "serve", "--token", token, NULL};
    return connect_argv(argv, token, error);
}

void pi_env_client_close(pi_env_client_t *client) {
    if (client == NULL) return;
    if (!client->closed) {
        if (client->stdin_fd >= 0) close(client->stdin_fd);
        if (client->stdout_fd >= 0) close(client->stdout_fd);
        if (client->stderr_fd >= 0) close(client->stderr_fd);
        if (client->pid > 0) pi_process_wait((pid_t)client->pid, NULL);
        client->closed = true;
    }
    free(client->token);
    free(client->pending.buffer);
    free(client);
}

int pi_env_client_request(pi_env_client_t *client, const char *operation,
                          const pi_json *params, const char *payload, size_t payload_len,
                          pi_env_event_cb on_event, void *user_data,
                          pi_json **result, char **result_payload,
                          size_t *result_payload_len, char **error) {
    if (error != NULL) *error = NULL;
    if (result != NULL) *result = NULL;
    if (result_payload != NULL) *result_payload = NULL;
    if (result_payload_len != NULL) *result_payload_len = 0;
    if (client == NULL || operation == NULL) {
        if (error != NULL) *error = pi_strdup("Invalid client");
        return -1;
    }
    uint32_t id = client->next_id++;
    pi_json *body = pi_json_new_object();
    pi_json_object_set_cstr(body, "op", operation);
    if (params != NULL && params->type == PI_JSON_OBJECT) {
        for (size_t i = 0; i < params->u.object.count; ++i) {
            const pi_json_pair *pair = &params->u.object.pairs[i];
            pi_json_object_set(body, pair->key, pi_json_copy(pair->value));
        }
    }
    int rc = send_frame(client->stdin_fd, 1, id, body, payload, payload_len);
    pi_json_free(body);
    if (rc != 0) {
        if (error != NULL) *error = pi_strdup("Failed to send frame");
        return -1;
    }
    for (;;) {
        uint8_t type = 0;
        uint32_t frame_id = 0;
        char *json = NULL;
        char *frame_payload = NULL;
        size_t frame_payload_len = 0;
        int read_rc = client_read_frame(client, &type, &frame_id, &json, &frame_payload,
                                        &frame_payload_len, 600000);
        if (read_rc != 1) {
            free(json);
            free(frame_payload);
            if (error != NULL) *error = pi_strdup("pi-env connection lost");
            return -1;
        }
        if (type == 6) {
            free(json);
            free(frame_payload);
            continue;
        }
        if (type == 4) {
            if (on_event != NULL && frame_id == id) {
                on_event(json != NULL ? json : "{}", frame_payload, frame_payload_len, user_data);
            }
            free(json);
            free(frame_payload);
            continue;
        }
        if (type == 2 || type == 3) {
            if (frame_id != id) {
                free(json);
                free(frame_payload);
                continue;
            }
            char *parsed_error = NULL;
            pi_json *parsed = json != NULL ? pi_json_parse(json, strlen(json), &parsed_error) : NULL;
            free(parsed_error);
            if (type == 3) {
                const char *message = parsed != NULL ? pi_json_value_string(parsed, "message", "pi-env error") : "pi-env error";
                if (error != NULL) *error = pi_strdup(message);
                pi_json_free(parsed);
                free(json);
                free(frame_payload);
                return -1;
            }
            if (result != NULL) *result = parsed != NULL ? parsed : pi_json_new_object();
            else pi_json_free(parsed);
            if (result_payload != NULL) *result_payload = frame_payload;
            else free(frame_payload);
            if (result_payload_len != NULL) *result_payload_len = frame_payload_len;
            free(json);
            return 0;
        }
        free(json);
        free(frame_payload);
    }
}

int pi_env_client_hello(pi_env_client_t *client, pi_json **info, char **error) {
    pi_json *params = pi_json_new_object();
    pi_json_object_set_int(params, "protocol", PI_ENV_PROTOCOL_VERSION);
    int rc = pi_env_client_request(client, "hello", params, NULL, 0, NULL, NULL, info, NULL, NULL, error);
    pi_json_free(params);
    return rc;
}

struct pi_env {
    char *id;
    char *cwd;
    bool local;
    pi_env_client_t *client;
};

static char *resolve_path(const pi_env_t *env, const char *path) {
    if (path == NULL) path = ".";
    if (pi_path_is_absolute(path)) return pi_path_normalize(path);
    char *joined = pi_path_join(env->cwd != NULL ? env->cwd : ".", path);
    char *normalized = pi_path_normalize(joined);
    free(joined);
    return normalized;
}

pi_env_t *pi_env_local_new(const char *cwd) {
    pi_env_t *env = pi_malloc(sizeof(*env));
    memset(env, 0, sizeof(*env));
    env->local = true;
    env->id = pi_strdup("local");
    env->cwd = cwd != NULL ? pi_path_absolute(cwd) : pi_cwd();
    return env;
}

pi_env_t *pi_env_remote_new(pi_env_client_t *client, const char *id, const char *cwd) {
    if (client == NULL) return NULL;
    pi_env_t *env = pi_malloc(sizeof(*env));
    memset(env, 0, sizeof(*env));
    env->local = false;
    env->client = client;
    env->id = pi_strdup(id != NULL ? id : "remote");
    env->cwd = cwd != NULL ? pi_strdup(cwd) : pi_strdup("/");
    return env;
}

void pi_env_free(pi_env_t *env) {
    if (env == NULL) return;
    if (!env->local && env->client != NULL) pi_env_client_close(env->client);
    free(env->id);
    free(env->cwd);
    free(env);
}

const char *pi_env_id(const pi_env_t *env) {
    return env != NULL && env->id != NULL ? env->id : "";
}

const char *pi_env_cwd(const pi_env_t *env) {
    return env != NULL && env->cwd != NULL ? env->cwd : "";
}

int pi_env_set_cwd(pi_env_t *env, const char *cwd) {
    if (env == NULL || cwd == NULL) return -1;
    free(env->cwd);
    env->cwd = pi_strdup(cwd);
    return 0;
}

int pi_env_stat(pi_env_t *env, const char *path, pi_env_info_t *info, char **error) {
    if (env == NULL || info == NULL) return -1;
    memset(info, 0, sizeof(*info));
    char *full = resolve_path(env, path);
    if (env->local) {
        struct stat st;
        if (lstat(full, &st) != 0) {
            free(full);
            if (error != NULL) *error = pi_asprintf("ENOENT: %s", path);
            return -1;
        }
        info->exists = true;
        info->is_file = S_ISREG(st.st_mode);
        info->is_dir = S_ISDIR(st.st_mode);
        info->is_symlink = S_ISLNK(st.st_mode);
        info->size = (long long)st.st_size;
        info->mtime_ms = (long long)st.st_mtime * 1000LL;
        free(full);
        return 0;
    }
    pi_json *params = pi_json_new_object();
    pi_json_object_set_cstr(params, "path", full);
    free(full);
    pi_json *result = NULL;
    int rc = pi_env_client_request(env->client, "lstat", params, NULL, 0, NULL, NULL, &result, NULL, NULL, error);
    pi_json_free(params);
    if (rc != 0) return -1;
    pi_json *obj = pi_json_object_get(result, "info");
    if (obj != NULL && obj->type == PI_JSON_OBJECT) {
        info->exists = true;
        info->is_file = pi_json_value_bool(obj, "isFile", 0);
        info->is_dir = pi_json_value_bool(obj, "isDirectory", 0);
        info->is_symlink = pi_json_value_bool(obj, "isSymbolicLink", 0);
        info->size = pi_json_value_int(obj, "size", 0);
        info->mtime_ms = pi_json_value_int(obj, "mtimeMs", 0);
    }
    pi_json_free(result);
    return 0;
}

int pi_env_read_file(pi_env_t *env, const char *path, char **data, size_t *len, char **error) {
    if (env == NULL || data == NULL) return -1;
    *data = NULL;
    if (len != NULL) *len = 0;
    char *full = resolve_path(env, path);
    if (env->local) {
        size_t size = 0;
        char *content = pi_read_file(full, &size);
        free(full);
        if (content == NULL) {
            if (error != NULL) *error = pi_asprintf("Cannot read %s", path);
            return -1;
        }
        *data = content;
        if (len != NULL) *len = size;
        return 0;
    }
    pi_json *params = pi_json_new_object();
    pi_json_object_set_cstr(params, "path", full);
    free(full);
    char *payload = NULL;
    size_t payload_len = 0;
    pi_json *result = NULL;
    int rc = pi_env_client_request(env->client, "read", params, NULL, 0, NULL, NULL, &result, &payload, &payload_len, error);
    pi_json_free(params);
    pi_json_free(result);
    if (rc != 0) return -1;
    *data = payload != NULL ? payload : pi_strdup("");
    if (len != NULL) *len = payload_len;
    return 0;
}

int pi_env_write_file(pi_env_t *env, const char *path, const char *data, size_t len, bool append, char **error) {
    if (env == NULL) return -1;
    char *full = resolve_path(env, path);
    if (env->local) {
        char *dir = pi_path_dirname(full);
        pi_mkdir_p(dir);
        free(dir);
        int rc = append ? pi_append_file(full, data != NULL ? data : "", len) : pi_write_file(full, data != NULL ? data : "", len);
        free(full);
        if (rc != 0 && error != NULL) *error = pi_asprintf("Cannot write %s", path);
        return rc;
    }
    pi_json *params = pi_json_new_object();
    pi_json_object_set_cstr(params, "path", full);
    pi_json_object_set_bool(params, "append", append);
    pi_json_object_set_bool(params, "parents", 1);
    free(full);
    pi_json *result = NULL;
    int rc = pi_env_client_request(env->client, "write", params, data != NULL ? data : "", len, NULL, NULL, &result, NULL, NULL, error);
    pi_json_free(params);
    pi_json_free(result);
    return rc;
}

int pi_env_mkdir(pi_env_t *env, const char *path, bool recursive, char **error) {
    if (env == NULL) return -1;
    char *full = resolve_path(env, path);
    if (env->local) {
        int rc = recursive ? pi_mkdir_p(full) : (mkdir(full, 0755) == 0 || errno == EEXIST ? 0 : -1);
        free(full);
        if (rc != 0 && error != NULL) *error = pi_asprintf("Cannot create directory %s", path);
        return rc;
    }
    pi_json *params = pi_json_new_object();
    pi_json_object_set_cstr(params, "path", full);
    pi_json_object_set_bool(params, "recursive", recursive);
    free(full);
    pi_json *result = NULL;
    int rc = pi_env_client_request(env->client, "mkdir", params, NULL, 0, NULL, NULL, &result, NULL, NULL, error);
    pi_json_free(params);
    pi_json_free(result);
    return rc;
}

int pi_env_remove(pi_env_t *env, const char *path, bool recursive, bool force, char **error) {
    if (env == NULL) return -1;
    char *full = resolve_path(env, path);
    if (env->local) {
        if (!pi_path_exists(full)) {
            free(full);
            return force ? 0 : -1;
        }
        int rc = recursive ? pi_remove_tree(full) : (unlink(full) == 0 ? 0 : -1);
        free(full);
        if (rc != 0 && error != NULL) *error = pi_asprintf("Cannot remove %s", path);
        return rc;
    }
    pi_json *params = pi_json_new_object();
    pi_json_object_set_cstr(params, "path", full);
    pi_json_object_set_bool(params, "recursive", recursive);
    pi_json_object_set_bool(params, "force", force);
    free(full);
    pi_json *result = NULL;
    int rc = pi_env_client_request(env->client, "rm", params, NULL, 0, NULL, NULL, &result, NULL, NULL, error);
    pi_json_free(params);
    pi_json_free(result);
    return rc;
}

int pi_env_rename(pi_env_t *env, const char *from, const char *to, char **error) {
    if (env == NULL) return -1;
    char *full_from = resolve_path(env, from);
    char *full_to = resolve_path(env, to);
    if (env->local) {
        int rc = rename(full_from, full_to);
        free(full_from);
        free(full_to);
        if (rc != 0 && error != NULL) *error = pi_asprintf("Cannot rename %s", from);
        return rc;
    }
    pi_json *params = pi_json_new_object();
    pi_json_object_set_cstr(params, "path", full_from);
    pi_json_object_set_cstr(params, "to", full_to);
    free(full_from);
    free(full_to);
    pi_json *result = NULL;
    int rc = pi_env_client_request(env->client, "rename", params, NULL, 0, NULL, NULL, &result, NULL, NULL, error);
    pi_json_free(params);
    pi_json_free(result);
    return rc;
}

static bool match_exclude(const pi_json *exclude, const char *relpath) {
    if (exclude == NULL || exclude->type != PI_JSON_ARRAY) return false;
    for (size_t i = 0; i < exclude->u.array.count; ++i) {
        const pi_json *item = exclude->u.array.items[i];
        if (item == NULL || item->type != PI_JSON_STRING) continue;
        const char *pattern = item->u.string.ptr;
        if (strcmp(pattern, relpath) == 0) return true;
        const char *base = strrchr(relpath, '/');
        base = base != NULL ? base + 1 : relpath;
        if (strcmp(pattern, base) == 0) return true;
        if (pi_str_startswith(relpath, pattern) && relpath[strlen(pattern)] == '/') return true;
        if (strchr(pattern, '*') != NULL) {
            const char *star = strchr(pattern, '*');
            size_t prefix_len = (size_t)(star - pattern);
            if (strncmp(relpath, pattern, prefix_len) == 0) return true;
        }
    }
    return false;
}

static void listing_add(pi_env_listing_t *listing, const char *path, const char *kind) {
    if (listing->count == listing->cap) {
        size_t cap = listing->cap == 0 ? 32 : listing->cap * 2;
        listing->entries = pi_realloc(listing->entries, cap * sizeof(pi_env_entry_t));
        listing->cap = cap;
    }
    listing->entries[listing->count].path = pi_strdup(path);
    listing->entries[listing->count].kind = pi_strdup(kind);
    listing->count++;
}

static void walk_dir(const char *root, const char *relative, int max_entries,
                     const pi_json *exclude, pi_env_listing_t *listing) {
    if ((int)listing->count >= max_entries) {
        listing->truncated = true;
        return;
    }
    char *full = relative[0] != '\0' ? pi_path_join(root, relative) : pi_strdup(root);
    DIR *dir = opendir(full);
    if (dir == NULL) {
        free(full);
        return;
    }
    pi_strlist_t names;
    pi_strlist_init(&names);
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        if (strcmp(entry->d_name, ".git") == 0) continue;
        pi_strlist_push(&names, entry->d_name);
    }
    closedir(dir);
    pi_strlist_sort(&names);
    for (size_t i = 0; i < names.count; ++i) {
        if ((int)listing->count >= max_entries) {
            listing->truncated = true;
            break;
        }
        char *child_rel = relative[0] != '\0' ? pi_path_join(relative, names.items[i]) : pi_strdup(names.items[i]);
        if (match_exclude(exclude, child_rel)) {
            free(child_rel);
            continue;
        }
        char *child_full = pi_path_join(full, names.items[i]);
        struct stat st;
        if (lstat(child_full, &st) == 0) {
            const char *kind = S_ISDIR(st.st_mode) ? "directory" : (S_ISLNK(st.st_mode) ? "link" : (S_ISREG(st.st_mode) ? "file" : "other"));
            listing_add(listing, child_rel, kind);
            if (S_ISDIR(st.st_mode)) walk_dir(root, child_rel, max_entries, exclude, listing);
        }
        free(child_full);
        free(child_rel);
    }
    pi_strlist_free(&names);
    free(full);
}

int pi_env_list_files(pi_env_t *env, const char *path, int max_entries,
                      const pi_json *exclude, pi_env_listing_t *listing, char **error) {
    if (env == NULL || listing == NULL) return -1;
    pi_env_listing_init(listing);
    if (max_entries <= 0) max_entries = 10000;
    char *full = resolve_path(env, path);
    if (env->local) {
        walk_dir(full, "", max_entries, exclude, listing);
        free(full);
        return 0;
    }
    pi_json *params = pi_json_new_object();
    pi_json_object_set_cstr(params, "path", full);
    pi_json_object_set_int(params, "maxEntries", max_entries);
    if (exclude != NULL) pi_json_object_set(params, "exclude", pi_json_copy(exclude));
    free(full);
    pi_json *result = NULL;
    int rc = pi_env_client_request(env->client, "listFiles", params, NULL, 0, NULL, NULL, &result, NULL, NULL, error);
    pi_json_free(params);
    if (rc != 0) return -1;
    listing->truncated = pi_json_value_bool(result, "truncated", 0);
    pi_json *entries = pi_json_object_get(result, "entries");
    if (entries != NULL && entries->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < entries->u.array.count; ++i) {
            const pi_json *entry = entries->u.array.items[i];
            listing_add(listing, pi_json_value_string(entry, "path", ""),
                        pi_json_value_string(entry, "kind", "file"));
        }
    }
    pi_json_free(result);
    return 0;
}

typedef struct {
    pi_env_exec_result_t *result;
} exec_event_ctx_t;

static int exec_event_cb(const char *event_json, const char *payload, size_t payload_len, void *user_data) {
    exec_event_ctx_t *ctx = user_data;
    char *error = NULL;
    pi_json *event = pi_json_parse(event_json, strlen(event_json), &error);
    free(error);
    const char *channel = event != NULL ? pi_json_value_string(event, "channel", "stdout") : "stdout";
    if (strcmp(channel, "stderr") == 0) {
        size_t old = ctx->result->stderr_len;
        ctx->result->stderr_data = pi_realloc(ctx->result->stderr_data, old + payload_len + 1);
        memcpy(ctx->result->stderr_data + old, payload, payload_len);
        ctx->result->stderr_data[old + payload_len] = '\0';
        ctx->result->stderr_len += payload_len;
    } else {
        size_t old = ctx->result->stdout_len;
        ctx->result->stdout_data = pi_realloc(ctx->result->stdout_data, old + payload_len + 1);
        memcpy(ctx->result->stdout_data + old, payload, payload_len);
        ctx->result->stdout_data[old + payload_len] = '\0';
        ctx->result->stdout_len += payload_len;
    }
    pi_json_free(event);
    return 0;
}

int pi_env_exec(pi_env_t *env, const char *const argv[], const char *cwd,
                uint64_t timeout_ms, const char *input, size_t input_len,
                pi_env_exec_result_t *result, char **error) {
    if (env == NULL || argv == NULL || result == NULL) return -1;
    pi_env_exec_result_init(result);
    char *run_cwd = cwd != NULL ? resolve_path(env, cwd) : pi_strdup(env->cwd != NULL ? env->cwd : ".");
    if (env->local) {
        pi_exec_result_t local;
        int rc = pi_exec_run(argv, run_cwd, input, input_len, timeout_ms, &local);
        result->exit_code = local.exit_code;
        result->timed_out = local.timed_out;
        result->stdout_data = local.output;
        result->stdout_len = local.output_len;
        result->stderr_data = local.error;
        result->stderr_len = local.error_len;
        free(run_cwd);
        if (rc == -2) {
            if (error != NULL) *error = pi_strdup("Command timed out");
            return -1;
        }
        return rc == 0 ? 0 : -1;
    }
    pi_json *params = pi_json_new_object();
    pi_json *argv_json = pi_json_new_array();
    for (size_t i = 0; argv[i] != NULL; ++i) pi_json_array_push_cstr(argv_json, argv[i]);
    pi_json_object_set(params, "argv", argv_json);
    pi_json_object_set_cstr(params, "cwd", run_cwd);
    pi_json_object_set_int(params, "timeoutMs", (long long)timeout_ms);
    if (input != NULL && input_len > 0) pi_json_object_set_bool(params, "hasStdin", 1);
    free(run_cwd);
    pi_json *res = NULL;
    char *res_payload = NULL;
    exec_event_ctx_t ctx;
    ctx.result = result;
    int rc = pi_env_client_request(env->client, "exec", params, input, input_len, exec_event_cb, &ctx, &res, &res_payload, NULL, error);
    pi_json_free(params);
    if (rc != 0) {
        if (error != NULL && *error != NULL && strstr(*error, "timeout") != NULL) result->timed_out = true;
        if (res != NULL) pi_json_free(res);
        free(res_payload);
        return -1;
    }
    if (res != NULL) {
        result->exit_code = (int)pi_json_value_int(res, "exitCode", -1);
        pi_json_free(res);
    }
    if (res_payload != NULL && res_payload[0] != '\0') {
        size_t old = result->stdout_len;
        result->stdout_data = pi_realloc(result->stdout_data, old + strlen(res_payload) + 1);
        memcpy(result->stdout_data + old, res_payload, strlen(res_payload));
        result->stdout_data[old + strlen(res_payload)] = '\0';
        result->stdout_len += strlen(res_payload);
    }
    free(res_payload);
    return 0;
}

int pi_env_shell(pi_env_t *env, const char *command, const char *cwd,
                 uint64_t timeout_ms, pi_env_exec_result_t *result, char **error) {
    const char *argv[] = {"/bin/sh", "-c", command, NULL};
    return pi_env_exec(env, argv, cwd, timeout_ms, NULL, 0, result, error);
}

/* daemon */

typedef struct {
    int fd;
    int in_fd;
    int out_fd;
    char *token;
} daemon_state_t;

static void daemon_send_result(daemon_state_t *daemon, uint32_t id, pi_json *json, const char *payload, size_t payload_len) {
    send_frame(daemon->out_fd, 2, id, json, payload, payload_len);
}

static void daemon_send_error(daemon_state_t *daemon, uint32_t id, const char *code, const char *message) {
    pi_json *body = pi_json_new_object();
    pi_json_object_set_cstr(body, "code", code != NULL ? code : "unknown");
    pi_json_object_set_cstr(body, "message", message != NULL ? message : "error");
    send_frame(daemon->out_fd, 3, id, body, NULL, 0);
    pi_json_free(body);
}

static void daemon_send_event(daemon_state_t *daemon, uint32_t id, pi_json *json, const char *payload, size_t payload_len) {
    send_frame(daemon->out_fd, 4, id, json, payload, payload_len);
}

static pi_json *stat_to_json(const char *path, const struct stat *st) {
    pi_json *info = pi_json_new_object();
    pi_json_object_set_cstr(info, "path", path);
    pi_json_object_set_int(info, "size", (long long)st->st_size);
    pi_json_object_set_bool(info, "isFile", S_ISREG(st->st_mode));
    pi_json_object_set_bool(info, "isDirectory", S_ISDIR(st->st_mode));
    pi_json_object_set_bool(info, "isSymbolicLink", S_ISLNK(st->st_mode));
    pi_json_object_set_int(info, "mtimeMs", (long long)st->st_mtime * 1000LL);
    pi_json_object_set_int(info, "mode", (long long)st->st_mode);
    return info;
}

typedef struct {
    int fd;
    int dir;
    DIR *dp;
} daemon_handle_t;

static void daemon_walk(const char *root, const char *relative, int max_entries,
                        const pi_json *exclude, pi_json *entries, bool *truncated) {
    if ((int)entries->u.array.count >= max_entries) {
        *truncated = true;
        return;
    }
    char *full = relative[0] != '\0' ? pi_path_join(root, relative) : pi_strdup(root);
    DIR *dir = opendir(full);
    if (dir == NULL) { free(full); return; }
    pi_strlist_t names;
    pi_strlist_init(&names);
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        if (strcmp(entry->d_name, ".git") == 0) continue;
        pi_strlist_push(&names, entry->d_name);
    }
    closedir(dir);
    pi_strlist_sort(&names);
    for (size_t i = 0; i < names.count; ++i) {
        if ((int)entries->u.array.count >= max_entries) { *truncated = true; break; }
        char *child_rel = relative[0] != '\0' ? pi_path_join(relative, names.items[i]) : pi_strdup(names.items[i]);
        if (match_exclude(exclude, child_rel)) { free(child_rel); continue; }
        char *child_full = pi_path_join(full, names.items[i]);
        struct stat st;
        if (lstat(child_full, &st) == 0) {
            pi_json *item = pi_json_new_object();
            pi_json_object_set_cstr(item, "path", child_rel);
            pi_json_object_set_cstr(item, "kind", S_ISDIR(st.st_mode) ? "directory" : (S_ISLNK(st.st_mode) ? "link" : (S_ISREG(st.st_mode) ? "file" : "other")));
            pi_json_array_push(entries, item);
            if (S_ISDIR(st.st_mode)) daemon_walk(root, child_rel, max_entries, exclude, entries, truncated);
        }
        free(child_full);
        free(child_rel);
    }
    pi_strlist_free(&names);
    free(full);
}

static void daemon_handle(daemon_state_t *daemon, uint32_t id, pi_json *request, char *payload, size_t payload_len) {
    const char *op = pi_json_value_string(request, "op", "");
    if (strcmp(op, "hello") == 0) {
        pi_json *result = pi_json_new_object();
        pi_json_object_set_int(result, "protocol", PI_ENV_PROTOCOL_VERSION);
        pi_json_object_set_cstr(result, "version", "1.12.0");
#if defined(__linux__)
        pi_json_object_set_cstr(result, "os", "linux");
#elif defined(__APPLE__)
        pi_json_object_set_cstr(result, "os", "macos");
#else
        pi_json_object_set_cstr(result, "os", "unknown");
#endif
#if defined(__x86_64__)
        pi_json_object_set_cstr(result, "arch", "x86_64");
#elif defined(__aarch64__)
        pi_json_object_set_cstr(result, "arch", "aarch64");
#else
        pi_json_object_set_cstr(result, "arch", "unknown");
#endif
        char *home = pi_home_dir();
        char *tmp = pi_temp_dir();
        char *cwd = pi_cwd();
        pi_json_object_set_cstr(result, "home", home);
        pi_json_object_set_cstr(result, "tmpdir", tmp);
        pi_json_object_set_cstr(result, "cwd", cwd);
        pi_json_object_set_int(result, "pid", (long long)getpid());
        char exe[4096];
        ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
        if (n > 0) { exe[n] = '\0'; pi_json_object_set_cstr(result, "exe", exe); }
        pi_json *features = pi_json_new_array();
        pi_json_array_push_cstr(features, "listFiles");
        pi_json_array_push_cstr(features, "search");
        pi_json_object_set(result, "features", features);
        free(home); free(tmp); free(cwd);
        daemon_send_result(daemon, id, result, NULL, 0);
        pi_json_free(result);
    } else if (strcmp(op, "lstat") == 0 || strcmp(op, "stat") == 0) {
        const char *path = pi_json_value_string(request, "path", "");
        struct stat st;
        if (lstat(path, &st) != 0) {
            daemon_send_error(daemon, id, "ENOENT", "No such file or directory");
        } else {
            pi_json *result = pi_json_new_object();
            pi_json_object_set(result, "info", stat_to_json(path, &st));
            daemon_send_result(daemon, id, result, NULL, 0);
            pi_json_free(result);
        }
    } else if (strcmp(op, "realpath") == 0) {
        const char *path = pi_json_value_string(request, "path", "");
        char resolved[4096];
        if (realpath(path, resolved) == NULL) daemon_send_error(daemon, id, "ENOENT", "Cannot resolve path");
        else {
            pi_json *result = pi_json_new_object();
            pi_json_object_set_cstr(result, "path", resolved);
            daemon_send_result(daemon, id, result, NULL, 0);
            pi_json_free(result);
        }
    } else if (strcmp(op, "read") == 0) {
        const char *path = pi_json_value_string(request, "path", "");
        size_t size = 0;
        char *content = pi_read_file(path, &size);
        if (content == NULL) daemon_send_error(daemon, id, "ENOENT", "Cannot read file");
        else {
            pi_json *result = pi_json_new_object();
            daemon_send_result(daemon, id, result, content, size);
            pi_json_free(result);
            free(content);
        }
    } else if (strcmp(op, "write") == 0) {
        const char *path = pi_json_value_string(request, "path", "");
        bool append = pi_json_value_bool(request, "append", 0);
        bool parents = pi_json_value_bool(request, "parents", 1);
        const char *data = payload != NULL ? payload : "";
        if (parents) {
            char *dir = pi_path_dirname(path);
            pi_mkdir_p(dir);
            free(dir);
        }
        int rc = append ? pi_append_file(path, data, payload_len) : pi_write_file(path, data, payload_len);
        if (rc != 0) daemon_send_error(daemon, id, "EIO", "Cannot write file");
        else {
            pi_json *result = pi_json_new_object();
            daemon_send_result(daemon, id, result, NULL, 0);
            pi_json_free(result);
        }
    } else if (strcmp(op, "truncate") == 0) {
        const char *path = pi_json_value_string(request, "path", "");
        long long size = pi_json_value_int(request, "size", 0);
        if (truncate(path, (off_t)size) != 0) daemon_send_error(daemon, id, "EIO", "Cannot truncate file");
        else {
            pi_json *result = pi_json_new_object();
            daemon_send_result(daemon, id, result, NULL, 0);
            pi_json_free(result);
        }
    } else if (strcmp(op, "mkdir") == 0) {
        const char *path = pi_json_value_string(request, "path", "");
        bool recursive = pi_json_value_bool(request, "recursive", 0);
        int rc = recursive ? pi_mkdir_p(path) : (mkdir(path, 0755) == 0 || errno == EEXIST ? 0 : -1);
        if (rc != 0) daemon_send_error(daemon, id, "EIO", "Cannot create directory");
        else {
            pi_json *result = pi_json_new_object();
            daemon_send_result(daemon, id, result, NULL, 0);
            pi_json_free(result);
        }
    } else if (strcmp(op, "rm") == 0) {
        const char *path = pi_json_value_string(request, "path", "");
        bool recursive = pi_json_value_bool(request, "recursive", 0);
        bool force = pi_json_value_bool(request, "force", 0);
        if (!pi_path_exists(path) && force) {
            pi_json *result = pi_json_new_object();
            daemon_send_result(daemon, id, result, NULL, 0);
            pi_json_free(result);
        } else {
            int rc = recursive ? pi_remove_tree(path) : (unlink(path) == 0 ? 0 : -1);
            if (rc != 0) daemon_send_error(daemon, id, "EIO", "Cannot remove path");
            else {
                pi_json *result = pi_json_new_object();
                daemon_send_result(daemon, id, result, NULL, 0);
                pi_json_free(result);
            }
        }
    } else if (strcmp(op, "rename") == 0) {
        const char *from = pi_json_value_string(request, "path", "");
        const char *to = pi_json_value_string(request, "to", "");
        if (rename(from, to) != 0) daemon_send_error(daemon, id, "EIO", "Cannot rename path");
        else {
            pi_json *result = pi_json_new_object();
            daemon_send_result(daemon, id, result, NULL, 0);
            pi_json_free(result);
        }
    } else if (strcmp(op, "mkdtemp") == 0) {
        const char *prefix = pi_json_value_string(request, "path", "/tmp/pi-env-");
        char *template = pi_asprintf("%sXXXXXX", prefix);
        if (mkdtemp(template) == NULL) daemon_send_error(daemon, id, "EIO", "Cannot create temp directory");
        else {
            pi_json *result = pi_json_new_object();
            pi_json_object_set_cstr(result, "path", template);
            daemon_send_result(daemon, id, result, NULL, 0);
            pi_json_free(result);
        }
        free(template);
    } else if (strcmp(op, "open") == 0) {
        const char *path = pi_json_value_string(request, "path", "");
        const char *mode = pi_json_value_string(request, "mode", "");
        char *handle_id = NULL;
        if (strcmp(mode, "read") == 0) {
            FILE *fp = fopen(path, "rb");
            if (fp == NULL) daemon_send_error(daemon, id, "ENOENT", "Cannot open file");
            else {
                fclose(fp);
                daemon_send_error(daemon, id, "ENOTSUP", "open handle mode not supported");
            }
        } else {
            int fd = open(path, O_RDONLY);
            if (fd < 0) daemon_send_error(daemon, id, "ENOENT", "Cannot open file");
            else {
                pi_json *result = pi_json_new_object();
                static int next_handle_fd = 1;
                pi_json_object_set_int(result, "handle", next_handle_fd++);
                struct stat st;
                if (fstat(fd, &st) == 0) pi_json_object_set(result, "info", stat_to_json(path, &st));
                daemon_send_result(daemon, id, result, NULL, 0);
                pi_json_free(result);
                close(fd);
            }
        }
        free(handle_id);
    } else if (strcmp(op, "pread") == 0) {
        const char *path = pi_json_value_string(request, "path", "");
        long long offset = pi_json_value_int(request, "offset", 0);
        long long length = pi_json_value_int(request, "length", 65536);
        FILE *fp = fopen(path, "rb");
        if (fp == NULL) daemon_send_error(daemon, id, "ENOENT", "Cannot open file");
        else {
            if (offset > 0) fseeko(fp, (off_t)offset, SEEK_SET);
            if (length <= 0) length = 65536;
            char *buf = pi_malloc((size_t)length + 1);
            size_t got = fread(buf, 1, (size_t)length, fp);
            fclose(fp);
            pi_json *result = pi_json_new_object();
            daemon_send_result(daemon, id, result, buf, got);
            pi_json_free(result);
            free(buf);
        }
    } else if (strcmp(op, "close") == 0 || strcmp(op, "fsync") == 0 || strcmp(op, "fsyncdir") == 0) {
        pi_json *result = pi_json_new_object();
        daemon_send_result(daemon, id, result, NULL, 0);
        pi_json_free(result);
    } else if (strcmp(op, "listFiles") == 0) {
        const char *path = pi_json_value_string(request, "path", ".");
        int max_entries = (int)pi_json_value_int(request, "maxEntries", 10000);
        pi_json *exclude = pi_json_object_get(request, "exclude");
        pi_json *entries = pi_json_new_array();
        bool truncated = false;
        daemon_walk(path, "", max_entries > 0 ? max_entries : 10000, exclude, entries, &truncated);
        pi_json *result = pi_json_new_object();
        pi_json_object_set(result, "entries", entries);
        pi_json_object_set_bool(result, "truncated", truncated);
        daemon_send_result(daemon, id, result, NULL, 0);
        pi_json_free(result);
    } else if (strcmp(op, "listDir") == 0 || strcmp(op, "opendir") == 0) {
        const char *path = pi_json_value_string(request, "path", ".");
        if (strcmp(op, "opendir") == 0) {
            pi_json *result = pi_json_new_object();
            pi_json_object_set_int(result, "handle", 1);
            daemon_send_result(daemon, id, result, NULL, 0);
            pi_json_free(result);
        } else {
            DIR *dir = opendir(path);
            if (dir == NULL) daemon_send_error(daemon, id, "ENOENT", "Cannot open directory");
            else {
                pi_json *entries = pi_json_new_array();
                struct dirent *entry;
                while ((entry = readdir(dir)) != NULL) {
                    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
                    pi_json_array_push_cstr(entries, entry->d_name);
                }
                closedir(dir);
                pi_json *result = pi_json_new_object();
                pi_json_object_set(result, "entries", entries);
                daemon_send_result(daemon, id, result, NULL, 0);
                pi_json_free(result);
            }
        }
    } else if (strcmp(op, "exec") == 0) {
        const char *cwd = pi_json_value_string(request, "cwd", NULL);
        long long timeout_ms = pi_json_value_int(request, "timeoutMs", 0);
        pi_json *argv_json = pi_json_object_get(request, "argv");
        pi_strlist_t args;
        pi_strlist_init(&args);
        if (argv_json != NULL && argv_json->type == PI_JSON_ARRAY) {
            for (size_t i = 0; i < argv_json->u.array.count; ++i) {
                pi_json *arg = argv_json->u.array.items[i];
                if (arg != NULL && arg->type == PI_JSON_STRING) pi_strlist_push(&args, arg->u.string.ptr);
            }
        }
        pi_strlist_push_owned(&args, NULL);
        pi_json *result_json = pi_json_new_object();
        pi_exec_result_t local;
        int rc = pi_exec_run((const char *const *)args.items, cwd, payload, payload_len,
                             timeout_ms > 0 ? (uint64_t)timeout_ms : 0, &local);
        pi_strlist_free(&args);
        if (local.output != NULL && local.output_len > 0) {
            pi_json *ev = pi_json_new_object();
            pi_json_object_set_cstr(ev, "channel", "stdout");
            daemon_send_event(daemon, id, ev, local.output, local.output_len);
            pi_json_free(ev);
        }
        if (local.error != NULL && local.error_len > 0) {
            pi_json *ev = pi_json_new_object();
            pi_json_object_set_cstr(ev, "channel", "stderr");
            daemon_send_event(daemon, id, ev, local.error, local.error_len);
            pi_json_free(ev);
        }
        if (rc == -2 || local.timed_out) {
            pi_json_free(result_json);
            pi_exec_result_free(&local);
            daemon_send_error(daemon, id, "timeout", "timeout");
        } else {
            pi_json_object_set_int(result_json, "exitCode", local.exit_code);
            daemon_send_result(daemon, id, result_json, NULL, 0);
            pi_json_free(result_json);
            pi_exec_result_free(&local);
        }
    } else if (strcmp(op, "process") == 0 || strcmp(op, "pty") == 0 || strcmp(op, "processWrite") == 0) {
        daemon_send_error(daemon, id, "ENOTSUP", "not supported");
    } else {
        daemon_send_error(daemon, id, "EINVAL", "Unknown operation");
    }
}

int pi_env_daemon_main(int argc, char **argv) {
    const char *token = NULL;
    bool serve = false;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "serve") == 0) serve = true;
        else if (strcmp(argv[i], "--token") == 0 && i + 1 < argc) token = argv[++i];
    }
    if (!serve) {
        printf("Usage: pi-env serve --token <token>\n");
        return 1;
    }
    if (token == NULL) token = "";
    signal(SIGPIPE, SIG_IGN);
    pi_buf_t sync;
    pi_buf_init(&sync);
    pi_buf_appendf(&sync, "PI-ENV %s\n", token);
    if (write_all_fd(STDOUT_FILENO, sync.data, sync.len) != 0) {
        pi_buf_free(&sync);
        return 1;
    }
    pi_buf_free(&sync);
    daemon_state_t daemon;
    memset(&daemon, 0, sizeof(daemon));
    daemon.fd = STDIN_FILENO;
    daemon.in_fd = STDIN_FILENO;
    daemon.out_fd = STDOUT_FILENO;
    daemon.token = pi_strdup(token);
    frame_buffer_t buffer;
    memset(&buffer, 0, sizeof(buffer));
    for (;;) {
        uint8_t type = 0;
        uint32_t id = 0;
        char *json = NULL;
        char *payload = NULL;
        size_t payload_len = 0;
        size_t consumed = 0;
        int rc = pi_env_frame_decode(buffer.buffer, buffer.len, &type, &id, &json, &payload, &payload_len, &consumed);
        if (rc == 0) {
            unsigned char temp[8192];
            ssize_t n = read(STDIN_FILENO, temp, sizeof(temp));
            if (n <= 0) break;
            if (buffer.len + (size_t)n > buffer.cap) {
                size_t cap = buffer.cap == 0 ? 8192 : buffer.cap;
                while (cap < buffer.len + (size_t)n) cap *= 2;
                buffer.buffer = pi_realloc(buffer.buffer, cap);
                buffer.cap = cap;
            }
            memcpy(buffer.buffer + buffer.len, temp, (size_t)n);
            buffer.len += (size_t)n;
            continue;
        }
        if (rc < 0) break;
        if (consumed < buffer.len) {
            memmove(buffer.buffer, buffer.buffer + consumed, buffer.len - consumed);
        }
        buffer.len -= consumed;
        if (type == 1) {
            char *error = NULL;
            pi_json *request = json != NULL ? pi_json_parse(json, strlen(json), &error) : NULL;
            free(error);
            if (request == NULL) {
                daemon_send_error(&daemon, id, "EINVAL", "Invalid JSON");
            } else {
                daemon_handle(&daemon, id, request, payload, payload_len);
            }
            pi_json_free(request);
        } else if (type == 5) {
            /* cancel handled synchronously; no-op */
        }
        free(json);
        free(payload);
    }
    free(daemon.token);
    free(buffer.buffer);
    return 0;
}
