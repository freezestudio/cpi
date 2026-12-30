#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pi/ai/pi_ai.h"
#include "pi/base/pi_http.h"
#include "pi/base/pi_util.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void pi_ai_response_init(pi_ai_response_t *response) {
    memset(response, 0, sizeof(*response));
    response->content = pi_json_new_array();
    response->stop_reason = pi_strdup("stop");
}

void pi_ai_response_free(pi_ai_response_t *response) {
    if (response == NULL) return;
    pi_json_free(response->content);
    free(response->stop_reason);
    free(response->error_message);
    free(response->api);
    free(response->provider);
    free(response->model);
    free(response->response_model);
    free(response->response_id);
    free(response->raw_stop_reason);
    memset(response, 0, sizeof(*response));
}

void pi_ai_usage_calculate_cost(const pi_ai_model_t *model, pi_ai_usage_t *usage) {
    if (usage == NULL) return;
    if (model == NULL) {
        memset(&usage->cost, 0, sizeof(usage->cost));
        return;
    }
    usage->cost.input = (double)usage->input * model->cost.input / 1000000.0;
    usage->cost.output = (double)usage->output * model->cost.output / 1000000.0;
    usage->cost.cache_read = (double)usage->cache_read * model->cost.cache_read / 1000000.0;
    usage->cost.cache_write = (double)usage->cache_write * model->cost.cache_write / 1000000.0;
    if (usage->total_tokens == 0) {
        usage->total_tokens = usage->input + usage->output + usage->cache_read + usage->cache_write;
    }
}

pi_json *pi_ai_usage_to_json(const pi_ai_usage_t *usage) {
    pi_json *object = pi_json_new_object();
    pi_json_object_set_int(object, "input", usage->input);
    pi_json_object_set_int(object, "output", usage->output);
    pi_json_object_set_int(object, "cacheRead", usage->cache_read);
    pi_json_object_set_int(object, "cacheWrite", usage->cache_write);
    pi_json_object_set_int(object, "reasoning", usage->reasoning);
    if (usage->image_output > 0) pi_json_object_set_int(object, "imageOutput", usage->image_output);
    pi_json_object_set_int(object, "totalTokens", usage->total_tokens);
    pi_json *cost = pi_json_new_object();
    pi_json_object_set_double(cost, "input", usage->cost.input);
    pi_json_object_set_double(cost, "output", usage->cost.output);
    pi_json_object_set_double(cost, "cacheRead", usage->cost.cache_read);
    pi_json_object_set_double(cost, "cacheWrite", usage->cost.cache_write);
    pi_json_object_set_double(cost, "total", usage->cost.input + usage->cost.output + usage->cost.cache_read + usage->cost.cache_write);
    pi_json_object_set_bool(cost, "totalFromProvider", 0);
    pi_json_object_set(object, "cost", cost);
    return object;
}

void pi_ai_usage_from_json(const pi_json *json, pi_ai_usage_t *usage) {
    memset(usage, 0, sizeof(*usage));
    if (json == NULL || json->type != PI_JSON_OBJECT) return;
    usage->input = pi_json_value_int(json, "input", 0);
    usage->output = pi_json_value_int(json, "output", 0);
    usage->cache_read = pi_json_value_int(json, "cacheRead", 0);
    usage->cache_write = pi_json_value_int(json, "cacheWrite", 0);
    usage->reasoning = pi_json_value_int(json, "reasoning", 0);
    usage->image_output = pi_json_value_int(json, "imageOutput", 0);
    usage->total_tokens = pi_json_value_int(json, "totalTokens", 0);
    pi_json *cost = pi_json_object_get(json, "cost");
    if (cost != NULL) {
        usage->cost.input = pi_json_value_double(cost, "input", 0);
        usage->cost.output = pi_json_value_double(cost, "output", 0);
        usage->cost.cache_read = pi_json_value_double(cost, "cacheRead", 0);
        usage->cost.cache_write = pi_json_value_double(cost, "cacheWrite", 0);
    }
}

char *pi_ai_content_text_alloc(const pi_json *content) {
    if (content == NULL) return pi_strdup("");
    if (content->type == PI_JSON_STRING) return pi_strndup(content->u.string.ptr, content->u.string.len);
    if (content->type != PI_JSON_ARRAY) return pi_strdup("");
    pi_buf_t buf;
    pi_buf_init(&buf);
    for (size_t i = 0; i < content->u.array.count; ++i) {
        const pi_json *block = content->u.array.items[i];
        if (block == NULL || block->type != PI_JSON_OBJECT) continue;
        const char *type = pi_json_value_string(block, "type", "");
        if (strcmp(type, "text") != 0) continue;
        const char *text = pi_json_value_string(block, "text", "");
        if (buf.len > 0) pi_buf_append_char(&buf, '\n');
        pi_buf_append(&buf, text);
    }
    return pi_buf_steal(&buf);
}

const char *pi_ai_content_text(const pi_json *content) {
    if (content == NULL) return "";
    if (content->type == PI_JSON_STRING) return content->u.string.ptr;
    return "";
}

static void msg_set_text(pi_json *object, const char *key, const char *text) {
    pi_json_object_set(object, key, pi_json_new_cstr(text != NULL ? text : ""));
}

static const char *jstr(const pi_json *obj, const char *key) {
    if (obj == NULL || obj->type != PI_JSON_OBJECT) return NULL;
    pi_json *v = pi_json_object_get(obj, key);
    if (v == NULL || v->type != PI_JSON_STRING) return NULL;
    return v->u.string.ptr;
}

static char *system_text_alloc(const pi_json *msg) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    pi_json *content = pi_json_object_get(msg, "content");
    if (content != NULL) {
        if (content->type == PI_JSON_STRING) pi_buf_append(&buf, content->u.string.ptr);
        else if (content->type == PI_JSON_ARRAY) {
            for (size_t i = 0; i < content->u.array.count; ++i) {
                const pi_json *b = content->u.array.items[i];
                if (b != NULL && b->type == PI_JSON_OBJECT) {
                    const char *t = jstr(b, "text");
                    if (t != NULL) pi_buf_append(&buf, t);
                }
            }
        }
    }
    pi_json *sections = pi_json_object_get(msg, "sections");
    if (sections != NULL && sections->type == PI_JSON_OBJECT) {
        for (size_t i = 0; i < sections->u.object.count; ++i) {
            const pi_json_pair *pair = &sections->u.object.pairs[i];
            if (pair->value != NULL && pair->value->type == PI_JSON_STRING) {
                if (buf.len > 0) pi_buf_append(&buf, "\n\n");
                pi_buf_append(&buf, pair->value->u.string.ptr);
            }
        }
    }
    return pi_buf_steal(&buf);
}

static pi_json *convert_openai_content(const pi_json *content) {
    if (content == NULL) return pi_json_new_cstr("");
    if (content->type == PI_JSON_STRING) return pi_json_copy(content);
    if (content->type != PI_JSON_ARRAY) return pi_json_new_cstr("");
    bool only_text = true;
    pi_buf_t text_buf;
    pi_buf_init(&text_buf);
    for (size_t i = 0; i < content->u.array.count; ++i) {
        const pi_json *block = content->u.array.items[i];
        if (block == NULL || block->type != PI_JSON_OBJECT) continue;
        const char *type = jstr(block, "type");
        if (type == NULL || strcmp(type, "text") != 0) only_text = false;
    }
    if (only_text) {
        for (size_t i = 0; i < content->u.array.count; ++i) {
            const char *text = jstr(content->u.array.items[i], "text");
            if (text != NULL) pi_buf_append(&text_buf, text);
        }
        return pi_json_new_cstr(pi_buf_cstr(&text_buf));
    }
    pi_json *array = pi_json_new_array();
    for (size_t i = 0; i < content->u.array.count; ++i) {
        const pi_json *block = content->u.array.items[i];
        if (block == NULL || block->type != PI_JSON_OBJECT) continue;
        const char *type = jstr(block, "type");
        if (type != NULL && strcmp(type, "text") == 0) {
            pi_json *part = pi_json_new_object();
            pi_json_object_set_cstr(part, "type", "text");
            msg_set_text(part, "text", jstr(block, "text") != NULL ? jstr(block, "text") : "");
            pi_json_array_push(array, part);
        } else if (type != NULL && strcmp(type, "image") == 0) {
            const char *data = pi_json_value_string(block, "data", "");
            const char *mime = pi_json_value_string(block, "mimeType", "image/png");
            char *url = pi_asprintf("data:%s;base64,%s", mime, data);
            pi_json *part = pi_json_new_object();
            pi_json_object_set_cstr(part, "type", "image_url");
            pi_json *image_url = pi_json_new_object();
            pi_json_object_set_cstr(image_url, "url", url);
            pi_json_object_set(part, "image_url", image_url);
            pi_json_array_push(array, part);
            free(url);
        }
    }
    pi_buf_free(&text_buf);
    return array;
}

static pi_json *convert_openai_messages(const pi_json *messages) {
    pi_json *out = pi_json_new_array();
    if (messages == NULL || messages->type != PI_JSON_ARRAY) return out;
    for (size_t i = 0; i < messages->u.array.count; ++i) {
        const pi_json *msg = messages->u.array.items[i];
        if (msg == NULL || msg->type != PI_JSON_OBJECT) continue;
        const char *role = jstr(msg, "role");
        if (role == NULL) continue;
        if (strcmp(role, "system") == 0) {
            char *text = system_text_alloc(msg);
            pi_json *entry = pi_json_new_object();
            pi_json_object_set_cstr(entry, "role", "system");
            msg_set_text(entry, "content", text);
            pi_json_array_push(out, entry);
            free(text);
        } else if (strcmp(role, "user") == 0) {
            pi_json *entry = pi_json_new_object();
            pi_json_object_set_cstr(entry, "role", "user");
            pi_json *content = pi_json_object_get(msg, "content");
            pi_json_object_set(entry, "content", convert_openai_content(content));
            pi_json_array_push(out, entry);
        } else if (strcmp(role, "assistant") == 0) {
            pi_json *entry = pi_json_new_object();
            pi_json_object_set_cstr(entry, "role", "assistant");
            pi_json *content = pi_json_object_get(msg, "content");
            pi_buf_t text_buf;
            pi_buf_init(&text_buf);
            pi_buf_t thinking_buf;
            pi_buf_init(&thinking_buf);
            pi_json *tool_calls = NULL;
            if (content != NULL && content->type == PI_JSON_ARRAY) {
                for (size_t j = 0; j < content->u.array.count; ++j) {
                    const pi_json *block = content->u.array.items[j];
                    if (block == NULL || block->type != PI_JSON_OBJECT) continue;
                    const char *type = jstr(block, "type");
                    if (type == NULL) continue;
                    if (strcmp(type, "text") == 0) {
                        const char *t = jstr(block, "text");
                        if (t != NULL) pi_buf_append(&text_buf, t);
                    } else if (strcmp(type, "thinking") == 0) {
                        const char *t = jstr(block, "thinking");
                        if (t != NULL) pi_buf_append(&thinking_buf, t);
                    } else if (strcmp(type, "toolCall") == 0) {
                        if (tool_calls == NULL) tool_calls = pi_json_new_array();
                        pi_json *tc = pi_json_new_object();
                        pi_json_object_set_cstr(tc, "id", pi_json_value_string(block, "id", "call"));
                        pi_json_object_set_cstr(tc, "type", "function");
                        pi_json *fn = pi_json_new_object();
                        pi_json_object_set_cstr(fn, "name", pi_json_value_string(block, "name", ""));
                        pi_json *args = pi_json_object_get(block, "arguments");
                        char *arg_text = args != NULL ? pi_json_dump(args, -1, NULL) : pi_strdup("{}");
                        msg_set_text(fn, "arguments", arg_text != NULL ? arg_text : "{}");
                        free(arg_text);
                        pi_json_object_set(tc, "function", fn);
                        pi_json_array_push(tool_calls, tc);
                    }
                }
            } else if (content != NULL && content->type == PI_JSON_STRING) {
                pi_buf_append(&text_buf, content->u.string.ptr);
            }
            if (text_buf.len > 0 || tool_calls == NULL) {
                msg_set_text(entry, "content", pi_buf_cstr(&text_buf));
            } else {
                pi_json_object_set(entry, "content", pi_json_new_null());
            }
            if (thinking_buf.len > 0) msg_set_text(entry, "reasoning_content", pi_buf_cstr(&thinking_buf));
            if (tool_calls != NULL) pi_json_object_set(entry, "tool_calls", tool_calls);
            pi_buf_free(&text_buf);
            pi_buf_free(&thinking_buf);
            pi_json_array_push(out, entry);
        } else if (strcmp(role, "toolResult") == 0) {
            pi_json *entry = pi_json_new_object();
            pi_json_object_set_cstr(entry, "role", "tool");
            pi_json_object_set_cstr(entry, "tool_call_id", pi_json_value_string(msg, "toolCallId", ""));
            pi_json *content = pi_json_object_get(msg, "content");
            char *text = pi_ai_content_text_alloc(content);
            msg_set_text(entry, "content", text);
            free(text);
            pi_json_array_push(out, entry);
        } else {
            pi_json *entry = pi_json_new_object();
            pi_json_object_set_cstr(entry, "role", "user");
            pi_buf_t buf;
            pi_buf_init(&buf);
            if (strcmp(role, "bashExecution") == 0) {
                const char *cmd = pi_json_value_string(msg, "command", "");
                const char *out_text = pi_json_value_string(msg, "output", "");
                pi_buf_appendf(&buf, "Ran `%s`\n```\n%s\n```", cmd, out_text);
            } else if (strcmp(role, "custom") == 0) {
                pi_json *content = pi_json_object_get(msg, "content");
                char *text = pi_ai_content_text_alloc(content);
                pi_buf_append(&buf, text);
                free(text);
            } else if (strcmp(role, "branchSummary") == 0 || strcmp(role, "compactionSummary") == 0) {
                const char *summary = pi_json_value_string(msg, "summary", "");
                pi_buf_append(&buf, summary);
            } else {
                pi_json *content = pi_json_object_get(msg, "content");
                char *text = pi_ai_content_text_alloc(content);
                pi_buf_append(&buf, text);
                free(text);
            }
            msg_set_text(entry, "content", pi_buf_cstr(&buf));
            pi_buf_free(&buf);
            pi_json_array_push(out, entry);
        }
    }
    return out;
}

static pi_json *convert_openai_tools(const pi_json *tools) {
    pi_json *out = pi_json_new_array();
    if (tools == NULL || tools->type != PI_JSON_ARRAY) return out;
    for (size_t i = 0; i < tools->u.array.count; ++i) {
        const pi_json *tool = tools->u.array.items[i];
        if (tool == NULL || tool->type != PI_JSON_OBJECT) continue;
        const char *name = jstr(tool, "name");
        if (name == NULL) continue;
        pi_json *entry = pi_json_new_object();
        pi_json_object_set_cstr(entry, "type", "function");
        pi_json *fn = pi_json_new_object();
        pi_json_object_set_cstr(fn, "name", name);
        pi_json_object_set_cstr(fn, "description", pi_json_value_string(tool, "description", ""));
        pi_json *params = pi_json_object_get(tool, "parameters");
        pi_json_object_set(fn, "parameters", params != NULL ? pi_json_copy(params) : pi_json_new_object());
        pi_json_object_set(entry, "function", fn);
        pi_json_array_push(out, entry);
    }
    return out;
}

static pi_json *convert_anthropic_messages(const pi_json *messages, pi_buf_t *system_buf) {
    pi_json *out = pi_json_new_array();
    if (messages == NULL || messages->type != PI_JSON_ARRAY) return out;
    for (size_t i = 0; i < messages->u.array.count; ++i) {
        const pi_json *msg = messages->u.array.items[i];
        if (msg == NULL || msg->type != PI_JSON_OBJECT) continue;
        const char *role = jstr(msg, "role");
        if (role == NULL) continue;
        if (strcmp(role, "system") == 0) {
            char *text = system_text_alloc(msg);
            if (text[0] != '\0') {
                if (system_buf->len > 0) pi_buf_append(system_buf, "\n\n");
                pi_buf_append(system_buf, text);
            }
            free(text);
        } else if (strcmp(role, "user") == 0) {
            pi_json *entry = pi_json_new_object();
            pi_json_object_set_cstr(entry, "role", "user");
            pi_json *content = pi_json_object_get(msg, "content");
            if (content == NULL || content->type == PI_JSON_STRING) {
                pi_json *blocks = pi_json_new_array();
                pi_json *block = pi_json_new_object();
                pi_json_object_set_cstr(block, "type", "text");
                msg_set_text(block, "text", content != NULL && content->type == PI_JSON_STRING ? content->u.string.ptr : "");
                pi_json_array_push(blocks, block);
                pi_json_object_set(entry, "content", blocks);
            } else if (content->type == PI_JSON_ARRAY) {
                pi_json *blocks = pi_json_new_array();
                for (size_t j = 0; j < content->u.array.count; ++j) {
                    const pi_json *b = content->u.array.items[j];
                    if (b == NULL || b->type != PI_JSON_OBJECT) continue;
                    const char *type = jstr(b, "type");
                    if (type != NULL && strcmp(type, "text") == 0) {
                        pi_json *block = pi_json_new_object();
                        pi_json_object_set_cstr(block, "type", "text");
                        msg_set_text(block, "text", jstr(b, "text") != NULL ? jstr(b, "text") : "");
                        pi_json_array_push(blocks, block);
                    } else if (type != NULL && strcmp(type, "image") == 0) {
                        pi_json *block = pi_json_new_object();
                        pi_json_object_set_cstr(block, "type", "image");
                        pi_json *source = pi_json_new_object();
                        pi_json_object_set_cstr(source, "type", "base64");
                        pi_json_object_set_cstr(source, "media_type", pi_json_value_string(b, "mimeType", "image/png"));
                        pi_json_object_set_cstr(source, "data", pi_json_value_string(b, "data", ""));
                        pi_json_object_set(block, "source", source);
                        pi_json_array_push(blocks, block);
                    }
                }
                pi_json_object_set(entry, "content", blocks);
            } else {
                pi_json *blocks = pi_json_new_array();
                pi_json_object_set(entry, "content", blocks);
            }
            pi_json_array_push(out, entry);
        } else if (strcmp(role, "assistant") == 0) {
            pi_json *entry = pi_json_new_object();
            pi_json_object_set_cstr(entry, "role", "assistant");
            pi_json *blocks = pi_json_new_array();
            pi_json *content = pi_json_object_get(msg, "content");
            if (content != NULL && content->type == PI_JSON_ARRAY) {
                for (size_t j = 0; j < content->u.array.count; ++j) {
                    const pi_json *b = content->u.array.items[j];
                    if (b == NULL || b->type != PI_JSON_OBJECT) continue;
                    const char *type = jstr(b, "type");
                    if (type == NULL) continue;
                    if (strcmp(type, "text") == 0) {
                        pi_json *block = pi_json_new_object();
                        pi_json_object_set_cstr(block, "type", "text");
                        msg_set_text(block, "text", jstr(b, "text") != NULL ? jstr(b, "text") : "");
                        pi_json_array_push(blocks, block);
                    } else if (strcmp(type, "thinking") == 0) {
                        pi_json *block = pi_json_new_object();
                        pi_json_object_set_cstr(block, "type", "thinking");
                        msg_set_text(block, "thinking", pi_json_value_string(b, "thinking", ""));
                        const char *sig = jstr(b, "thinkingSignature");
                        if (sig != NULL) msg_set_text(block, "signature", sig);
                        pi_json_array_push(blocks, block);
                    } else if (strcmp(type, "toolCall") == 0) {
                        pi_json *block = pi_json_new_object();
                        pi_json_object_set_cstr(block, "type", "tool_use");
                        pi_json_object_set_cstr(block, "id", pi_json_value_string(b, "id", "call"));
                        pi_json_object_set_cstr(block, "name", pi_json_value_string(b, "name", ""));
                        pi_json *args = pi_json_object_get(b, "arguments");
                        pi_json_object_set(block, "input", args != NULL ? pi_json_copy(args) : pi_json_new_object());
                        pi_json_array_push(blocks, block);
                    }
                }
            } else if (content != NULL && content->type == PI_JSON_STRING) {
                pi_json *block = pi_json_new_object();
                pi_json_object_set_cstr(block, "type", "text");
                msg_set_text(block, "text", content->u.string.ptr);
                pi_json_array_push(blocks, block);
            }
            pi_json_object_set(entry, "content", blocks);
            pi_json_array_push(out, entry);
        } else if (strcmp(role, "toolResult") == 0) {
            pi_json *tblock = pi_json_new_object();
            pi_json_object_set_cstr(tblock, "type", "tool_result");
            pi_json_object_set_cstr(tblock, "tool_use_id", pi_json_value_string(msg, "toolCallId", ""));
            pi_json *content = pi_json_object_get(msg, "content");
            char *text = pi_ai_content_text_alloc(content);
            pi_json *tcontent = pi_json_new_array();
            pi_json *text_block = pi_json_new_object();
            pi_json_object_set_cstr(text_block, "type", "text");
            msg_set_text(text_block, "text", text);
            pi_json_array_push(tcontent, text_block);
            pi_json_object_set(tblock, "content", tcontent);
            free(text);
            if (pi_json_value_bool(msg, "isError", 0)) pi_json_object_set_bool(tblock, "is_error", 1);
            bool merged = false;
            if (out->u.array.count > 0) {
                pi_json *last = out->u.array.items[out->u.array.count - 1];
                const char *last_role = jstr(last, "role");
                pi_json *last_content = pi_json_object_get(last, "content");
                if (last_role != NULL && strcmp(last_role, "user") == 0 && last_content != NULL &&
                    last_content->type == PI_JSON_ARRAY && last_content->u.array.count > 0) {
                    pi_json *first = last_content->u.array.items[0];
                    const char *ftype = jstr(first, "type");
                    if (ftype != NULL && strcmp(ftype, "tool_result") == 0) {
                        pi_json_array_push(last_content, tblock);
                        merged = true;
                    }
                }
            }
            if (!merged) {
                pi_json *entry = pi_json_new_object();
                pi_json_object_set_cstr(entry, "role", "user");
                pi_json *blocks = pi_json_new_array();
                pi_json_array_push(blocks, tblock);
                pi_json_object_set(entry, "content", blocks);
                pi_json_array_push(out, entry);
            }
        } else {
            pi_json *entry = pi_json_new_object();
            pi_json_object_set_cstr(entry, "role", "user");
            pi_json *blocks = pi_json_new_array();
            pi_json *block = pi_json_new_object();
            pi_json_object_set_cstr(block, "type", "text");
            pi_buf_t buf;
            pi_buf_init(&buf);
            if (strcmp(role, "bashExecution") == 0) {
                pi_buf_appendf(&buf, "Ran `%s`\n```\n%s\n```",
                               pi_json_value_string(msg, "command", ""),
                               pi_json_value_string(msg, "output", ""));
            } else if (strcmp(role, "branchSummary") == 0 || strcmp(role, "compactionSummary") == 0) {
                pi_buf_append(&buf, pi_json_value_string(msg, "summary", ""));
            } else {
                pi_json *content = pi_json_object_get(msg, "content");
                char *text = pi_ai_content_text_alloc(content);
                pi_buf_append(&buf, text);
                free(text);
            }
            msg_set_text(block, "text", pi_buf_cstr(&buf));
            pi_buf_free(&buf);
            pi_json_array_push(blocks, block);
            pi_json_object_set(entry, "content", blocks);
            pi_json_array_push(out, entry);
        }
    }
    return out;
}

static pi_json *convert_anthropic_tools(const pi_json *tools) {
    pi_json *out = pi_json_new_array();
    if (tools == NULL || tools->type != PI_JSON_ARRAY) return out;
    for (size_t i = 0; i < tools->u.array.count; ++i) {
        const pi_json *tool = tools->u.array.items[i];
        if (tool == NULL || tool->type != PI_JSON_OBJECT) continue;
        const char *name = jstr(tool, "name");
        if (name == NULL) continue;
        pi_json *entry = pi_json_new_object();
        pi_json_object_set_cstr(entry, "name", name);
        pi_json_object_set_cstr(entry, "description", pi_json_value_string(tool, "description", ""));
        pi_json *params = pi_json_object_get(tool, "parameters");
        pi_json_object_set(entry, "input_schema", params != NULL ? pi_json_copy(params) : pi_json_new_object());
        pi_json_array_push(out, entry);
    }
    return out;
}

static pi_json *convert_google_contents(const pi_json *messages, pi_buf_t *system_buf) {
    pi_json *contents = pi_json_new_array();
    if (messages == NULL || messages->type != PI_JSON_ARRAY) return contents;
    for (size_t i = 0; i < messages->u.array.count; ++i) {
        const pi_json *msg = messages->u.array.items[i];
        if (msg == NULL || msg->type != PI_JSON_OBJECT) continue;
        const char *role = jstr(msg, "role");
        if (role == NULL) continue;
        if (strcmp(role, "system") == 0) {
            char *text = system_text_alloc(msg);
            if (text[0] != '\0') {
                if (system_buf->len > 0) pi_buf_append(system_buf, "\n\n");
                pi_buf_append(system_buf, text);
            }
            free(text);
            continue;
        }
        pi_json *entry = pi_json_new_object();
        bool is_model = strcmp(role, "assistant") == 0;
        pi_json_object_set_cstr(entry, "role", is_model ? "model" : "user");
        pi_json *parts = pi_json_new_array();
        pi_json *content = pi_json_object_get(msg, "content");
        if (is_model && content != NULL && content->type == PI_JSON_ARRAY) {
            for (size_t j = 0; j < content->u.array.count; ++j) {
                const pi_json *b = content->u.array.items[j];
                if (b == NULL || b->type != PI_JSON_OBJECT) continue;
                const char *type = jstr(b, "type");
                if (type == NULL) continue;
                if (strcmp(type, "text") == 0) {
                    pi_json *part = pi_json_new_object();
                    msg_set_text(part, "text", jstr(b, "text") != NULL ? jstr(b, "text") : "");
                    pi_json_array_push(parts, part);
                } else if (strcmp(type, "thinking") == 0) {
                    pi_json *part = pi_json_new_object();
                    msg_set_text(part, "text", pi_json_value_string(b, "thinking", ""));
                    pi_json_object_set_bool(part, "thought", 1);
                    pi_json_array_push(parts, part);
                } else if (strcmp(type, "toolCall") == 0) {
                    pi_json *part = pi_json_new_object();
                    pi_json *fc = pi_json_new_object();
                    pi_json_object_set_cstr(fc, "name", pi_json_value_string(b, "name", ""));
                    pi_json *args = pi_json_object_get(b, "arguments");
                    pi_json_object_set(fc, "args", args != NULL ? pi_json_copy(args) : pi_json_new_object());
                    pi_json_object_set(part, "functionCall", fc);
                    pi_json_array_push(parts, part);
                }
            }
        } else if (strcmp(role, "toolResult") == 0) {
            pi_json *part = pi_json_new_object();
            pi_json *fr = pi_json_new_object();
            pi_json_object_set_cstr(fr, "name", pi_json_value_string(msg, "toolName", ""));
            char *text = pi_ai_content_text_alloc(content);
            pi_json *response = pi_json_new_object();
            msg_set_text(response, "output", text);
            free(text);
            pi_json_object_set(fr, "response", response);
            pi_json_object_set(part, "functionResponse", fr);
            pi_json_array_push(parts, part);
        } else if (content != NULL && content->type == PI_JSON_ARRAY) {
            for (size_t j = 0; j < content->u.array.count; ++j) {
                const pi_json *b = content->u.array.items[j];
                if (b == NULL || b->type != PI_JSON_OBJECT) continue;
                const char *type = jstr(b, "type");
                if (type != NULL && strcmp(type, "text") == 0) {
                    pi_json *part = pi_json_new_object();
                    msg_set_text(part, "text", jstr(b, "text") != NULL ? jstr(b, "text") : "");
                    pi_json_array_push(parts, part);
                } else if (type != NULL && strcmp(type, "image") == 0) {
                    pi_json *part = pi_json_new_object();
                    pi_json *inline_data = pi_json_new_object();
                    pi_json_object_set_cstr(inline_data, "mimeType", pi_json_value_string(b, "mimeType", "image/png"));
                    pi_json_object_set_cstr(inline_data, "data", pi_json_value_string(b, "data", ""));
                    pi_json_object_set(part, "inlineData", inline_data);
                    pi_json_array_push(parts, part);
                }
            }
        } else {
            pi_json *part = pi_json_new_object();
            pi_buf_t buf;
            pi_buf_init(&buf);
            if (content != NULL && content->type == PI_JSON_STRING) pi_buf_append(&buf, content->u.string.ptr);
            else if (strcmp(role, "bashExecution") == 0) {
                pi_buf_appendf(&buf, "Ran `%s`\n```\n%s\n```",
                               pi_json_value_string(msg, "command", ""),
                               pi_json_value_string(msg, "output", ""));
            } else if (strcmp(role, "branchSummary") == 0 || strcmp(role, "compactionSummary") == 0) {
                pi_buf_append(&buf, pi_json_value_string(msg, "summary", ""));
            } else {
                char *text = pi_ai_content_text_alloc(content);
                pi_buf_append(&buf, text);
                free(text);
            }
            msg_set_text(part, "text", pi_buf_cstr(&buf));
            pi_buf_free(&buf);
            pi_json_array_push(parts, part);
        }
        pi_json_object_set(entry, "parts", parts);
        pi_json_array_push(contents, entry);
    }
    return contents;
}

char *pi_ai_build_request_body(const pi_ai_model_t *model, const pi_ai_request_t *request) {
    if (model == NULL || request == NULL) return NULL;
    pi_json *body = pi_json_new_object();
    if (strcmp(model->api, "anthropic-messages") == 0) {
        pi_buf_t system_buf;
        pi_buf_init(&system_buf);
        pi_json *messages = convert_anthropic_messages(request->messages, &system_buf);
        pi_json_object_set_cstr(body, "model", model->id);
        long max_tokens = request->max_tokens > 0 ? request->max_tokens : model->max_tokens;
        if (max_tokens <= 0) max_tokens = 8192;
        pi_json_object_set_int(body, "max_tokens", max_tokens);
        if (system_buf.len > 0) msg_set_text(body, "system", pi_buf_cstr(&system_buf));
        pi_json_object_set(body, "messages", messages);
        if (request->stream) pi_json_object_set_bool(body, "stream", 1);
        pi_json *tools = convert_anthropic_tools(request->tools);
        if (tools->u.array.count > 0) pi_json_object_set(body, "tools", tools);
        else pi_json_free(tools);
        if (request->has_temperature && !request->stream) pi_json_object_set_double(body, "temperature", request->temperature);
        if (request->thinking_level != NULL && strcmp(request->thinking_level, "off") != 0 && model->reasoning) {
            long budget = 2048;
            if (strcmp(request->thinking_level, "minimal") == 0) budget = 1024;
            else if (strcmp(request->thinking_level, "low") == 0) budget = 2048;
            else if (strcmp(request->thinking_level, "medium") == 0) budget = 4096;
            else if (strcmp(request->thinking_level, "high") == 0) budget = 8192;
            else budget = 12000;
            if (budget >= max_tokens) {
                max_tokens = budget + 1024;
                pi_json_object_set_int(body, "max_tokens", max_tokens);
            }
            pi_json *thinking = pi_json_new_object();
            pi_json_object_set_cstr(thinking, "type", "enabled");
            pi_json_object_set_int(thinking, "budget_tokens", budget);
            pi_json_object_set(body, "thinking", thinking);
        }
        pi_buf_free(&system_buf);
    } else if (strcmp(model->api, "google-generative-ai") == 0) {
        pi_buf_t system_buf;
        pi_buf_init(&system_buf);
        pi_json *contents = convert_google_contents(request->messages, &system_buf);
        pi_json_object_set(body, "contents", contents);
        if (system_buf.len > 0) {
            pi_json *sys = pi_json_new_object();
            pi_json *parts = pi_json_new_array();
            pi_json *part = pi_json_new_object();
            msg_set_text(part, "text", pi_buf_cstr(&system_buf));
            pi_json_array_push(parts, part);
            pi_json_object_set(sys, "parts", parts);
            pi_json_object_set(body, "systemInstruction", sys);
        }
        if (request->tools != NULL && request->tools->type == PI_JSON_ARRAY && request->tools->u.array.count > 0) {
            pi_json *tools = pi_json_new_array();
            pi_json *tool_entry = pi_json_new_object();
            pi_json *decls = pi_json_new_array();
            for (size_t i = 0; i < request->tools->u.array.count; ++i) {
                const pi_json *tool = request->tools->u.array.items[i];
                if (tool == NULL || tool->type != PI_JSON_OBJECT) continue;
                pi_json *decl = pi_json_new_object();
                pi_json_object_set_cstr(decl, "name", pi_json_value_string(tool, "name", ""));
                pi_json_object_set_cstr(decl, "description", pi_json_value_string(tool, "description", ""));
                pi_json *params = pi_json_object_get(tool, "parameters");
                pi_json_object_set(decl, "parameters", params != NULL ? pi_json_copy(params) : pi_json_new_object());
                pi_json_array_push(decls, decl);
            }
            pi_json_object_set(tool_entry, "functionDeclarations", decls);
            pi_json_array_push(tools, tool_entry);
            pi_json_object_set(body, "tools", tools);
        }
        pi_json *config = pi_json_new_object();
        long max_tokens = request->max_tokens > 0 ? request->max_tokens : model->max_tokens;
        if (max_tokens > 0) pi_json_object_set_int(config, "maxOutputTokens", max_tokens);
        if (request->has_temperature) pi_json_object_set_double(config, "temperature", request->temperature);
        if (strcmp(request->thinking_level != NULL ? request->thinking_level : "off", "off") != 0 && model->reasoning) {
            pi_json_object_set_int(config, "thinkingBudget", 4096);
        }
        if (pi_json_object_count(config) > 0) pi_json_object_set(body, "generationConfig", config);
        else pi_json_free(config);
        pi_buf_free(&system_buf);
    } else if (strcmp(model->api, "openai-responses") == 0) {
        pi_json_object_set_cstr(body, "model", model->id);
        pi_json *messages = convert_openai_messages(request->messages);
        pi_json *input = pi_json_new_array();
        for (size_t i = 0; i < messages->u.array.count; ++i) {
            const pi_json *msg = messages->u.array.items[i];
            const char *role = jstr(msg, "role");
            if (role != NULL && strcmp(role, "tool") == 0) {
                pi_json *item = pi_json_new_object();
                pi_json_object_set_cstr(item, "type", "function_call_output");
                pi_json_object_set_cstr(item, "call_id", pi_json_value_string(msg, "tool_call_id", ""));
                pi_json_object_set_cstr(item, "output", pi_json_value_string(msg, "content", ""));
                pi_json_array_push(input, item);
            } else if (role != NULL && strcmp(role, "assistant") == 0) {
                pi_json *item = pi_json_new_object();
                pi_json_object_set_cstr(item, "type", "message");
                pi_json_object_set_cstr(item, "role", "assistant");
                pi_json *content = pi_json_object_get(msg, "content");
                pi_json *parts = pi_json_new_array();
                if (content != NULL && content->type == PI_JSON_STRING && content->u.string.len > 0) {
                    pi_json *part = pi_json_new_object();
                    pi_json_object_set_cstr(part, "type", "output_text");
                    msg_set_text(part, "text", content->u.string.ptr);
                    pi_json_array_push(parts, part);
                }
                pi_json_object_set(item, "content", parts);
                pi_json_array_push(input, item);
                pi_json *tcs = pi_json_object_get(msg, "tool_calls");
                if (tcs != NULL && tcs->type == PI_JSON_ARRAY) {
                    for (size_t j = 0; j < tcs->u.array.count; ++j) {
                        const pi_json *tc = tcs->u.array.items[j];
                        const pi_json *fn = pi_json_object_get(tc, "function");
                        pi_json *fc = pi_json_new_object();
                        pi_json_object_set_cstr(fc, "type", "function_call");
                        pi_json_object_set_cstr(fc, "call_id", pi_json_value_string(tc, "id", ""));
                        pi_json_object_set_cstr(fc, "name", pi_json_value_string(fn, "name", ""));
                        pi_json_object_set_cstr(fc, "arguments", pi_json_value_string(fn, "arguments", "{}"));
                        pi_json_array_push(input, fc);
                    }
                }
            } else {
                pi_json *item = pi_json_new_object();
                pi_json_object_set_cstr(item, "type", "message");
                pi_json_object_set_cstr(item, "role", role != NULL && strcmp(role, "system") == 0 ? "developer" : "user");
                pi_json *content = pi_json_object_get(msg, "content");
                pi_json *parts = pi_json_new_array();
                if (content != NULL && content->type == PI_JSON_STRING) {
                    pi_json *part = pi_json_new_object();
                    pi_json_object_set_cstr(part, "type", "input_text");
                    msg_set_text(part, "text", content->u.string.ptr);
                    pi_json_array_push(parts, part);
                } else if (content != NULL && content->type == PI_JSON_ARRAY) {
                    for (size_t j = 0; j < content->u.array.count; ++j) {
                        const pi_json *b = content->u.array.items[j];
                        if (b == NULL || b->type != PI_JSON_OBJECT) continue;
                        const char *type = jstr(b, "type");
                        if (type != NULL && strcmp(type, "text") == 0) {
                            pi_json *part = pi_json_new_object();
                            pi_json_object_set_cstr(part, "type", "input_text");
                            msg_set_text(part, "text", jstr(b, "text") != NULL ? jstr(b, "text") : "");
                            pi_json_array_push(parts, part);
                        } else if (type != NULL && strcmp(type, "image") == 0) {
                            char *url = pi_asprintf("data:%s;base64,%s",
                                                    pi_json_value_string(b, "mimeType", "image/png"),
                                                    pi_json_value_string(b, "data", ""));
                            pi_json *part = pi_json_new_object();
                            pi_json_object_set_cstr(part, "type", "input_image");
                            pi_json_object_set_cstr(part, "image_url", url);
                            pi_json_array_push(parts, part);
                            free(url);
                        }
                    }
                }
                pi_json_object_set(item, "content", parts);
                pi_json_array_push(input, item);
            }
        }
        pi_json_free(messages);
        pi_json_object_set(body, "input", input);
        if (request->tools != NULL && request->tools->type == PI_JSON_ARRAY && request->tools->u.array.count > 0) {
            pi_json *tools = pi_json_new_array();
            for (size_t i = 0; i < request->tools->u.array.count; ++i) {
                const pi_json *tool = request->tools->u.array.items[i];
                if (tool == NULL || tool->type != PI_JSON_OBJECT) continue;
                pi_json *entry = pi_json_new_object();
                pi_json_object_set_cstr(entry, "type", "function");
                pi_json_object_set_cstr(entry, "name", pi_json_value_string(tool, "name", ""));
                pi_json_object_set_cstr(entry, "description", pi_json_value_string(tool, "description", ""));
                pi_json *params = pi_json_object_get(tool, "parameters");
                pi_json_object_set(entry, "parameters", params != NULL ? pi_json_copy(params) : pi_json_new_object());
                pi_json_array_push(tools, entry);
            }
            pi_json_object_set(body, "tools", tools);
        }
        if (request->stream) pi_json_object_set_bool(body, "stream", 1);
        if (request->max_tokens > 0) pi_json_object_set_int(body, "max_output_tokens", request->max_tokens);
        if (request->thinking_level != NULL && strcmp(request->thinking_level, "off") != 0 && model->reasoning) {
            pi_json *reasoning = pi_json_new_object();
            const char *effort = "medium";
            if (strcmp(request->thinking_level, "minimal") == 0) effort = "minimal";
            else if (strcmp(request->thinking_level, "low") == 0) effort = "low";
            else if (strcmp(request->thinking_level, "high") == 0) effort = "high";
            else if (strcmp(request->thinking_level, "xhigh") == 0 || strcmp(request->thinking_level, "max") == 0) effort = "high";
            pi_json_object_set_cstr(reasoning, "effort", effort);
            pi_json_object_set(body, "reasoning", reasoning);
        }
    } else {
        pi_json_object_set_cstr(body, "model", model->id);
        pi_json *messages = convert_openai_messages(request->messages);
        pi_json_object_set(body, "messages", messages);
        if (request->stream) {
            pi_json_object_set_bool(body, "stream", 1);
            pi_json *stream_options = pi_json_new_object();
            pi_json_object_set_bool(stream_options, "include_usage", 1);
            pi_json_object_set(body, "stream_options", stream_options);
        }
        if (request->tools != NULL && request->tools->type == PI_JSON_ARRAY && request->tools->u.array.count > 0) {
            pi_json_object_set(body, "tools", convert_openai_tools(request->tools));
            pi_json_object_set_cstr(body, "tool_choice", "auto");
        }
        if (request->max_tokens > 0) {
            if (pi_str_startswith(model->id, "gpt-5") || pi_str_startswith(model->id, "o1") ||
                pi_str_startswith(model->id, "o3") || pi_str_startswith(model->id, "o4")) {
                pi_json_object_set_int(body, "max_completion_tokens", request->max_tokens);
            } else {
                pi_json_object_set_int(body, "max_tokens", request->max_tokens);
            }
        }
        if (request->has_temperature) pi_json_object_set_double(body, "temperature", request->temperature);
        if (request->thinking_level != NULL && strcmp(request->thinking_level, "off") != 0 && model->reasoning) {
            const char *effort = request->thinking_level;
            if (strcmp(effort, "minimal") == 0) effort = "low";
            if (strcmp(effort, "xhigh") == 0 || strcmp(effort, "max") == 0) effort = "high";
            pi_json_object_set_cstr(body, "reasoning_effort", effort);
        }
    }
    char *body_text = pi_json_dump(body, -1, NULL);
    pi_json_free(body);
    return body_text;
}

static void emit_simple_event(const pi_ai_request_t *request, const char *type,
                              int content_index, const char *field, const char *value) {
    if (request->on_event == NULL) return;
    pi_json *event = pi_json_new_object();
    pi_json_object_set_cstr(event, "type", type);
    if (content_index >= 0) pi_json_object_set_int(event, "contentIndex", content_index);
    if (field != NULL && value != NULL) pi_json_object_set_cstr(event, field, value);
    request->on_event(type, event, request->user_data);
    pi_json_free(event);
}

static void block_append_field(pi_json *block, const char *field, const char *delta) {
    const char *existing = pi_json_value_string(block, field, "");
    size_t elen = strlen(existing);
    size_t dlen = strlen(delta);
    char *combined = pi_malloc(elen + dlen + 1);
    if (elen > 0) memcpy(combined, existing, elen);
    if (dlen > 0) memcpy(combined + elen, delta, dlen);
    combined[elen + dlen] = '\0';
    pi_json_object_set(block, field, pi_json_new_string(combined, elen + dlen));
    free(combined);
}


static const char *map_openai_stop(const char *reason, bool has_tool_calls) {
    if (reason == NULL) return has_tool_calls ? "toolUse" : "stop";
    if (strcmp(reason, "tool_calls") == 0 || strcmp(reason, "function_call") == 0) return "toolUse";
    if (strcmp(reason, "length") == 0) return "length";
    if (strcmp(reason, "content_filter") == 0) return "stop";
    return has_tool_calls ? "toolUse" : "stop";
}

static const char *map_anthropic_stop(const char *reason) {
    if (reason == NULL) return "stop";
    if (strcmp(reason, "tool_use") == 0) return "toolUse";
    if (strcmp(reason, "max_tokens") == 0) return "length";
    return "stop";
}

typedef struct openai_stream {
    const pi_ai_model_t *model;
    const pi_ai_request_t *request;
    pi_ai_response_t *response;
    int text_index;
    int thinking_index;
    int *tool_indices;
    size_t tool_count;
    size_t tool_cap;
    char *finish_reason;
    bool saw_tool_call;
    bool done;
} openai_stream_t;

static int find_or_add_tool_block(openai_stream_t *st, int64_t tool_index) {
    if (tool_index < 0) tool_index = (int64_t)st->tool_count;
    if ((size_t)tool_index >= st->tool_cap) {
        size_t cap = st->tool_cap == 0 ? 8 : st->tool_cap;
        while (cap <= (size_t)tool_index) cap *= 2;
        st->tool_indices = pi_realloc(st->tool_indices, cap * sizeof(int));
        for (size_t i = st->tool_cap; i < cap; ++i) st->tool_indices[i] = -1;
        st->tool_cap = cap;
    }
    if (st->tool_indices[tool_index] >= 0) return st->tool_indices[tool_index];
    int content_index = (int)st->response->content->u.array.count;
    pi_json *block = pi_json_new_object();
    pi_json_object_set_cstr(block, "type", "toolCall");
    pi_json_object_set_cstr(block, "id", "");
    pi_json_object_set_cstr(block, "name", "");
    pi_json_object_set(block, "arguments", pi_json_new_object());
    pi_json_array_push(st->response->content, block);
    st->tool_indices[tool_index] = content_index;
    st->tool_count++;
    st->saw_tool_call = true;
    return content_index;
}

static void openai_process_message(openai_stream_t *st, const pi_json *message, bool streaming) {
    if (message == NULL || message->type != PI_JSON_OBJECT) return;
    pi_json *content = pi_json_object_get(message, "content");
    if (content != NULL) {
        if (content->type == PI_JSON_STRING && content->u.string.len > 0) {
            if (st->text_index < 0) {
                int idx = (int)st->response->content->u.array.count;
                pi_json *block = pi_json_new_object();
                pi_json_object_set_cstr(block, "type", "text");
                pi_json_object_set_cstr(block, "text", "");
                pi_json_array_push(st->response->content, block);
                st->text_index = idx;
                emit_simple_event(st->request, "text_start", idx, NULL, NULL);
            }
            pi_json *block = pi_json_array_get(st->response->content, (size_t)st->text_index);
            block_append_field(block, "text", content->u.string.ptr);
            if (streaming) emit_simple_event(st->request, "text_delta", st->text_index, "delta", content->u.string.ptr);
        } else if (content->type == PI_JSON_ARRAY) {
            for (size_t i = 0; i < content->u.array.count; ++i) {
                const pi_json *part = content->u.array.items[i];
                if (part == NULL || part->type != PI_JSON_OBJECT) continue;
                const char *t = jstr(part, "text");
                if (t != NULL) {
                    if (st->text_index < 0) {
                        int idx = (int)st->response->content->u.array.count;
                        pi_json *block = pi_json_new_object();
                        pi_json_object_set_cstr(block, "type", "text");
                        pi_json_object_set_cstr(block, "text", "");
                        pi_json_array_push(st->response->content, block);
                        st->text_index = idx;
                        emit_simple_event(st->request, "text_start", idx, NULL, NULL);
                    }
                    pi_json *block = pi_json_array_get(st->response->content, (size_t)st->text_index);
                    block_append_field(block, "text", t);
                    if (streaming) emit_simple_event(st->request, "text_delta", st->text_index, "delta", t);
                }
            }
        }
    }
    const char *reasoning = jstr(message, "reasoning_content");
    if (reasoning == NULL) reasoning = jstr(message, "reasoning");
    if (reasoning != NULL && reasoning[0] != '\0') {
        if (st->thinking_index < 0) {
            int idx = (int)st->response->content->u.array.count;
            pi_json *block = pi_json_new_object();
            pi_json_object_set_cstr(block, "type", "thinking");
            pi_json_object_set_cstr(block, "thinking", "");
            pi_json_array_push(st->response->content, block);
            st->thinking_index = idx;
            emit_simple_event(st->request, "thinking_start", idx, NULL, NULL);
        }
        pi_json *block = pi_json_array_get(st->response->content, (size_t)st->thinking_index);
        block_append_field(block, "thinking", reasoning);
        if (streaming) emit_simple_event(st->request, "thinking_delta", st->thinking_index, "delta", reasoning);
    }
    pi_json *tool_calls = pi_json_object_get(message, "tool_calls");
    if (tool_calls != NULL && tool_calls->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < tool_calls->u.array.count; ++i) {
            const pi_json *tc = tool_calls->u.array.items[i];
            if (tc == NULL || tc->type != PI_JSON_OBJECT) continue;
            int64_t index = pi_json_value_int(tc, "index", (long long)i);
            int before_count = (int)st->response->content->u.array.count;
            int content_index = find_or_add_tool_block(st, index);
            pi_json *block = pi_json_array_get(st->response->content, (size_t)content_index);
            bool fresh = content_index >= before_count;
            const char *id = jstr(tc, "id");
            if (id != NULL && id[0] != '\0') pi_json_object_set_cstr(block, "id", id);
            const pi_json *fn = pi_json_object_get(tc, "function");
            const char *name = fn != NULL ? jstr(fn, "name") : NULL;
            if (name != NULL && name[0] != '\0') pi_json_object_set_cstr(block, "name", name);
            if (fresh) {
                pi_json *start_event = pi_json_new_object();
                pi_json_object_set_cstr(start_event, "type", "toolcall_start");
                pi_json_object_set_int(start_event, "contentIndex", content_index);
                pi_json_object_set_cstr(start_event, "id", pi_json_value_string(block, "id", ""));
                pi_json_object_set_cstr(start_event, "toolName", pi_json_value_string(block, "name", ""));
                if (st->request->on_event != NULL) st->request->on_event("toolcall_start", start_event, st->request->user_data);
                pi_json_free(start_event);
            }
            if (fn != NULL) {
                const char *args = jstr(fn, "arguments");
                if (args != NULL && args[0] != '\0') {
                    block_append_field(block, "_arguments", args);
                    if (st->request->on_event != NULL) {
                        pi_json *ev = pi_json_new_object();
                        pi_json_object_set_cstr(ev, "type", "toolcall_delta");
                        pi_json_object_set_int(ev, "contentIndex", content_index);
                        pi_json_object_set_cstr(ev, "delta", args);
                        st->request->on_event("toolcall_delta", ev, st->request->user_data);
                        pi_json_free(ev);
                    }
                }
            }
        }
    }
}

static void openai_apply_usage(openai_stream_t *st, const pi_json *usage) {
    if (usage == NULL || usage->type != PI_JSON_OBJECT) return;
    long long prompt = pi_json_value_int(usage, "prompt_tokens", 0);
    long long completion = pi_json_value_int(usage, "completion_tokens", 0);
    long long total = pi_json_value_int(usage, "total_tokens", 0);
    if (prompt > 0) st->response->usage.input = prompt;
    if (completion > 0) st->response->usage.output = completion;
    if (total > 0) st->response->usage.total_tokens = total;
    pi_json *prompt_details = pi_json_object_get(usage, "prompt_tokens_details");
    if (prompt_details != NULL) {
        long long cached = pi_json_value_int(prompt_details, "cached_tokens", 0);
        if (cached > 0) st->response->usage.cache_read = cached;
    }
    pi_json *completion_details = pi_json_object_get(usage, "completion_tokens_details");
    if (completion_details != NULL) {
        long long reasoning = pi_json_value_int(completion_details, "reasoning_tokens", 0);
        if (reasoning > 0) st->response->usage.reasoning = reasoning;
    }
}

static void openai_finalize(openai_stream_t *st) {
    for (size_t i = 0; i < st->response->content->u.array.count; ++i) {
        pi_json *block = st->response->content->u.array.items[i];
        const char *type = jstr(block, "type");
        if (type == NULL) continue;
        if (strcmp(type, "toolCall") == 0) {
            const char *args_text = pi_json_value_string(block, "_arguments", "");
            if (args_text[0] == '\0') args_text = "{}";
            char *error = NULL;
            pi_json *parsed = pi_json_parse(args_text, strlen(args_text), &error);
            if (parsed != NULL && parsed->type == PI_JSON_OBJECT) {
                pi_json_object_set(block, "arguments", parsed);
            } else {
                if (parsed != NULL) pi_json_free(parsed);
                pi_json_object_set(block, "arguments", pi_json_new_object());
                char *msg = pi_asprintf("Invalid tool arguments: %s", args_text);
                pi_json_object_set_cstr(block, "argumentsError", msg);
                free(msg);
            }
            free(error);
            pi_json_object_remove(block, "_arguments");
            if (st->request->on_event != NULL) {
                pi_json *ev = pi_json_new_object();
                pi_json_object_set_cstr(ev, "type", "toolcall_end");
                pi_json_object_set_int(ev, "contentIndex", (long long)i);
                pi_json_object_set(ev, "toolCall", pi_json_copy(block));
                st->request->on_event("toolcall_end", ev, st->request->user_data);
                pi_json_free(ev);
            }
        } else if (strcmp(type, "text") == 0) {
            emit_simple_event(st->request, "text_end", (int)i, "content", pi_json_value_string(block, "text", ""));
        } else if (strcmp(type, "thinking") == 0) {
            emit_simple_event(st->request, "thinking_end", (int)i, "content", pi_json_value_string(block, "thinking", ""));
        }
    }
    if (st->finish_reason != NULL) {
        free(st->response->raw_stop_reason);
        st->response->raw_stop_reason = pi_strdup(st->finish_reason);
    }
    free(st->response->stop_reason);
    st->response->stop_reason = pi_strdup(map_openai_stop(st->finish_reason, st->saw_tool_call));
    pi_ai_usage_calculate_cost(st->model, &st->response->usage);
}


static void openai_parse_output_items(openai_stream_t *st, const pi_json *output) {
    if (output == NULL || output->type != PI_JSON_ARRAY) return;
    for (size_t i = 0; i < output->u.array.count; ++i) {
        const pi_json *item = output->u.array.items[i];
        if (item == NULL || item->type != PI_JSON_OBJECT) continue;
        const char *item_type = jstr(item, "type");
        if (item_type == NULL) continue;
        if (strcmp(item_type, "message") == 0) {
            pi_json *content = pi_json_object_get(item, "content");
            if (content != NULL && content->type == PI_JSON_ARRAY) {
                for (size_t j = 0; j < content->u.array.count; ++j) {
                    const pi_json *part = content->u.array.items[j];
                    if (part == NULL || part->type != PI_JSON_OBJECT) continue;
                    const char *ptype = jstr(part, "type");
                    const char *text = jstr(part, "text");
                    if (text == NULL && ptype != NULL && strcmp(ptype, "refusal") == 0) text = jstr(part, "refusal");
                    if (text != NULL) {
                        pi_json *block = pi_json_new_object();
                        pi_json_object_set_cstr(block, "type", "text");
                        msg_set_text(block, "text", text);
                        pi_json_array_push(st->response->content, block);
                    }
                }
            }
        } else if (strcmp(item_type, "function_call") == 0) {
            pi_json *block = pi_json_new_object();
            pi_json_object_set_cstr(block, "type", "toolCall");
            const char *cid = jstr(item, "call_id");
            if (cid == NULL) cid = jstr(item, "id");
            pi_json_object_set_cstr(block, "id", cid != NULL ? cid : "call");
            pi_json_object_set_cstr(block, "name", pi_json_value_string(item, "name", ""));
            const char *args_text = pi_json_value_string(item, "arguments", "{}");
            char *perr = NULL;
            pi_json *parsed_args = pi_json_parse(args_text, strlen(args_text), &perr);
            free(perr);
            if (parsed_args != NULL && parsed_args->type == PI_JSON_OBJECT) pi_json_object_set(block, "arguments", parsed_args);
            else { if (parsed_args) pi_json_free(parsed_args); pi_json_object_set(block, "arguments", pi_json_new_object()); }
            pi_json_array_push(st->response->content, block);
            st->saw_tool_call = true;
        } else if (strcmp(item_type, "reasoning") == 0) {
            pi_json *summary = pi_json_object_get(item, "summary");
            if (summary != NULL && summary->type == PI_JSON_ARRAY) {
                pi_buf_t text;
                pi_buf_init(&text);
                for (size_t j = 0; j < summary->u.array.count; ++j) {
                    const pi_json *part = summary->u.array.items[j];
                    const char *t = jstr(part, "text");
                    if (t != NULL) pi_buf_append(&text, t);
                }
                if (text.len > 0) {
                    pi_json *block = pi_json_new_object();
                    pi_json_object_set_cstr(block, "type", "thinking");
                    pi_json_object_set_cstr(block, "thinking", pi_buf_cstr(&text));
                    pi_json_array_push(st->response->content, block);
                }
                pi_buf_free(&text);
            }
        }
    }
}

static int openai_handle_json_event(openai_stream_t *st, const pi_json *data) {
    if (data == NULL || data->type != PI_JSON_OBJECT) return 0;
    pi_json *error = pi_json_object_get(data, "error");
    if (error != NULL && error->type != PI_JSON_NULL) {
        const char *msg = jstr(error, "message");
        free(st->response->error_message);
        st->response->error_message = pi_strdup(msg != NULL ? msg : "Provider error");
        free(st->response->stop_reason);
        st->response->stop_reason = pi_strdup("error");
        return -1;
    }
    const char *id = jstr(data, "id");
    if (id != NULL && id[0] != '\0') {
        free(st->response->response_id);
        st->response->response_id = pi_strdup(id);
    }
    const char *model_name = jstr(data, "model");
    if (model_name != NULL && model_name[0] != '\0') {
        free(st->response->response_model);
        st->response->response_model = pi_strdup(model_name);
    }
    openai_apply_usage(st, pi_json_object_get(data, "usage"));
    pi_json *root_output = pi_json_object_get(data, "output");
    if (root_output != NULL && root_output->type == PI_JSON_ARRAY && st->response->content->u.array.count == 0) {
        pi_json *usage_obj = pi_json_object_get(data, "usage");
        if (usage_obj != NULL && usage_obj->type == PI_JSON_OBJECT) {
            long long input = pi_json_value_int(usage_obj, "input_tokens", 0);
            long long output = pi_json_value_int(usage_obj, "output_tokens", 0);
            long long total = pi_json_value_int(usage_obj, "total_tokens", 0);
            if (input > 0) st->response->usage.input = input;
            if (output > 0) st->response->usage.output = output;
            if (total > 0) st->response->usage.total_tokens = total;
            pi_json *details = pi_json_object_get(usage_obj, "input_tokens_details");
            if (details != NULL) {
                long long cached = pi_json_value_int(details, "cached_tokens", 0);
                if (cached > 0) st->response->usage.cache_read = cached;
            }
            pi_json *out_details = pi_json_object_get(usage_obj, "output_tokens_details");
            if (out_details != NULL) {
                long long reasoning = pi_json_value_int(out_details, "reasoning_tokens", 0);
                if (reasoning > 0) st->response->usage.reasoning = reasoning;
            }
        }
        openai_parse_output_items(st, root_output);
        const char *status = jstr(data, "status");
        if (status != NULL && strcmp(status, "incomplete") == 0) {
            free(st->finish_reason);
            st->finish_reason = pi_strdup("length");
        }
    }
    pi_json *choices = pi_json_object_get(data, "choices");
    if (choices != NULL && choices->type == PI_JSON_ARRAY && choices->u.array.count > 0) {
        const pi_json *choice = choices->u.array.items[0];
        const char *finish = jstr(choice, "finish_reason");
        if (finish != NULL && finish[0] != '\0') {
            free(st->finish_reason);
            st->finish_reason = pi_strdup(finish);
        }
        pi_json *delta = pi_json_object_get(choice, "delta");
        if (delta != NULL) openai_process_message(st, delta, true);
        pi_json *message = pi_json_object_get(choice, "message");
        if (message != NULL) {
            const pi_json *role = pi_json_object_get(message, "role");
            (void)role;
            openai_process_message(st, message, false);
        }
    }
    pi_json *type = pi_json_object_get(data, "type");
    if (type != NULL && type->type == PI_JSON_STRING) {
        const char *t = type->u.string.ptr;
        if (strcmp(t, "response.output_text.delta") == 0) {
            const char *delta = jstr(data, "delta");
            if (delta != NULL) {
                if (st->text_index < 0) {
                    int idx = (int)st->response->content->u.array.count;
                    pi_json *block = pi_json_new_object();
                    pi_json_object_set_cstr(block, "type", "text");
                    pi_json_object_set_cstr(block, "text", "");
                    pi_json_array_push(st->response->content, block);
                    st->text_index = idx;
                    emit_simple_event(st->request, "text_start", idx, NULL, NULL);
                }
                pi_json *block = pi_json_array_get(st->response->content, (size_t)st->text_index);
                block_append_field(block, "text", delta);
                emit_simple_event(st->request, "text_delta", st->text_index, "delta", delta);
            }
        } else if (strcmp(t, "response.reasoning_summary_text.delta") == 0 || strcmp(t, "response.reasoning.delta") == 0) {
            const char *delta = jstr(data, "delta");
            if (delta != NULL) {
                if (st->thinking_index < 0) {
                    int idx = (int)st->response->content->u.array.count;
                    pi_json *block = pi_json_new_object();
                    pi_json_object_set_cstr(block, "type", "thinking");
                    pi_json_object_set_cstr(block, "thinking", "");
                    pi_json_array_push(st->response->content, block);
                    st->thinking_index = idx;
                    emit_simple_event(st->request, "thinking_start", idx, NULL, NULL);
                }
                pi_json *block = pi_json_array_get(st->response->content, (size_t)st->thinking_index);
                block_append_field(block, "thinking", delta);
                emit_simple_event(st->request, "thinking_delta", st->thinking_index, "delta", delta);
            }
        } else if (strcmp(t, "response.output_item.added") == 0) {
            pi_json *item = pi_json_object_get(data, "item");
            if (item != NULL && item->type == PI_JSON_OBJECT) {
                const char *item_type = jstr(item, "type");
                if (item_type != NULL && strcmp(item_type, "function_call") == 0) {
                    const char *call_id = jstr(item, "call_id");
                    const char *name = jstr(item, "name");
                    const char *args = jstr(item, "arguments");
                    if (call_id != NULL || name != NULL) {
                        int idx = (int)st->response->content->u.array.count;
                        pi_json *block = pi_json_new_object();
                        pi_json_object_set_cstr(block, "type", "toolCall");
                        pi_json_object_set_cstr(block, "id", call_id != NULL ? call_id : "");
                        pi_json_object_set_cstr(block, "name", name != NULL ? name : "");
                        pi_json_object_set_cstr(block, "_arguments", args != NULL ? args : "");
                        pi_json_array_push(st->response->content, block);
                        st->saw_tool_call = true;
                        pi_json *ev = pi_json_new_object();
                        pi_json_object_set_cstr(ev, "type", "toolcall_start");
                        pi_json_object_set_int(ev, "contentIndex", idx);
                        pi_json_object_set_cstr(ev, "id", call_id != NULL ? call_id : "");
                        pi_json_object_set_cstr(ev, "toolName", name != NULL ? name : "");
                        if (st->request->on_event != NULL) st->request->on_event("toolcall_start", ev, st->request->user_data);
                        pi_json_free(ev);
                    }
                }
            }
        } else if (strcmp(t, "response.function_call_arguments.delta") == 0) {
            const char *delta = jstr(data, "delta");
            if (delta != NULL && st->response->content->u.array.count > 0) {
                pi_json *block = st->response->content->u.array.items[st->response->content->u.array.count - 1];
                const char *btype = jstr(block, "type");
                if (btype != NULL && strcmp(btype, "toolCall") == 0) {
                    block_append_field(block, "_arguments", delta);
                }
            }
        } else if (strcmp(t, "response.completed") == 0) {
            pi_json *resp_obj = pi_json_object_get(data, "response");
            if (resp_obj != NULL) {
                const char *rid = jstr(resp_obj, "id");
                if (rid != NULL) {
                    free(st->response->response_id);
                    st->response->response_id = pi_strdup(rid);
                }
                const char *rmodel = jstr(resp_obj, "model");
                if (rmodel != NULL) {
                    free(st->response->response_model);
                    st->response->response_model = pi_strdup(rmodel);
                }
                pi_json *usage = pi_json_object_get(resp_obj, "usage");
                if (usage != NULL) {
                    long long input = pi_json_value_int(usage, "input_tokens", 0);
                    long long output = pi_json_value_int(usage, "output_tokens", 0);
                    long long total = pi_json_value_int(usage, "total_tokens", 0);
                    if (input > 0) st->response->usage.input = input;
                    if (output > 0) st->response->usage.output = output;
                    if (total > 0) st->response->usage.total_tokens = total;
                }
                pi_json *output = pi_json_object_get(resp_obj, "output");
                if (output != NULL && st->response->content->u.array.count == 0) {
                    pi_json *usage_obj = pi_json_object_get(resp_obj, "usage");
                    if (usage_obj != NULL && usage_obj->type == PI_JSON_OBJECT) {
                        long long input = pi_json_value_int(usage_obj, "input_tokens", 0);
                        long long output_count = pi_json_value_int(usage_obj, "output_tokens", 0);
                        long long total = pi_json_value_int(usage_obj, "total_tokens", 0);
                        if (input > 0) st->response->usage.input = input;
                        if (output_count > 0) st->response->usage.output = output_count;
                        if (total > 0) st->response->usage.total_tokens = total;
                    }
                    openai_parse_output_items(st, output);
                }
            }
            st->done = true;
        } else if (strcmp(t, "response.failed") == 0 || strcmp(t, "error") == 0) {
            pi_json *error_obj = pi_json_object_get(data, "error");
            if (error_obj == NULL) {
                pi_json *resp_obj = pi_json_object_get(data, "response");
                if (resp_obj != NULL) error_obj = pi_json_object_get(resp_obj, "error");
            }
            const char *msg = error_obj != NULL ? jstr(error_obj, "message") : "Provider error";
            free(st->response->error_message);
            st->response->error_message = pi_strdup(msg != NULL ? msg : "Provider error");
            free(st->response->stop_reason);
            st->response->stop_reason = pi_strdup("error");
            return -1;
        }
    }
    return 0;
}

typedef struct anthropic_stream {
    const pi_ai_model_t *model;
    const pi_ai_request_t *request;
    pi_ai_response_t *response;
    char *stop_reason;
    bool streaming;
} anthropic_stream_t;

static int anthropic_handle_json(anthropic_stream_t *st, const char *event_name, const pi_json *data) {
    if (data == NULL || data->type != PI_JSON_OBJECT) return 0;
    const char *type = jstr(data, "type");
    if (type == NULL) type = event_name;
    if (type == NULL) return 0;
    if (strcmp(type, "error") == 0) {
        pi_json *error_obj = pi_json_object_get(data, "error");
        const char *msg = error_obj != NULL ? jstr(error_obj, "message") : jstr(data, "message");
        free(st->response->error_message);
        st->response->error_message = pi_strdup(msg != NULL ? msg : "Provider error");
        free(st->response->stop_reason);
        st->response->stop_reason = pi_strdup("error");
        return -1;
    }
    if (strcmp(type, "message_start") == 0) {
        pi_json *message = pi_json_object_get(data, "message");
        if (message != NULL) {
            const char *id = jstr(message, "id");
            if (id != NULL) {
                free(st->response->response_id);
                st->response->response_id = pi_strdup(id);
            }
            const char *model_name = jstr(message, "model");
            if (model_name != NULL) {
                free(st->response->response_model);
                st->response->response_model = pi_strdup(model_name);
            }
            pi_json *usage = pi_json_object_get(message, "usage");
            if (usage != NULL) {
                st->response->usage.input = pi_json_value_int(usage, "input_tokens", 0);
                st->response->usage.cache_read = pi_json_value_int(usage, "cache_read_input_tokens", 0);
                st->response->usage.cache_write = pi_json_value_int(usage, "cache_creation_input_tokens", 0);
            }
        }
    } else if (strcmp(type, "content_block_start") == 0) {
        int index = (int)pi_json_value_int(data, "index", 0);
        pi_json *content_block = pi_json_object_get(data, "content_block");
        if (content_block == NULL) return 0;
        const char *btype = jstr(content_block, "type");
        if (btype == NULL) return 0;
        while ((int)st->response->content->u.array.count <= index) {
            pi_json_array_push(st->response->content, pi_json_new_object());
        }
        pi_json *block = st->response->content->u.array.items[index];
        pi_json_free(block);
        block = pi_json_new_object();
        st->response->content->u.array.items[index] = block;
        if (strcmp(btype, "text") == 0) {
            pi_json_object_set_cstr(block, "type", "text");
            pi_json_object_set_cstr(block, "text", "");
            emit_simple_event(st->request, "text_start", index, NULL, NULL);
        } else if (strcmp(btype, "thinking") == 0) {
            pi_json_object_set_cstr(block, "type", "thinking");
            pi_json_object_set_cstr(block, "thinking", "");
            emit_simple_event(st->request, "thinking_start", index, NULL, NULL);
        } else if (strcmp(btype, "tool_use") == 0) {
            pi_json_object_set_cstr(block, "type", "toolCall");
            pi_json_object_set_cstr(block, "id", pi_json_value_string(content_block, "id", ""));
            pi_json_object_set_cstr(block, "name", pi_json_value_string(content_block, "name", ""));
            pi_json_object_set_cstr(block, "_arguments", "");
            pi_json_object_set(block, "arguments", pi_json_new_object());
            if (st->request->on_event != NULL) {
                pi_json *ev = pi_json_new_object();
                pi_json_object_set_cstr(ev, "type", "toolcall_start");
                pi_json_object_set_int(ev, "contentIndex", index);
                pi_json_object_set_cstr(ev, "id", pi_json_value_string(block, "id", ""));
                pi_json_object_set_cstr(ev, "toolName", pi_json_value_string(block, "name", ""));
                st->request->on_event("toolcall_start", ev, st->request->user_data);
                pi_json_free(ev);
            }
        } else {
            pi_json_object_set_cstr(block, "type", btype);
        }
    } else if (strcmp(type, "content_block_delta") == 0) {
        int index = (int)pi_json_value_int(data, "index", 0);
        if (index < 0 || (size_t)index >= st->response->content->u.array.count) return 0;
        pi_json *block = st->response->content->u.array.items[index];
        pi_json *delta = pi_json_object_get(data, "delta");
        if (delta == NULL) return 0;
        const char *dtype = jstr(delta, "type");
        if (dtype == NULL) return 0;
        if (strcmp(dtype, "text_delta") == 0) {
            const char *text = jstr(delta, "text");
            if (text != NULL) {
                block_append_field(block, "text", text);
                emit_simple_event(st->request, "text_delta", index, "delta", text);
            }
        } else if (strcmp(dtype, "thinking_delta") == 0) {
            const char *text = jstr(delta, "thinking");
            if (text != NULL) {
                block_append_field(block, "thinking", text);
                emit_simple_event(st->request, "thinking_delta", index, "delta", text);
            }
        } else if (strcmp(dtype, "signature_delta") == 0) {
            const char *sig = jstr(delta, "signature");
            if (sig != NULL) block_append_field(block, "thinkingSignature", sig);
        } else if (strcmp(dtype, "input_json_delta") == 0) {
            const char *partial = jstr(delta, "partial_json");
            if (partial != NULL) {
                block_append_field(block, "_arguments", partial);
                if (st->request->on_event != NULL) {
                    pi_json *ev = pi_json_new_object();
                    pi_json_object_set_cstr(ev, "type", "toolcall_delta");
                    pi_json_object_set_int(ev, "contentIndex", index);
                    pi_json_object_set_cstr(ev, "delta", partial);
                    st->request->on_event("toolcall_delta", ev, st->request->user_data);
                    pi_json_free(ev);
                }
            }
        }
    } else if (strcmp(type, "content_block_stop") == 0) {
        int index = (int)pi_json_value_int(data, "index", 0);
        if (index < 0 || (size_t)index >= st->response->content->u.array.count) return 0;
        pi_json *block = st->response->content->u.array.items[index];
        const char *btype = jstr(block, "type");
        if (btype == NULL) return 0;
        if (strcmp(btype, "toolCall") == 0) {
            const char *args_text = pi_json_value_string(block, "_arguments", "");
            if (args_text[0] == '\0') args_text = "{}";
            char *error = NULL;
            pi_json *parsed = pi_json_parse(args_text, strlen(args_text), &error);
            free(error);
            if (parsed != NULL && parsed->type == PI_JSON_OBJECT) {
                pi_json_object_set(block, "arguments", parsed);
            } else {
                if (parsed != NULL) pi_json_free(parsed);
                pi_json_object_set(block, "arguments", pi_json_new_object());
            }
            pi_json_object_remove(block, "_arguments");
            if (st->request->on_event != NULL) {
                pi_json *ev = pi_json_new_object();
                pi_json_object_set_cstr(ev, "type", "toolcall_end");
                pi_json_object_set_int(ev, "contentIndex", index);
                pi_json_object_set(ev, "toolCall", pi_json_copy(block));
                st->request->on_event("toolcall_end", ev, st->request->user_data);
                pi_json_free(ev);
            }
        } else if (strcmp(btype, "text") == 0) {
            emit_simple_event(st->request, "text_end", index, "content", pi_json_value_string(block, "text", ""));
        } else if (strcmp(btype, "thinking") == 0) {
            emit_simple_event(st->request, "thinking_end", index, "content", pi_json_value_string(block, "thinking", ""));
        }
    } else if (strcmp(type, "message_delta") == 0) {
        pi_json *delta = pi_json_object_get(data, "delta");
        if (delta != NULL) {
            const char *reason = jstr(delta, "stop_reason");
            if (reason != NULL) {
                free(st->stop_reason);
                st->stop_reason = pi_strdup(reason);
            }
        }
        pi_json *usage = pi_json_object_get(data, "usage");
        if (usage != NULL) {
            long long out = pi_json_value_int(usage, "output_tokens", -1);
            if (out >= 0) st->response->usage.output = out;
        }
    } else if (strcmp(type, "message_stop") == 0) {
        st->streaming = false;
    }
    return 0;
}

static void anthropic_finalize(anthropic_stream_t *st) {
    if (st->response->content->u.array.count == 0 &&
        st->response->error_message == NULL) {
        pi_json *block = pi_json_new_object();
        pi_json_object_set_cstr(block, "type", "text");
        pi_json_object_set_cstr(block, "text", "");
        pi_json_array_push(st->response->content, block);
    }
    if (st->stop_reason != NULL) {
        free(st->response->raw_stop_reason);
        st->response->raw_stop_reason = pi_strdup(st->stop_reason);
    }
    free(st->response->stop_reason);
    st->response->stop_reason = pi_strdup(map_anthropic_stop(st->stop_reason));
    pi_ai_usage_calculate_cost(st->model, &st->response->usage);
}

static int anthropic_handle_initial_json(anthropic_stream_t *st, const pi_json *data) {
    pi_json *content = pi_json_object_get(data, "content");
    if (content != NULL && content->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < content->u.array.count; ++i) {
            const pi_json *b = content->u.array.items[i];
            if (b == NULL || b->type != PI_JSON_OBJECT) continue;
            const char *type = jstr(b, "type");
            if (type == NULL) continue;
            if (strcmp(type, "text") == 0) {
                pi_json *block = pi_json_new_object();
                pi_json_object_set_cstr(block, "type", "text");
                msg_set_text(block, "text", jstr(b, "text") != NULL ? jstr(b, "text") : "");
                pi_json_array_push(st->response->content, block);
            } else if (strcmp(type, "thinking") == 0) {
                pi_json *block = pi_json_new_object();
                pi_json_object_set_cstr(block, "type", "thinking");
                msg_set_text(block, "thinking", pi_json_value_string(b, "thinking", ""));
                if (jstr(b, "signature") != NULL) msg_set_text(block, "thinkingSignature", jstr(b, "signature"));
                pi_json_array_push(st->response->content, block);
            } else if (strcmp(type, "tool_use") == 0) {
                pi_json *block = pi_json_new_object();
                pi_json_object_set_cstr(block, "type", "toolCall");
                pi_json_object_set_cstr(block, "id", pi_json_value_string(b, "id", ""));
                pi_json_object_set_cstr(block, "name", pi_json_value_string(b, "name", ""));
                pi_json *input = pi_json_object_get(b, "input");
                pi_json_object_set(block, "arguments", input != NULL ? pi_json_copy(input) : pi_json_new_object());
                pi_json_array_push(st->response->content, block);
            }
        }
    }
    const char *id = jstr(data, "id");
    if (id != NULL) {
        free(st->response->response_id);
        st->response->response_id = pi_strdup(id);
    }
    const char *model_name = jstr(data, "model");
    if (model_name != NULL) {
        free(st->response->response_model);
        st->response->response_model = pi_strdup(model_name);
    }
    const char *reason = jstr(data, "stop_reason");
    if (reason != NULL) {
        free(st->stop_reason);
        st->stop_reason = pi_strdup(reason);
    }
    pi_json *usage = pi_json_object_get(data, "usage");
    if (usage != NULL) {
        st->response->usage.input = pi_json_value_int(usage, "input_tokens", 0);
        st->response->usage.output = pi_json_value_int(usage, "output_tokens", 0);
        st->response->usage.cache_read = pi_json_value_int(usage, "cache_read_input_tokens", 0);
        st->response->usage.cache_write = pi_json_value_int(usage, "cache_creation_input_tokens", 0);
    }
    pi_json *error = pi_json_object_get(data, "error");
    if (error != NULL && error->type == PI_JSON_OBJECT) {
        const char *msg = jstr(error, "message");
        free(st->response->error_message);
        st->response->error_message = pi_strdup(msg != NULL ? msg : "Provider error");
        free(st->response->stop_reason);
        st->response->stop_reason = pi_strdup("error");
        return -1;
    }
    return 0;
}

typedef struct google_stream {
    const pi_ai_model_t *model;
    const pi_ai_request_t *request;
    pi_ai_response_t *response;
    char *finish_reason;
    int text_index;
    int thinking_index;
    int tool_count;
} google_stream_t;

static int google_handle_json(google_stream_t *st, const pi_json *data) {
    if (data == NULL || data->type != PI_JSON_OBJECT) return 0;
    pi_json *error = pi_json_object_get(data, "error");
    if (error != NULL && error->type == PI_JSON_OBJECT) {
        const char *msg = jstr(error, "message");
        free(st->response->error_message);
        st->response->error_message = pi_strdup(msg != NULL ? msg : "Provider error");
        free(st->response->stop_reason);
        st->response->stop_reason = pi_strdup("error");
        return -1;
    }
    pi_json *usage = pi_json_object_get(data, "usageMetadata");
    if (usage != NULL) {
        long long prompt = pi_json_value_int(usage, "promptTokenCount", 0);
        long long candidates = pi_json_value_int(usage, "candidatesTokenCount", 0);
        long long total = pi_json_value_int(usage, "totalTokenCount", 0);
        long long cached = pi_json_value_int(usage, "cachedContentTokenCount", 0);
        long long thoughts = pi_json_value_int(usage, "thoughtsTokenCount", 0);
        if (prompt > 0) st->response->usage.input = prompt;
        if (candidates > 0) st->response->usage.output = candidates;
        if (total > 0) st->response->usage.total_tokens = total;
        if (cached > 0) st->response->usage.cache_read = cached;
        if (thoughts > 0) st->response->usage.reasoning = thoughts;
    }
    pi_json *candidates = pi_json_object_get(data, "candidates");
    if (candidates == NULL || candidates->type != PI_JSON_ARRAY || candidates->u.array.count == 0) return 0;
    const pi_json *candidate = candidates->u.array.items[0];
    const char *finish = jstr(candidate, "finishReason");
    if (finish != NULL) {
        free(st->finish_reason);
        st->finish_reason = pi_strdup(finish);
    }
    pi_json *content = pi_json_object_get(candidate, "content");
    if (content == NULL) return 0;
    pi_json *parts = pi_json_object_get(content, "parts");
    if (parts == NULL || parts->type != PI_JSON_ARRAY) return 0;
    for (size_t i = 0; i < parts->u.array.count; ++i) {
        const pi_json *part = parts->u.array.items[i];
        if (part == NULL || part->type != PI_JSON_OBJECT) continue;
        const char *text = jstr(part, "text");
        if (text != NULL) {
            bool thought = pi_json_value_bool(part, "thought", 0);
            int *index_ptr = thought ? &st->thinking_index : &st->text_index;
            const char *type = thought ? "thinking" : "text";
            if (*index_ptr < 0) {
                int idx = (int)st->response->content->u.array.count;
                pi_json *block = pi_json_new_object();
                pi_json_object_set_cstr(block, "type", type);
                pi_json_object_set_cstr(block, thought ? "thinking" : "text", "");
                pi_json_array_push(st->response->content, block);
                *index_ptr = idx;
                emit_simple_event(st->request, thought ? "thinking_start" : "text_start", idx, NULL, NULL);
            }
            pi_json *block = pi_json_array_get(st->response->content, (size_t)*index_ptr);
            block_append_field(block, thought ? "thinking" : "text", text);
            emit_simple_event(st->request, thought ? "thinking_delta" : "text_delta", *index_ptr, "delta", text);
        }
        pi_json *fc = pi_json_object_get(part, "functionCall");
        if (fc != NULL && fc->type == PI_JSON_OBJECT) {
            int idx = (int)st->response->content->u.array.count;
            pi_json *block = pi_json_new_object();
            pi_json_object_set_cstr(block, "type", "toolCall");
            char idbuf[32];
            snprintf(idbuf, sizeof(idbuf), "call_%d", ++st->tool_count);
            pi_json_object_set_cstr(block, "id", jstr(fc, "id") != NULL ? jstr(fc, "id") : idbuf);
            pi_json_object_set_cstr(block, "name", pi_json_value_string(fc, "name", ""));
            pi_json *args = pi_json_object_get(fc, "args");
            pi_json_object_set(block, "arguments", args != NULL ? pi_json_copy(args) : pi_json_new_object());
            pi_json_array_push(st->response->content, block);
            pi_json *ev = pi_json_new_object();
            pi_json_object_set_cstr(ev, "type", "toolcall_start");
            pi_json_object_set_int(ev, "contentIndex", idx);
            pi_json_object_set_cstr(ev, "id", pi_json_value_string(block, "id", ""));
            pi_json_object_set_cstr(ev, "toolName", pi_json_value_string(block, "name", ""));
            if (st->request->on_event != NULL) st->request->on_event("toolcall_start", ev, st->request->user_data);
            pi_json_free(ev);
            pi_json *ev2 = pi_json_new_object();
            pi_json_object_set_cstr(ev2, "type", "toolcall_end");
            pi_json_object_set_int(ev2, "contentIndex", idx);
            pi_json_object_set(ev2, "toolCall", pi_json_copy(block));
            if (st->request->on_event != NULL) st->request->on_event("toolcall_end", ev2, st->request->user_data);
            pi_json_free(ev2);
        }
    }
    return 0;
}

static void google_finalize(google_stream_t *st) {
    bool has_tool = false;
    for (size_t i = 0; i < st->response->content->u.array.count; ++i) {
        const char *t = jstr(st->response->content->u.array.items[i], "type");
        if (t != NULL && strcmp(t, "toolCall") == 0) has_tool = true;
        if (t != NULL && strcmp(t, "text") == 0) {
            emit_simple_event(st->request, "text_end", (int)i, "content",
                              pi_json_value_string(st->response->content->u.array.items[i], "text", ""));
        }
        if (t != NULL && strcmp(t, "thinking") == 0) {
            emit_simple_event(st->request, "thinking_end", (int)i, "content",
                              pi_json_value_string(st->response->content->u.array.items[i], "thinking", ""));
        }
    }
    if (st->finish_reason != NULL) {
        free(st->response->raw_stop_reason);
        st->response->raw_stop_reason = pi_strdup(st->finish_reason);
    }
    free(st->response->stop_reason);
    if (has_tool) st->response->stop_reason = pi_strdup("toolUse");
    else if (st->finish_reason != NULL && strcmp(st->finish_reason, "MAX_TOKENS") == 0) st->response->stop_reason = pi_strdup("length");
    else st->response->stop_reason = pi_strdup("stop");
    pi_ai_usage_calculate_cost(st->model, &st->response->usage);
}

typedef struct sse_parser {
    pi_buf_t line;
    pi_buf_t data;
    pi_buf_t event;
    const char *provider;
    void *state;
    int (*on_event)(void *state, const char *event_name, const char *data);
    int failed;
} sse_parser_t;

static void sse_dispatch(sse_parser_t *parser) {
    if (parser->data.len == 0 && parser->event.len == 0) return;
    char *event_name = pi_strdup(pi_buf_cstr(&parser->event));
    char *data = pi_strdup(pi_buf_cstr(&parser->data));
    pi_buf_reset(&parser->data);
    pi_buf_reset(&parser->event);
    if (data[0] != '\0') {
        if (parser->on_event != NULL) {
            int rc = parser->on_event(parser->state, event_name[0] != '\0' ? event_name : NULL, data);
            if (rc < 0) parser->failed = 1;
        }
    }
    free(event_name);
    free(data);
}

static void sse_feed(sse_parser_t *parser, const char *chunk, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        char c = chunk[i];
        if (c == '\r') continue;
        if (c == '\n') {
            const char *line = pi_buf_cstr(&parser->line);
            if (parser->line.len == 0) {
                sse_dispatch(parser);
            } else if (pi_str_startswith(line, "data:")) {
                const char *payload = line + 5;
                if (*payload == ' ') payload++;
                if (parser->data.len > 0) pi_buf_append_char(&parser->data, '\n');
                pi_buf_append(&parser->data, payload);
            } else if (pi_str_startswith(line, "event:")) {
                const char *name = line + 6;
                if (*name == ' ') name++;
                pi_buf_reset(&parser->event);
                pi_buf_append(&parser->event, name);
            }
            pi_buf_reset(&parser->line);
        } else {
            pi_buf_append_char(&parser->line, c);
        }
    }
}

typedef struct stream_capture {
    pi_buf_t body;
    sse_parser_t parser;
    bool sse;
    bool header_checked;
    const char *provider;
    void *state;
    int (*on_event)(void *state, const char *event_name, const char *data);
    int failed;
    const pi_ai_request_t *request;
} stream_capture_t;

static int stream_capture_cb(const char *data, size_t len, void *user_data) {
    stream_capture_t *capture = user_data;
    if (capture->request != NULL && capture->request->is_cancelled != NULL &&
        capture->request->is_cancelled(capture->request->user_data)) {
        capture->failed = 1;
        return 1;
    }
    pi_buf_append_n(&capture->body, data, len);
    if (!capture->header_checked) {
        if (capture->body.len >= 1) {
            const char *body = pi_buf_cstr(&capture->body);
            while (*body == ' ' || *body == '\n' || *body == '\r' || *body == '\t') body++;
            capture->sse = pi_str_startswith(body, "data:") || pi_str_startswith(body, "event:") || *body == ':';
            capture->header_checked = true;
        }
    }
    if (capture->sse) {
        sse_feed(&capture->parser, data, len);
        if (capture->parser.failed) capture->failed = 1;
    }
    return 0;
}

static int openai_sse_event(void *state, const char *event_name, const char *data) {
    openai_stream_t *st = state;
    (void)event_name;
    if (strcmp(data, "[DONE]") == 0) {
        st->done = true;
        return 0;
    }
    char *error = NULL;
    pi_json *parsed = pi_json_parse(data, strlen(data), &error);
    free(error);
    if (parsed == NULL) return 0;
    int rc = openai_handle_json_event(st, parsed);
    pi_json_free(parsed);
    return rc;
}

static int anthropic_sse_event(void *state, const char *event_name, const char *data) {
    anthropic_stream_t *st = state;
    char *error = NULL;
    pi_json *parsed = pi_json_parse(data, strlen(data), &error);
    free(error);
    if (parsed == NULL) return 0;
    const char *name = event_name;
    if (name == NULL) name = jstr(parsed, "type");
    int rc = anthropic_handle_json(st, name, parsed);
    pi_json_free(parsed);
    return rc;
}

static int google_sse_event(void *state, const char *event_name, const char *data) {
    google_stream_t *st = state;
    (void)event_name;
    char *error = NULL;
    pi_json *parsed = pi_json_parse(data, strlen(data), &error);
    free(error);
    if (parsed == NULL) return 0;
    int rc = google_handle_json(st, parsed);
    pi_json_free(parsed);
    return rc;
}

static char *trim_base_url(const char *url) {
    if (url == NULL) return NULL;
    size_t len = strlen(url);
    while (len > 0 && url[len - 1] == '/') len--;
    return pi_strndup(url, len);
}

static char *expand_base_url_env(const char *url, char **missing_env) {
    if (missing_env != NULL) *missing_env = NULL;
    pi_buf_t out;
    pi_buf_init(&out);
    size_t i = 0;
    while (url[i] != '\0') {
        if (url[i] == '{') {
            const char *end = strchr(url + i + 1, '}');
            if (end != NULL) {
                char *name = pi_strndup(url + i + 1, (size_t)(end - (url + i + 1)));
                const char *value = getenv(name);
                if (value == NULL || value[0] == '\0') {
                    if (missing_env != NULL) *missing_env = name;
                    else free(name);
                    pi_buf_free(&out);
                    return NULL;
                }
                pi_buf_append(&out, value);
                free(name);
                i = (size_t)(end - url) + 1;
                continue;
            }
        }
        pi_buf_append_char(&out, url[i]);
        i++;
    }
    return pi_buf_steal(&out);
}

static char *extract_error_message(const char *body, size_t len) {
    char *error = NULL;
    pi_json *parsed = pi_json_parse(body, len, &error);
    free(error);
    if (parsed == NULL) return NULL;
    char *message = NULL;
    pi_json *err = pi_json_object_get(parsed, "error");
    if (err != NULL) {
        if (err->type == PI_JSON_STRING) message = pi_strdup(err->u.string.ptr);
        else if (err->type == PI_JSON_OBJECT) {
            const char *msg = jstr(err, "message");
            if (msg != NULL) message = pi_strdup(msg);
        }
    } else {
        const char *msg = jstr(parsed, "message");
        if (msg != NULL) message = pi_strdup(msg);
    }
    pi_json_free(parsed);
    return message;
}

static void apply_request_headers(pi_http_headers_t *headers, const pi_ai_model_t *model,
                                  const pi_ai_request_t *request, const char *api_key,
                                  const char *api) {
    pi_http_headers_add(headers, "Content-Type", "application/json");
    pi_http_headers_add(headers, "Accept", request->stream ? "text/event-stream" : "application/json");
    if (strcmp(api, "anthropic-messages") == 0) {
        pi_http_headers_add(headers, "anthropic-version", "2023-06-01");
        if (api_key != NULL && strcmp(model->provider, "github-copilot") == 0) {
            char *auth = pi_asprintf("Bearer %s", api_key);
            pi_http_headers_add(headers, "Authorization", auth);
            free(auth);
        } else if (api_key != NULL) {
            pi_http_headers_add(headers, "x-api-key", api_key);
        }
    } else if (strcmp(api, "google-generative-ai") == 0) {
        /* key travels in the URL */
    } else if (api_key != NULL) {
        char *auth = pi_asprintf("Bearer %s", api_key);
        pi_http_headers_add(headers, "Authorization", auth);
        free(auth);
    }
    if (request->headers != NULL) {
        for (size_t i = 0; i < request->headers->count; ++i) {
            pi_http_headers_add(headers, request->headers->items[i].name, request->headers->items[i].value);
        }
    }
    if (model->headers != NULL && model->headers->type == PI_JSON_OBJECT) {
        for (size_t i = 0; i < model->headers->u.object.count; ++i) {
            const pi_json_pair *pair = &model->headers->u.object.pairs[i];
            if (pair->value != NULL && pair->value->type == PI_JSON_STRING) {
                pi_http_headers_add(headers, pair->key, pair->value->u.string.ptr);
            }
        }
    }
}

int pi_ai_complete(const pi_ai_model_t *model, const pi_ai_request_t *request,
                   pi_ai_response_t *response) {
    pi_ai_response_init(response);
    if (model == NULL || request == NULL) {
        response->error_message = pi_strdup("Invalid model or request");
        free(response->stop_reason);
        response->stop_reason = pi_strdup("error");
        return -1;
    }
    response->api = pi_strdup(model->api);
    response->provider = pi_strdup(model->provider);
    response->model = pi_strdup(model->id);
    const char *base = request->base_url != NULL && request->base_url[0] != '\0' ? request->base_url : model->base_url;
    if (base == NULL || base[0] == '\0') base = pi_ai_default_base_url(model->provider);
    if (base == NULL || base[0] == '\0') {
        response->error_message = pi_strdup("No base URL configured for provider");
        free(response->stop_reason);
        response->stop_reason = pi_strdup("error");
        return -1;
    }
    char *api_key = pi_ai_resolve_api_key(model->provider, request->api_key, NULL);
    bool needs_key = strcmp(model->api, "google-generative-ai") == 0 ||
                     strcmp(model->provider, "openrouter") == 0 ||
                     strcmp(model->provider, "openai") == 0 ||
                     strcmp(model->provider, "anthropic") == 0 ||
                     strcmp(model->provider, "deepseek") == 0;
    if (needs_key && api_key == NULL && strcmp(model->api, "google-generative-ai") != 0) {
        const char *base_lower = base;
        bool local = pi_str_startswith(base_lower, "http://127.0.0.1") || pi_str_startswith(base_lower, "http://localhost");
        if (!local) {
            response->error_message = pi_asprintf("No API key for provider: %s", model->provider);
            free(response->stop_reason);
            response->stop_reason = pi_strdup("error");
            return -1;
        }
    }
    char *body = pi_ai_build_request_body(model, request);
    if (body == NULL) {
        free(api_key);
        response->error_message = pi_strdup("Could not build request body");
        free(response->stop_reason);
        response->stop_reason = pi_strdup("error");
        return -1;
    }
    char *missing_env = NULL;
    char *expanded_base = expand_base_url_env(base, &missing_env);
    if (expanded_base == NULL) {
        response->error_message = pi_asprintf("Missing environment variable: %s",
                                               missing_env != NULL ? missing_env : "unknown");
        free(missing_env);
        free(api_key);
        free(body);
        free(response->stop_reason);
        response->stop_reason = pi_strdup("error");
        return -1;
    }
    free(missing_env);
    char *trimmed = trim_base_url(expanded_base);
    free(expanded_base);
    char *url = NULL;
    const char *api = model->api;
    if (strcmp(api, "anthropic-messages") == 0) {
        if (pi_str_endswith(trimmed, "/v1")) url = pi_asprintf("%s/messages", trimmed);
        else url = pi_asprintf("%s/v1/messages", trimmed);
    } else if (strcmp(api, "google-generative-ai") == 0) {
        if (request->stream) {
            url = pi_asprintf("%s/v1beta/models/%s:streamGenerateContent?alt=sse&key=%s",
                              trimmed, model->id, api_key != NULL ? api_key : "");
        } else {
            url = pi_asprintf("%s/v1beta/models/%s:generateContent?key=%s",
                              trimmed, model->id, api_key != NULL ? api_key : "");
        }
    } else if (strcmp(api, "openai-responses") == 0) {
        url = pi_asprintf("%s/responses", trimmed);
    } else {
        url = pi_asprintf("%s/chat/completions", trimmed);
    }
    free(trimmed);
    pi_http_headers_t headers;
    pi_http_headers_init(&headers);
    apply_request_headers(&headers, model, request, api_key, api);
    pi_http_response_t http;
    pi_http_response_init(&http);

    openai_stream_t oa;
    anthropic_stream_t an;
    google_stream_t go;
    memset(&oa, 0, sizeof(oa));
    memset(&an, 0, sizeof(an));
    memset(&go, 0, sizeof(go));
    oa.text_index = -1;
    oa.thinking_index = -1;
    oa.model = model; oa.request = request; oa.response = response;
    go.text_index = -1;
    go.thinking_index = -1;
    go.model = model; go.request = request; go.response = response;
    an.model = model; an.request = request; an.response = response;
    stream_capture_t capture;
    memset(&capture, 0, sizeof(capture));
    pi_buf_init(&capture.body);
    pi_buf_init(&capture.parser.line);
    pi_buf_init(&capture.parser.data);
    pi_buf_init(&capture.parser.event);
    capture.parser.provider = api;
    capture.request = request;
    bool is_anthropic = strcmp(api, "anthropic-messages") == 0;
    bool is_google = strcmp(api, "google-generative-ai") == 0;
    if (is_anthropic) {
        capture.state = &an;
        capture.parser.state = &an;
        capture.parser.on_event = anthropic_sse_event;
    } else if (is_google) {
        capture.state = &go;
        capture.parser.state = &go;
        capture.parser.on_event = google_sse_event;
    } else {
        capture.state = &oa;
        capture.parser.state = &oa;
        capture.parser.on_event = openai_sse_event;
    }
    uint64_t timeout_ms = request->timeout_ms > 0 ? request->timeout_ms : 600000;
    pi_http_stream("POST", url, &headers, body, strlen(body), timeout_ms,
                   stream_capture_cb, &capture, &http);
    response->http_status = http.status;
    bool failed = false;
    if (http.status >= 400 || http.exit_code != 0) {
        char *msg = extract_error_message(pi_buf_cstr(&capture.body), capture.body.len);
        if (msg == NULL) msg = pi_strdup(http.error != NULL && http.error[0] != '\0' ? http.error : "HTTP request failed");
        response->error_message = msg;
        free(response->stop_reason);
        response->stop_reason = pi_strdup("error");
        failed = true;
    } else if (capture.sse) {
        if (!capture.header_checked || capture.body.len == 0) {
            response->error_message = pi_strdup("Empty response from provider");
            free(response->stop_reason);
            response->stop_reason = pi_strdup("error");
            failed = true;
        }
    } else {
        char *error = NULL;
        pi_json *parsed = pi_json_parse(pi_buf_cstr(&capture.body), capture.body.len, &error);
        if (parsed == NULL) {
            response->error_message = pi_asprintf("Invalid JSON response: %s", error != NULL ? error : "parse error");
            free(error);
            free(response->stop_reason);
            response->stop_reason = pi_strdup("error");
            failed = true;
        } else if (is_anthropic) {
            if (anthropic_handle_initial_json(&an, parsed) < 0) failed = true;
        } else if (is_google) {
            if (google_handle_json(&go, parsed) < 0) failed = true;
        } else {
            if (openai_handle_json_event(&oa, parsed) < 0) failed = true;
        }
        pi_json_free(parsed);
    }
    if (!failed) {
        if (is_anthropic) anthropic_finalize(&an);
        else if (is_google) google_finalize(&go);
        else openai_finalize(&oa);
        if (response->error_message != NULL) failed = true;
    }
    if (failed) {
        free(response->stop_reason);
        if (response->stop_reason == NULL || strcmp(response->stop_reason, "error") != 0) {
            response->stop_reason = pi_strdup("error");
        }
        if (response->error_message == NULL) response->error_message = pi_strdup("Provider request failed");
    }
    free(oa.finish_reason);
    free(oa.tool_indices);
    free(an.stop_reason);
    free(go.finish_reason);
    pi_buf_free(&capture.body);
    pi_buf_free(&capture.parser.line);
    pi_buf_free(&capture.parser.data);
    pi_buf_free(&capture.parser.event);
    pi_http_response_free(&http);
    pi_http_headers_free(&headers);
    free(url);
    free(body);
    free(api_key);
    return failed ? -1 : 0;
}

int pi_ai_parse_response_json(const pi_ai_model_t *model, const char *body, size_t len,
                              pi_ai_response_t *response) {
    pi_ai_response_init(response);
    if (model == NULL || body == NULL) return -1;
    response->api = pi_strdup(model->api);
    response->provider = pi_strdup(model->provider);
    response->model = pi_strdup(model->id);
    char *error = NULL;
    pi_json *parsed = pi_json_parse(body, len, &error);
    free(error);
    if (parsed == NULL) {
        response->error_message = pi_strdup("Invalid JSON response");
        free(response->stop_reason);
        response->stop_reason = pi_strdup("error");
        return -1;
    }
    if (strcmp(model->api, "anthropic-messages") == 0) {
        anthropic_stream_t st;
        memset(&st, 0, sizeof(st));
        st.model = model; st.response = response;
        int rc = anthropic_handle_initial_json(&st, parsed);
        anthropic_finalize(&st);
        free(st.stop_reason);
        pi_json_free(parsed);
        return rc < 0 || response->error_message != NULL ? -1 : 0;
    }
    if (strcmp(model->api, "google-generative-ai") == 0) {
        pi_ai_request_t req;
        memset(&req, 0, sizeof(req));
        google_stream_t st;
        memset(&st, 0, sizeof(st));
        st.model = model; st.request = &req; st.response = response;
        st.text_index = -1; st.thinking_index = -1;
        int rc = google_handle_json(&st, parsed);
        google_finalize(&st);
        free(st.finish_reason);
        pi_json_free(parsed);
        return rc < 0 || response->error_message != NULL ? -1 : 0;
    }
    pi_ai_request_t req;
    memset(&req, 0, sizeof(req));
    openai_stream_t st;
    memset(&st, 0, sizeof(st));
    st.model = model; st.request = &req; st.response = response;
    st.text_index = -1; st.thinking_index = -1;
    int rc = openai_handle_json_event(&st, parsed);
    pi_json *choices = pi_json_object_get(parsed, "choices");
    if (choices != NULL && choices->type == PI_JSON_ARRAY && choices->u.array.count > 0) {
        const pi_json *choice = choices->u.array.items[0];
        const char *finish = jstr(choice, "finish_reason");
        if (finish != NULL) st.finish_reason = pi_strdup(finish);
    }
    openai_finalize(&st);
    free(st.finish_reason);
    free(st.tool_indices);
    pi_json_free(parsed);
    return rc < 0 || response->error_message != NULL ? -1 : 0;
}
