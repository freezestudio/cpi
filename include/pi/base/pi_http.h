#ifndef PI_BASE_HTTP_H
#define PI_BASE_HTTP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pi_http_header {
    char *name;
    char *value;
} pi_http_header_t;

typedef struct pi_http_headers {
    pi_http_header_t *items;
    size_t count;
    size_t cap;
} pi_http_headers_t;

typedef struct pi_http_response {
    long status;
    char *body;
    size_t body_len;
    char *headers;
    char *error;
    int exit_code;
} pi_http_response_t;

typedef int (*pi_http_chunk_cb)(const char *data, size_t len, void *user_data);

void pi_http_headers_init(pi_http_headers_t *headers);
void pi_http_headers_free(pi_http_headers_t *headers);
void pi_http_headers_add(pi_http_headers_t *headers, const char *name, const char *value);

void pi_http_response_init(pi_http_response_t *response);
void pi_http_response_free(pi_http_response_t *response);

int pi_http_request(const char *method, const char *url,
                    const pi_http_headers_t *headers,
                    const char *body, size_t body_len,
                    uint64_t timeout_ms,
                    pi_http_response_t *response);

int pi_http_stream(const char *method, const char *url,
                   const pi_http_headers_t *headers,
                   const char *body, size_t body_len,
                   uint64_t timeout_ms,
                   pi_http_chunk_cb callback, void *user_data,
                   pi_http_response_t *response);

int pi_http_get(const char *url, const pi_http_headers_t *headers,
                uint64_t timeout_ms, pi_http_response_t *response);

int pi_http_post(const char *url, const pi_http_headers_t *headers,
                 const char *body, size_t body_len,
                 uint64_t timeout_ms, pi_http_response_t *response);

#ifdef __cplusplus
}
#endif

#endif
