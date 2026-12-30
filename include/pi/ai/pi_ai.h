#ifndef PI_AI_H
#define PI_AI_H

#include <stdbool.h>
#include <stddef.h>

#include "pi/base/json.h"
#include "pi/base/pi_http.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pi_ai_cost {
    double input;
    double output;
    double cache_read;
    double cache_write;
} pi_ai_cost_t;

typedef struct pi_ai_model {
    char *provider;
    char *id;
    char *name;
    char *api;
    char *base_url;
    bool reasoning;
    bool image_input;
    long context_window;
    long max_tokens;
    pi_ai_cost_t cost;
    pi_json *headers;
    pi_json *thinking_level_map;
    pi_json *compat;
    pi_json *input_limits;
    char *type;
} pi_ai_model_t;

typedef struct pi_ai_model_list {
    pi_ai_model_t *items;
    size_t count;
    size_t cap;
} pi_ai_model_list_t;

void pi_ai_model_list_init(pi_ai_model_list_t *list);
void pi_ai_model_list_free(pi_ai_model_list_t *list);
void pi_ai_model_free(pi_ai_model_t *model);
pi_ai_model_t *pi_ai_model_copy(const pi_ai_model_t *model);
int pi_ai_model_list_add(pi_ai_model_list_t *list, const pi_ai_model_t *model);
int pi_ai_model_list_add_owned(pi_ai_model_list_t *list, pi_ai_model_t *model);

void pi_ai_models_load_builtin(pi_ai_model_list_t *list);
int pi_ai_models_load_file(const char *path, pi_ai_model_list_t *list);
int pi_ai_models_load_json(const pi_json *config, pi_ai_model_list_t *list);
pi_ai_model_t *pi_ai_model_find(const pi_ai_model_list_t *list,
                                const char *pattern, const char *provider,
                                const char *explicit_api_key);
pi_ai_model_t *pi_ai_model_find_exact(const pi_ai_model_list_t *list,
                                      const char *provider, const char *id);
char *pi_ai_resolve_api_key(const char *provider, const char *explicit_key,
                            const char *auth_json_path);
const char *pi_ai_provider_env_var(const char *provider);
const char *pi_ai_default_base_url(const char *provider);
pi_json *pi_ai_model_to_json(const pi_ai_model_t *model);

typedef struct pi_ai_usage {
    long long input;
    long long output;
    long long cache_read;
    long long cache_write;
    long long reasoning;
    long long image_output;
    long long total_tokens;
    pi_ai_cost_t cost;
} pi_ai_usage_t;

typedef int (*pi_ai_event_cb)(const char *event_type, const pi_json *event, void *user_data);

typedef struct pi_ai_request {
    const char *api_key;
    const char *base_url;
    const pi_json *messages;
    const pi_json *tools;
    const char *thinking_level;
    long max_tokens;
    double temperature;
    bool has_temperature;
    bool stream;
    uint64_t timeout_ms;
    const char *session_id;
    const pi_http_headers_t *headers;
    pi_ai_event_cb on_event;
    void *user_data;
    int (*is_cancelled)(void *user_data);
} pi_ai_request_t;

typedef struct pi_ai_response {
    pi_json *content;
    char *stop_reason;
    char *error_message;
    char *api;
    char *provider;
    char *model;
    char *response_model;
    char *response_id;
    char *raw_stop_reason;
    pi_ai_usage_t usage;
    long http_status;
} pi_ai_response_t;

void pi_ai_response_init(pi_ai_response_t *response);
void pi_ai_response_free(pi_ai_response_t *response);
void pi_ai_usage_calculate_cost(const pi_ai_model_t *model, pi_ai_usage_t *usage);
pi_json *pi_ai_usage_to_json(const pi_ai_usage_t *usage);
void pi_ai_usage_from_json(const pi_json *json, pi_ai_usage_t *usage);

int pi_ai_complete(const pi_ai_model_t *model, const pi_ai_request_t *request,
                   pi_ai_response_t *response);
char *pi_ai_build_request_body(const pi_ai_model_t *model, const pi_ai_request_t *request);
int pi_ai_parse_response_json(const pi_ai_model_t *model, const char *body, size_t len,
                              pi_ai_response_t *response);
const char *pi_ai_content_text(const pi_json *content);
char *pi_ai_content_text_alloc(const pi_json *content);

#ifdef __cplusplus
}
#endif

#endif
