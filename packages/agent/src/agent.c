#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pi/agent/pi_agent.h"
#include "pi/base/pi_util.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct pi_agent {
    pi_ai_model_t *model;
    pi_agent_options_t options;
    char *system_prompt;
    pi_json *system_message;
    const pi_ai_usage_t *stream_usage;
    char *thinking_level;
    pi_json *messages;
    pi_json *tools;
    pi_json *steering;
    pi_json *follow_up;
    char *steering_mode;
    char *follow_up_mode;
    char *last_assistant_text;
    pi_json *last_assistant_message;
    pi_ai_usage_t last_usage;
    bool streaming;
    volatile bool aborted;
    bool force_abort;
    pthread_mutex_t lock;
};

static void emit_event(pi_agent_t *agent, const char *type, pi_json *event) {
    if (agent->options.on_event == NULL) return;
    if (event == NULL) event = pi_json_new_object();
    pi_json_object_set_cstr(event, "type", type);
    agent->options.on_event(type, event, agent->options.user_data);
    pi_json_free(event);
}

static int ai_request_cancelled(void *user_data) {
    pi_agent_t *agent = user_data;
    return agent != NULL && agent->aborted ? 1 : 0;
}

static int find_tool(const pi_agent_t *agent, const char *name) {
    if (agent->tools == NULL) return -1;
    for (size_t i = 0; i < agent->tools->u.array.count; ++i) {
        const pi_json *tool = agent->tools->u.array.items[i];
        const char *tname = pi_json_value_string(tool, "name", "");
        if (strcmp(tname, name) == 0) return (int)i;
    }
    return -1;
}

pi_agent_t *pi_agent_new(const pi_ai_model_t *model, const pi_agent_options_t *options) {
    pi_agent_t *agent = pi_malloc(sizeof(*agent));
    memset(agent, 0, sizeof(*agent));
    if (options != NULL) agent->options = *options;
    agent->options.max_turns = options != NULL && options->max_turns > 0 ? options->max_turns : 64;
    agent->model = pi_ai_model_copy(model);
    agent->messages = pi_json_new_array();
    agent->tools = pi_json_new_array();
    agent->steering = pi_json_new_array();
    agent->follow_up = pi_json_new_array();
    agent->steering_mode = pi_strdup("one-at-a-time");
    agent->follow_up_mode = pi_strdup("one-at-a-time");
    agent->thinking_level = pi_strdup(options != NULL && options->thinking_level != NULL ? options->thinking_level : "off");
    pthread_mutex_init(&agent->lock, NULL);
    return agent;
}

void pi_agent_free(pi_agent_t *agent) {
    if (agent == NULL) return;
    pi_ai_model_free(agent->model);
    free(agent->system_prompt);
    pi_json_free(agent->system_message);
    free(agent->thinking_level);
    pi_json_free(agent->messages);
    pi_json_free(agent->tools);
    pi_json_free(agent->steering);
    pi_json_free(agent->follow_up);
    free(agent->steering_mode);
    free(agent->follow_up_mode);
    free(agent->last_assistant_text);
    pi_json_free(agent->last_assistant_message);
    pthread_mutex_destroy(&agent->lock);
    free(agent);
}

void pi_agent_set_model(pi_agent_t *agent, const pi_ai_model_t *model) {
    pi_ai_model_free(agent->model);
    agent->model = pi_ai_model_copy(model);
}

const pi_ai_model_t *pi_agent_get_model(const pi_agent_t *agent) {
    return agent->model;
}

void pi_agent_set_thinking_level(pi_agent_t *agent, const char *level) {
    free(agent->thinking_level);
    agent->thinking_level = pi_strdup(level != NULL ? level : "off");
}

const char *pi_agent_get_thinking_level(const pi_agent_t *agent) {
    return agent->thinking_level;
}

void pi_agent_set_system_prompt(pi_agent_t *agent, const char *prompt) {
    free(agent->system_prompt);
    agent->system_prompt = prompt != NULL ? pi_strdup(prompt) : NULL;
    pi_json_free(agent->system_message);
    agent->system_message = NULL;
}

void pi_agent_set_system_message(pi_agent_t *agent, const pi_json *message) {
    if (agent == NULL) return;
    pi_json_free(agent->system_message);
    agent->system_message = message != NULL ? pi_json_copy(message) : NULL;
}

void pi_agent_append_system_prompt(pi_agent_t *agent, const char *prompt) {
    if (prompt == NULL || prompt[0] == '\0') return;
    if (agent->system_prompt == NULL) {
        agent->system_prompt = pi_strdup(prompt);
    } else {
        char *joined = pi_asprintf("%s\n\n%s", agent->system_prompt, prompt);
        free(agent->system_prompt);
        agent->system_prompt = joined;
    }
}

const char *pi_agent_get_system_prompt(const pi_agent_t *agent) {
    return agent->system_prompt != NULL ? agent->system_prompt : "";
}

int pi_agent_set_tool(pi_agent_t *agent, const char *name, const char *description,
                      const pi_json *parameters) {
    if (name == NULL || name[0] == '\0') return -1;
    pi_json *entry = pi_json_new_object();
    pi_json_object_set_cstr(entry, "name", name);
    pi_json_object_set_cstr(entry, "description", description != NULL ? description : "");
    pi_json_object_set(entry, "parameters", parameters != NULL ? pi_json_copy(parameters) : pi_json_new_object());
    int existing = find_tool(agent, name);
    if (existing >= 0) {
        pi_json_free(agent->tools->u.array.items[existing]);
        agent->tools->u.array.items[existing] = entry;
    } else {
        pi_json_array_push(agent->tools, entry);
    }
    return 0;
}

int pi_agent_remove_tool(pi_agent_t *agent, const char *name) {
    int index = find_tool(agent, name);
    if (index < 0) return -1;
    pi_json_free(agent->tools->u.array.items[index]);
    for (size_t i = (size_t)index + 1; i < agent->tools->u.array.count; ++i) {
        agent->tools->u.array.items[i - 1] = agent->tools->u.array.items[i];
    }
    agent->tools->u.array.count--;
    return 0;
}

bool pi_agent_has_tool(const pi_agent_t *agent, const char *name) {
    return find_tool(agent, name) >= 0;
}

pi_json *pi_agent_get_tools(const pi_agent_t *agent) {
    return pi_json_copy(agent->tools);
}

void pi_agent_clear_tools(pi_agent_t *agent) {
    pi_json_free(agent->tools);
    agent->tools = pi_json_new_array();
}

void pi_agent_set_messages(pi_agent_t *agent, const pi_json *messages) {
    pi_json_free(agent->messages);
    agent->messages = messages != NULL ? pi_json_copy(messages) : pi_json_new_array();
}

const pi_json *pi_agent_get_messages(const pi_agent_t *agent) {
    return agent->messages;
}

void pi_agent_add_message(pi_agent_t *agent, const pi_json *message) {
    if (message != NULL) pi_json_array_push(agent->messages, pi_json_copy(message));
}

int pi_agent_message_count(const pi_agent_t *agent) {
    return (int)agent->messages->u.array.count;
}

static pi_json *make_user_message_content(const pi_json *content) {
    pi_json *msg = pi_json_new_object();
    pi_json_object_set_cstr(msg, "role", "user");
    if (content == NULL) {
        pi_json_object_set(msg, "content", pi_json_new_array());
    } else if (content->type == PI_JSON_STRING) {
        pi_json *blocks = pi_json_new_array();
        pi_json *block = pi_json_new_object();
        pi_json_object_set_cstr(block, "type", "text");
        pi_json_object_set(block, "text", pi_json_copy(content));
        pi_json_array_push(blocks, block);
        pi_json_object_set(msg, "content", blocks);
    } else {
        pi_json_object_set(msg, "content", pi_json_copy(content));
    }
    pi_json_object_set_int(msg, "timestamp", (long long)pi_now_ms());
    return msg;
}

static pi_json *make_user_message(const char *text) {
    pi_json *value = pi_json_new_cstr(text != NULL ? text : "");
    pi_json *msg = make_user_message_content(value);
    pi_json_free(value);
    return msg;
}

static pi_json *usage_basic_json(const pi_ai_usage_t *usage) {
    pi_json *object = pi_json_new_object();
    pi_json_object_set_int(object, "input", usage != NULL ? usage->input : 0);
    pi_json_object_set_int(object, "output", usage != NULL ? usage->output : 0);
    pi_json_object_set_int(object, "cacheRead", usage != NULL ? usage->cache_read : 0);
    pi_json_object_set_int(object, "cacheWrite", usage != NULL ? usage->cache_write : 0);
    pi_json_object_set_int(object, "totalTokens", usage != NULL ? usage->total_tokens : 0);
    pi_json *cost = pi_json_new_object();
    pi_json_object_set_double(cost, "input", usage != NULL ? usage->cost.input : 0);
    pi_json_object_set_double(cost, "output", usage != NULL ? usage->cost.output : 0);
    pi_json_object_set_double(cost, "cacheRead", usage != NULL ? usage->cost.cache_read : 0);
    pi_json_object_set_double(cost, "cacheWrite", usage != NULL ? usage->cost.cache_write : 0);
    double total = usage != NULL ? usage->cost.input + usage->cost.output + usage->cost.cache_read + usage->cost.cache_write : 0;
    pi_json_object_set_double(cost, "total", total);
    pi_json_object_set(object, "cost", cost);
    return object;
}

static void emit_message(pi_agent_t *agent, const char *type, const pi_json *message) {
    pi_json *event = pi_json_new_object();
    pi_json_object_set(event, "message", pi_json_copy(message));
    emit_event(agent, type, event);
}

static void append_and_emit_message(pi_agent_t *agent, pi_json *message) {
    pi_json_array_push(agent->messages, message);
    emit_message(agent, "message_start", message);
    emit_message(agent, "message_end", message);
}

static int ai_event_bridge(const char *event_type, const pi_json *event, void *user_data) {
    pi_agent_t *agent = user_data;
    if (agent->aborted) return 1;
    pi_json *wrapper = pi_json_new_object();
    pi_ai_usage_t zero_usage;
    memset(&zero_usage, 0, sizeof(zero_usage));
    pi_json_object_set(wrapper, "usage", pi_ai_usage_to_json(agent->stream_usage != NULL ? agent->stream_usage : &zero_usage));
    pi_json_object_set(wrapper, "assistantMessageEvent", pi_json_copy(event));
    (void)event_type;
    emit_event(agent, "message_update", wrapper);
    return 0;
}

static bool is_retryable_error(const char *message) {
    if (message == NULL) return false;
    if (strstr(message, "429") != NULL || strstr(message, "overloaded") != NULL ||
        strstr(message, "rate limit") != NULL || strstr(message, "500") != NULL ||
        strstr(message, "502") != NULL || strstr(message, "503") != NULL ||
        strstr(message, "529") != NULL || strstr(message, "timeout") != NULL ||
        strstr(message, "temporarily") != NULL) return true;
    return false;
}

static void pop_queued(pi_agent_t *agent, pi_json *queue, bool all, pi_json *out_messages) {
    pthread_mutex_lock(&agent->lock);
    while (queue->u.array.count > 0) {
        pi_json *item = queue->u.array.items[0];
        for (size_t i = 1; i < queue->u.array.count; ++i) queue->u.array.items[i - 1] = queue->u.array.items[i];
        queue->u.array.count--;
        pi_json_array_push(out_messages, item);
        if (!all) break;
    }
    pthread_mutex_unlock(&agent->lock);
}

static size_t queue_count(pi_agent_t *agent, pi_json *queue) {
    pthread_mutex_lock(&agent->lock);
    size_t count = queue->u.array.count;
    pthread_mutex_unlock(&agent->lock);
    return count;
}

static int run_loop(pi_agent_t *agent, int max_turns, pi_json *initial_user) {
    agent->streaming = true;
    agent->aborted = false;
    pi_json *run_messages = pi_json_new_array();
    pi_json *system_message = NULL;
    if (agent->system_message != NULL) {
        system_message = pi_json_copy(agent->system_message);
    } else if (agent->system_prompt != NULL && agent->system_prompt[0] != '\0') {
        system_message = pi_json_new_object();
        pi_json_object_set_cstr(system_message, "role", "system");
        pi_json_object_set_cstr(system_message, "content", agent->system_prompt);
        pi_json_object_set_int(system_message, "timestamp", (long long)pi_now_ms());
    }
    emit_event(agent, "agent_start", NULL);
    int result = 0;
    bool finished = false;
    for (int turn = 0; turn < max_turns && !finished; ++turn) {
        if (agent->aborted) break;
        emit_event(agent, "turn_start", NULL);
        if (turn == 0 && system_message != NULL) {
            emit_message(agent, "message_start", system_message);
            emit_message(agent, "message_end", system_message);
            pi_json_array_push(run_messages, pi_json_copy(system_message));
        }
        if (turn == 0 && initial_user != NULL) {
            emit_message(agent, "message_start", initial_user);
            emit_message(agent, "message_end", initial_user);
            pi_json_array_push(run_messages, pi_json_copy(initial_user));
        }

        pi_json *request_messages = pi_json_new_array();
        bool has_system = false;
        if (system_message != NULL) {
            pi_json_array_push(request_messages, pi_json_copy(system_message));
            has_system = true;
        }
        for (size_t i = 0; i < agent->messages->u.array.count; ++i) {
            const pi_json *msg = agent->messages->u.array.items[i];
            const char *role = pi_json_value_string(msg, "role", "");
            if (strcmp(role, "system") == 0) {
                if (system_message == NULL && !has_system) {
                    pi_json_array_push(request_messages, pi_json_copy(msg));
                    has_system = true;
                }
                continue;
            }
            pi_json_array_push(request_messages, pi_json_copy(msg));
        }

        pi_json *pending = pi_json_new_object();
        pi_json_object_set_cstr(pending, "role", "assistant");
        pi_json_object_set(pending, "content", pi_json_new_array());
        pi_json_object_set_cstr(pending, "api", agent->model->api != NULL ? agent->model->api : "");
        pi_json_object_set_cstr(pending, "provider", agent->model->provider != NULL ? agent->model->provider : "");
        pi_json_object_set_cstr(pending, "model", agent->model->id != NULL ? agent->model->id : "");
        pi_ai_usage_t zero_usage;
        memset(&zero_usage, 0, sizeof(zero_usage));
        pi_json_object_set(pending, "usage", usage_basic_json(&zero_usage));
        pi_json_object_set_cstr(pending, "stopReason", "pending");
        pi_json_object_set_int(pending, "timestamp", (long long)pi_now_ms());
        emit_message(agent, "message_start", pending);
        pi_json_free(pending);

        pi_ai_response_t response;
        memset(&response, 0, sizeof(response));
        uint64_t assistant_start_ms = pi_monotonic_ms();
        int attempts = 0;
        int max_retries = agent->options.retry_enabled ? agent->options.max_retries : 0;
        bool ok = false;
        for (;;) {
            pi_ai_request_t request;
            memset(&request, 0, sizeof(request));
            request.api_key = agent->options.api_key;
            request.base_url = agent->options.base_url;
            request.messages = request_messages;
            request.tools = agent->tools;
            request.thinking_level = agent->thinking_level;
            request.max_tokens = agent->options.max_tokens;
            request.stream = agent->options.stream;
            request.timeout_ms = agent->options.timeout_ms;
            request.on_event = ai_event_bridge;
            request.user_data = agent;
            request.is_cancelled = ai_request_cancelled;
            agent->stream_usage = &response.usage;
            int rc = pi_ai_complete(agent->model, &request, &response);
            agent->stream_usage = NULL;
            if (rc == 0 && response.error_message == NULL) {
                ok = true;
                break;
            }
            if (rc == 0) ok = true;
            if (!ok && attempts < max_retries && is_retryable_error(response.error_message) && !agent->aborted) {
                int delay = agent->options.base_delay_ms > 0 ? agent->options.base_delay_ms : 1000;
                delay *= (attempts + 1);
                pi_json *retry_start = pi_json_new_object();
                pi_json_object_set_int(retry_start, "attempt", attempts + 1);
                pi_json_object_set_int(retry_start, "maxAttempts", max_retries);
                pi_json_object_set_int(retry_start, "delayMs", delay);
                pi_json_object_set_cstr(retry_start, "errorMessage", response.error_message != NULL ? response.error_message : "");
                emit_event(agent, "auto_retry_start", retry_start);
                pi_sleep_ms((uint64_t)delay);
                attempts++;
                pi_ai_response_free(&response);
                memset(&response, 0, sizeof(response));
                continue;
            }
            break;
        }
        pi_json_free(request_messages);

        if (agent->aborted) {
            free(response.stop_reason);
            response.stop_reason = pi_strdup("aborted");
            free(response.error_message);
            response.error_message = NULL;
        }
        pi_json *assistant = pi_json_new_object();
        pi_json_object_set_cstr(assistant, "role", "assistant");
        pi_json_object_set(assistant, "content", response.content != NULL ? response.content : pi_json_new_array());
        response.content = NULL;
        pi_json_object_set_cstr(assistant, "api", response.api != NULL ? response.api : (agent->model->api != NULL ? agent->model->api : ""));
        pi_json_object_set_cstr(assistant, "provider", response.provider != NULL ? response.provider : (agent->model->provider != NULL ? agent->model->provider : ""));
        pi_json_object_set_cstr(assistant, "model", response.model != NULL ? response.model : (agent->model->id != NULL ? agent->model->id : ""));
        if (response.response_model != NULL) pi_json_object_set_cstr(assistant, "responseModel", response.response_model);
        if (response.response_id != NULL) pi_json_object_set_cstr(assistant, "responseId", response.response_id);
        pi_json_object_set(assistant, "usage", pi_ai_usage_to_json(&response.usage));
        pi_json_object_set_cstr(assistant, "stopReason", response.stop_reason != NULL ? response.stop_reason : "stop");
        if (response.raw_stop_reason != NULL) pi_json_object_set_cstr(assistant, "rawStopReason", response.raw_stop_reason);
        if (response.error_message != NULL) pi_json_object_set_cstr(assistant, "errorMessage", response.error_message);
        pi_json_object_set_int(assistant, "durationMs", (long long)(pi_monotonic_ms() - assistant_start_ms));
        pi_json_object_set_cstr(assistant, "thinkingLevel", agent->thinking_level != NULL ? agent->thinking_level : "off");
        pi_json_object_set_int(assistant, "timestamp", (long long)pi_now_ms());
        agent->last_usage = response.usage;
        char stop_reason_buf[64];
        snprintf(stop_reason_buf, sizeof(stop_reason_buf), "%s",
                 pi_json_value_string(assistant, "stopReason", "stop"));
        const char *stop_reason = stop_reason_buf;
        emit_message(agent, "message_end", assistant);
        pi_json_array_push(agent->messages, pi_json_copy(assistant));
        pi_json_array_push(run_messages, pi_json_copy(assistant));
        pi_json_free(agent->last_assistant_message);
        agent->last_assistant_message = pi_json_copy(assistant);
        free(agent->last_assistant_text);
        agent->last_assistant_text = pi_ai_content_text_alloc(pi_json_object_get(assistant, "content"));

        if (attempts > 0 && ok) {
            pi_json *retry_end = pi_json_new_object();
            pi_json_object_set_bool(retry_end, "success", 1);
            pi_json_object_set_int(retry_end, "attempt", attempts);
            emit_event(agent, "auto_retry_end", retry_end);
        }

        pi_json *tool_results = pi_json_new_array();
        bool had_error = strcmp(stop_reason, "error") == 0 || strcmp(stop_reason, "aborted") == 0;
        if (strcmp(stop_reason, "toolUse") == 0) {
            const pi_json *content = pi_json_object_get(assistant, "content");
            if (content != NULL && content->type == PI_JSON_ARRAY) {
                for (size_t i = 0; i < content->u.array.count; ++i) {
                    const pi_json *block = content->u.array.items[i];
                    if (block == NULL || block->type != PI_JSON_OBJECT) continue;
                    const char *btype = pi_json_value_string(block, "type", "");
                    if (strcmp(btype, "toolCall") != 0) continue;
                    const char *call_id = pi_json_value_string(block, "id", "");
                    const char *call_name = pi_json_value_string(block, "name", "");
                    pi_json *args = pi_json_object_get(block, "arguments");
                    pi_json *start_event = pi_json_new_object();
                    pi_json_object_set_cstr(start_event, "toolCallId", call_id);
                    pi_json_object_set_cstr(start_event, "toolName", call_name);
                    pi_json_object_set(start_event, "args", args != NULL ? pi_json_copy(args) : pi_json_new_object());
                    emit_event(agent, "tool_execution_start", start_event);
                    pi_json *tool_args_snapshot = args != NULL ? pi_json_copy(args) : pi_json_new_object();
                    bool emit_bash_updates = strcmp(call_name, "bash") == 0;
                    if (emit_bash_updates) {
                        pi_json *update = pi_json_new_object();
                        pi_json_object_set_cstr(update, "toolCallId", call_id);
                        pi_json_object_set_cstr(update, "toolName", call_name);
                        pi_json_object_set(update, "args", pi_json_copy(tool_args_snapshot));
                        pi_json *partial = pi_json_new_object();
                        pi_json_object_set(partial, "content", pi_json_new_array());
                        pi_json_object_set(update, "partialResult", partial);
                        emit_event(agent, "tool_execution_update", update);
                    }

                    uint64_t start_time = pi_monotonic_ms();
                    pi_json *result_content = NULL;
                    pi_json *result_details = NULL;
                    bool is_error = false;
                    if (agent->aborted) {
                        is_error = true;
                        result_content = pi_json_new_array();
                        pi_json *text_block = pi_json_new_object();
                        pi_json_object_set_cstr(text_block, "type", "text");
                        pi_json_object_set_cstr(text_block, "text", "Aborted");
                        pi_json_array_push(result_content, text_block);
                    } else if (find_tool(agent, call_name) < 0) {
                        is_error = true;
                        result_content = pi_json_new_array();
                        pi_json *text_block = pi_json_new_object();
                        pi_json_object_set_cstr(text_block, "type", "text");
                        char *msg = pi_asprintf("Tool not found: %s", call_name);
                        pi_json_object_set_cstr(text_block, "text", msg);
                        free(msg);
                        pi_json_array_push(result_content, text_block);
                    } else if (agent->options.on_tool != NULL) {
                        pi_json *tool_args = args != NULL ? args : pi_json_new_object();
                        int trc = agent->options.on_tool(call_name, tool_args, &result_content, &result_details,
                                                         &is_error, agent->options.tool_user_data);
                        if (trc != 0 && result_content == NULL) is_error = true;
                    } else {
                        is_error = true;
                        result_content = pi_json_new_array();
                    }
                    if (result_content == NULL) {
                        result_content = pi_json_new_array();
                        pi_json *text_block = pi_json_new_object();
                        pi_json_object_set_cstr(text_block, "type", "text");
                        pi_json_object_set_cstr(text_block, "text", "");
                        pi_json_array_push(result_content, text_block);
                    }
                    if (emit_bash_updates) {
                        char *partial_text = pi_ai_content_text_alloc(result_content);
                        bool has_text = partial_text != NULL && partial_text[0] != '\0';
                        free(partial_text);
                        if (has_text) {
                            pi_json *update = pi_json_new_object();
                            pi_json_object_set_cstr(update, "toolCallId", call_id);
                            pi_json_object_set_cstr(update, "toolName", call_name);
                            pi_json_object_set(update, "args", pi_json_copy(tool_args_snapshot));
                            pi_json *partial = pi_json_new_object();
                            pi_json_object_set(partial, "content", pi_json_copy(result_content));
                            pi_json_object_set(partial, "details", pi_json_new_object());
                            pi_json_object_set(update, "partialResult", partial);
                            emit_event(agent, "tool_execution_update", update);
                        }
                    }
                    pi_json_free(tool_args_snapshot);
                    pi_json *message_details = result_details != NULL ? pi_json_copy(result_details) : NULL;
                    pi_json *structured_content = NULL;
                    if (message_details != NULL) {
                        structured_content = pi_json_object_get(message_details, "structuredContent");
                        if (structured_content != NULL) {
                            structured_content = pi_json_copy(structured_content);
                            pi_json_object_remove(message_details, "structuredContent");
                            if (message_details->type == PI_JSON_OBJECT && message_details->u.object.count == 0) {
                                pi_json_free(message_details);
                                message_details = NULL;
                            }
                        }
                    }
                    pi_json *result_object = pi_json_new_object();
                    pi_json_object_set(result_object, "content", pi_json_copy(result_content));
                    if (structured_content != NULL) pi_json_object_set(result_object, "structuredContent", structured_content);
                    if (message_details != NULL) pi_json_object_set(result_object, "details", pi_json_copy(message_details));
                    pi_json *end_event = pi_json_new_object();
                    pi_json_object_set_cstr(end_event, "toolCallId", call_id);
                    pi_json_object_set_cstr(end_event, "toolName", call_name);
                    pi_json_object_set(end_event, "result", result_object);
                    pi_json_object_set_bool(end_event, "isError", is_error);
                    long long tool_duration_ms = (long long)(pi_monotonic_ms() - start_time);
                    pi_json_object_set_int(end_event, "durationMs", tool_duration_ms);
                    emit_event(agent, "tool_execution_end", end_event);

                    pi_json *tool_msg = pi_json_new_object();
                    pi_json_object_set_cstr(tool_msg, "role", "toolResult");
                    pi_json_object_set_cstr(tool_msg, "toolCallId", call_id);
                    pi_json_object_set_cstr(tool_msg, "toolName", call_name);
                    pi_json_object_set(tool_msg, "content", pi_json_copy(result_content));
                    if (message_details != NULL) pi_json_object_set(tool_msg, "details", pi_json_copy(message_details));
                    pi_json_object_set_bool(tool_msg, "isError", is_error);
                    pi_json_object_set_int(tool_msg, "durationMs", tool_duration_ms);
                    pi_json_object_set_int(tool_msg, "timestamp", (long long)pi_now_ms());
                    pi_json_array_push(tool_results, pi_json_copy(tool_msg));
                    append_and_emit_message(agent, tool_msg);
                    pi_json_array_push(run_messages, pi_json_copy(tool_msg));
                    pi_json_free(result_content);
                    pi_json_free(result_details);
                    pi_json_free(message_details);
                }
            }
        }

        pi_json *turn_end = pi_json_new_object();
        pi_json_object_set(turn_end, "message", pi_json_copy(assistant));
        pi_json_object_set(turn_end, "toolResults", pi_json_copy(tool_results));
        emit_event(agent, "turn_end", turn_end);
        pi_json_free(assistant);

        if (had_error) {
            result = -1;
            pi_json_free(tool_results);
            finished = true;
        } else if (strcmp(stop_reason, "toolUse") == 0) {
            pi_json *queued = pi_json_new_array();
            bool all = agent->steering_mode != NULL && strcmp(agent->steering_mode, "all") == 0;
            pop_queued(agent, agent->steering, all, queued);
            for (size_t i = 0; i < queued->u.array.count; ++i) {
                pi_json *msg = queued->u.array.items[i];
                pi_json_array_push(agent->messages, pi_json_copy(msg));
                emit_message(agent, "message_start", msg);
                emit_message(agent, "message_end", msg);
                pi_json_array_push(run_messages, pi_json_copy(msg));
            }
            pi_json_free(queued);
            pi_json_free(tool_results);
        } else {
            if (queue_count(agent, agent->steering) > 0) {
                pi_json *queued = pi_json_new_array();
                bool all = agent->steering_mode != NULL && strcmp(agent->steering_mode, "all") == 0;
                pop_queued(agent, agent->steering, all, queued);
                for (size_t i = 0; i < queued->u.array.count; ++i) {
                    pi_json *msg = queued->u.array.items[i];
                    pi_json_array_push(agent->messages, pi_json_copy(msg));
                    emit_message(agent, "message_start", msg);
                    emit_message(agent, "message_end", msg);
                    pi_json_array_push(run_messages, pi_json_copy(msg));
                }
                pi_json_free(queued);
                    pi_json_free(tool_results);
            } else if (queue_count(agent, agent->follow_up) > 0) {
                pi_json *queued = pi_json_new_array();
                bool all = agent->follow_up_mode != NULL && strcmp(agent->follow_up_mode, "all") == 0;
                pop_queued(agent, agent->follow_up, all, queued);
                for (size_t i = 0; i < queued->u.array.count; ++i) {
                    pi_json *msg = queued->u.array.items[i];
                    pi_json_array_push(agent->messages, pi_json_copy(msg));
                    emit_message(agent, "message_start", msg);
                    emit_message(agent, "message_end", msg);
                    pi_json_array_push(run_messages, pi_json_copy(msg));
                }
                pi_json_free(queued);
                    pi_json_free(tool_results);
            } else {
                pi_json_free(tool_results);
                finished = true;
            }
        }
        pi_ai_response_free(&response);
    }
    if (agent->aborted) {
        pi_json *end = pi_json_new_object();
        pi_json_object_set(end, "messages", pi_json_copy(run_messages));
        pi_json_object_set_bool(end, "willRetry", 0);
        emit_event(agent, "agent_end", end);
        pi_json *settled = pi_json_new_object();
        pi_json_object_set_bool(settled, "aborted", 1);
        emit_event(agent, "agent_settled", settled);
    } else {
        pi_json *end = pi_json_new_object();
        pi_json_object_set(end, "messages", pi_json_copy(run_messages));
        pi_json_object_set_bool(end, "willRetry", 0);
        emit_event(agent, "agent_end", end);
        pi_json *settled = pi_json_new_object();
        pi_json_object_set_bool(settled, "aborted", 0);
        emit_event(agent, "agent_settled", settled);
    }
    pi_json_free(system_message);
    pi_json_free(run_messages);
    agent->streaming = false;
    return result;
}

static int prompt_internal(pi_agent_t *agent, pi_json *user_message) {
    if (agent->streaming) {
        pi_json_free(user_message);
        return -1;
    }
    pi_json_array_push(agent->messages, user_message);
    int rc = run_loop(agent, agent->options.max_turns > 0 ? agent->options.max_turns : 64, user_message);
    return rc;
}

int pi_agent_prompt(pi_agent_t *agent, const char *text) {
    return prompt_internal(agent, make_user_message(text));
}

int pi_agent_prompt_content(pi_agent_t *agent, const pi_json *content) {
    return prompt_internal(agent, make_user_message_content(content));
}

int pi_agent_continue(pi_agent_t *agent) {
    return run_loop(agent, agent->options.max_turns > 0 ? agent->options.max_turns : 64, NULL);
}

void pi_agent_abort(pi_agent_t *agent) {
    if (agent == NULL) return;
    pthread_mutex_lock(&agent->lock);
    agent->aborted = true;
    pthread_mutex_unlock(&agent->lock);
}

bool pi_agent_is_streaming(const pi_agent_t *agent) {
    return agent->streaming;
}

static void queue_text(pi_json *queue, const char *text) {
    pi_json_array_push(queue, make_user_message(text));
}

void pi_agent_steer(pi_agent_t *agent, const char *text) {
    if (agent == NULL) return;
    pthread_mutex_lock(&agent->lock);
    queue_text(agent->steering, text);
    pthread_mutex_unlock(&agent->lock);
}

void pi_agent_follow_up(pi_agent_t *agent, const char *text) {
    if (agent == NULL) return;
    pthread_mutex_lock(&agent->lock);
    queue_text(agent->follow_up, text);
    pthread_mutex_unlock(&agent->lock);
}

static pi_json *queue_texts_json(const pi_json *queue) {
    pi_json *array = pi_json_new_array();
    for (size_t i = 0; i < queue->u.array.count; ++i) {
        const pi_json *msg = queue->u.array.items[i];
        const pi_json *content = pi_json_object_get(msg, "content");
        char *text = pi_ai_content_text_alloc(content);
        pi_json_array_push_cstr(array, text);
        free(text);
    }
    return array;
}

pi_json *pi_agent_clear_queue(pi_agent_t *agent) {
    if (agent == NULL) return pi_json_new_object();
    pi_json *result = pi_json_new_object();
    pthread_mutex_lock(&agent->lock);
    pi_json_object_set(result, "steering", queue_texts_json(agent->steering));
    pi_json_object_set(result, "followUp", queue_texts_json(agent->follow_up));
    pi_json_free(agent->steering);
    pi_json_free(agent->follow_up);
    agent->steering = pi_json_new_array();
    agent->follow_up = pi_json_new_array();
    pthread_mutex_unlock(&agent->lock);
    return result;
}

pi_json *pi_agent_get_queue(const pi_agent_t *agent) {
    pi_json *result = pi_json_new_object();
    if (agent == NULL) {
        pi_json_object_set(result, "steering", pi_json_new_array());
        pi_json_object_set(result, "followUp", pi_json_new_array());
        return result;
    }
    pthread_mutex_lock((pthread_mutex_t *)&agent->lock);
    pi_json_object_set(result, "steering", queue_texts_json(agent->steering));
    pi_json_object_set(result, "followUp", queue_texts_json(agent->follow_up));
    pthread_mutex_unlock((pthread_mutex_t *)&agent->lock);
    return result;
}

size_t pi_agent_pending_count(const pi_agent_t *agent) {
    if (agent == NULL) return 0;
    pthread_mutex_lock((pthread_mutex_t *)&agent->lock);
    size_t count = agent->steering->u.array.count + agent->follow_up->u.array.count;
    pthread_mutex_unlock((pthread_mutex_t *)&agent->lock);
    return count;
}

int pi_agent_set_queue_modes(pi_agent_t *agent, const char *steering, const char *follow_up) {
    if (agent == NULL) return -1;
    if (steering != NULL && strcmp(steering, "all") != 0 && strcmp(steering, "one-at-a-time") != 0) return -1;
    if (follow_up != NULL && strcmp(follow_up, "all") != 0 && strcmp(follow_up, "one-at-a-time") != 0) return -1;
    pthread_mutex_lock(&agent->lock);
    if (steering != NULL) {
        free(agent->steering_mode);
        agent->steering_mode = pi_strdup(steering);
    }
    if (follow_up != NULL) {
        free(agent->follow_up_mode);
        agent->follow_up_mode = pi_strdup(follow_up);
    }
    pthread_mutex_unlock(&agent->lock);
    return 0;
}

const char *pi_agent_get_last_assistant_text(const pi_agent_t *agent) {
    return agent->last_assistant_text != NULL ? agent->last_assistant_text : "";
}

pi_ai_usage_t pi_agent_get_last_usage(const pi_agent_t *agent) {
    return agent->last_usage;
}

pi_json *pi_agent_get_last_assistant_message(const pi_agent_t *agent) {
    return agent->last_assistant_message != NULL ? pi_json_copy(agent->last_assistant_message) : NULL;
}
