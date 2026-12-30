#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pi/base/pi_http.h"
#include "pi/base/pi_process.h"
#include "pi/base/pi_util.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void pi_http_headers_init(pi_http_headers_t *headers) {
    headers->items = NULL;
    headers->count = 0;
    headers->cap = 0;
}

void pi_http_headers_free(pi_http_headers_t *headers) {
    for (size_t i = 0; i < headers->count; ++i) {
        free(headers->items[i].name);
        free(headers->items[i].value);
    }
    free(headers->items);
    headers->items = NULL;
    headers->count = 0;
    headers->cap = 0;
}

void pi_http_headers_add(pi_http_headers_t *headers, const char *name, const char *value) {
    if (headers->count == headers->cap) {
        size_t cap = headers->cap == 0 ? 8 : headers->cap * 2;
        headers->items = pi_realloc(headers->items, cap * sizeof(pi_http_header_t));
        headers->cap = cap;
    }
    headers->items[headers->count].name = pi_strdup(name);
    headers->items[headers->count].value = pi_strdup(value);
    headers->count++;
}

void pi_http_response_init(pi_http_response_t *response) {
    memset(response, 0, sizeof(*response));
}

void pi_http_response_free(pi_http_response_t *response) {
    free(response->body);
    free(response->headers);
    free(response->error);
    memset(response, 0, sizeof(*response));
}

static void list_push_owned(pi_strlist_t *list, char *value) {
    pi_strlist_push_owned(list, value);
}

static char *build_curl_args(pi_strlist_t *args, const char *method, const char *url,
                             const pi_http_headers_t *headers,
                             const char *body_path, const char *header_path,
                             uint64_t timeout_ms, int streaming) {
    list_push_owned(args, pi_strdup("curl"));
    list_push_owned(args, pi_strdup("-sS"));
    if (streaming) list_push_owned(args, pi_strdup("-N"));
    list_push_owned(args, pi_strdup("-D"));
    list_push_owned(args, pi_strdup(header_path));
    if (timeout_ms > 0) {
        unsigned long long seconds = (timeout_ms + 999ULL) / 1000ULL;
        if (seconds == 0) seconds = 1;
        list_push_owned(args, pi_strdup("--max-time"));
        list_push_owned(args, pi_asprintf("%llu", seconds));
        list_push_owned(args, pi_strdup("--connect-timeout"));
        list_push_owned(args, pi_asprintf("%llu", seconds < 10 ? seconds : 10));
    }
    list_push_owned(args, pi_strdup("-X"));
    list_push_owned(args, pi_strdup(method != NULL ? method : "GET"));
    if (headers != NULL) {
        for (size_t i = 0; i < headers->count; ++i) {
            list_push_owned(args, pi_strdup("-H"));
            list_push_owned(args, pi_asprintf("%s: %s", headers->items[i].name, headers->items[i].value));
        }
    }
    if (body_path != NULL) {
        list_push_owned(args, pi_strdup("--data-binary"));
        list_push_owned(args, pi_asprintf("@%s", body_path));
    }
    list_push_owned(args, pi_strdup(url));
    list_push_owned(args, NULL);
    (void)body_path;
    return NULL;
}

static long parse_status_from_headers(const char *text) {
    long status = 0;
    const char *line = text;
    while (line != NULL && *line != '\0') {
        const char *end = strchr(line, '\n');
        if (strncmp(line, "HTTP/", 5) == 0) {
            const char *space = strchr(line, ' ');
            if (space != NULL) status = strtol(space + 1, NULL, 10);
        }
        if (end == NULL) break;
        line = end + 1;
    }
    return status;
}

static int run_curl(pi_strlist_t *args, pi_http_chunk_cb callback, void *user_data,
                    pi_http_response_t *response, int capture_body) {
    (void)capture_body;
    pi_exec_result_t result;
    pi_exec_result_init(&result);
    const char *const *argv = (const char *const *)args->items;
    int rc;
    if (callback == NULL) {
        rc = pi_exec_run(argv, NULL, NULL, 0, 0, &result);
        if (rc < 0 && !result.timed_out) {
            response->error = pi_strdup("Failed to launch curl");
            pi_exec_result_free(&result);
            return -1;
        }
        if (result.output != NULL) {
            response->body = pi_strdup(result.output);
            response->body_len = result.output_len;
        } else {
            response->body = pi_strdup("");
        }
        response->error = result.error != NULL && result.error[0] != '\0' ? pi_strdup(result.error) : NULL;
        response->exit_code = result.exit_code;
        pi_exec_result_free(&result);
        return result.timed_out ? -2 : (result.exit_code == 0 ? 0 : -1);
    }
    int in_fd = -1, out_fd = -1, err_fd = -1;
    pid_t pid = -1;
    if (pi_process_spawn(argv, NULL, &in_fd, &out_fd, &err_fd, &pid) != 0) {
        response->error = pi_strdup("Failed to launch curl");
        return -1;
    }
    close(in_fd);
    pi_buf_t body_buf, err_buf;
    pi_buf_init(&body_buf);
    pi_buf_init(&err_buf);
    int flags = fcntl(out_fd, F_GETFL, 0);
    if (flags >= 0) fcntl(out_fd, F_SETFL, flags | O_NONBLOCK);
    flags = fcntl(err_fd, F_GETFL, 0);
    if (flags >= 0) fcntl(err_fd, F_SETFL, flags | O_NONBLOCK);
    int out_open = 1, err_open = 1;
    int callback_abort = 0;
    while (out_open || err_open) {
        struct pollfd fds[2];
        int count = 0;
        if (out_open) { fds[count].fd = out_fd; fds[count].events = POLLIN; fds[count].revents = 0; count++; }
        if (err_open) { fds[count].fd = err_fd; fds[count].events = POLLIN; fds[count].revents = 0; count++; }
        int ready = poll(fds, (nfds_t)count, 200);
        if (ready < 0) {
            if (errno == EINTR) continue;
            break;
        }
        int index = 0;
        if (out_open) {
            short rev = fds[index++].revents;
            if (rev & (POLLIN | POLLHUP | POLLERR)) {
                char chunk[8192];
                ssize_t n = read(out_fd, chunk, sizeof(chunk));
                if (n > 0) {
                    pi_buf_append_n(&body_buf, chunk, (size_t)n);
                    if (callback != NULL && callback(chunk, (size_t)n, user_data) != 0) {
                        callback_abort = 1;
                        kill(-pid, SIGKILL);
                        break;
                    }
                } else if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
                    close(out_fd);
                    out_fd = -1;
                    out_open = 0;
                }
            }
        }
        if (err_open) {
            short rev = fds[index].revents;
            if (rev & (POLLIN | POLLHUP | POLLERR)) {
                char chunk[4096];
                ssize_t n = read(err_fd, chunk, sizeof(chunk));
                if (n > 0) pi_buf_append_n(&err_buf, chunk, (size_t)n);
                else if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
                    close(err_fd);
                    err_fd = -1;
                    err_open = 0;
                }
            }
        }
    }
    if (out_open && out_fd >= 0) close(out_fd);
    if (err_open && err_fd >= 0) close(err_fd);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) break;
    }
    char *captured_body = pi_buf_steal(&body_buf);
    if (callback != NULL) {
        free(captured_body);
    } else {
        response->body = captured_body;
        response->body_len = strlen(captured_body);
    }
    if (err_buf.len > 0) response->error = pi_strdup(pi_buf_cstr(&err_buf));
    pi_buf_free(&err_buf);
    if (WIFEXITED(status)) response->exit_code = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) response->exit_code = 128 + WTERMSIG(status);
    return callback_abort ? -1 : (response->exit_code == 0 ? 0 : -1);
}

static int http_common(const char *method, const char *url,
                       const pi_http_headers_t *headers,
                       const char *body, size_t body_len,
                       uint64_t timeout_ms,
                       pi_http_chunk_cb callback, void *user_data,
                       pi_http_response_t *response) {
    pi_http_response_init(response);
    if (url == NULL) {
        response->error = pi_strdup("Missing URL");
        return -1;
    }
    char *body_path = NULL;
    if (body != NULL) {
        body_path = pi_make_temp_file("pi-http-body-");
        if (body_path == NULL) {
            response->error = pi_strdup("Could not create temporary body file");
            return -1;
        }
        if (pi_write_file(body_path, body, body_len) != 0) {
            unlink(body_path);
            free(body_path);
            response->error = pi_strdup("Could not write request body");
            return -1;
        }
    }
    char *header_path = pi_make_temp_file("pi-http-headers-");
    if (header_path == NULL) {
        if (body_path != NULL) unlink(body_path);
        free(body_path);
        response->error = pi_strdup("Could not create temporary header file");
        return -1;
    }
    pi_strlist_t args;
    pi_strlist_init(&args);
    build_curl_args(&args, method, url, headers, body_path, header_path, timeout_ms, callback != NULL);
    int rc = run_curl(&args, callback, user_data, response, callback == NULL);
    if (callback != NULL) {
        pi_json_free(NULL);
        free(response->body);
        response->body = NULL;
        response->body_len = 0;
    }
    size_t hlen = 0;
    char *header_text = pi_read_file(header_path, &hlen);
    if (header_text != NULL) {
        response->headers = header_text;
        response->status = parse_status_from_headers(header_text);
    }
    if (response->status == 0 && rc != 0) response->status = 0;
    pi_strlist_free(&args);
    unlink(header_path);
    free(header_path);
    if (body_path != NULL) {
        unlink(body_path);
        free(body_path);
    }
    return rc;
}

int pi_http_request(const char *method, const char *url,
                    const pi_http_headers_t *headers,
                    const char *body, size_t body_len,
                    uint64_t timeout_ms, pi_http_response_t *response) {
    return http_common(method, url, headers, body, body_len, timeout_ms, NULL, NULL, response);
}

int pi_http_stream(const char *method, const char *url,
                   const pi_http_headers_t *headers,
                   const char *body, size_t body_len,
                   uint64_t timeout_ms,
                   pi_http_chunk_cb callback, void *user_data,
                   pi_http_response_t *response) {
    return http_common(method, url, headers, body, body_len, timeout_ms, callback, user_data, response);
}

int pi_http_get(const char *url, const pi_http_headers_t *headers,
                uint64_t timeout_ms, pi_http_response_t *response) {
    return pi_http_request("GET", url, headers, NULL, 0, timeout_ms, response);
}

int pi_http_post(const char *url, const pi_http_headers_t *headers,
                 const char *body, size_t body_len,
                 uint64_t timeout_ms, pi_http_response_t *response) {
    return pi_http_request("POST", url, headers, body, body_len, timeout_ms, response);
}
