#ifndef PI_AGENT_H
#define PI_AGENT_H

#include <stdbool.h>
#include <stddef.h>

#include "pi/ai/pi_ai.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pi_agent pi_agent_t;

typedef int (*pi_agent_event_cb)(const char *event_type, const pi_json *event, void *user_data);

typedef int (*pi_agent_tool_cb)(const char *tool_name, const pi_json *args,
                                pi_json **result_content, pi_json **result_details,
                                bool *is_error, void *user_data);

typedef struct pi_agent_options {
    bool stream;
    bool parallel_tools;
    bool retry_enabled;
    int max_retries;
    int base_delay_ms;
    int max_turns;
    const char *thinking_level;
    long max_tokens;
    const char *api_key;
    const char *base_url;
    uint64_t timeout_ms;
    pi_agent_event_cb on_event;
    void *user_data;
    pi_agent_tool_cb on_tool;
    void *tool_user_data;
} pi_agent_options_t;

pi_agent_t *pi_agent_new(const pi_ai_model_t *model, const pi_agent_options_t *options);
void pi_agent_free(pi_agent_t *agent);

void pi_agent_set_model(pi_agent_t *agent, const pi_ai_model_t *model);
const pi_ai_model_t *pi_agent_get_model(const pi_agent_t *agent);
void pi_agent_set_thinking_level(pi_agent_t *agent, const char *level);
const char *pi_agent_get_thinking_level(const pi_agent_t *agent);
void pi_agent_set_system_prompt(pi_agent_t *agent, const char *prompt);
void pi_agent_set_system_message(pi_agent_t *agent, const pi_json *message);
void pi_agent_append_system_prompt(pi_agent_t *agent, const char *prompt);
const char *pi_agent_get_system_prompt(const pi_agent_t *agent);
int pi_agent_set_tool(pi_agent_t *agent, const char *name, const char *description,
                      const pi_json *parameters);
int pi_agent_remove_tool(pi_agent_t *agent, const char *name);
bool pi_agent_has_tool(const pi_agent_t *agent, const char *name);
pi_json *pi_agent_get_tools(const pi_agent_t *agent);
void pi_agent_clear_tools(pi_agent_t *agent);

void pi_agent_set_messages(pi_agent_t *agent, const pi_json *messages);
const pi_json *pi_agent_get_messages(const pi_agent_t *agent);
void pi_agent_add_message(pi_agent_t *agent, const pi_json *message);
int pi_agent_message_count(const pi_agent_t *agent);

int pi_agent_prompt(pi_agent_t *agent, const char *text);
int pi_agent_prompt_content(pi_agent_t *agent, const pi_json *content);
int pi_agent_continue(pi_agent_t *agent);
void pi_agent_abort(pi_agent_t *agent);
bool pi_agent_is_streaming(const pi_agent_t *agent);
void pi_agent_steer(pi_agent_t *agent, const char *text);
void pi_agent_follow_up(pi_agent_t *agent, const char *text);
pi_json *pi_agent_clear_queue(pi_agent_t *agent);
pi_json *pi_agent_get_queue(const pi_agent_t *agent);
size_t pi_agent_pending_count(const pi_agent_t *agent);
int pi_agent_set_queue_modes(pi_agent_t *agent, const char *steering, const char *follow_up);
const char *pi_agent_get_last_assistant_text(const pi_agent_t *agent);
pi_ai_usage_t pi_agent_get_last_usage(const pi_agent_t *agent);
pi_json *pi_agent_get_last_assistant_message(const pi_agent_t *agent);

#ifdef __cplusplus
}
#endif

#endif
