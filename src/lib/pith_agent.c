/**
 * @file pith_agent.c
 * @brief Agent implementation
 *
 * With a provider attached, pith_agent_run sends the conversation turns to the
 * provider and stores the chat completion as the response. Without a provider
 * it keeps the legacy placeholder response so offline use and tests still work.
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
    uint64_t timestamp;
} pith_agent_turn_t;

struct pith_agent {
    pith_session_t *session;
    pith_agent_state_t state;
    int turn_count;
    size_t max_turns;
    pith_agent_turn_t *turns;
    char *response;
    size_t response_len;
    size_t context_window;
    uint64_t total_tokens;
    pith_provider_t *provider;
    char *system_prompt;
};

static const char *s_default_system_prompt =
    "You are a helpful AI assistant named 'pith'. "
    "You can help with various tasks including reading files, writing code, "
    "executing commands, and searching for files. "
    "Always be helpful, harmless, and honest. "
    "If you're unsure about something, ask for clarification.";

/* ============================================================================
 * Agent Functions
 * ============================================================================ */

pith_agent_t *pith_agent_new(pith_session_t *session) {
    if (session == NULL) {
        return NULL;
    }

    pith_agent_t *agent = (pith_agent_t *)malloc(sizeof(pith_agent_t));
    if (agent == NULL) {
        return NULL;
    }

    agent->session = session;
    agent->state = PITH_AGENT_STATE_IDLE;
    agent->turn_count = 0;
    agent->max_turns = 100;
    agent->turns = NULL;
    agent->response = NULL;
    agent->response_len = 0;
    agent->context_window = 8192;
    agent->total_tokens = 0;
    agent->provider = NULL;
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
 * Turn and Message Helpers
 * ============================================================================ */

static int agent_add_turn(pith_agent_t *agent, const char *role,
                          const char *content) {
    pith_agent_turn_t *grown = (pith_agent_turn_t *)realloc(
        agent->turns,
        (size_t)(agent->turn_count + 1) * sizeof(pith_agent_turn_t));
    if (grown == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    agent->turns = grown;

    pith_agent_turn_t *turn = &agent->turns[agent->turn_count];
    turn->role = pith_util_strdup(role);
    turn->content = pith_util_strdup(content);
    turn->timestamp = pith_get_timestamp_ms();
    if (turn->role == NULL || turn->content == NULL) {
        free(turn->role);
        free(turn->content);
        turn->role = NULL;
        turn->content = NULL;
        return PITH_ERR_NO_MEMORY;
    }
    agent->turn_count++;
    return PITH_OK;
}

int pith_agent_restore(pith_agent_t *agent) {
    if (agent == NULL || agent->session == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    if (agent->turn_count != 0) {
        return PITH_ERR_INVALID_SESSION;
    }
    size_t count = pith_session_message_count(agent->session);
    for (size_t i = 0U; i < count; ++i) {
        char *role = NULL;
        char *content = NULL;
        int ret = pith_session_get_message(agent->session, i, &role, &content);
        if (ret != PITH_OK) {
            free(role);
            free(content);
            return ret;
        }
        ret = agent_add_turn(agent, role, content);
        free(role);
        free(content);
        if (ret != PITH_OK) {
            return ret;
        }
    }
    agent->state = PITH_AGENT_STATE_IDLE;
    return PITH_OK;
}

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

/* Build the provider messages: system prompt followed by all turns. */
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
        if (!message_push(messages, agent->turns[i].role,
                          agent->turns[i].content)) {
            pi_json_free(messages);
            return NULL;
        }
    }
    return messages;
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

    char *response = NULL;
    if (agent->provider != NULL) {
        pi_json *messages = agent_build_messages(agent);
        if (messages == NULL) {
            agent->state = PITH_AGENT_STATE_ERROR;
            return PITH_ERR_NO_MEMORY;
        }

        char provider_error[1024];
        size_t prompt_tokens = 0U;
        size_t completion_tokens = 0U;
        ret = pith_provider_chat(agent->provider, messages, &response, NULL,
                                 &prompt_tokens, &completion_tokens,
                                 provider_error, sizeof(provider_error));
        pi_json_free(messages);
        if (ret != PITH_OK) {
            pith_log(PITH_LOG_ERROR, "provider request failed: %s",
                     provider_error);
            agent->state = PITH_AGENT_STATE_ERROR;
            return ret;
        }
        agent->total_tokens += (uint64_t)(prompt_tokens + completion_tokens);
    } else {
        /* Legacy placeholder response when no provider is attached. */
        const char *prefix = "Agent: I received your message:\n\n";
        const char *suffix =
            "\n\nI'm ready to help you with any tasks. Please let me know "
            "how I can assist you!";
        size_t response_len = strlen(prefix) + prompt_len + strlen(suffix);
        response = (char *)malloc(response_len + 1U);
        if (response == NULL) {
            agent->state = PITH_AGENT_STATE_ERROR;
            return PITH_ERR_NO_MEMORY;
        }
        snprintf(response, response_len + 1U, "%s%s%s", prefix, prompt, suffix);
        agent->total_tokens +=
            (uint64_t)pith_token_count(response, response_len);
    }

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
