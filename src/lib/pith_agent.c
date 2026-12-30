/**
 * @file pith_agent.c
 * @brief Agent implementation with provider-backed tool-call loop.
 *
 * With a provider attached, pith_agent_run sends the conversation turns and
 * enabled built-in tools to the provider, executes requested tool calls, and
 * repeats until the model returns a final text response. Without a provider it
 * keeps the legacy placeholder response so offline use and tests still work.
 */

#include "pith/pith.h"
#include "pith/pith_error.h"
#include "pith/pith_util.h"
#include "pith/pith_platform.h"
#include "pith/base/json.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* ============================================================================
 * Agent Structure
 * ============================================================================ */

typedef struct pith_agent_turn {
    char *role;
    char *content;
    pith_provider_tool_call_t *tool_calls;
    size_t tool_call_count;
    char *tool_call_id;
    char *tool_name;
    bool is_error;
    uint64_t timestamp;
} pith_agent_turn_t;

struct pith_agent {
    pith_session_t *session;
    pith_agent_state_t state;
    int turn_count;
    size_t max_turns;
    size_t max_tool_rounds;
    pith_agent_turn_t *turns;
    char *response;
    size_t response_len;
    size_t context_window;
    uint64_t total_tokens;
    pith_provider_t *provider;
    char *system_prompt;
    unsigned int tool_mask;
};

#define PITH_AGENT_ALL_TOOLS_MASK 0x7Fu

static const char *s_default_system_prompt =
    "You are a helpful AI assistant named 'pith'. "
    "You can help with various tasks including reading files, writing code, "
    "executing commands, and searching for files. "
    "Always be helpful, harmless, and honest. "
    "If you're unsure about something, ask for clarification.";

/* ============================================================================
 * Turn Helpers
 * ============================================================================ */

static void agent_free_tool_calls(pith_provider_tool_call_t *calls,
                                  size_t count) {
    if (calls == NULL) {
        return;
    }
    for (size_t i = 0U; i < count; ++i) {
        free(calls[i].id);
        free(calls[i].name);
        free(calls[i].arguments);
    }
    free(calls);
}

static char *agent_dup_or_empty(const char *text) {
    return pith_util_strdup(text != NULL ? text : "");
}

static int agent_copy_tool_calls(const pith_provider_tool_call_t *source,
                                 size_t count,
                                 pith_provider_tool_call_t **out) {
    *out = NULL;
    if (count == 0U) {
        return PITH_OK;
    }
    if (source == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    pith_provider_tool_call_t *copy =
        (pith_provider_tool_call_t *)calloc(count, sizeof(*copy));
    if (copy == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    for (size_t i = 0U; i < count; ++i) {
        copy[i].id = agent_dup_or_empty(source[i].id);
        copy[i].name = agent_dup_or_empty(source[i].name);
        copy[i].arguments = agent_dup_or_empty(source[i].arguments);
        if (copy[i].id == NULL || copy[i].name == NULL ||
            copy[i].arguments == NULL) {
            agent_free_tool_calls(copy, count);
            return PITH_ERR_NO_MEMORY;
        }
    }
    *out = copy;
    return PITH_OK;
}

static int agent_add_turn_ex(pith_agent_t *agent, const char *role,
                             const char *content,
                             const pith_provider_tool_call_t *tool_calls,
                             size_t tool_call_count,
                             const char *tool_call_id,
                             const char *tool_name,
                             bool is_error) {
    pith_agent_turn_t *grown = (pith_agent_turn_t *)realloc(
        agent->turns,
        (size_t)(agent->turn_count + 1) * sizeof(pith_agent_turn_t));
    if (grown == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    agent->turns = grown;
    pith_agent_turn_t *turn = &agent->turns[agent->turn_count];
    memset(turn, 0, sizeof(*turn));
    turn->role = agent_dup_or_empty(role);
    turn->content = agent_dup_or_empty(content);
    turn->timestamp = pith_get_timestamp_ms();
    turn->is_error = is_error;
    if (tool_call_id != NULL) {
        turn->tool_call_id = agent_dup_or_empty(tool_call_id);
    }
    if (tool_name != NULL) {
        turn->tool_name = agent_dup_or_empty(tool_name);
    }
    int ret = agent_copy_tool_calls(tool_calls, tool_call_count,
                                    &turn->tool_calls);
    if (ret != PITH_OK || turn->role == NULL || turn->content == NULL ||
        (tool_call_id != NULL && turn->tool_call_id == NULL) ||
        (tool_name != NULL && turn->tool_name == NULL)) {
        free(turn->role);
        free(turn->content);
        free(turn->tool_call_id);
        free(turn->tool_name);
        agent_free_tool_calls(turn->tool_calls, tool_call_count);
        memset(turn, 0, sizeof(*turn));
        return ret != PITH_OK ? ret : PITH_ERR_NO_MEMORY;
    }
    turn->tool_call_count = tool_call_count;
    agent->turn_count++;
    return PITH_OK;
}

static int agent_add_turn(pith_agent_t *agent, const char *role,
                          const char *content) {
    return agent_add_turn_ex(agent, role, content, NULL, 0U, NULL, NULL,
                             false);
}

/* ============================================================================
 * Agent Functions
 * ============================================================================ */

pith_agent_t *pith_agent_new(pith_session_t *session) {
    if (session == NULL) {
        return NULL;
    }

    pith_agent_t *agent = (pith_agent_t *)calloc(1U, sizeof(pith_agent_t));
    if (agent == NULL) {
        return NULL;
    }

    agent->session = session;
    agent->state = PITH_AGENT_STATE_IDLE;
    agent->turn_count = 0;
    agent->max_turns = 100;
    agent->max_tool_rounds = 50;
    agent->turns = NULL;
    agent->response = NULL;
    agent->response_len = 0;
    agent->context_window = 8192;
    agent->total_tokens = 0;
    agent->provider = NULL;
    agent->tool_mask = PITH_AGENT_ALL_TOOLS_MASK;
    agent->system_prompt = pith_util_strdup(s_default_system_prompt);
    if (agent->system_prompt == NULL) {
        free(agent);
        return NULL;
    }

    return agent;
}

void pith_agent_free(pith_agent_t *agent) {
    if (agent == NULL) {
        return;
    }

    /* Note: the agent does not own the session; the caller frees it */

    for (int i = 0; i < agent->turn_count; i++) {
        free(agent->turns[i].role);
        free(agent->turns[i].content);
        free(agent->turns[i].tool_call_id);
        free(agent->turns[i].tool_name);
        agent_free_tool_calls(agent->turns[i].tool_calls,
                              agent->turns[i].tool_call_count);
    }
    free(agent->turns);

    free(agent->response);
    pith_provider_free(agent->provider);
    free(agent->system_prompt);
    free(agent);
}

pith_agent_state_t pith_agent_get_state(const pith_agent_t *agent) {
    if (agent == NULL) {
        return PITH_AGENT_STATE_ERROR;
    }
    return agent->state;
}

int pith_agent_set_provider(pith_agent_t *agent,
                            const pith_provider_t *provider) {
    if (agent == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    if (provider == NULL) {
        /* Passing NULL clears the provider and restores placeholder mode. */
        pith_provider_free(agent->provider);
        agent->provider = NULL;
        return PITH_OK;
    }

    pith_provider_t *copy = pith_provider_copy(provider);
    if (copy == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    pith_provider_free(agent->provider);
    agent->provider = copy;
    return PITH_OK;
}

void pith_agent_set_tool_enabled(pith_agent_t *agent,
                                 pith_tool_type_t tool, bool enabled) {
    if (agent == NULL) {
        return;
    }
    unsigned int index = (unsigned int)tool;
    if (index >= 7U) {
        return;
    }
    unsigned int bit = 1U << index;
    if (enabled) {
        agent->tool_mask |= bit;
    } else {
        agent->tool_mask &= ~bit;
    }
}

void pith_agent_set_all_tools_enabled(pith_agent_t *agent, bool enabled) {
    if (agent == NULL) {
        return;
    }
    agent->tool_mask = enabled ? PITH_AGENT_ALL_TOOLS_MASK : 0U;
}

void pith_agent_set_system_prompt(pith_agent_t *agent, const char *prompt) {
    if (agent == NULL) {
        return;
    }
    free(agent->system_prompt);
    agent->system_prompt = pith_util_strdup(
        prompt != NULL ? prompt : s_default_system_prompt);
}

void pith_agent_append_system_prompt(pith_agent_t *agent, const char *prompt) {
    if (agent == NULL || prompt == NULL) {
        return;
    }
    const char *old = agent->system_prompt != NULL ? agent->system_prompt : "";
    size_t old_len = strlen(old);
    size_t add_len = strlen(prompt);
    if (add_len > SIZE_MAX - old_len - 3U) {
        return;
    }
    char *combined = (char *)malloc(old_len + add_len + 3U);
    if (combined == NULL) {
        return;
    }
    memcpy(combined, old, old_len);
    if (old_len != 0U) {
        memcpy(combined + old_len, "\n\n", 2U);
    }
    memcpy(combined + old_len + (old_len != 0U ? 2U : 0U), prompt, add_len + 1U);
    free(agent->system_prompt);
    agent->system_prompt = combined;
}

void pith_agent_set_context_window(pith_agent_t *agent, size_t window_size) {
    if (agent == NULL) {
        return;
    }
    agent->context_window = window_size;
}

/* ============================================================================
 * Session Restore Helpers
 * ============================================================================ */

static char *agent_content_text(const pi_json *content, const char *separator) {
    if (content == NULL) {
        return agent_dup_or_empty("");
    }
    if (content->type == PI_JSON_STRING) {
        char *copy = (char *)malloc(content->u.string.len + 1U);
        if (copy == NULL) {
            return NULL;
        }
        memcpy(copy, content->u.string.ptr, content->u.string.len);
        copy[content->u.string.len] = '\0';
        return copy;
    }
    if (content->type != PI_JSON_ARRAY) {
        return agent_dup_or_empty("");
    }
    char *buffer = NULL;
    size_t length = 0U;
    size_t capacity = 0U;
    bool have_piece = false;
    for (size_t i = 0U; i < content->u.array.count; ++i) {
        pi_json *block = content->u.array.items[i];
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
        size_t sep_len = (have_piece && separator != NULL)
                             ? strlen(separator) : 0U;
        if (text_len > SIZE_MAX - length - sep_len - 1U) {
            free(buffer);
            return NULL;
        }
        size_t needed = length + sep_len + text_len + 1U;
        if (needed > capacity) {
            size_t new_cap = capacity == 0U ? 64U : capacity;
            while (new_cap < needed) {
                if (new_cap > SIZE_MAX / 2U) {
                    free(buffer);
                    return NULL;
                }
                new_cap *= 2U;
            }
            char *grown = (char *)realloc(buffer, new_cap);
            if (grown == NULL) {
                free(buffer);
                return NULL;
            }
            buffer = grown;
            capacity = new_cap;
        }
        if (sep_len > 0U) {
            memcpy(buffer + length, separator, sep_len);
            length += sep_len;
        }
        if (text_len > 0U) {
            memcpy(buffer + length, text, text_len);
            length += text_len;
        }
        buffer[length] = '\0';
        have_piece = true;
    }
    if (buffer == NULL) {
        return agent_dup_or_empty("");
    }
    return buffer;
}

static int agent_restore_assistant(pith_agent_t *agent, const pi_json *message) {
    const pi_json *content = pi_json_object_get(message, "content");
    char *text = agent_content_text(content, "");
    if (text == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    pith_provider_tool_call_t *calls = NULL;
    size_t call_count = 0U;
    if (content != NULL && content->type == PI_JSON_ARRAY) {
        for (size_t i = 0U; i < content->u.array.count; ++i) {
            pi_json *block = content->u.array.items[i];
            if (block == NULL || block->type != PI_JSON_OBJECT) {
                continue;
            }
            const char *type = NULL;
            size_t type_len = 0U;
            if (!pi_json_get_string(block, "type", &type, &type_len) ||
                type_len != 8U || memcmp(type, "toolCall", 8U) != 0) {
                continue;
            }
            pith_provider_tool_call_t *grown =
                (pith_provider_tool_call_t *)realloc(
                    calls, (call_count + 1U) * sizeof(*calls));
            if (grown == NULL) {
                agent_free_tool_calls(calls, call_count);
                free(text);
                return PITH_ERR_NO_MEMORY;
            }
            calls = grown;
            pith_provider_tool_call_t *call = &calls[call_count];
            memset(call, 0, sizeof(*call));
            const char *id = NULL;
            size_t id_len = 0U;
            const char *name = NULL;
            size_t name_len = 0U;
            if (pi_json_get_string(block, "id", &id, &id_len)) {
                call->id = (char *)malloc(id_len + 1U);
                if (call->id != NULL) {
                    memcpy(call->id, id, id_len);
                    call->id[id_len] = '\0';
                }
            }
            if (pi_json_get_string(block, "name", &name, &name_len)) {
                call->name = (char *)malloc(name_len + 1U);
                if (call->name != NULL) {
                    memcpy(call->name, name, name_len);
                    call->name[name_len] = '\0';
                }
            }
            const pi_json *args = pi_json_object_get(block, "arguments");
            if (args != NULL) {
                char *args_json = NULL;
                if (args->type == PI_JSON_STRING) {
                    args_json = (char *)malloc(args->u.string.len + 1U);
                    if (args_json != NULL) {
                        memcpy(args_json, args->u.string.ptr,
                               args->u.string.len);
                        args_json[args->u.string.len] = '\0';
                    }
                } else {
                    char *parse_error = NULL;
                    args_json = pi_json_dump(args, -1, &parse_error);
                    free(parse_error);
                }
                call->arguments = args_json != NULL ? args_json
                                                    : agent_dup_or_empty("{}");
            } else {
                call->arguments = agent_dup_or_empty("{}");
            }
            if (call->id == NULL) {
                call->id = agent_dup_or_empty("");
            }
            if (call->name == NULL) {
                call->name = agent_dup_or_empty("");
            }
            if (call->id == NULL || call->name == NULL ||
                call->arguments == NULL) {
                call_count++;
                agent_free_tool_calls(calls, call_count);
                free(text);
                return PITH_ERR_NO_MEMORY;
            }
            call_count++;
        }
    }
    int ret = agent_add_turn_ex(agent, "assistant", text, calls, call_count,
                                NULL, NULL, false);
    agent_free_tool_calls(calls, call_count);
    free(text);
    return ret;
}

int pith_agent_restore(pith_agent_t *agent) {
    if (agent == NULL || agent->session == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    if (agent->turn_count != 0) {
        return PITH_ERR_INVALID_SESSION;
    }
    size_t count = pith_session_context_message_count(agent->session);
    for (size_t i = 0U; i < count; ++i) {
        pi_json *message = NULL;
        int ret = pith_session_get_context_message(agent->session, i,
                                                   &message);
        if (ret != PITH_OK) {
            pi_json_free(message);
            return ret;
        }
        const char *role = NULL;
        size_t role_len = 0U;
        if (message == NULL ||
            !pi_json_get_string(message, "role", &role, &role_len)) {
            pi_json_free(message);
            continue;
        }
        if (role_len == 4U && memcmp(role, "user", 4U) == 0) {
            char *text = agent_content_text(
                pi_json_object_get(message, "content"), "");
            if (text == NULL) {
                pi_json_free(message);
                return PITH_ERR_NO_MEMORY;
            }
            ret = agent_add_turn(agent, "user", text);
            free(text);
        } else if (role_len == 9U &&
                   memcmp(role, "assistant", 9U) == 0) {
            ret = agent_restore_assistant(agent, message);
        } else if (role_len == 10U &&
                   memcmp(role, "toolResult", 10U) == 0) {
            char *text = agent_content_text(
                pi_json_object_get(message, "content"), "\n");
            const char *call_id = NULL;
            size_t call_id_len = 0U;
            const char *name = NULL;
            size_t name_len = 0U;
            if (text == NULL) {
                pi_json_free(message);
                return PITH_ERR_NO_MEMORY;
            }
            char *call_id_copy = NULL;
            char *name_copy = NULL;
            if (pi_json_get_string(message, "toolCallId", &call_id,
                                   &call_id_len)) {
                call_id_copy = (char *)malloc(call_id_len + 1U);
                if (call_id_copy != NULL) {
                    memcpy(call_id_copy, call_id, call_id_len);
                    call_id_copy[call_id_len] = '\0';
                }
            }
            if (pi_json_get_string(message, "toolName", &name, &name_len)) {
                name_copy = (char *)malloc(name_len + 1U);
                if (name_copy != NULL) {
                    memcpy(name_copy, name, name_len);
                    name_copy[name_len] = '\0';
                }
            }
            int is_error = 0;
            (void)pi_json_get_bool(message, "isError", &is_error);
            ret = agent_add_turn_ex(agent, "toolResult", text, NULL, 0U,
                                    call_id_copy != NULL ? call_id_copy : "",
                                    name_copy != NULL ? name_copy : "",
                                    is_error != 0);
            free(call_id_copy);
            free(name_copy);
            free(text);
        } else {
            ret = PITH_OK;
        }
        pi_json_free(message);
        if (ret != PITH_OK) {
            return ret;
        }
    }
    agent->state = PITH_AGENT_STATE_IDLE;
    return PITH_OK;
}

/* ============================================================================
 * Provider Message Building and Tool Loop
 * ============================================================================ */

static int json_set_owned(pi_json *object, const char *key, pi_json *value) {
    if (value == NULL) {
        return 0;
    }
    if (!pi_json_object_set(object, key, value)) {
        pi_json_free(value);
        return 0;
    }
    return 1;
}

static int message_push(pi_json *messages, const char *role,
                        const char *content) {
    pi_json *message = pi_json_new_object();
    if (message == NULL) {
        return 0;
    }
    int ok = json_set_owned(message, "role",
                            pi_json_new_string(role, strlen(role))) &&
             json_set_owned(message, "content",
                            pi_json_new_string(content, strlen(content)));
    if (!ok || !pi_json_array_push(messages, message)) {
        pi_json_free(message);
        return 0;
    }
    return 1;
}

static pi_json *agent_tool_call_block(const pith_provider_tool_call_t *call) {
    pi_json *block = pi_json_new_object();
    if (block == NULL) {
        return NULL;
    }
    const char *id = call->id != NULL ? call->id : "";
    const char *name = call->name != NULL ? call->name : "";
    if (!json_set_owned(block, "type", pi_json_new_string("toolCall", 8U)) ||
        !json_set_owned(block, "id", pi_json_new_string(id, strlen(id))) ||
        !json_set_owned(block, "name", pi_json_new_string(name, strlen(name)))) {
        pi_json_free(block);
        return NULL;
    }
    const char *args_text = call->arguments != NULL ? call->arguments : "{}";
    pi_json *args = NULL;
    char *parse_error = NULL;
    args = pi_json_parse(args_text, strlen(args_text), &parse_error);
    free(parse_error);
    if (args == NULL) {
        args = pi_json_new_string(args_text, strlen(args_text));
    }
    if (args == NULL || !json_set_owned(block, "arguments", args)) {
        pi_json_free(args);
        pi_json_free(block);
        return NULL;
    }
    return block;
}

/* Build provider-neutral pi-style messages: system prompt followed by turns. */
static pi_json *agent_build_messages(const pith_agent_t *agent) {
    pi_json *messages = pi_json_new_array();
    if (messages == NULL) {
        return NULL;
    }

    if (agent->system_prompt != NULL && agent->system_prompt[0] != '\0' &&
        !message_push(messages, "system", agent->system_prompt)) {
        pi_json_free(messages);
        return NULL;
    }

    for (int i = 0; i < agent->turn_count; ++i) {
        const pith_agent_turn_t *turn = &agent->turns[i];
        if (strcmp(turn->role, "assistant") == 0 &&
            turn->tool_call_count > 0U) {
            pi_json *message = pi_json_new_object();
            pi_json *content = pi_json_new_array();
            if (message == NULL || content == NULL ||
                !json_set_owned(message, "role",
                                pi_json_new_string("assistant", 9U))) {
                pi_json_free(message);
                pi_json_free(content);
                pi_json_free(messages);
                return NULL;
            }
            if (turn->content != NULL && turn->content[0] != '\0') {
                pi_json *block = pi_json_new_object();
                if (block == NULL ||
                    !json_set_owned(block, "type",
                                    pi_json_new_string("text", 4U)) ||
                    !json_set_owned(block, "text",
                        pi_json_new_string(turn->content,
                                           strlen(turn->content))) ||
                    !pi_json_array_push(content, block)) {
                    pi_json_free(block);
                    pi_json_free(content);
                    pi_json_free(message);
                    pi_json_free(messages);
                    return NULL;
                }
            }
            for (size_t call_index = 0U;
                 call_index < turn->tool_call_count; ++call_index) {
                pi_json *block =
                    agent_tool_call_block(&turn->tool_calls[call_index]);
                if (block == NULL || !pi_json_array_push(content, block)) {
                    pi_json_free(block);
                    pi_json_free(content);
                    pi_json_free(message);
                    pi_json_free(messages);
                    return NULL;
                }
            }
            if (!json_set_owned(message, "content", content) ||
                !pi_json_array_push(messages, message)) {
                pi_json_free(message);
                pi_json_free(messages);
                return NULL;
            }
            continue;
        }
        if (strcmp(turn->role, "toolResult") == 0) {
            pi_json *message = pi_json_new_object();
            if (message == NULL) {
                pi_json_free(messages);
                return NULL;
            }
            const char *call_id =
                turn->tool_call_id != NULL ? turn->tool_call_id : "";
            const char *tool_name =
                turn->tool_name != NULL ? turn->tool_name : "";
            if (!json_set_owned(message, "role",
                                pi_json_new_string("toolResult", 10U)) ||
                !json_set_owned(message, "toolCallId",
                                pi_json_new_string(call_id,
                                                   strlen(call_id))) ||
                !json_set_owned(message, "toolName",
                                pi_json_new_string(tool_name,
                                                   strlen(tool_name)))) {
                pi_json_free(message);
                pi_json_free(messages);
                return NULL;
            }
            pi_json *content = pi_json_new_array();
            if (content == NULL) {
                pi_json_free(message);
                pi_json_free(messages);
                return NULL;
            }
            pi_json *block = pi_json_new_object();
            if (block == NULL) {
                pi_json_free(content);
                pi_json_free(message);
                pi_json_free(messages);
                return NULL;
            }
            const char *text = turn->content != NULL ? turn->content : "";
            if (!json_set_owned(block, "type",
                                pi_json_new_string("text", 4U)) ||
                !json_set_owned(block, "text",
                                pi_json_new_string(text, strlen(text)))) {
                pi_json_free(block);
                pi_json_free(content);
                pi_json_free(message);
                pi_json_free(messages);
                return NULL;
            }
            if (!pi_json_array_push(content, block)) {
                pi_json_free(block);
                pi_json_free(content);
                pi_json_free(message);
                pi_json_free(messages);
                return NULL;
            }
            if (!json_set_owned(message, "content", content)) {
                /* json_set_owned freed content on failure. */
                pi_json_free(message);
                pi_json_free(messages);
                return NULL;
            }
            if (!json_set_owned(message, "isError",
                                pi_json_new_bool(turn->is_error ? 1 : 0))) {
                pi_json_free(message);
                pi_json_free(messages);
                return NULL;
            }
            if (!pi_json_array_push(messages, message)) {
                pi_json_free(message);
                pi_json_free(messages);
                return NULL;
            }
            continue;
        }
        if (!message_push(messages, turn->role,
                          turn->content != NULL ? turn->content : "")) {
            pi_json_free(messages);
            return NULL;
        }
    }
    return messages;
}

static size_t agent_build_tool_definitions(
    const pith_agent_t *agent, pith_provider_tool_t *definitions) {
    const pith_tool_info_t *builtins = pith_tool_get_builtin_tools();
    size_t count = 0U;
    for (unsigned int i = 0U; i < 7U; ++i) {
        if ((agent->tool_mask & (1U << i)) == 0U) {
            continue;
        }
        definitions[count].name = builtins[i].name;
        definitions[count].description = builtins[i].description;
        definitions[count].parameters = builtins[i].parameters;
        count++;
    }
    return count;
}

static int agent_tool_index(const char *name) {
    if (name == NULL) {
        return -1;
    }
    const pith_tool_info_t *builtins = pith_tool_get_builtin_tools();
    for (int i = 0; i < 7; ++i) {
        if (builtins[i].name != NULL &&
            strcmp(builtins[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static char *agent_execute_tool(const pith_agent_t *agent,
                                const char *name, const char *arguments,
                                bool *is_error) {
    *is_error = true;
    if (name == NULL || name[0] == '\0') {
        return agent_dup_or_empty("Tool call is missing a name");
    }
    int index = agent_tool_index(name);
    if (index < 0) {
        size_t len = strlen(name) + 32U;
        char *message = (char *)malloc(len);
        if (message != NULL) {
            snprintf(message, len, "Tool %s not found", name);
        }
        return message;
    }
    if (((unsigned int)index >= 32U) ||
        (agent->tool_mask & (1U << (unsigned int)index)) == 0U) {
        size_t len = strlen(name) + 32U;
        char *message = (char *)malloc(len);
        if (message != NULL) {
            snprintf(message, len, "Tool %s is disabled", name);
        }
        return message;
    }
    const char *args = (arguments != NULL && arguments[0] != '\0')
                           ? arguments : "{}";
    pith_tool_result_t *result = pith_tool_execute_by_name(name, args);
    if (result == NULL) {
        return agent_dup_or_empty("Tool execution failed");
    }
    pith_tool_result_status_t status = pith_tool_result_get_status(result);
    const char *output = pith_tool_result_get_output(result);
    const char *error = pith_tool_result_get_error(result);
    *is_error = status != PITH_TOOL_RESULT_SUCCESS;
    const char *text = NULL;
    if (status == PITH_TOOL_RESULT_SUCCESS) {
        text = output != NULL ? output : "";
    } else if (error != NULL && error[0] != '\0') {
        text = error;
    } else if (output != NULL) {
        text = output;
    } else {
        text = "Tool execution failed";
    }
    char *copy = agent_dup_or_empty(text);
    pith_tool_result_free(result);
    return copy;
}

static int agent_run_provider_loop(pith_agent_t *agent) {
    size_t tool_rounds = 0U;
    for (;;) {
        pi_json *messages = agent_build_messages(agent);
        if (messages == NULL) {
            return PITH_ERR_NO_MEMORY;
        }
        pith_provider_tool_t tool_defs[7];
        size_t tool_count = agent_build_tool_definitions(agent, tool_defs);
        pith_provider_response_t response;
        pith_provider_response_init(&response);
        char provider_error[1024];
        int ret = pith_provider_chat_full(
            agent->provider, messages,
            tool_count > 0U ? tool_defs : NULL, tool_count,
            &response, provider_error, sizeof(provider_error));
        pi_json_free(messages);
        if (ret != PITH_OK) {
            pith_log(PITH_LOG_ERROR, "provider request failed: %s",
                     provider_error);
            pith_provider_response_free(&response);
            return ret;
        }
        agent->total_tokens +=
            (uint64_t)(response.prompt_tokens + response.completion_tokens);

        if (response.tool_call_count > 0U) {
            const char *text = response.content != NULL ? response.content : "";
            ret = agent_add_turn_ex(agent, "assistant", text,
                                    response.tool_calls,
                                    response.tool_call_count,
                                    NULL, NULL, false);
            if (ret == PITH_OK) {
                ret = pith_session_append_assistant_message(
                    agent->session, text, response.tool_calls,
                    response.tool_call_count);
            }
            if (ret != PITH_OK) {
                pith_provider_response_free(&response);
                return ret;
            }
            for (size_t i = 0U; i < response.tool_call_count; ++i) {
                const pith_provider_tool_call_t *call =
                    &response.tool_calls[i];
                bool is_error = false;
                char *output = agent_execute_tool(agent, call->name,
                                                  call->arguments, &is_error);
                if (output == NULL) {
                    pith_provider_response_free(&response);
                    return PITH_ERR_NO_MEMORY;
                }
                const char *call_id = call->id != NULL ? call->id : "";
                const char *call_name = call->name != NULL ? call->name : "";
                ret = agent_add_turn_ex(agent, "toolResult", output, NULL, 0U,
                                        call_id, call_name, is_error);
                if (ret == PITH_OK) {
                    ret = pith_session_append_tool_result(
                        agent->session, call_id, call_name, output, is_error);
                }
                free(output);
                if (ret != PITH_OK) {
                    pith_provider_response_free(&response);
                    return ret;
                }
            }
            pith_provider_response_free(&response);
            tool_rounds++;
            if (tool_rounds >= agent->max_tool_rounds) {
                pith_log(PITH_LOG_ERROR,
                         "tool loop exceeded %zu rounds",
                         agent->max_tool_rounds);
                return PITH_ERR_TOOL_TIMEOUT;
            }
            continue;
        }

        char *final_content = response.content;
        response.content = NULL;
        if (final_content == NULL) {
            final_content = agent_dup_or_empty("");
        }
        pith_provider_response_free(&response);
        if (final_content == NULL) {
            return PITH_ERR_NO_MEMORY;
        }
        free(agent->response);
        agent->response = final_content;
        agent->response_len = strlen(final_content);
        ret = pith_session_append_message(agent->session, "assistant",
                                          agent->response);
        if (ret == PITH_OK) {
            ret = agent_add_turn(agent, "assistant", agent->response);
        }
        return ret;
    }
}

/* ============================================================================
 * Agent Run
 * ============================================================================ */

int pith_agent_run(pith_agent_t *agent, const char *prompt) {
    if (agent == NULL || prompt == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }

    /* IDLE and COMPLETED allow multi-turn conversations. */
    if (agent->state != PITH_AGENT_STATE_IDLE &&
        agent->state != PITH_AGENT_STATE_COMPLETED) {
        return PITH_ERR_INVALID_SESSION;
    }
    agent->state = PITH_AGENT_STATE_RUNNING;

    size_t prompt_len = strlen(prompt);

    int ret = pith_session_append_message(agent->session, "user", prompt);
    if (ret != PITH_OK) {
        agent->state = PITH_AGENT_STATE_ERROR;
        return ret;
    }

    ret = agent_add_turn(agent, "user", prompt);
    if (ret != PITH_OK) {
        agent->state = PITH_AGENT_STATE_ERROR;
        return ret;
    }

    if (agent->provider != NULL) {
        ret = agent_run_provider_loop(agent);
        if (ret != PITH_OK) {
            agent->state = PITH_AGENT_STATE_ERROR;
            return ret;
        }
        agent->state = PITH_AGENT_STATE_COMPLETED;
        return PITH_OK;
    }

    /* Legacy placeholder response when no provider is attached. */
    const char *prefix = "Agent: I received your message:\n\n";
    const char *suffix =
        "\n\nI'm ready to help you with any tasks. Please let me know "
        "how I can assist you!";
    size_t response_len = strlen(prefix) + prompt_len + strlen(suffix);
    char *response = (char *)malloc(response_len + 1U);
    if (response == NULL) {
        agent->state = PITH_AGENT_STATE_ERROR;
        return PITH_ERR_NO_MEMORY;
    }
    snprintf(response, response_len + 1U, "%s%s%s", prefix, prompt, suffix);
    agent->total_tokens +=
        (uint64_t)pith_token_count(response, response_len);

    free(agent->response);
    agent->response = response;
    agent->response_len = strlen(response);

    /* Store the assistant response as an array-of-text-blocks message. */
    ret = pith_session_append_message(agent->session, "assistant", response);
    if (ret != PITH_OK) {
        agent->state = PITH_AGENT_STATE_ERROR;
        return ret;
    }

    ret = agent_add_turn(agent, "assistant", response);
    if (ret != PITH_OK) {
        agent->state = PITH_AGENT_STATE_ERROR;
        return ret;
    }

    agent->state = PITH_AGENT_STATE_COMPLETED;
    return PITH_OK;
}

int pith_agent_run_file(pith_agent_t *agent, const char *filepath) {
    if (agent == NULL || filepath == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }

    /* Read file content */
    char content[65536];
    size_t content_len = 0;

    int ret = pith_file_read(filepath, content, sizeof(content), &content_len);
    if (ret != PITH_OK) {
        return ret;
    }

    /* Create prompt from file content */
    char prompt[131072];
    snprintf(prompt, sizeof(prompt),
             "Please read the following file and respond to any questions:\n\n%s\n\n"
             "What would you like to know about this file?",
             content);

    return pith_agent_run(agent, prompt);
}

int pith_agent_abort(pith_agent_t *agent) {
    if (agent == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }

    agent->state = PITH_AGENT_STATE_PAUSED;
    return PITH_OK;
}

int pith_agent_get_response(const pith_agent_t *agent,
                             char *output, size_t output_size,
                             size_t *token_count) {
    if (agent == NULL || output == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }

    if (agent->state != PITH_AGENT_STATE_COMPLETED || agent->response == NULL) {
        return PITH_ERR_INTERNAL_ERROR;
    }

    size_t len = strlen(agent->response);
    if (len >= output_size) {
        return PITH_ERR_NO_MEMORY;
    }

    strncpy(output, agent->response, output_size - 1);
    output[output_size - 1] = '\0';

    if (token_count) {
        *token_count = agent->total_tokens;
    }

    return PITH_OK;
}
