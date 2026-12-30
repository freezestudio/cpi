#define _GNU_SOURCE
/**
 * @file pith_session.c
 * @brief JSONL v3 session storage with an append-only entry tree.
 *
 * The public session API intentionally remains small. Internally, entries are
 * kept as ordered JSON objects so strings are escaped correctly and sessions
 * can be loaded without substring-based JSON parsing.
 */

#include "pith/pith.h"
#include "pith/pith_error.h"
#include "pith/pith_util.h"
#include "pith/base/json.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <stdint.h>

/* ============================================================================
 * Session
 * ============================================================================ */

struct pith_session {
    char *id;
    char *title;
    char *content;
    char *cwd;
    char *path;
    pith_session_type_t type;
    uint64_t created_at;
    uint64_t updated_at;
    size_t token_count;
    bool is_private;
    pi_json *header;
    pi_json **entries;
    size_t entry_count;
    size_t entry_cap;
    char *leaf_id;
};

static int session_json_set(pi_json *object, const char *key, pi_json *value) {
    if (object == NULL || value == NULL) {
        pi_json_free(value);
        return 0;
    }
    if (!pi_json_object_set(object, key, value)) {
        pi_json_free(value);
        return 0;
    }
    return 1;
}

static pi_json *session_json_string(const char *text) {
    return pi_json_new_string(text != NULL ? text : "",
                              text != NULL ? strlen(text) : 0U);
}

static void session_iso_timestamp(uint64_t timestamp_ms, char output[64]) {
    time_t seconds = (time_t)(timestamp_ms / 1000U);
    struct tm broken_down;
#ifdef _WIN32
    if (gmtime_s(&broken_down, &seconds) != 0) {
        memset(&broken_down, 0, sizeof(broken_down));
    }
#else
    if (gmtime_r(&seconds, &broken_down) == NULL) {
        memset(&broken_down, 0, sizeof(broken_down));
    }
#endif
    char date[32];
    if (strftime(date, sizeof(date), "%Y-%m-%dT%H:%M:%S", &broken_down) == 0) {
        strcpy(date, "1970-01-01T00:00:00");
    }
    snprintf(output, 64, "%s.%03lluZ", date,
             (unsigned long long)(timestamp_ms % 1000U));
}

static void session_new_entry_id(char output[32]) {
    static uint64_t counter = 0U;
    uint64_t value = pith_get_timestamp_ms() ^ (++counter * 0x9e3779b97f4a7c15ULL);
    snprintf(output, 32, "%08llx", (unsigned long long)(value & 0xffffffffULL));
}

static pi_json *session_new_entry(const pith_session_t *session,
                                  const char *type) {
    pi_json *entry = pi_json_new_object();
    if (entry == NULL) {
        return NULL;
    }
    char id[32];
    char timestamp[64];
    session_new_entry_id(id);
    session_iso_timestamp(pith_get_timestamp_ms(), timestamp);
    int ok = session_json_set(entry, "type", session_json_string(type)) &&
             session_json_set(entry, "id", session_json_string(id)) &&
             (session->leaf_id != NULL
                  ? session_json_set(entry, "parentId",
                                     session_json_string(session->leaf_id))
                  : session_json_set(entry, "parentId", pi_json_new_null())) &&
             session_json_set(entry, "timestamp", session_json_string(timestamp));
    if (!ok) {
        pi_json_free(entry);
        return NULL;
    }
    return entry;
}

static pi_json *session_make_header(const char *id, const char *cwd) {
    pi_json *header = pi_json_new_object();
    if (header == NULL) {
        return NULL;
    }
    char timestamp[64];
    session_iso_timestamp(pith_get_timestamp_ms(), timestamp);
    int ok = session_json_set(header, "type", session_json_string("session")) &&
             session_json_set(header, "version", pi_json_new_int(3)) &&
             session_json_set(header, "id", session_json_string(id)) &&
             session_json_set(header, "timestamp", session_json_string(timestamp)) &&
             session_json_set(header, "cwd", session_json_string(cwd));
    if (!ok) {
        pi_json_free(header);
        return NULL;
    }
    return header;
}

/* Takes ownership of entry, including on failure. */
static int session_add_entry(pith_session_t *session, pi_json *entry) {
    if (session == NULL || entry == NULL || entry->type != PI_JSON_OBJECT) {
        pi_json_free(entry);
        return PITH_ERR_INVALID_ARGS;
    }
    const char *id = NULL;
    size_t id_len = 0U;
    if (!pi_json_get_string(entry, "id", &id, &id_len) || id_len == 0U) {
        pi_json_free(entry);
        return PITH_ERR_INVALID_SESSION;
    }
    char *leaf_copy = pith_util_strdup(id);
    if (leaf_copy == NULL) {
        pi_json_free(entry);
        return PITH_ERR_NO_MEMORY;
    }
    if (session->entry_count == session->entry_cap) {
        size_t new_cap = session->entry_cap == 0U ? 8U : session->entry_cap * 2U;
        if (new_cap < session->entry_cap ||
            new_cap > SIZE_MAX / sizeof(*session->entries)) {
            free(leaf_copy);
            pi_json_free(entry);
            return PITH_ERR_NO_MEMORY;
        }
        pi_json **grown = (pi_json **)realloc(
            session->entries, new_cap * sizeof(*session->entries));
        if (grown == NULL) {
            free(leaf_copy);
            pi_json_free(entry);
            return PITH_ERR_NO_MEMORY;
        }
        session->entries = grown;
        session->entry_cap = new_cap;
    }
    session->entries[session->entry_count++] = entry;
    free(session->leaf_id);
    session->leaf_id = leaf_copy;
    session->updated_at = pith_get_timestamp_ms();
    return PITH_OK;
}

static pi_json *session_find_entry(const pith_session_t *session,
                                   const char *id) {
    if (session == NULL || id == NULL) {
        return NULL;
    }
    for (size_t i = 0U; i < session->entry_count; ++i) {
        const char *candidate = NULL;
        size_t candidate_len = 0U;
        if (pi_json_get_string(session->entries[i], "id", &candidate,
                               &candidate_len) &&
            candidate_len == strlen(id) &&
            memcmp(candidate, id, candidate_len) == 0) {
            return session->entries[i];
        }
    }
    return NULL;
}

/* Return the active root-to-leaf path. The returned array is owned by caller. */
static pi_json **session_active_path(const pith_session_t *session,
                                     size_t *path_count) {
    if (path_count != NULL) {
        *path_count = 0U;
    }
    if (session == NULL || path_count == NULL || session->entry_count == 0U) {
        return NULL;
    }
    pi_json **path = (pi_json **)malloc(session->entry_count * sizeof(*path));
    char *current = pith_util_strdup(session->leaf_id);
    if (path == NULL || current == NULL) {
        free(path);
        free(current);
        return NULL;
    }
    size_t count = 0U;
    while (count < session->entry_count) {
        pi_json *entry = session_find_entry(session, current);
        if (entry == NULL) {
            break;
        }
        path[count++] = entry;
        const char *parent = NULL;
        size_t parent_len = 0U;
        if (!pi_json_get_string(entry, "parentId", &parent, &parent_len) ||
            parent_len == 0U) {
            break;
        }
        char *next = (char *)malloc(parent_len + 1U);
        if (next == NULL) {
            free(path);
            free(current);
            return NULL;
        }
        memcpy(next, parent, parent_len);
        next[parent_len] = '\0';
        free(current);
        current = next;
    }
    free(current);
    for (size_t i = 0U; i < count / 2U; ++i) {
        pi_json *tmp = path[i];
        path[i] = path[count - i - 1U];
        path[count - i - 1U] = tmp;
    }
    *path_count = count;
    return path;
}

static char *session_message_text(const pi_json *message) {
    if (message == NULL || message->type != PI_JSON_OBJECT) {
        return pith_util_strdup("");
    }
    pi_json *content = pi_json_object_get(message, "content");
    if (content == NULL) {
        return pith_util_strdup("");
    }
    if (content->type == PI_JSON_STRING) {
        char *text = (char *)malloc(content->u.string.len + 1U);
        if (text == NULL) {
            return NULL;
        }
        memcpy(text, content->u.string.ptr, content->u.string.len);
        text[content->u.string.len] = '\0';
        return text;
    }
    if (content->type != PI_JSON_ARRAY) {
        return pith_util_strdup("");
    }
    size_t length = 0U;
    for (size_t i = 0U; i < content->u.array.count; ++i) {
        pi_json *block = content->u.array.items[i];
        const char *type = NULL;
        size_t type_len = 0U;
        if (block == NULL || block->type != PI_JSON_OBJECT ||
            !pi_json_get_string(block, "type", &type, &type_len) ||
            type_len != 4U || memcmp(type, "text", 4U) != 0) {
            continue;
        }
        const char *text = NULL;
        size_t text_len = 0U;
        if (pi_json_get_string(block, "text", &text, &text_len)) {
            if (text_len > SIZE_MAX - length - 1U) {
                return NULL;
            }
            length += text_len;
        }
    }
    char *result = (char *)malloc(length + 1U);
    if (result == NULL) {
        return NULL;
    }
    size_t offset = 0U;
    for (size_t i = 0U; i < content->u.array.count; ++i) {
        pi_json *block = content->u.array.items[i];
        const char *type = NULL;
        size_t type_len = 0U;
        if (block == NULL || block->type != PI_JSON_OBJECT ||
            !pi_json_get_string(block, "type", &type, &type_len) ||
            type_len != 4U || memcmp(type, "text", 4U) != 0) {
            continue;
        }
        const char *text = NULL;
        size_t text_len = 0U;
        if (pi_json_get_string(block, "text", &text, &text_len)) {
            memcpy(result + offset, text, text_len);
            offset += text_len;
        }
    }
    result[offset] = '\0';
    return result;
}

static int session_append_content(pith_session_t *session, const char *text) {
    size_t old_len = strlen(session->content);
    size_t add_len = strlen(text);
    if (add_len > SIZE_MAX - old_len - 1U) {
        return PITH_ERR_NO_MEMORY;
    }
    char *grown = (char *)realloc(session->content, old_len + add_len + 1U);
    if (grown == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    session->content = grown;
    memcpy(session->content + old_len, text, add_len + 1U);
    session->token_count += pith_token_count(text, add_len);
    return PITH_OK;
}

static int session_refresh(pith_session_t *session) {
    size_t path_count = 0U;
    pi_json **path = session_active_path(session, &path_count);
    if (session->entry_count != 0U && path == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    free(session->content);
    session->content = pith_util_strdup("");
    if (session->content == NULL) {
        free(path);
        return PITH_ERR_NO_MEMORY;
    }
    session->token_count = 0U;
    char *new_title = NULL;
    for (size_t i = 0U; i < path_count; ++i) {
        pi_json *entry = path[i];
        const char *entry_type = NULL;
        size_t entry_type_len = 0U;
        (void)pi_json_get_string(entry, "type", &entry_type, &entry_type_len);
        if (entry_type != NULL && entry_type_len == 12U &&
            memcmp(entry_type, "session_info", 12U) == 0) {
            const char *name = NULL;
            size_t name_len = 0U;
            if (pi_json_get_string(entry, "name", &name, &name_len)) {
                char *copy = (char *)malloc(name_len + 1U);
                if (copy == NULL) {
                    free(path);
                    return PITH_ERR_NO_MEMORY;
                }
                memcpy(copy, name, name_len);
                copy[name_len] = '\0';
                free(new_title);
                new_title = copy;
            }
            continue;
        }
        if (entry_type == NULL || entry_type_len != 7U ||
            memcmp(entry_type, "message", 7U) != 0) {
            continue;
        }
        pi_json *message = pi_json_object_get(entry, "message");
        const char *role = NULL;
        size_t role_len = 0U;
        if (message == NULL ||
            !pi_json_get_string(message, "role", &role, &role_len) ||
            !((role_len == 4U && memcmp(role, "user", 4U) == 0) ||
              (role_len == 9U && memcmp(role, "assistant", 9U) == 0))) {
            continue;
        }
        char *text = session_message_text(message);
        if (text == NULL || session_append_content(session, text) != PITH_OK) {
            free(text);
            free(new_title);
            free(path);
            return PITH_ERR_NO_MEMORY;
        }
        free(text);
    }
    free(path);
    if (new_title != NULL) {
        free(session->title);
        session->title = new_title;
    } else if (session->title == NULL) {
        session->title = pith_util_strdup("Untitled");
    }
    return session->title == NULL ? PITH_ERR_NO_MEMORY : PITH_OK;
}

/* ============================================================================
 * Session lifecycle
 * ============================================================================ */

pith_session_t *pith_session_new(const char *id, const char *title) {
    char auto_id[64];
    if (id == NULL || id[0] == '\0') {
        snprintf(auto_id, sizeof(auto_id), "session-%llu",
                 (unsigned long long)pith_get_timestamp_ms());
        id = auto_id;
    }
    char cwd[4096];
    if (pith_get_cwd(cwd, sizeof(cwd)) != PITH_OK) {
        cwd[0] = '\0';
    }

    pith_session_t *session = (pith_session_t *)calloc(1U, sizeof(*session));
    if (session == NULL) {
        return NULL;
    }
    session->id = pith_util_strdup(id);
    session->title = pith_util_strdup(title != NULL ? title : "Untitled");
    session->content = pith_util_strdup("");
    session->cwd = pith_util_strdup(cwd);
    session->type = PITH_SESSION_TYPE_CONVERSATION;
    session->created_at = pith_get_timestamp_ms();
    session->updated_at = session->created_at;
    session->header = session_make_header(id, cwd);
    if (session->id == NULL || session->title == NULL ||
        session->content == NULL || session->cwd == NULL ||
        session->header == NULL) {
        pith_session_free(session);
        return NULL;
    }
    if (title != NULL && title[0] != '\0' && strcmp(title, "Untitled") != 0) {
        pi_json *entry = session_new_entry(session, "session_info");
        if (entry == NULL ||
            !session_json_set(entry, "name", session_json_string(title)) ||
            session_add_entry(session, entry) != PITH_OK) {
            pith_session_free(session);
            return NULL;
        }
    }
    return session;
}

void pith_session_free(pith_session_t *session) {
    if (session == NULL) {
        return;
    }
    free(session->id);
    free(session->title);
    free(session->content);
    free(session->cwd);
    free(session->path);
    free(session->leaf_id);
    pi_json_free(session->header);
    for (size_t i = 0U; i < session->entry_count; ++i) {
        pi_json_free(session->entries[i]);
    }
    free(session->entries);
    free(session);
}

const char *pith_session_get_id(const pith_session_t *session) {
    return session != NULL ? session->id : NULL;
}

const char *pith_session_get_title(const pith_session_t *session) {
    return session != NULL ? session->title : NULL;
}

const char *pith_session_get_cwd(const pith_session_t *session) {
    return session != NULL ? session->cwd : NULL;
}

const char *pith_session_get_path(const pith_session_t *session) {
    return session != NULL ? session->path : NULL;
}

int pith_session_set_cwd(pith_session_t *session, const char *cwd) {
    if (session == NULL || cwd == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    char *copy = pith_util_strdup(cwd);
    if (copy == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    free(session->cwd);
    session->cwd = copy;
    if (session->header != NULL &&
        !session_json_set(session->header, "cwd", session_json_string(cwd))) {
        return PITH_ERR_NO_MEMORY;
    }
    return PITH_OK;
}

int pith_session_set_path(pith_session_t *session, const char *path) {
    if (session == NULL || path == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    char *copy = pith_util_strdup(path);
    if (copy == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    free(session->path);
    session->path = copy;
    return PITH_OK;
}

pith_session_info_t *pith_session_get_info(const pith_session_t *session) {
    if (session == NULL) {
        return NULL;
    }
    pith_session_info_t *info = (pith_session_info_t *)calloc(1U, sizeof(*info));
    if (info == NULL) {
        return NULL;
    }
    info->id = pith_util_strdup(session->id);
    info->title = pith_util_strdup(session->title);
    info->content = pith_util_strdup(session->content);
    info->type = session->type;
    info->created_at = session->created_at;
    info->updated_at = session->updated_at;
    info->token_count = session->token_count;
    info->is_private = session->is_private;
    if (info->id == NULL || info->title == NULL || info->content == NULL) {
        free(info->id);
        free(info->title);
        free(info->content);
        free(info);
        return NULL;
    }
    return info;
}

/* ============================================================================
 * Messages and tree appends
 * ============================================================================ */

int pith_session_append_message(pith_session_t *session, const char *role,
                                const char *content) {
    if (session == NULL || role == NULL || content == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    pi_json *entry = session_new_entry(session, "message");
    pi_json *message = pi_json_new_object();
    if (entry == NULL || message == NULL) {
        pi_json_free(entry);
        pi_json_free(message);
        return PITH_ERR_NO_MEMORY;
    }
    int is_array_content = strcmp(role, "assistant") == 0 ||
                           strcmp(role, "toolResult") == 0;
    pi_json *content_json = NULL;
    if (is_array_content) {
        content_json = pi_json_new_array();
        pi_json *block = pi_json_new_object();
        if (content_json == NULL || block == NULL) {
            pi_json_free(content_json);
            pi_json_free(block);
            pi_json_free(entry);
            pi_json_free(message);
            return PITH_ERR_NO_MEMORY;
        }
        if (!session_json_set(block, "type", session_json_string("text")) ||
            !session_json_set(block, "text", session_json_string(content))) {
            pi_json_free(block);
            pi_json_free(content_json);
            pi_json_free(entry);
            pi_json_free(message);
            return PITH_ERR_NO_MEMORY;
        }
        if (!pi_json_array_push(content_json, block)) {
            pi_json_free(block);
            pi_json_free(content_json);
            pi_json_free(entry);
            pi_json_free(message);
            return PITH_ERR_NO_MEMORY;
        }
    } else {
        content_json = session_json_string(content);
        if (content_json == NULL) {
            pi_json_free(entry);
            pi_json_free(message);
            return PITH_ERR_NO_MEMORY;
        }
    }
    /* session_json_set takes ownership of a value even when insertion fails. */
    if (!session_json_set(message, "role", session_json_string(role))) {
        pi_json_free(content_json);
        pi_json_free(message);
        pi_json_free(entry);
        return PITH_ERR_NO_MEMORY;
    }
    if (!session_json_set(message, "content", content_json)) {
        pi_json_free(message);
        pi_json_free(entry);
        return PITH_ERR_NO_MEMORY;
    }
    if (!session_json_set(message, "timestamp",
                          pi_json_new_uint(pith_get_timestamp_ms()))) {
        pi_json_free(message);
        pi_json_free(entry);
        return PITH_ERR_NO_MEMORY;
    }
    if (!session_json_set(entry, "message", message)) {
        pi_json_free(entry);
        return PITH_ERR_NO_MEMORY;
    }
    int ret = session_add_entry(session, entry);
    if (ret != PITH_OK) {
        return ret;
    }
    return session_append_content(session, content);
}

/* Store a fully constructed message object. Takes ownership of message. */
static int session_store_message(pith_session_t *session, pi_json *message,
                                 const char *aggregate_text) {
    if (session == NULL || message == NULL ||
        message->type != PI_JSON_OBJECT) {
        pi_json_free(message);
        return PITH_ERR_INVALID_ARGS;
    }
    if (!pi_json_has(message, "timestamp") &&
        !session_json_set(message, "timestamp",
                          pi_json_new_uint(pith_get_timestamp_ms()))) {
        pi_json_free(message);
        return PITH_ERR_NO_MEMORY;
    }
    pi_json *entry = session_new_entry(session, "message");
    if (entry == NULL) {
        pi_json_free(message);
        return PITH_ERR_NO_MEMORY;
    }
    if (!session_json_set(entry, "message", message)) {
        pi_json_free(entry);
        return PITH_ERR_NO_MEMORY;
    }
    int ret = session_add_entry(session, entry);
    if (ret != PITH_OK) {
        return ret;
    }
    if (aggregate_text != NULL) {
        return session_append_content(session, aggregate_text);
    }
    return PITH_OK;
}

static pi_json *session_make_text_block(const char *text) {
    pi_json *block = pi_json_new_object();
    if (block == NULL ||
        !session_json_set(block, "type", session_json_string("text")) ||
        !session_json_set(block, "text",
                          session_json_string(text != NULL ? text : ""))) {
        pi_json_free(block);
        return NULL;
    }
    return block;
}

int pith_session_append_assistant_message(
    pith_session_t *session, const char *text,
    const pith_provider_tool_call_t *tool_calls, size_t tool_call_count) {
    if (session == NULL ||
        (tool_call_count > 0U && tool_calls == NULL)) {
        return PITH_ERR_INVALID_ARGS;
    }
    const char *response_text = text != NULL ? text : "";
    if (tool_call_count == 0U) {
        return pith_session_append_message(session, "assistant", response_text);
    }

    pi_json *message = pi_json_new_object();
    if (message == NULL ||
        !session_json_set(message, "role", session_json_string("assistant"))) {
        pi_json_free(message);
        return PITH_ERR_NO_MEMORY;
    }
    pi_json *content = pi_json_new_array();
    if (content == NULL) {
        pi_json_free(message);
        return PITH_ERR_NO_MEMORY;
    }
    if (response_text[0] != '\0') {
        pi_json *block = session_make_text_block(response_text);
        if (block == NULL || !pi_json_array_push(content, block)) {
            pi_json_free(block);
            pi_json_free(content);
            pi_json_free(message);
            return PITH_ERR_NO_MEMORY;
        }
    }
    for (size_t i = 0U; i < tool_call_count; ++i) {
        const pith_provider_tool_call_t *call = &tool_calls[i];
        pi_json *block = pi_json_new_object();
        if (block == NULL ||
            !session_json_set(block, "type",
                              session_json_string("toolCall")) ||
            !session_json_set(block, "id",
                session_json_string(call->id != NULL ? call->id : "")) ||
            !session_json_set(block, "name",
                session_json_string(call->name != NULL ? call->name : ""))) {
            pi_json_free(block);
            pi_json_free(content);
            pi_json_free(message);
            return PITH_ERR_NO_MEMORY;
        }
        pi_json *arguments = NULL;
        if (call->arguments != NULL) {
            char *parse_error = NULL;
            arguments = pi_json_parse(call->arguments,
                                      strlen(call->arguments), &parse_error);
            free(parse_error);
        }
        if (arguments == NULL) {
            const char *raw = call->arguments != NULL ? call->arguments : "";
            arguments = pi_json_new_string(raw, strlen(raw));
        }
        if (arguments == NULL ||
            !session_json_set(block, "arguments", arguments)) {
            /* session_json_set frees arguments on failure. */
            pi_json_free(block);
            pi_json_free(content);
            pi_json_free(message);
            return PITH_ERR_NO_MEMORY;
        }
        if (!pi_json_array_push(content, block)) {
            pi_json_free(block);
            pi_json_free(content);
            pi_json_free(message);
            return PITH_ERR_NO_MEMORY;
        }
    }
    if (!session_json_set(message, "content", content)) {
        pi_json_free(message);
        return PITH_ERR_NO_MEMORY;
    }
    return session_store_message(session, message, response_text);
}

int pith_session_append_tool_result(pith_session_t *session,
                                    const char *tool_call_id,
                                    const char *tool_name,
                                    const char *content, bool is_error) {
    if (session == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    pi_json *message = pi_json_new_object();
    if (message == NULL ||
        !session_json_set(message, "role", session_json_string("toolResult")) ||
        !session_json_set(message, "toolCallId",
            session_json_string(tool_call_id != NULL ? tool_call_id : "")) ||
        !session_json_set(message, "toolName",
            session_json_string(tool_name != NULL ? tool_name : ""))) {
        pi_json_free(message);
        return PITH_ERR_NO_MEMORY;
    }
    pi_json *body = pi_json_new_array();
    pi_json *block = session_make_text_block(content != NULL ? content : "");
    if (body == NULL || block == NULL || !pi_json_array_push(body, block)) {
        pi_json_free(block);
        pi_json_free(body);
        pi_json_free(message);
        return PITH_ERR_NO_MEMORY;
    }
    if (!session_json_set(message, "content", body) ||
        !session_json_set(message, "isError",
                          pi_json_new_bool(is_error ? 1 : 0))) {
        pi_json_free(message);
        return PITH_ERR_NO_MEMORY;
    }
    /* Tool results are persisted for context replay but not appended to the
     * session's flattened display content/token counter. */
    return session_store_message(session, message, NULL);
}

int pith_session_append(pith_session_t *session, const char *content) {
    /* The old API appended raw text. Treat it as a user message while keeping
     * the same concatenated content visible through pith_session_get_info. */
    return pith_session_append_message(session, "user", content);
}

int pith_session_set_title(pith_session_t *session, const char *title) {
    if (session == NULL || title == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    pi_json *entry = session_new_entry(session, "session_info");
    if (entry == NULL ||
        !session_json_set(entry, "name", session_json_string(title))) {
        pi_json_free(entry);
        return PITH_ERR_NO_MEMORY;
    }
    int ret = session_add_entry(session, entry);
    if (ret != PITH_OK) {
        return ret;
    }
    char *copy = pith_util_strdup(title);
    if (copy == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    free(session->title);
    session->title = copy;
    return PITH_OK;
}

size_t pith_session_message_count(const pith_session_t *session) {
    size_t path_count = 0U;
    pi_json **path = session_active_path(session, &path_count);
    if (path == NULL) {
        return 0U;
    }
    size_t count = 0U;
    for (size_t i = 0U; i < path_count; ++i) {
        pi_json *entry = path[i];
        const char *type = NULL;
        size_t type_len = 0U;
        if (!pi_json_get_string(entry, "type", &type, &type_len) ||
            type_len != 7U || memcmp(type, "message", 7U) != 0) {
            continue;
        }
        pi_json *message = pi_json_object_get(entry, "message");
        const char *role = NULL;
        size_t role_len = 0U;
        if (message != NULL &&
            pi_json_get_string(message, "role", &role, &role_len) &&
            ((role_len == 4U && memcmp(role, "user", 4U) == 0) ||
             (role_len == 9U && memcmp(role, "assistant", 9U) == 0))) {
            ++count;
        }
    }
    free(path);
    return count;
}

int pith_session_get_message(const pith_session_t *session, size_t index,
                             char **role, char **content) {
    if (role != NULL) {
        *role = NULL;
    }
    if (content != NULL) {
        *content = NULL;
    }
    if (session == NULL || role == NULL || content == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    if (session->entry_count == 0U) {
        return PITH_ERR_SESSION_NOT_FOUND;
    }
    size_t path_count = 0U;
    pi_json **path = session_active_path(session, &path_count);
    if (path == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    size_t current = 0U;
    int ret = PITH_ERR_SESSION_NOT_FOUND;
    for (size_t i = 0U; i < path_count; ++i) {
        pi_json *entry = path[i];
        const char *type = NULL;
        size_t type_len = 0U;
        if (!pi_json_get_string(entry, "type", &type, &type_len) ||
            type_len != 7U || memcmp(type, "message", 7U) != 0) {
            continue;
        }
        pi_json *message = pi_json_object_get(entry, "message");
        const char *message_role = NULL;
        size_t role_len = 0U;
        if (message == NULL ||
            !pi_json_get_string(message, "role", &message_role, &role_len) ||
            !((role_len == 4U && memcmp(message_role, "user", 4U) == 0) ||
              (role_len == 9U && memcmp(message_role, "assistant", 9U) == 0))) {
            continue;
        }
        if (current++ != index) {
            continue;
        }
        char *role_copy = (char *)malloc(role_len + 1U);
        char *text = session_message_text(message);
        if (role_copy == NULL || text == NULL) {
            free(role_copy);
            free(text);
            ret = PITH_ERR_NO_MEMORY;
        } else {
            memcpy(role_copy, message_role, role_len);
            role_copy[role_len] = '\0';
            *role = role_copy;
            *content = text;
            ret = PITH_OK;
        }
        break;
    }
    free(path);
    return ret;
}

static bool session_role_in_context(const char *role, size_t role_len) {
    return (role_len == 4U && memcmp(role, "user", 4U) == 0) ||
           (role_len == 9U && memcmp(role, "assistant", 9U) == 0) ||
           (role_len == 10U && memcmp(role, "toolResult", 10U) == 0);
}

size_t pith_session_context_message_count(const pith_session_t *session) {
    if (session == NULL) {
        return 0U;
    }
    size_t path_count = 0U;
    pi_json **path = session_active_path(session, &path_count);
    if (path == NULL) {
        return 0U;
    }
    size_t count = 0U;
    for (size_t i = 0U; i < path_count; ++i) {
        const char *type = NULL;
        size_t type_len = 0U;
        if (!pi_json_get_string(path[i], "type", &type, &type_len) ||
            type_len != 7U || memcmp(type, "message", 7U) != 0) {
            continue;
        }
        pi_json *message = pi_json_object_get(path[i], "message");
        const char *role = NULL;
        size_t role_len = 0U;
        if (message != NULL &&
            pi_json_get_string(message, "role", &role, &role_len) &&
            session_role_in_context(role, role_len)) {
            ++count;
        }
    }
    free(path);
    return count;
}

int pith_session_get_context_message(const pith_session_t *session,
                                     size_t index, pi_json **message) {
    if (message != NULL) {
        *message = NULL;
    }
    if (session == NULL || message == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    if (session->entry_count == 0U) {
        return PITH_ERR_SESSION_NOT_FOUND;
    }
    size_t path_count = 0U;
    pi_json **path = session_active_path(session, &path_count);
    if (path == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    size_t current = 0U;
    int ret = PITH_ERR_SESSION_NOT_FOUND;
    for (size_t i = 0U; i < path_count; ++i) {
        const char *type = NULL;
        size_t type_len = 0U;
        if (!pi_json_get_string(path[i], "type", &type, &type_len) ||
            type_len != 7U || memcmp(type, "message", 7U) != 0) {
            continue;
        }
        pi_json *entry_message = pi_json_object_get(path[i], "message");
        const char *role = NULL;
        size_t role_len = 0U;
        if (entry_message == NULL ||
            !pi_json_get_string(entry_message, "role", &role, &role_len) ||
            !session_role_in_context(role, role_len)) {
            continue;
        }
        if (current++ != index) {
            continue;
        }
        pi_json *copy = pi_json_copy(entry_message);
        if (copy == NULL) {
            ret = PITH_ERR_NO_MEMORY;
        } else {
            *message = copy;
            ret = PITH_OK;
        }
        break;
    }
    free(path);
    return ret;
}

/* ============================================================================
 * Persistence
 * ============================================================================ */

static char *session_read_file(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return NULL;
    }
    size_t capacity = 4096U;
    size_t length = 0U;
    char *buffer = (char *)malloc(capacity + 1U);
    if (buffer == NULL) {
        fclose(fp);
        return NULL;
    }
    for (;;) {
        if (length == capacity) {
            if (capacity > (SIZE_MAX - 1U) / 2U) {
                free(buffer);
                fclose(fp);
                return NULL;
            }
            capacity *= 2U;
            char *grown = (char *)realloc(buffer, capacity + 1U);
            if (grown == NULL) {
                free(buffer);
                fclose(fp);
                return NULL;
            }
            buffer = grown;
        }
        size_t got = fread(buffer + length, 1U, capacity - length, fp);
        length += got;
        if (got == 0U) {
            break;
        }
    }
    if (ferror(fp)) {
        free(buffer);
        fclose(fp);
        return NULL;
    }
    fclose(fp);
    buffer[length] = '\0';
    return buffer;
}

static int session_make_parent_dirs(const char *path) {
    char *copy = pith_util_strdup(path);
    if (copy == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    for (char *p = copy + 1; *p != '\0'; ++p) {
        if (*p != '/' && *p != '\\') {
            continue;
        }
        char separator = *p;
        *p = '\0';
        if (copy[0] != '\0' && !pith_dir_exists(copy) &&
            pith_dir_create(copy) != PITH_OK) {
            free(copy);
            return PITH_ERR_FILE_NOT_WRITABLE;
        }
        *p = separator;
    }
    free(copy);
    return PITH_OK;
}

static int session_append_json_line(char **output, size_t *length,
                                    size_t *capacity, const pi_json *value) {
    char *error = NULL;
    char *json = pi_json_dump(value, -1, &error);
    free(error);
    if (json == NULL) {
        return PITH_ERR_CONFIG_ERROR;
    }
    size_t json_len = strlen(json);
    if (json_len > SIZE_MAX - *length - 2U) {
        free(json);
        return PITH_ERR_NO_MEMORY;
    }
    size_t needed = *length + json_len + 2U;
    if (needed > *capacity) {
        size_t new_capacity = *capacity == 0U ? 4096U : *capacity;
        while (new_capacity < needed) {
            if (new_capacity > (SIZE_MAX - 1U) / 2U) {
                free(json);
                return PITH_ERR_NO_MEMORY;
            }
            new_capacity *= 2U;
        }
        char *grown = (char *)realloc(*output, new_capacity);
        if (grown == NULL) {
            free(json);
            return PITH_ERR_NO_MEMORY;
        }
        *output = grown;
        *capacity = new_capacity;
    }
    memcpy(*output + *length, json, json_len);
    *length += json_len;
    (*output)[(*length)++] = '\n';
    (*output)[*length] = '\0';
    free(json);
    return PITH_OK;
}

int pith_session_save(const pith_session_t *session, const char *path) {
    if (session == NULL || path == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    int ret = session_make_parent_dirs(path);
    if (ret != PITH_OK) {
        return ret;
    }
    char *output = NULL;
    size_t length = 0U;
    size_t capacity = 0U;
    ret = session_append_json_line(&output, &length, &capacity, session->header);
    for (size_t i = 0U; ret == PITH_OK && i < session->entry_count; ++i) {
        ret = session_append_json_line(&output, &length, &capacity,
                                       session->entries[i]);
    }
    if (ret == PITH_OK) {
        ret = pith_file_write(path, output);
    }
    free(output);
    return ret;
}

pith_session_t *pith_session_load(const char *path) {
    if (path == NULL) {
        return NULL;
    }
    char *file_content = session_read_file(path);
    if (file_content == NULL) {
        return NULL;
    }
    pith_session_t *session = (pith_session_t *)calloc(1U, sizeof(*session));
    if (session == NULL) {
        free(file_content);
        return NULL;
    }
    session->type = PITH_SESSION_TYPE_CONVERSATION;
    session->content = pith_util_strdup("");
    session->title = pith_util_strdup("Untitled");
    session->cwd = pith_util_strdup("");
    session->path = pith_util_strdup(path);
    session->created_at = pith_get_timestamp_ms();
    session->updated_at = session->created_at;
    if (session->content == NULL || session->title == NULL ||
        session->cwd == NULL || session->path == NULL) {
        pith_session_free(session);
        free(file_content);
        return NULL;
    }

    char *cursor = file_content;
    while (*cursor != '\0') {
        char *line_end = strchr(cursor, '\n');
        if (line_end != NULL) {
            *line_end = '\0';
        }
        char *parse_error = NULL;
        pi_json *entry = pi_json_parse(cursor, strlen(cursor), &parse_error);
        free(parse_error);
        if (entry != NULL && entry->type == PI_JSON_OBJECT) {
            const char *type = NULL;
            size_t type_len = 0U;
            (void)pi_json_get_string(entry, "type", &type, &type_len);
            if (type != NULL && type_len == 7U &&
                memcmp(type, "session", 7U) == 0 && session->header == NULL) {
                session->header = entry;
                const char *id = NULL;
                size_t id_len = 0U;
                if (pi_json_get_string(entry, "id", &id, &id_len)) {
                    session->id = (char *)malloc(id_len + 1U);
                    if (session->id != NULL) {
                        memcpy(session->id, id, id_len);
                        session->id[id_len] = '\0';
                    }
                }
                const char *cwd = NULL;
                size_t cwd_len = 0U;
                if (pi_json_get_string(entry, "cwd", &cwd, &cwd_len)) {
                    free(session->cwd);
                    session->cwd = (char *)malloc(cwd_len + 1U);
                    if (session->cwd != NULL) {
                        memcpy(session->cwd, cwd, cwd_len);
                        session->cwd[cwd_len] = '\0';
                    }
                }
                /* The header is owned by the session, not by the parse loop. */
                entry = NULL;
            } else {
                long long version = session->header != NULL ? 3LL : 1LL;
                if (session->header != NULL) {
                    (void)pi_json_get_int(session->header, "version", &version);
                }
                if (!pi_json_has(entry, "id")) {
                    char id[32];
                    session_new_entry_id(id);
                    if (!session_json_set(entry, "id", session_json_string(id))) {
                        pi_json_free(entry);
                        entry = NULL;
                    }
                }
                if (entry != NULL && !pi_json_has(entry, "parentId")) {
                    if (version < 3 && session->leaf_id != NULL) {
                        (void)session_json_set(entry, "parentId",
                                               session_json_string(session->leaf_id));
                    } else {
                        (void)session_json_set(entry, "parentId", pi_json_new_null());
                    }
                }
                if (entry != NULL && !pi_json_has(entry, "timestamp")) {
                    char timestamp[64];
                    session_iso_timestamp(pith_get_timestamp_ms(), timestamp);
                    (void)session_json_set(entry, "timestamp",
                                           session_json_string(timestamp));
                }
                if (entry != NULL) {
                    (void)session_add_entry(session, entry);
                    entry = NULL; /* session_add_entry owns it. */
                }
            }
        }
        pi_json_free(entry);
        if (line_end == NULL) {
            break;
        }
        cursor = line_end + 1;
    }
    free(file_content);

    if (session->header == NULL) {
        char auto_id[64];
        snprintf(auto_id, sizeof(auto_id), "session-%llu",
                 (unsigned long long)session->created_at);
        session->header = session_make_header(auto_id, session->cwd);
        if (session->header == NULL) {
            pith_session_free(session);
            return NULL;
        }
        free(session->id);
        session->id = pith_util_strdup(auto_id);
    }
    if (session->id == NULL || session->cwd == NULL) {
        pith_session_free(session);
        return NULL;
    }
    /* Loading older JSONL versions is a migration to the v3 representation. */
    if (!session_json_set(session->header, "version", pi_json_new_int(3))) {
        pith_session_free(session);
        return NULL;
    }
    if (session_refresh(session) != PITH_OK) {
        pith_session_free(session);
        return NULL;
    }
    return session;
}

pith_session_t *pith_session_fork(const pith_session_t *session,
                                  const char *id, const char *title) {
    if (session == NULL) {
        return NULL;
    }
    pith_session_t *forked = pith_session_new(id, NULL);
    if (forked == NULL) {
        return NULL;
    }
    if (session->cwd != NULL &&
        pith_session_set_cwd(forked, session->cwd) != PITH_OK) {
        pith_session_free(forked);
        return NULL;
    }
    if (session->path != NULL && forked->header != NULL) {
        (void)session_json_set(forked->header, "parentSession",
                               session_json_string(session->path));
    }
    /* Pi's forkFrom copies the complete stored history in file order, including
     * abandoned branches. It skips every session header and rebuilds the leaf
     * from the last stored non-header entry. */
    for (size_t i = 0U; i < session->entry_count; ++i) {
        const char *entry_type = NULL;
        size_t entry_type_len = 0U;
        if (pi_json_get_string(session->entries[i], "type", &entry_type,
                               &entry_type_len) &&
            entry_type_len == 7U && memcmp(entry_type, "session", 7U) == 0) {
            continue;
        }
        pi_json *copy = pi_json_copy(session->entries[i]);
        if (copy == NULL) {
            pith_session_free(forked);
            return NULL;
        }
        if (session_add_entry(forked, copy) != PITH_OK) {
            /* session_add_entry has already released copy on failure. */
            pith_session_free(forked);
            return NULL;
        }
    }
    const char *new_title = title != NULL ? title : session->title;
    if (new_title != NULL && pith_session_set_title(forked, new_title) != PITH_OK) {
        pith_session_free(forked);
        return NULL;
    }
    if (session_refresh(forked) != PITH_OK) {
        pith_session_free(forked);
        return NULL;
    }
    return forked;
}
