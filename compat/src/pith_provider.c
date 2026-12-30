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

static size_t json_usage_int(const pi_json *object, const char *key) {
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

void pith_provider_response_init(pith_provider_response_t *response) {
    if (response != NULL) {
        memset(response, 0, sizeof(*response));
    }
}

void pith_provider_response_free(pith_provider_response_t *response) {
    if (response == NULL) {
        return;
    }
    free(response->content);
    for (size_t i = 0U; i < response->tool_call_count; ++i) {
        free(response->tool_calls[i].id);
        free(response->tool_calls[i].name);
        free(response->tool_calls[i].arguments);
    }
    free(response->tool_calls);
    memset(response, 0, sizeof(*response));
}

static char *provider_json_dump(const pi_json *value) {
    if (value == NULL) {
        return NULL;
    }
    char *error = NULL;
    char *json = pi_json_dump(value, -1, &error);
    free(error);
    return json;
}

static pi_json *provider_json_parse(const char *text, size_t length) {
    if (text == NULL) {
        return NULL;
    }
    char *error = NULL;
    pi_json *value = pi_json_parse(text, length, &error);
    free(error);
    return value;
}

static char *provider_dup_field(const pi_json *object, const char *key,
                                const char *fallback) {
    const char *value = NULL;
    size_t length = 0U;
    if (object == NULL ||
        !pi_json_get_string(object, key, &value, &length)) {
        if (fallback == NULL) {
            return NULL;
        }
        value = fallback;
        length = strlen(fallback);
    }
    char *copy = (char *)malloc(length + 1U);
    if (copy == NULL) {
        return NULL;
    }
    memcpy(copy, value, length);
    copy[length] = '\0';
    return copy;
}

/* Append a slice to a growable string buffer. */
static int text_builder_append(char **buffer, size_t *length, size_t *capacity,
                               const char *piece, size_t piece_len) {
    if (piece_len > SIZE_MAX - *length - 1U) {
        return 0;
    }
    size_t needed = *length + piece_len + 1U;
    if (needed > *capacity) {
        size_t new_capacity = *capacity == 0U ? 64U : *capacity;
        while (new_capacity < needed) {
            if (new_capacity > SIZE_MAX / 2U) {
                return 0;
            }
            new_capacity *= 2U;
        }
        char *grown = (char *)realloc(*buffer, new_capacity);
        if (grown == NULL) {
            return 0;
        }
        *buffer = grown;
        *capacity = new_capacity;
    }
    if (piece_len > 0U) {
        memcpy(*buffer + *length, piece, piece_len);
        *length += piece_len;
    }
    (*buffer)[*length] = '\0';
    return 1;
}

static int text_builder_add_piece(char **buffer, size_t *length,
                                  size_t *capacity, const char *separator,
                                  bool *have_piece, const char *piece,
                                  size_t piece_len) {
    if (*have_piece && separator != NULL && separator[0] != '\0') {
        if (!text_builder_append(buffer, length, capacity, separator,
                                 strlen(separator))) {
            return 0;
        }
    }
    if (!text_builder_append(buffer, length, capacity, piece, piece_len)) {
        return 0;
    }
    *have_piece = true;
    return 1;
}

/* Flatten a string or pi content-block array to plain text. Text blocks are
 * joined with @p separator. Returns a malloc'd string (possibly empty). */
static char *content_flat_text(const pi_json *content, const char *separator,
                               bool *had_text) {
    if (had_text != NULL) {
        *had_text = false;
    }
    if (content == NULL) {
        return (char *)calloc(1U, 1U);
    }
    if (content->type == PI_JSON_STRING) {
        if (had_text != NULL) {
            *had_text = true;
        }
        char *copy = (char *)malloc(content->u.string.len + 1U);
        if (copy == NULL) {
            return NULL;
        }
        memcpy(copy, content->u.string.ptr, content->u.string.len);
        copy[content->u.string.len] = '\0';
        return copy;
    }
    if (content->type != PI_JSON_ARRAY) {
        return (char *)calloc(1U, 1U);
    }
    char *buffer = NULL;
    size_t length = 0U;
    size_t capacity = 0U;
    bool have_piece = false;
    for (size_t i = 0U; i < content->u.array.count; ++i) {
        const pi_json *block = content->u.array.items[i];
        if (block == NULL || block->type != PI_JSON_OBJECT) {
            continue;
        }
        const char *type = NULL;
        size_t type_len = 0U;
        if (!pi_json_get_string(block, "type", &type, &type_len) ||
            type_len != 4U || memcmp(type, "text", 4U) != 0) {
            continue;
        }
        const char *text = NULL;
        size_t text_len = 0U;
        if (!pi_json_get_string(block, "text", &text, &text_len)) {
            continue;
        }
        if (!text_builder_add_piece(&buffer, &length, &capacity, separator,
                                    &have_piece, text, text_len)) {
            free(buffer);
            return NULL;
        }
        if (had_text != NULL) {
            *had_text = true;
        }
    }
    if (buffer == NULL) {
        return (char *)calloc(1U, 1U);
    }
    return buffer;
}

/* ============================================================================
 * Pi-style message and tool conversion
 * ============================================================================ */

static pi_json *openai_convert_message(const pi_json *message) {
    if (message == NULL || message->type != PI_JSON_OBJECT) {
        return NULL;
    }
    const char *role = NULL;
    size_t role_len = 0U;
    if (!pi_json_get_string(message, "role", &role, &role_len)) {
        return NULL;
    }
    const pi_json *content = pi_json_object_get(message, "content");
    pi_json *out = pi_json_new_object();
    if (out == NULL) {
        return NULL;
    }
    if (!json_object_set_owned(out, "role",
                               pi_json_new_string(role, role_len))) {
        pi_json_free(out);
        return NULL;
    }

    bool is_assistant = role_len == 9U && memcmp(role, "assistant", 9U) == 0;
    bool is_tool_result = role_len == 10U &&
                          memcmp(role, "toolResult", 10U) == 0;
    if (is_tool_result) {
        /* OpenAI chat completions expect role "tool". */
        if (!pi_json_object_set(out, "role",
                                pi_json_new_string("tool", 4U))) {
            pi_json_free(out);
            return NULL;
        }
        char *call_id = provider_dup_field(message, "toolCallId", "");
        if (call_id == NULL ||
            !json_object_set_owned(out, "tool_call_id",
                                   pi_json_new_string(call_id, strlen(call_id)))) {
            free(call_id);
            pi_json_free(out);
            return NULL;
        }
        free(call_id);
        char *flat = content_flat_text(content, "\n", NULL);
        if (flat == NULL) {
            pi_json_free(out);
            return NULL;
        }
        const char *result_text = flat[0] != '\0' ? flat : "(no tool output)";
        if (!json_object_set_owned(out, "content",
                                   pi_json_new_string(result_text,
                                                      strlen(result_text)))) {
            free(flat);
            pi_json_free(out);
            return NULL;
        }
        free(flat);
        return out;
    }

    if (!is_assistant) {
        /* system/user: preserve simple string content; flatten block arrays. */
        if (content != NULL && content->type == PI_JSON_STRING) {
            if (!json_object_set_owned(
                    out, "content",
                    pi_json_new_string(content->u.string.ptr,
                                       content->u.string.len))) {
                pi_json_free(out);
                return NULL;
            }
        } else {
            char *flat = content_flat_text(content, "", NULL);
            if (flat == NULL ||
                !json_object_set_owned(out, "content",
                                       pi_json_new_string(flat, strlen(flat)))) {
                free(flat);
                pi_json_free(out);
                return NULL;
            }
            free(flat);
        }
        return out;
    }

    /* Assistant: text blocks become string content, toolCall blocks become
     * OpenAI tool_calls. */
    pi_json *tool_calls = pi_json_new_array();
    if (tool_calls == NULL) {
        pi_json_free(out);
        return NULL;
    }
    char *text_buffer = NULL;
    size_t text_length = 0U;
    size_t text_capacity = 0U;
    bool has_text_content = false;

    if (content != NULL && content->type == PI_JSON_STRING) {
        has_text_content = true;
        if (!text_builder_append(&text_buffer, &text_length, &text_capacity,
                                 content->u.string.ptr,
                                 content->u.string.len)) {
            free(text_buffer);
            pi_json_free(tool_calls);
            pi_json_free(out);
            return NULL;
        }
    } else if (content != NULL && content->type == PI_JSON_ARRAY) {
        for (size_t i = 0U; i < content->u.array.count; ++i) {
            const pi_json *block = content->u.array.items[i];
            if (block == NULL || block->type != PI_JSON_OBJECT) {
                continue;
            }
            const char *type = NULL;
            size_t type_len = 0U;
            if (!pi_json_get_string(block, "type", &type, &type_len)) {
                continue;
            }
            if (type_len == 4U && memcmp(type, "text", 4U) == 0) {
                const char *text = NULL;
                size_t piece_len = 0U;
                if (pi_json_get_string(block, "text", &text, &piece_len)) {
                    has_text_content = true;
                    if (!text_builder_append(&text_buffer, &text_length,
                                             &text_capacity, text,
                                             piece_len)) {
                        free(text_buffer);
                        pi_json_free(tool_calls);
                        pi_json_free(out);
                        return NULL;
                    }
                }
            } else if (type_len == 8U && memcmp(type, "toolCall", 8U) == 0) {
                const pi_json *args = pi_json_object_get(block, "arguments");
                char *args_text = NULL;
                if (args == NULL) {
                    args_text = provider_dup_field(NULL, "", "{}");
                } else if (args->type == PI_JSON_STRING) {
                    args_text = (char *)malloc(args->u.string.len + 1U);
                    if (args_text != NULL) {
                        memcpy(args_text, args->u.string.ptr,
                               args->u.string.len);
                        args_text[args->u.string.len] = '\0';
                    }
                } else {
                    args_text = provider_json_dump(args);
                }
                if (args_text == NULL) {
                    args_text = provider_dup_field(NULL, "", "{}");
                }
                pi_json *call = pi_json_new_object();
                pi_json *function = pi_json_new_object();
                char *id = provider_dup_field(block, "id", "");
                char *name = provider_dup_field(block, "name", "");
                int ok = call != NULL && function != NULL && id != NULL &&
                         name != NULL && args_text != NULL &&
                         json_object_set_owned(call, "id",
                             pi_json_new_string(id, strlen(id))) &&
                         json_object_set_owned(call, "type",
                             pi_json_new_string("function", 8U)) &&
                         json_object_set_owned(function, "name",
                             pi_json_new_string(name, strlen(name))) &&
                         json_object_set_owned(function, "arguments",
                             pi_json_new_string(args_text, strlen(args_text))) &&
                         json_object_set_owned(call, "function", function);
                free(id);
                free(name);
                free(args_text);
                if (!ok) {
                    if (call != NULL && pi_json_object_get(call, "function") == NULL) {
                        pi_json_free(function);
                    }
                    pi_json_free(call);
                    free(text_buffer);
                    pi_json_free(tool_calls);
                    pi_json_free(out);
                    return NULL;
                }
                if (!pi_json_array_push(tool_calls, call)) {
                    pi_json_free(call);
                    free(text_buffer);
                    pi_json_free(tool_calls);
                    pi_json_free(out);
                    return NULL;
                }
            }
        }
    } else if (content == NULL) {
        /* Pass through an OpenAI-style assistant message with tool_calls. */
        const pi_json *existing = pi_json_object_get(message, "tool_calls");
        if (existing != NULL && existing->type == PI_JSON_ARRAY) {
            pi_json *copy = pi_json_copy(existing);
            if (copy != NULL) {
                pi_json_free(tool_calls);
                tool_calls = copy;
            }
        }
    }

    if (has_text_content) {
        const char *text = text_buffer != NULL ? text_buffer : "";
        if (!json_object_set_owned(out, "content",
                                   pi_json_new_string(text, strlen(text)))) {
            free(text_buffer);
            pi_json_free(tool_calls);
            pi_json_free(out);
            return NULL;
        }
    } else {
        if (!json_object_set_owned(out, "content", pi_json_new_null())) {
            free(text_buffer);
            pi_json_free(tool_calls);
            pi_json_free(out);
            return NULL;
        }
    }
    if (tool_calls->u.array.count > 0U) {
        if (!json_object_set_owned(out, "tool_calls", tool_calls)) {
            free(text_buffer);
            pi_json_free(tool_calls);
            pi_json_free(out);
            return NULL;
        }
    } else {
        pi_json_free(tool_calls);
    }
    free(text_buffer);
    return out;
}

static pi_json *openai_convert_messages(const pi_json *messages) {
    pi_json *out = pi_json_new_array();
    if (out == NULL) {
        return NULL;
    }
    for (size_t i = 0U; i < messages->u.array.count; ++i) {
        pi_json *converted = openai_convert_message(messages->u.array.items[i]);
        if (converted == NULL || !pi_json_array_push(out, converted)) {
            pi_json_free(converted);
            pi_json_free(out);
            return NULL;
        }
    }
    return out;
}

static pi_json *arguments_as_object(const pi_json *arguments) {
    if (arguments != NULL && arguments->type == PI_JSON_OBJECT) {
        return pi_json_copy(arguments);
    }
    if (arguments != NULL && arguments->type == PI_JSON_STRING) {
        pi_json *parsed = provider_json_parse(arguments->u.string.ptr,
                                              arguments->u.string.len);
        if (parsed != NULL && parsed->type == PI_JSON_OBJECT) {
            return parsed;
        }
        pi_json_free(parsed);
    }
    return pi_json_new_object();
}

static pi_json *anthropic_convert_assistant(const pi_json *message) {
    const pi_json *content = pi_json_object_get(message, "content");
    pi_json *blocks = pi_json_new_array();
    if (blocks == NULL) {
        return NULL;
    }
    if (content != NULL && content->type == PI_JSON_STRING) {
        if (content->u.string.len > 0U) {
            pi_json *block = pi_json_new_object();
            if (block == NULL ||
                !json_object_set_owned(block, "type",
                    pi_json_new_string("text", 4U)) ||
                !json_object_set_owned(block, "text",
                    pi_json_new_string(content->u.string.ptr,
                                       content->u.string.len)) ||
                !pi_json_array_push(blocks, block)) {
                pi_json_free(block);
                pi_json_free(blocks);
                return NULL;
            }
        }
    } else if (content != NULL && content->type == PI_JSON_ARRAY) {
        for (size_t i = 0U; i < content->u.array.count; ++i) {
            const pi_json *item = content->u.array.items[i];
            if (item == NULL || item->type != PI_JSON_OBJECT) {
                continue;
            }
            const char *type = NULL;
            size_t type_len = 0U;
            if (!pi_json_get_string(item, "type", &type, &type_len)) {
                continue;
            }
            if (type_len == 4U && memcmp(type, "text", 4U) == 0) {
                const char *text = NULL;
                size_t text_len = 0U;
                if (!pi_json_get_string(item, "text", &text, &text_len) ||
                    text_len == 0U) {
                    continue;
                }
                pi_json *block = pi_json_new_object();
                if (block == NULL ||
                    !json_object_set_owned(block, "type",
                        pi_json_new_string("text", 4U)) ||
                    !json_object_set_owned(block, "text",
                        pi_json_new_string(text, text_len)) ||
                    !pi_json_array_push(blocks, block)) {
                    pi_json_free(block);
                    pi_json_free(blocks);
                    return NULL;
                }
            } else if (type_len == 8U &&
                       memcmp(type, "toolCall", 8U) == 0) {
                char *id = provider_dup_field(item, "id", "");
                char *name = provider_dup_field(item, "name", "");
                pi_json *input = arguments_as_object(
                    pi_json_object_get(item, "arguments"));
                pi_json *block = pi_json_new_object();
                int ok = id != NULL && name != NULL && input != NULL &&
                         block != NULL &&
                         json_object_set_owned(block, "type",
                             pi_json_new_string("tool_use", 8U)) &&
                         json_object_set_owned(block, "id",
                             pi_json_new_string(id, strlen(id))) &&
                         json_object_set_owned(block, "name",
                             pi_json_new_string(name, strlen(name))) &&
                         json_object_set_owned(block, "input", input);
                if (!ok && block != NULL &&
                    pi_json_object_get(block, "input") == NULL) {
                    pi_json_free(input);
                }
                free(id);
                free(name);
                if (!ok || !pi_json_array_push(blocks, block)) {
                    pi_json_free(block);
                    pi_json_free(blocks);
                    return NULL;
                }
            }
        }
    }
    if (blocks->u.array.count == 0U) {
        pi_json_free(blocks);
        return NULL;
    }
    pi_json *out = pi_json_new_object();
    if (out == NULL ||
        !json_object_set_owned(out, "role",
            pi_json_new_string("assistant", 9U)) ||
        !json_object_set_owned(out, "content", blocks)) {
        if (out != NULL && pi_json_object_get(out, "content") == NULL) {
            pi_json_free(blocks);
        }
        pi_json_free(out);
        return NULL;
    }
    return out;
}

static int anthropic_append_tool_result(pi_json *content_array,
                                        const pi_json *message) {
    const pi_json *content = pi_json_object_get(message, "content");
    char *flat = content_flat_text(content, "\n", NULL);
    if (flat == NULL) {
        return 0;
    }
    char *id = provider_dup_field(message, "toolCallId", "");
    pi_json *block = pi_json_new_object();
    int is_error = 0;
    (void)pi_json_get_bool(message, "isError", &is_error);
    int ok = id != NULL && block != NULL &&
             json_object_set_owned(block, "type",
                 pi_json_new_string("tool_result", 11U)) &&
             json_object_set_owned(block, "tool_use_id",
                 pi_json_new_string(id, strlen(id))) &&
             json_object_set_owned(block, "content",
                 pi_json_new_string(flat, strlen(flat))) &&
             json_object_set_owned(block, "is_error",
                 pi_json_new_bool(is_error != 0));
    free(id);
    free(flat);
    if (!ok || !pi_json_array_push(content_array, block)) {
        pi_json_free(block);
        return 0;
    }
    return 1;
}

/* Convert pi-style messages into Anthropic's alternating message list and
 * extract system messages into a top-level system string. */
static pi_json *anthropic_convert_messages(const pi_json *messages,
                                           char **system_out) {
    *system_out = NULL;
    size_t sys_len = 0U;
    size_t sys_cap = 0U;
    bool have_system = false;
    pi_json *out = pi_json_new_array();
    if (out == NULL) {
        return NULL;
    }
    for (size_t i = 0U; i < messages->u.array.count; ++i) {
        const pi_json *message = messages->u.array.items[i];
        if (message == NULL || message->type != PI_JSON_OBJECT) {
            continue;
        }
        const char *role = NULL;
        size_t role_len = 0U;
        if (!pi_json_get_string(message, "role", &role, &role_len)) {
            continue;
        }
        if (role_len == 6U && memcmp(role, "system", 6U) == 0) {
            char *flat = content_flat_text(
                pi_json_object_get(message, "content"), "\n", NULL);
            if (flat == NULL ||
                !text_builder_add_piece(system_out, &sys_len, &sys_cap,
                                        "\n\n", &have_system, flat,
                                        strlen(flat))) {
                free(flat);
                free(*system_out);
                *system_out = NULL;
                pi_json_free(out);
                return NULL;
            }
            free(flat);
            continue;
        }
        if (role_len == 10U &&
            memcmp(role, "toolResult", 10U) == 0) {
            pi_json *content_array = pi_json_new_array();
            if (content_array == NULL) {
                free(*system_out);
                *system_out = NULL;
                pi_json_free(out);
                return NULL;
            }
            size_t j = i;
            while (j < messages->u.array.count) {
                const pi_json *candidate = messages->u.array.items[j];
                const char *candidate_role = NULL;
                size_t candidate_len = 0U;
                if (candidate == NULL || candidate->type != PI_JSON_OBJECT ||
                    !pi_json_get_string(candidate, "role", &candidate_role,
                                        &candidate_len) ||
                    candidate_len != 10U ||
                    memcmp(candidate_role, "toolResult", 10U) != 0) {
                    break;
                }
                if (!anthropic_append_tool_result(content_array, candidate)) {
                    pi_json_free(content_array);
                    free(*system_out);
                    *system_out = NULL;
                    pi_json_free(out);
                    return NULL;
                }
                ++j;
            }
            i = j - 1U;
            pi_json *user = pi_json_new_object();
            if (user == NULL ||
                !json_object_set_owned(user, "role",
                    pi_json_new_string("user", 4U)) ||
                !json_object_set_owned(user, "content", content_array)) {
                if (user != NULL &&
                    pi_json_object_get(user, "content") == NULL) {
                    pi_json_free(content_array);
                }
                pi_json_free(user);
                free(*system_out);
                *system_out = NULL;
                pi_json_free(out);
                return NULL;
            }
            if (!pi_json_array_push(out, user)) {
                pi_json_free(user);
                free(*system_out);
                *system_out = NULL;
                pi_json_free(out);
                return NULL;
            }
            continue;
        }
        pi_json *converted = NULL;
        if (role_len == 9U && memcmp(role, "assistant", 9U) == 0) {
            converted = anthropic_convert_assistant(message);
            if (converted == NULL) {
                /* Skip empty assistant messages, as pi does. */
                continue;
            }
        } else if (role_len == 4U && memcmp(role, "user", 4U) == 0) {
            const pi_json *content = pi_json_object_get(message, "content");
            converted = pi_json_new_object();
            if (converted == NULL ||
                !json_object_set_owned(converted, "role",
                    pi_json_new_string("user", 4U))) {
                pi_json_free(converted);
                free(*system_out);
                *system_out = NULL;
                pi_json_free(out);
                return NULL;
            }
            if (content != NULL && content->type == PI_JSON_STRING) {
                if (!json_object_set_owned(converted, "content",
                        pi_json_new_string(content->u.string.ptr,
                                           content->u.string.len))) {
                    pi_json_free(converted);
                    free(*system_out);
                    *system_out = NULL;
                    pi_json_free(out);
                    return NULL;
                }
            } else {
                char *flat = content_flat_text(content, "", NULL);
                if (flat == NULL ||
                    !json_object_set_owned(converted, "content",
                        pi_json_new_string(flat, strlen(flat)))) {
                    free(flat);
                    pi_json_free(converted);
                    free(*system_out);
                    *system_out = NULL;
                    pi_json_free(out);
                    return NULL;
                }
                free(flat);
            }
        }
        if (converted != NULL) {
            if (!pi_json_array_push(out, converted)) {
                pi_json_free(converted);
                free(*system_out);
                *system_out = NULL;
                pi_json_free(out);
                return NULL;
            }
        }
    }
    return out;
}

static pi_json *convert_tool_definitions(pith_provider_kind_t kind,
                                         const pith_provider_tool_t *tools,
                                         size_t tool_count) {
    pi_json *array = pi_json_new_array();
    if (array == NULL) {
        return NULL;
    }
    for (size_t i = 0U; i < tool_count; ++i) {
        if (tools[i].name == NULL) {
            continue;
        }
        pi_json *schema = NULL;
        if (tools[i].parameters != NULL) {
            schema = provider_json_parse(tools[i].parameters,
                                         strlen(tools[i].parameters));
        }
        if (schema == NULL || schema->type != PI_JSON_OBJECT) {
            pi_json_free(schema);
            schema = pi_json_new_object();
        }
        if (schema == NULL) {
            pi_json_free(array);
            return NULL;
        }
        pi_json *definition = pi_json_new_object();
        int ok = definition != NULL;
        if (ok && kind == PITH_PROVIDER_KIND_ANTHROPIC) {
            ok = json_object_set_owned(definition, "name",
                     pi_json_new_string(tools[i].name,
                                        strlen(tools[i].name))) &&
                 (tools[i].description == NULL ||
                  json_object_set_owned(definition, "description",
                     pi_json_new_string(tools[i].description,
                                        strlen(tools[i].description)))) &&
                 json_object_set_owned(definition, "input_schema", schema);
            if (!ok && definition != NULL &&
                pi_json_object_get(definition, "input_schema") == NULL) {
                pi_json_free(schema);
            }
        } else if (ok) {
            pi_json *function = pi_json_new_object();
            ok = function != NULL &&
                 json_object_set_owned(function, "name",
                     pi_json_new_string(tools[i].name,
                                        strlen(tools[i].name))) &&
                 (tools[i].description == NULL ||
                  json_object_set_owned(function, "description",
                     pi_json_new_string(tools[i].description,
                                        strlen(tools[i].description)))) &&
                 json_object_set_owned(function, "parameters", schema) &&
                 json_object_set_owned(definition, "type",
                     pi_json_new_string("function", 8U)) &&
                 json_object_set_owned(definition, "function", function);
            if (!ok) {
                if (function != NULL &&
                    pi_json_object_get(function, "parameters") == NULL) {
                    pi_json_free(schema);
                }
                pi_json_free(function);
            }
        }
        if (!ok || !pi_json_array_push(array, definition)) {
            pi_json_free(definition);
            pi_json_free(array);
            return NULL;
        }
    }
    return array;
}

char *pith_provider_build_request_with_tools(
    const pith_provider_t *provider, const pi_json *messages,
    const pith_provider_tool_t *tools, size_t tool_count) {
    if (provider == NULL || messages == NULL ||
        messages->type != PI_JSON_ARRAY ||
        (tool_count > 0U && tools == NULL)) {
        return NULL;
    }
    pi_json *root = pi_json_new_object();
    if (root == NULL) {
        return NULL;
    }
    if (!json_object_set_owned(root, "model",
            pi_json_new_string(provider->model,
                               strlen(provider->model)))) {
        pi_json_free(root);
        return NULL;
    }

    if (provider->kind == PITH_PROVIDER_KIND_ANTHROPIC) {
        char *system = NULL;
        pi_json *converted = anthropic_convert_messages(messages, &system);
        if (converted == NULL) {
            free(system);
            pi_json_free(root);
            return NULL;
        }
        if (!json_object_set_owned(root, "messages", converted)) {
            pi_json_free(converted);
            free(system);
            pi_json_free(root);
            return NULL;
        }
        if (!json_object_set_owned(root, "max_tokens",
                pi_json_new_uint(PITH_PROVIDER_DEFAULT_MAX_TOKENS))) {
            free(system);
            pi_json_free(root);
            return NULL;
        }
        if (system != NULL && system[0] != '\0') {
            if (!json_object_set_owned(root, "system",
                    pi_json_new_string(system, strlen(system)))) {
                free(system);
                pi_json_free(root);
                return NULL;
            }
        }
        free(system);
        if (tool_count > 0U) {
            pi_json *defs = convert_tool_definitions(provider->kind, tools,
                                                     tool_count);
            if (defs == NULL ||
                !json_object_set_owned(root, "tools", defs)) {
                pi_json_free(defs);
                pi_json_free(root);
                return NULL;
            }
        }
    } else {
        pi_json *converted = openai_convert_messages(messages);
        if (converted == NULL) {
            pi_json_free(root);
            return NULL;
        }
        if (!json_object_set_owned(root, "messages", converted)) {
            pi_json_free(converted);
            pi_json_free(root);
            return NULL;
        }
        if (tool_count > 0U) {
            pi_json *defs = convert_tool_definitions(provider->kind, tools,
                                                     tool_count);
            if (defs == NULL ||
                !json_object_set_owned(root, "tools", defs)) {
                pi_json_free(defs);
                pi_json_free(root);
                return NULL;
            }
        }
    }

    char *error = NULL;
    char *json = pi_json_dump(root, -1, &error);
    pi_json_free(root);
    free(error);
    return json;
}

/* ============================================================================
 * Full response parsing (text + tool calls)
 * ============================================================================ */

static int response_add_tool_call(pith_provider_response_t *response,
                                  char *id, char *name, char *arguments) {
    pith_provider_tool_call_t *grown = (pith_provider_tool_call_t *)realloc(
        response->tool_calls,
        (response->tool_call_count + 1U) * sizeof(*response->tool_calls));
    if (grown == NULL) {
        return 0;
    }
    response->tool_calls = grown;
    pith_provider_tool_call_t *call =
        &response->tool_calls[response->tool_call_count];
    call->id = id;
    call->name = name;
    call->arguments = arguments;
    response->tool_call_count++;
    return 1;
}

static int parse_error_body(const pi_json *root, char *error,
                            size_t error_size, int *handled) {
    *handled = 0;
    pi_json *api_error = pi_json_object_get(root, "error");
    if (api_error == NULL) {
        return PITH_OK;
    }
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
    *handled = 1;
    return PITH_ERR_HTTP_ERROR;
}

int pith_provider_parse_response_full(const pith_provider_t *provider,
                                      const char *body, size_t body_len,
                                      pith_provider_response_t *response,
                                      char *error, size_t error_size) {
    if (response != NULL) {
        pith_provider_response_init(response);
    }
    if (provider == NULL || body == NULL || response == NULL) {
        provider_error(error, error_size, "invalid arguments");
        return PITH_ERR_INVALID_ARGS;
    }

    pi_json *root = provider_json_parse(body, body_len);
    if (root == NULL) {
        provider_error(error, error_size, "provider returned invalid JSON");
        return PITH_ERR_JSON_PARSE_ERROR;
    }
    if (root->type != PI_JSON_OBJECT) {
        pi_json_free(root);
        provider_error(error, error_size,
                       "provider response is not a JSON object");
        return PITH_ERR_MALFORMED_RESPONSE;
    }
    int handled = 0;
    int error_ret = parse_error_body(root, error, error_size, &handled);
    if (handled) {
        pi_json_free(root);
        return error_ret;
    }

    if (provider->kind == PITH_PROVIDER_KIND_ANTHROPIC) {
        const pi_json *blocks = pi_json_object_get(root, "content");
        char *text = NULL;
        size_t text_len = 0U;
        size_t text_cap = 0U;
        bool have_text = false;
        bool saw_text_block = false;
        if (blocks != NULL && blocks->type == PI_JSON_ARRAY) {
            for (size_t i = 0U; i < blocks->u.array.count; ++i) {
                const pi_json *block = blocks->u.array.items[i];
                if (block == NULL || block->type != PI_JSON_OBJECT) {
                    continue;
                }
                const char *type = NULL;
                size_t type_len = 0U;
                if (!pi_json_get_string(block, "type", &type, &type_len)) {
                    continue;
                }
                if (type_len == 4U && memcmp(type, "text", 4U) == 0) {
                    const char *piece = NULL;
                    size_t piece_len = 0U;
                    if (pi_json_get_string(block, "text", &piece,
                                           &piece_len)) {
                        saw_text_block = true;
                        if (!text_builder_append(&text, &text_len, &text_cap,
                                                 piece, piece_len)) {
                            free(text);
                            pi_json_free(root);
                            provider_error(error, error_size, "out of memory");
                            return PITH_ERR_NO_MEMORY;
                        }
                        have_text = true;
                    }
                } else if (type_len == 8U &&
                           memcmp(type, "tool_use", 8U) == 0) {
                    char *id = provider_dup_field(block, "id", "");
                    char *name = provider_dup_field(block, "name", "");
                    const pi_json *input =
                        pi_json_object_get(block, "input");
                    char *args = input != NULL ? provider_json_dump(input)
                                               : provider_dup_field(NULL, "",
                                                                    "{}");
                    if (args == NULL) {
                        args = provider_dup_field(NULL, "", "{}");
                    }
                    if (id == NULL || name == NULL || args == NULL ||
                        !response_add_tool_call(response, id, name, args)) {
                        free(id);
                        free(name);
                        free(args);
                        free(text);
                        pith_provider_response_free(response);
                        pi_json_free(root);
                        provider_error(error, error_size, "out of memory");
                        return PITH_ERR_NO_MEMORY;
                    }
                }
            }
        }
        if (response->tool_call_count == 0U && !saw_text_block) {
            free(text);
            pi_json_free(root);
            provider_error(error, error_size,
                           "provider response did not contain message content");
            return PITH_ERR_MALFORMED_RESPONSE;
        }
        if (!have_text) {
            free(text);
            text = provider_dup_field(NULL, "", "");
            text_len = 0U;
        }
        response->content = text;
        response->content_len = text_len;
        const pi_json *usage = pi_json_object_get(root, "usage");
        if (usage != NULL) {
            response->prompt_tokens = json_usage_int(usage, "input_tokens");
            size_t output = json_usage_int(usage, "output_tokens");
            if (output == 0U) {
                output = json_usage_int(usage, "completion_tokens");
            }
            response->completion_tokens = output;
        }
    } else {
        const pi_json *choices = pi_json_object_get(root, "choices");
        const pi_json *message = NULL;
        if (choices != NULL && choices->type == PI_JSON_ARRAY &&
            choices->u.array.count > 0U) {
            const pi_json *choice = choices->u.array.items[0];
            if (choice != NULL && choice->type == PI_JSON_OBJECT) {
                message = pi_json_object_get(choice, "message");
            }
        }
        if (message == NULL || message->type != PI_JSON_OBJECT) {
            pi_json_free(root);
            provider_error(error, error_size,
                           "provider response did not contain message content");
            return PITH_ERR_MALFORMED_RESPONSE;
        }
        const pi_json *content = pi_json_object_get(message, "content");
        char *text = NULL;
        bool saw_content = false;
        if (content != NULL && content->type == PI_JSON_STRING) {
            saw_content = true;
            text = (char *)malloc(content->u.string.len + 1U);
            if (text != NULL) {
                memcpy(text, content->u.string.ptr, content->u.string.len);
                text[content->u.string.len] = '\0';
            }
        } else if (content != NULL && content->type == PI_JSON_ARRAY) {
            saw_content = true;
            text = content_flat_text(content, "", NULL);
        } else if (content != NULL && content->type == PI_JSON_NULL) {
            saw_content = false;
        }
        if (saw_content && text == NULL) {
            pi_json_free(root);
            provider_error(error, error_size, "out of memory");
            return PITH_ERR_NO_MEMORY;
        }

        const pi_json *tool_calls = pi_json_object_get(message, "tool_calls");
        if (tool_calls != NULL && tool_calls->type == PI_JSON_ARRAY) {
            for (size_t i = 0U; i < tool_calls->u.array.count; ++i) {
                const pi_json *call = tool_calls->u.array.items[i];
                if (call == NULL || call->type != PI_JSON_OBJECT) {
                    continue;
                }
                char *id = provider_dup_field(call, "id", "");
                const pi_json *function =
                    pi_json_object_get(call, "function");
                const pi_json *function_obj = function;
                if (function_obj == NULL ||
                    function_obj->type != PI_JSON_OBJECT) {
                    function_obj = call;
                }
                char *name = provider_dup_field(function_obj, "name", "");
                const pi_json *arguments =
                    pi_json_object_get(function_obj, "arguments");
                char *args_text = NULL;
                if (arguments == NULL) {
                    args_text = provider_dup_field(NULL, "", "{}");
                } else if (arguments->type == PI_JSON_STRING) {
                    args_text = (char *)malloc(arguments->u.string.len + 1U);
                    if (args_text != NULL) {
                        memcpy(args_text, arguments->u.string.ptr,
                               arguments->u.string.len);
                        args_text[arguments->u.string.len] = '\0';
                    }
                } else {
                    args_text = provider_json_dump(arguments);
                }
                if (args_text == NULL) {
                    args_text = provider_dup_field(NULL, "", "{}");
                }
                if (id == NULL || name == NULL || args_text == NULL ||
                    !response_add_tool_call(response, id, name, args_text)) {
                    free(id);
                    free(name);
                    free(args_text);
                    free(text);
                    pith_provider_response_free(response);
                    pi_json_free(root);
                    provider_error(error, error_size, "out of memory");
                    return PITH_ERR_NO_MEMORY;
                }
            }
        }

        if (!saw_content && response->tool_call_count == 0U) {
            free(text);
            pi_json_free(root);
            provider_error(error, error_size,
                           "provider response did not contain message content");
            return PITH_ERR_MALFORMED_RESPONSE;
        }
        if (text == NULL) {
            text = provider_dup_field(NULL, "", "");
        }
        if (text == NULL) {
            pith_provider_response_free(response);
            pi_json_free(root);
            provider_error(error, error_size, "out of memory");
            return PITH_ERR_NO_MEMORY;
        }
        response->content = text;
        response->content_len = strlen(text);
        const pi_json *usage = pi_json_object_get(root, "usage");
        if (usage != NULL) {
            response->prompt_tokens = json_usage_int(usage, "prompt_tokens");
            response->completion_tokens =
                json_usage_int(usage, "completion_tokens");
        }
    }

    pi_json_free(root);
    return PITH_OK;
}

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
    pith_provider_response_t response;
    pith_provider_response_init(&response);
    int ret = pith_provider_parse_response_full(provider, body, body_len,
                                                &response, error, error_size);
    if (ret == PITH_OK) {
        if (content != NULL) {
            *content = response.content;
            response.content = NULL;
        }
        if (content_len != NULL) {
            *content_len = response.content_len;
        }
        if (prompt_tokens != NULL) {
            *prompt_tokens = response.prompt_tokens;
        }
        if (completion_tokens != NULL) {
            *completion_tokens = response.completion_tokens;
        }
    }
    pith_provider_response_free(&response);
    return ret;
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

int pith_provider_chat_full(const pith_provider_t *provider,
                            const pi_json *messages,
                            const pith_provider_tool_t *tools,
                            size_t tool_count,
                            pith_provider_response_t *response,
                            char *error, size_t error_size) {
    if (response != NULL) {
        pith_provider_response_init(response);
    }
    if (provider == NULL || messages == NULL || response == NULL ||
        (tool_count > 0U && tools == NULL)) {
        provider_error(error, error_size, "invalid arguments");
        return PITH_ERR_INVALID_ARGS;
    }
    if (provider->api_key == NULL || provider->api_key[0] == '\0') {
        provider_error(error, error_size,
                       "API key is not configured; set OPENAI_API_KEY, "
                       "ANTHROPIC_API_KEY, or PITH_API_KEY");
        return PITH_ERR_CONFIG_ERROR;
    }

    char *body = pith_provider_build_request_with_tools(provider, messages,
                                                        tools, tool_count);
    if (body == NULL) {
        provider_error(error, error_size, "could not build request body");
        return PITH_ERR_NO_MEMORY;
    }
    char *raw = NULL;
    size_t raw_len = 0U;
    int ret = pith_provider_post(provider, body, &raw, &raw_len,
                                 error, error_size);
    free(body);
    if (ret != PITH_OK) {
        return ret;
    }
    ret = pith_provider_parse_response_full(provider, raw, raw_len, response,
                                            error, error_size);
    free(raw);
    return ret;
}
