/**
 * @file pith_provider.c
 * @brief LLM provider integration (OpenAI-compatible and Anthropic APIs)
 *
 * HTTP is performed by invoking the `curl` command line tool with fork/exec
 * and pipes (no shell, no libcurl headers). This keeps the build dependency
 * free while still supporting HTTPS endpoints. On Windows the transport
 * currently reports PITH_ERR_INTERNAL_ERROR.
 */

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pith/pith.h"
#include "pith/pith_provider.h"
#include "pith/pith_util.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#ifndef _WIN32
#include <errno.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#endif

#define PITH_PROVIDER_DEFAULT_MAX_TOKENS 4096ULL
#define PITH_PROVIDER_CURL_TIMEOUT "120"

/* ============================================================================
 * Provider Structure
 * ============================================================================ */

struct pith_provider {
    char *name;
    char *model;
    char *api_key;
    char *base_url;
    pith_provider_kind_t kind;
};

/* ============================================================================
 * Helpers
 * ============================================================================ */

static void provider_error(char *error, size_t error_size, const char *message) {
    if (error != NULL && error_size > 0U) {
        snprintf(error, error_size, "%s", message != NULL ? message : "");
    }
}

static int provider_kind_from_name(const char *name,
                                   pith_provider_kind_t *kind,
                                   const char **default_base) {
    if (pith_util_strcasecmp(name, "openai") == 0) {
        *kind = PITH_PROVIDER_KIND_OPENAI;
        *default_base = "https://api.openai.com/v1";
        return 1;
    }
    if (pith_util_strcasecmp(name, "anthropic") == 0) {
        *kind = PITH_PROVIDER_KIND_ANTHROPIC;
        *default_base = "https://api.anthropic.com/v1";
        return 1;
    }
    return 0;
}

/* Set an owned value on an object; frees value on failure. */
static int json_object_set_owned(pi_json *object, const char *key,
                                 pi_json *value) {
    if (value == NULL) {
        return 0;
    }
    if (!pi_json_object_set(object, key, value)) {
        pi_json_free(value);
        return 0;
    }
    return 1;
}

/* Duplicate a string field; returns 1 on success. */
static int json_dup_string(pi_json *object, const char *key,
                           char **out, size_t *out_len) {
    const char *value = NULL;
    size_t len = 0U;
    if (object == NULL || !pi_json_get_string(object, key, &value, &len)) {
        return 0;
    }
    char *copy = (char *)malloc(len + 1U);
    if (copy == NULL) {
        return 0;
    }
    memcpy(copy, value, len);
    copy[len] = '\0';
    *out = copy;
    if (out_len != NULL) {
        *out_len = len;
    }
    return 1;
}

static size_t json_usage_int(pi_json *object, const char *key) {
    long long value = 0LL;
    if (object != NULL && pi_json_get_int(object, key, &value) && value > 0LL) {
        return (size_t)value;
    }
    return 0U;
}

/* ============================================================================
 * Provider Lifecycle
 * ============================================================================ */

pith_provider_t *pith_provider_create(const char *name, const char *model,
                                      const char *api_key, const char *base_url) {
    if (name == NULL || name[0] == '\0' || model == NULL || model[0] == '\0') {
        return NULL;
    }

    pith_provider_kind_t kind = PITH_PROVIDER_KIND_OPENAI_COMPAT;
    const char *default_base = NULL;
    int known = provider_kind_from_name(name, &kind, &default_base);
    if (!known) {
        kind = PITH_PROVIDER_KIND_OPENAI_COMPAT;
    }

    const char *base = (base_url != NULL && base_url[0] != '\0')
                           ? base_url
                           : default_base;
    if (base == NULL || base[0] == '\0') {
        /* Unknown provider names require an explicit base URL. */
        return NULL;
    }

    const char *key = NULL;
    if (api_key != NULL && api_key[0] != '\0') {
        key = api_key;
    } else {
        const char *primary = NULL;
        const char *secondary = "PITH_API_KEY";
        switch (kind) {
            case PITH_PROVIDER_KIND_OPENAI:
                primary = "OPENAI_API_KEY";
                break;
            case PITH_PROVIDER_KIND_ANTHROPIC:
                primary = "ANTHROPIC_API_KEY";
                break;
            default:
                primary = "PITH_API_KEY";
                secondary = "OPENAI_API_KEY";
                break;
        }
        key = getenv(primary);
        if (key == NULL || key[0] == '\0') {
            key = getenv(secondary);
        }
        if (key != NULL && key[0] == '\0') {
            key = NULL;
        }
    }

    pith_provider_t *provider =
        (pith_provider_t *)malloc(sizeof(pith_provider_t));
    if (provider == NULL) {
        return NULL;
    }
    provider->kind = kind;
    provider->name = pith_util_strdup(name);
    provider->model = pith_util_strdup(model);
    provider->base_url = pith_util_strdup(base);
    provider->api_key = (key != NULL) ? pith_util_strdup(key) : NULL;

    if (provider->name == NULL || provider->model == NULL ||
        provider->base_url == NULL || (key != NULL && provider->api_key == NULL)) {
        pith_provider_free(provider);
        return NULL;
    }

    /* Normalize the base URL by stripping trailing slashes. */
    size_t base_len = strlen(provider->base_url);
    while (base_len > 0U && provider->base_url[base_len - 1U] == '/') {
        provider->base_url[--base_len] = '\0';
    }
    if (base_len == 0U) {
        pith_provider_free(provider);
        return NULL;
    }

    return provider;
}

pith_provider_t *pith_provider_copy(const pith_provider_t *provider) {
    if (provider == NULL) {
        return NULL;
    }
    return pith_provider_create(provider->name, provider->model,
                                provider->api_key, provider->base_url);
}

void pith_provider_free(pith_provider_t *provider) {
    if (provider == NULL) {
        return;
    }
    free(provider->name);
    free(provider->model);
    free(provider->api_key);
    free(provider->base_url);
    free(provider);
}

const char *pith_provider_get_name(const pith_provider_t *provider) {
    return provider != NULL ? provider->name : NULL;
}

const char *pith_provider_get_model(const pith_provider_t *provider) {
    return provider != NULL ? provider->model : NULL;
}

const char *pith_provider_get_base_url(const pith_provider_t *provider) {
    return provider != NULL ? provider->base_url : NULL;
}

pith_provider_kind_t pith_provider_get_kind(const pith_provider_t *provider) {
    return provider != NULL ? provider->kind : PITH_PROVIDER_KIND_OPENAI;
}

/* ============================================================================
 * Request Building
 * ============================================================================ */

char *pith_provider_build_request(const pith_provider_t *provider,
                                  const pi_json *messages) {
    if (provider == NULL || messages == NULL ||
        messages->type != PI_JSON_ARRAY) {
        return NULL;
    }

    pi_json *root = pi_json_new_object();
    if (root == NULL) {
        return NULL;
    }
    pi_json *messages_copy = pi_json_copy(messages);
    if (messages_copy == NULL) {
        pi_json_free(root);
        return NULL;
    }

    if (!json_object_set_owned(root, "model",
                               pi_json_new_string(provider->model,
                                                  strlen(provider->model)))) {
        pi_json_free(messages_copy);
        pi_json_free(root);
        return NULL;
    }
    if (!json_object_set_owned(root, "messages", messages_copy)) {
        pi_json_free(root);
        return NULL;
    }
    if (provider->kind == PITH_PROVIDER_KIND_ANTHROPIC &&
        !json_object_set_owned(root, "max_tokens",
                               pi_json_new_uint(PITH_PROVIDER_DEFAULT_MAX_TOKENS))) {
        pi_json_free(root);
        return NULL;
    }

    char *error = NULL;
    char *json = pi_json_dump(root, -1, &error);
    pi_json_free(root);
    free(error);
    return json;
}

/* ============================================================================
 * Response Parsing
 * ============================================================================ */

int pith_provider_parse_response(const pith_provider_t *provider,
                                 const char *body, size_t body_len,
                                 char **content, size_t *content_len,
                                 size_t *prompt_tokens,
                                 size_t *completion_tokens,
                                 char *error, size_t error_size) {
    if (content != NULL) {
        *content = NULL;
    }
    if (content_len != NULL) {
        *content_len = 0U;
    }
    if (prompt_tokens != NULL) {
        *prompt_tokens = 0U;
    }
    if (completion_tokens != NULL) {
        *completion_tokens = 0U;
    }

    if (provider == NULL || body == NULL) {
        provider_error(error, error_size, "invalid arguments");
        return PITH_ERR_INVALID_ARGS;
    }

    char *parse_error = NULL;
    pi_json *root = pi_json_parse(body, body_len, &parse_error);
    free(parse_error);
    if (root == NULL) {
        provider_error(error, error_size, "provider returned invalid JSON");
        return PITH_ERR_JSON_PARSE_ERROR;
    }
    if (root->type != PI_JSON_OBJECT) {
        pi_json_free(root);
        provider_error(error, error_size, "provider response is not a JSON object");
        return PITH_ERR_MALFORMED_RESPONSE;
    }

    /* API error bodies: {"error":{"message":"..."}} or {"error":"..."}. */
    pi_json *api_error = pi_json_object_get(root, "error");
    if (api_error != NULL) {
        char *message = NULL;
        if (api_error->type == PI_JSON_OBJECT) {
            (void)json_dup_string(api_error, "message", &message, NULL);
        } else if (api_error->type == PI_JSON_STRING) {
            size_t len = api_error->u.string.len;
            message = (char *)malloc(len + 1U);
            if (message != NULL) {
                memcpy(message, api_error->u.string.ptr, len);
                message[len] = '\0';
            }
        }
        provider_error(error, error_size,
                       message != NULL ? message : "provider returned an error");
        free(message);
        pi_json_free(root);
        return PITH_ERR_HTTP_ERROR;
    }

    char *text = NULL;
    size_t text_len = 0U;
    size_t prompt = 0U;
    size_t completion = 0U;

    if (provider->kind == PITH_PROVIDER_KIND_ANTHROPIC) {
        /* Anthropic: content is an array of blocks such as {"type":"text",...}. */
        pi_json *blocks = pi_json_object_get(root, "content");
        if (blocks != NULL && blocks->type == PI_JSON_ARRAY) {
            for (size_t i = 0U; i < blocks->u.array.count; ++i) {
                pi_json *block = blocks->u.array.items[i];
                if (block == NULL || block->type != PI_JSON_OBJECT) {
                    continue;
                }
                const char *type = NULL;
                size_t type_len = 0U;
                (void)pi_json_get_string(block, "type", &type, &type_len);
                if (type != NULL &&
                    !(type_len == 4U && memcmp(type, "text", 4U) == 0)) {
                    continue;
                }
                if (json_dup_string(block, "text", &text, &text_len)) {
                    break;
                }
            }
        }
        pi_json *usage = pi_json_object_get(root, "usage");
        if (usage != NULL) {
            prompt = json_usage_int(usage, "input_tokens");
            completion = json_usage_int(usage, "completion_tokens");
        }
    } else {
        /* OpenAI compatible: choices[0].message.content. */
        pi_json *choices = pi_json_object_get(root, "choices");
        if (choices != NULL && choices->type == PI_JSON_ARRAY &&
            choices->u.array.count > 0U) {
            pi_json *choice = choices->u.array.items[0];
            pi_json *message = NULL;
            if (choice != NULL && choice->type == PI_JSON_OBJECT) {
                message = pi_json_object_get(choice, "message");
            }
            if (message != NULL) {
                (void)json_dup_string(message, "content", &text, &text_len);
            }
        }
        pi_json *usage = pi_json_object_get(root, "usage");
        if (usage != NULL) {
            prompt = json_usage_int(usage, "prompt_tokens");
            completion = json_usage_int(usage, "completion_tokens");
        }
    }

    if (text == NULL) {
        pi_json_free(root);
        provider_error(error, error_size,
                       "provider response did not contain message content");
        return PITH_ERR_MALFORMED_RESPONSE;
    }

    if (content != NULL) {
        *content = text;
    } else {
        free(text);
    }
    if (content_len != NULL) {
        *content_len = text_len;
    }
    if (prompt_tokens != NULL) {
        *prompt_tokens = prompt;
    }
    if (completion_tokens != NULL) {
        *completion_tokens = completion;
    }
    pi_json_free(root);
    return PITH_OK;
}

/* ============================================================================
 * HTTP Transport (curl command line tool)
 * ============================================================================ */

int pith_provider_post(const pith_provider_t *provider, const char *body,
                       char **response, size_t *response_len,
                       char *error, size_t error_size) {
    if (response != NULL) {
        *response = NULL;
    }
    if (response_len != NULL) {
        *response_len = 0U;
    }

    if (provider == NULL || body == NULL) {
        provider_error(error, error_size, "invalid arguments");
        return PITH_ERR_INVALID_ARGS;
    }
    if (provider->api_key == NULL || provider->api_key[0] == '\0') {
        provider_error(error, error_size,
                       "API key is not configured; set OPENAI_API_KEY, "
                       "ANTHROPIC_API_KEY, or PITH_API_KEY");
        return PITH_ERR_CONFIG_ERROR;
    }

#ifdef _WIN32
    (void)body;
    provider_error(error, error_size,
                   "HTTP transport currently requires the curl command on "
                   "POSIX systems");
    return PITH_ERR_INTERNAL_ERROR;
#else
    const char *path = provider->kind == PITH_PROVIDER_KIND_ANTHROPIC
                           ? "/messages"
                           : "/chat/completions";
    size_t base_len = strlen(provider->base_url);
    size_t path_len = strlen(path);
    char *url = (char *)malloc(base_len + path_len + 1U);
    if (url == NULL) {
        provider_error(error, error_size, "out of memory");
        return PITH_ERR_NO_MEMORY;
    }
    memcpy(url, provider->base_url, base_len);
    memcpy(url + base_len, path, path_len + 1U);

    const char *auth_prefix = provider->kind == PITH_PROVIDER_KIND_ANTHROPIC
                                  ? "x-api-key: "
                                  : "Authorization: Bearer ";
    size_t prefix_len = strlen(auth_prefix);
    size_t key_len = strlen(provider->api_key);
    char *auth = (char *)malloc(prefix_len + key_len + 1U);
    if (auth == NULL) {
        free(url);
        provider_error(error, error_size, "out of memory");
        return PITH_ERR_NO_MEMORY;
    }
    snprintf(auth, prefix_len + key_len + 1U, "%s%s", auth_prefix,
             provider->api_key);

    size_t capacity = 8192U;
    size_t length = 0U;
    char *buffer = (char *)malloc(capacity + 1U);
    if (buffer == NULL) {
        free(url);
        free(auth);
        provider_error(error, error_size, "out of memory");
        return PITH_ERR_NO_MEMORY;
    }

    char *argv[20];
    int argc = 0;
    argv[argc++] = (char *)"curl";
    argv[argc++] = (char *)"--silent";
    argv[argc++] = (char *)"--show-error";
    argv[argc++] = (char *)"--request";
    argv[argc++] = (char *)"POST";
    argv[argc++] = (char *)"--header";
    argv[argc++] = (char *)"Content-Type: application/json";
    argv[argc++] = (char *)"--header";
    argv[argc++] = auth;
    argv[argc++] = (char *)"--data";
    argv[argc++] = (char *)body;
    argv[argc++] = (char *)"--max-time";
    argv[argc++] = (char *)PITH_PROVIDER_CURL_TIMEOUT;
    argv[argc++] = url;
    argv[argc] = NULL;

    int fds[2];
    if (pipe(fds) != 0) {
        free(url);
        free(auth);
        free(buffer);
        provider_error(error, error_size, "could not create pipe");
        return PITH_ERR_NETWORK_ERROR;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        free(url);
        free(auth);
        free(buffer);
        provider_error(error, error_size, "could not start curl");
        return PITH_ERR_NETWORK_ERROR;
    }

    if (pid == 0) {
        /* Child: capture stdout and stderr through the pipe, then exec curl
         * directly (no shell) so arguments cannot be injected. */
        if (dup2(fds[1], STDOUT_FILENO) < 0 ||
            dup2(fds[1], STDERR_FILENO) < 0) {
            _exit(127);
        }
        close(fds[0]);
        close(fds[1]);
        execvp("curl", argv);
        _exit(127);
    }

    /* Parent: drain the pipe while curl runs to avoid pipe-buffer deadlock. */
    close(fds[1]);
    int result = PITH_OK;
    for (;;) {
        if (length == capacity) {
            size_t new_capacity = capacity * 2U;
            char *grown = (char *)realloc(buffer, new_capacity + 1U);
            if (grown == NULL) {
                result = PITH_ERR_NO_MEMORY;
                break;
            }
            buffer = grown;
            capacity = new_capacity;
        }
        ssize_t got = read(fds[0], buffer + length, capacity - length);
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            result = PITH_ERR_NETWORK_ERROR;
            break;
        }
        if (got == 0) {
            break;
        }
        length += (size_t)got;
    }
    close(fds[0]);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        /* retry */
    }

    free(url);
    free(auth);
    buffer[length] = '\0';

    if (result != PITH_OK) {
        provider_error(error, error_size,
                       result == PITH_ERR_NO_MEMORY ? "out of memory"
                                                    : "failed to read curl output");
        free(buffer);
        return result;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        provider_error(error, error_size,
                       length > 0U ? buffer : "curl execution failed");
        free(buffer);
        return PITH_ERR_NETWORK_ERROR;
    }

    if (response != NULL) {
        *response = buffer;
    } else {
        free(buffer);
    }
    if (response_len != NULL) {
        *response_len = length;
    }
    return PITH_OK;
#endif
}

/* ============================================================================
 * Chat Completion
 * ============================================================================ */

int pith_provider_chat(const pith_provider_t *provider,
                       const pi_json *messages,
                       char **content, size_t *content_len,
                       size_t *prompt_tokens, size_t *completion_tokens,
                       char *error, size_t error_size) {
    if (content != NULL) {
        *content = NULL;
    }
    if (content_len != NULL) {
        *content_len = 0U;
    }

    if (provider == NULL || messages == NULL) {
        provider_error(error, error_size, "invalid arguments");
        return PITH_ERR_INVALID_ARGS;
    }
    if (provider->api_key == NULL || provider->api_key[0] == '\0') {
        provider_error(error, error_size,
                       "API key is not configured; set OPENAI_API_KEY, "
                       "ANTHROPIC_API_KEY, or PITH_API_KEY");
        return PITH_ERR_CONFIG_ERROR;
    }

    char *body = pith_provider_build_request(provider, messages);
    if (body == NULL) {
        provider_error(error, error_size, "could not build request body");
        return PITH_ERR_NO_MEMORY;
    }

    char *response = NULL;
    size_t response_len = 0U;
    int ret = pith_provider_post(provider, body, &response, &response_len,
                                 error, error_size);
    free(body);
    if (ret != PITH_OK) {
        return ret;
    }

    ret = pith_provider_parse_response(provider, response, response_len,
                                       content, content_len, prompt_tokens,
                                       completion_tokens, error, error_size);
    free(response);
    return ret;
}
