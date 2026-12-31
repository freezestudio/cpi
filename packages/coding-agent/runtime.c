#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "coding_agent.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

void pi_ca_cli_options_init(pi_ca_cli_options_t *options) {
    memset(options, 0, sizeof(*options));
    pi_strlist_init(&options->append_system_prompts);
    pi_strlist_init(&options->extensions);
    pi_strlist_init(&options->skills);
    pi_strlist_init(&options->prompt_templates);
    pi_strlist_init(&options->theme_paths);
    pi_strlist_init(&options->messages);
    pi_strlist_init(&options->file_args);
    pi_strlist_init(&options->tool_args);
}

void pi_ca_cli_options_free(pi_ca_cli_options_t *options) {
    if (options == NULL) return;
    free(options->mode);
    free(options->export_input);
    free(options->export_output);
    free(options->provider);
    free(options->model);
    free(options->api_key);
    free(options->thinking);
    free(options->models_scope);
    free(options->list_models_search);
    free(options->session_arg);
    free(options->session_id_arg);
    free(options->fork_arg);
    free(options->session_dir);
    free(options->agent_dir);
    free(options->name);
    free(options->tools_list);
    free(options->exclude_tools);
    free(options->system_prompt);
    free(options->tui_mode);
    free(options->theme);
    free(options->use_theme);
    free(options->cwd);
    free(options->config_path);
    free(options->config_file_legacy);
    pi_strlist_free(&options->append_system_prompts);
    pi_strlist_free(&options->extensions);
    pi_strlist_free(&options->skills);
    pi_strlist_free(&options->prompt_templates);
    pi_strlist_free(&options->theme_paths);
    pi_strlist_free(&options->messages);
    pi_strlist_free(&options->file_args);
    pi_strlist_free(&options->tool_args);
    memset(options, 0, sizeof(*options));
}

void pi_ca_runtime_init_struct(pi_ca_runtime_t *runtime) {
    memset(runtime, 0, sizeof(*runtime));
    pthread_mutex_init(&runtime->output_mutex, NULL);
    pthread_mutex_init(&runtime->state_mutex, NULL);
    pthread_cond_init(&runtime->state_cond, NULL);
    pi_strlist_init(&runtime->loaded_tools);
    runtime->auto_compaction = true;
    runtime->auto_retry = true;
    runtime->steering_mode = pi_strdup("one-at-a-time");
    runtime->follow_up_mode = pi_strdup("one-at-a-time");
}

static const char *THINKING_LEVELS[] = {"off", "minimal", "low", "medium", "high", "xhigh", "max", NULL};

static char *runtime_settings_models_scope(const pi_ca_settings_t *settings) {
    pi_json *enabled = pi_ca_settings_get(settings, "enabledModels");
    if (enabled == NULL || enabled->type != PI_JSON_ARRAY) {
        pi_json_free(enabled);
        return NULL;
    }
    pi_buf_t scope;
    pi_buf_init(&scope);
    for (size_t i = 0; i < enabled->u.array.count; ++i) {
        const pi_json *entry = enabled->u.array.items[i];
        const char *pattern = entry != NULL && entry->type == PI_JSON_STRING ? entry->u.string.ptr : NULL;
        if (pattern == NULL || pattern[0] == '\0') continue;
        char *copy = pi_strdup(pattern);
        char *trimmed = pi_str_trim(copy);
        if (trimmed[0] == '\0') { free(copy); continue; }
        if (scope.len > 0) pi_buf_append_char(&scope, ',');
        if (trimmed[0] != '=' && !pi_glob_has_magic(trimmed) && strchr(trimmed, '/') != NULL) {
            pi_buf_append_char(&scope, '=');
        }
        pi_buf_append(&scope, trimmed);
        free(copy);
    }
    pi_json_free(enabled);
    if (scope.len == 0) {
        pi_buf_free(&scope);
        return NULL;
    }
    return pi_buf_steal(&scope);
}

static bool valid_thinking_level(const char *level) {
    if (level == NULL) return false;
    for (size_t i = 0; THINKING_LEVELS[i] != NULL; ++i) {
        if (strcmp(level, THINKING_LEVELS[i]) == 0) return true;
    }
    return false;
}

static size_t available_thinking_levels(const pi_ai_model_t *model, const char **out, size_t max) {
    if (model == NULL) {
        if (max > 0) out[0] = "off";
        return max > 0 ? 1 : 0;
    }
    if (!model->reasoning) {
        if (max > 0) out[0] = "off";
        return max > 0 ? 1 : 0;
    }
    size_t count = 0;
    for (size_t i = 0; THINKING_LEVELS[i] != NULL && count < max; ++i) {
        const char *level = THINKING_LEVELS[i];
        bool extended = strcmp(level, "xhigh") == 0 || strcmp(level, "max") == 0;
        pi_json *mapped = model->thinking_level_map != NULL && model->thinking_level_map->type == PI_JSON_OBJECT
            ? pi_json_object_get(model->thinking_level_map, level) : NULL;
        if (mapped != NULL && mapped->type == PI_JSON_NULL) continue;
        if (extended && mapped == NULL) continue;
        out[count++] = level;
    }
    if (count == 0 && max > 0) out[count++] = "off";
    return count;
}

static const char *clamp_thinking_level(const pi_ai_model_t *model, const char *level) {
    const char *levels[8];
    size_t count = available_thinking_levels(model, levels, 8);
    if (level != NULL) {
        for (size_t i = 0; i < count; ++i) if (strcmp(levels[i], level) == 0) return levels[i];
    }
    int requested = -1;
    for (size_t i = 0; THINKING_LEVELS[i] != NULL; ++i) {
        if (level != NULL && strcmp(THINKING_LEVELS[i], level) == 0) { requested = (int)i; break; }
    }
    if (requested < 0) return count > 0 ? levels[0] : "off";
    for (size_t i = (size_t)requested; THINKING_LEVELS[i] != NULL; ++i) {
        for (size_t j = 0; j < count; ++j) if (strcmp(levels[j], THINKING_LEVELS[i]) == 0) return levels[j];
    }
    for (int i = requested - 1; i >= 0; --i) {
        for (size_t j = 0; j < count; ++j) if (strcmp(levels[j], THINKING_LEVELS[i]) == 0) return levels[j];
    }
    return count > 0 ? levels[0] : "off";
}

static char *read_optional_text_or_file(const char *value) {
    if (value == NULL || value[0] == '\0') return NULL;
    if (pi_path_is_file(value)) {
        char *content = pi_read_file(value, NULL);
        if (content != NULL) return content;
    }
    char *expanded = pi_path_expand_home(value);
    if (pi_path_is_file(expanded)) {
        char *content = pi_read_file(expanded, NULL);
        free(expanded);
        return content;
    }
    free(expanded);
    return pi_strdup(value);
}

void pi_ca_runtime_emit(pi_ca_runtime_t *runtime, const char *type, pi_json *event) {
    if (event == NULL) event = pi_json_new_object();
    pi_json_object_set_cstr(event, "type", type);
    if (runtime != NULL && runtime->ui_event_cb != NULL && !runtime->suppress_events) {
        runtime->ui_event_cb(type, event, runtime->ui_event_user);
    }
    if (runtime != NULL && (runtime->json_events || runtime->rpc_events) && !runtime->suppress_events) {
        char *line = pi_json_dump(event, -1, NULL);
        if (line != NULL) {
            pthread_mutex_lock(&runtime->output_mutex);
            printf("%s\n", line);
            fflush(stdout);
            pthread_mutex_unlock(&runtime->output_mutex);
            free(line);
        }
    }
    pi_json_free(event);
}

static void emit_raw_json(pi_ca_runtime_t *runtime, pi_json *event) {
    if (event == NULL) return;
    char *line = pi_json_dump(event, -1, NULL);
    if (line != NULL) {
        if (runtime != NULL) pthread_mutex_lock(&runtime->output_mutex);
        printf("%s\n", line);
        fflush(stdout);
        if (runtime != NULL) pthread_mutex_unlock(&runtime->output_mutex);
        free(line);
    }
}

static void runtime_apply_codemode_store(pi_ca_runtime_t *runtime, const pi_json *entry) {
    pi_json *data = pi_json_object_get(entry, "data");
    if (data == NULL || data->type != PI_JSON_OBJECT) return;
    pi_json *set = pi_json_object_get(data, "set");
    if (set != NULL && set->type == PI_JSON_OBJECT) {
        for (size_t i = 0; i < set->u.object.count; ++i) {
            const pi_json_pair *pair = &set->u.object.pairs[i];
            pi_json_object_set(runtime->codemode_store, pair->key, pi_json_copy(pair->value));
        }
    }
    pi_json *del = pi_json_object_get(data, "delete");
    if (del != NULL && del->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < del->u.array.count; ++i) {
            const pi_json *item = del->u.array.items[i];
            if (item != NULL && item->type == PI_JSON_STRING) pi_json_object_remove(runtime->codemode_store, item->u.string.ptr);
        }
    }
}

static void runtime_load_codemode_store(pi_ca_runtime_t *runtime) {
    pi_json_free(runtime->codemode_store);
    runtime->codemode_store = pi_json_new_object();
    pi_json *path = pi_ca_session_active_path(runtime->session);
    for (size_t i = 0; i < path->u.array.count; ++i) {
        pi_json *entry = path->u.array.items[i];
        if (strcmp(pi_json_value_string(entry, "type", ""), "custom") == 0 &&
            strcmp(pi_json_value_string(entry, "customType", ""), "codemode-store") == 0) {
            runtime_apply_codemode_store(runtime, entry);
        } else if (strcmp(pi_json_value_string(entry, "type", ""), "custom") == 0 &&
                   strcmp(pi_json_value_string(entry, "customType", ""), "tool-search-loaded") == 0) {
            pi_json *data = pi_json_object_get(entry, "data");
            pi_json *tools = data != NULL ? pi_json_object_get(data, "tools") : NULL;
            if (tools != NULL && tools->type == PI_JSON_ARRAY) {
                for (size_t t = 0; t < tools->u.array.count; ++t) {
                    const char *name = pi_json_value_string(tools->u.array.items[t], "", NULL);
                    if (name != NULL && !pi_strlist_contains(&runtime->loaded_tools, name)) pi_strlist_push(&runtime->loaded_tools, name);
                }
            }
        }
    }
    pi_json_free(path);
}

static void runtime_mcp_add(pi_ca_runtime_t *runtime, pi_ca_mcp_connection_t connection) {
    if (runtime->mcp_count == runtime->mcp_cap) {
        size_t cap = runtime->mcp_cap == 0 ? 4 : runtime->mcp_cap * 2;
        runtime->mcp = pi_realloc(runtime->mcp, cap * sizeof(pi_ca_mcp_connection_t));
        runtime->mcp_cap = cap;
    }
    runtime->mcp[runtime->mcp_count++] = connection;
}

static bool valid_mcp_exposure(const char *exposure) {
    return exposure != NULL && (strcmp(exposure, "codemode") == 0 || strcmp(exposure, "deferred") == 0 ||
                                strcmp(exposure, "direct") == 0 || strcmp(exposure, "hidden") == 0);
}

static const char *runtime_mcp_tool_exposure(const pi_ca_mcp_connection_t *conn, const char *tool_name) {
    if (conn != NULL && conn->tool_exposure != NULL && conn->tool_exposure->type == PI_JSON_OBJECT && tool_name != NULL) {
        const char *override = pi_json_value_string(conn->tool_exposure, tool_name, NULL);
        if (valid_mcp_exposure(override)) return override;
    }
    if (conn != NULL && valid_mcp_exposure(conn->exposure)) return conn->exposure;
    return "codemode";
}

static const pi_json *runtime_mcp_find_tool(const pi_ca_mcp_connection_t *conn, const char *tool_name) {
    if (conn == NULL || tool_name == NULL || conn->tools == NULL || conn->tools->type != PI_JSON_ARRAY) return NULL;
    for (size_t i = 0; i < conn->tools->u.array.count; ++i) {
        const pi_json *tool = conn->tools->u.array.items[i];
        if (tool != NULL && strcmp(pi_json_value_string(tool, "name", ""), tool_name) == 0) return tool;
    }
    return NULL;
}

static const char *runtime_mcp_effective_exposure(const pi_ca_mcp_connection_t *conn, const char *tool_name) {
    const char *exposure = runtime_mcp_tool_exposure(conn, tool_name);
    if (strcmp(exposure, "direct") == 0) {
        const pi_json *tool = runtime_mcp_find_tool(conn, tool_name);
        const pi_json *schema = tool != NULL ? pi_json_object_get(tool, "inputSchema") : NULL;
        if (!pi_mcp_input_schema_declarable(schema)) return "codemode";
    }
    return exposure;
}

static bool runtime_mcp_has_exposure(const pi_ca_runtime_t *runtime, const char *exposure) {
    for (size_t i = 0; i < runtime->mcp_count; ++i) {
        const pi_ca_mcp_connection_t *conn = &runtime->mcp[i];
        if (conn->tools == NULL || conn->tools->type != PI_JSON_ARRAY) continue;
        for (size_t j = 0; j < conn->tools->u.array.count; ++j) {
            const char *name = pi_json_value_string(conn->tools->u.array.items[j], "name", "");
            if (strcmp(runtime_mcp_effective_exposure(conn, name), exposure) == 0) return true;
        }
    }
    return false;
}

static bool runtime_mcp_auto_enable_codemode(const pi_ca_runtime_t *runtime) {
    bool enabled = true;
    char *agent_path = pi_path_join(runtime->agent_dir, "mcp.json");
    pi_json *agent_cfg = pi_mcp_config_load(agent_path);
    free(agent_path);
    if (agent_cfg != NULL && pi_json_has(agent_cfg, "autoEnableCodemode")) {
        enabled = pi_json_value_bool(agent_cfg, "autoEnableCodemode", 1);
    }
    pi_json_free(agent_cfg);
    if (runtime->settings.project_trusted && runtime->cwd != NULL) {
        char *project_path = pi_path_join(runtime->cwd, ".pi/mcp.json");
        pi_json *project_cfg = pi_mcp_config_load(project_path);
        free(project_path);
        if (project_cfg != NULL && pi_json_has(project_cfg, "autoEnableCodemode")) {
            enabled = pi_json_value_bool(project_cfg, "autoEnableCodemode", 1);
        }
        pi_json_free(project_cfg);
    }
    return enabled;
}

static const pi_json *runtime_find_mcp_tool(const pi_ca_runtime_t *runtime, const char *full_name) {
    if (runtime == NULL || full_name == NULL || strncmp(full_name, "mcp__", 5) != 0) return NULL;
    for (size_t i = 0; i < runtime->mcp_count; ++i) {
        const pi_ca_mcp_connection_t *conn = &runtime->mcp[i];
        char *prefix = pi_asprintf("mcp__%s__", conn->name);
        bool match = pi_str_startswith(full_name, prefix);
        size_t plen = strlen(prefix);
        free(prefix);
        if (!match || conn->tools == NULL || conn->tools->type != PI_JSON_ARRAY) continue;
        const char *short_name = full_name + plen;
        for (size_t j = 0; j < conn->tools->u.array.count; ++j) {
            const pi_json *tool = conn->tools->u.array.items[j];
            if (strcmp(pi_json_value_string(tool, "name", ""), short_name) == 0) return tool;
        }
    }
    return NULL;
}

static bool runtime_wildcard_match(const char *pattern, const char *text) {
    return pi_glob_match(pattern, text, 0);
}

static bool mcp_tool_selected(const pi_ca_cli_options_t *options, const char *name) {
    if (options->tools_list != NULL) {
        pi_strlist_t tokens = pi_str_split(options->tools_list, ",");
        bool has_mcp_filter = false;
        for (size_t i = 0; i < tokens.count; ++i) {
            char *token = pi_str_trim(tokens.items[i]);
            if (token[0] == '+') token++;
            if (pi_str_startswith(token, "mcp__")) has_mcp_filter = true;
        }
        bool keep = !has_mcp_filter;
        if (has_mcp_filter) {
            for (size_t i = 0; i < tokens.count; ++i) {
                char *token = pi_str_trim(tokens.items[i]);
                if (token[0] == '+') token++;
                if (pi_str_startswith(token, "mcp__") && runtime_wildcard_match(token, name)) keep = true;
            }
        }
        pi_strlist_free(&tokens);
        if (!keep) return false;
    }
    if (options->exclude_tools != NULL) {
        pi_strlist_t tokens = pi_str_split(options->exclude_tools, ",");
        for (size_t i = 0; i < tokens.count; ++i) {
            char *token = pi_str_trim(tokens.items[i]);
            if (token[0] == '\0') continue;
            if (runtime_wildcard_match(token, name)) {
                pi_strlist_free(&tokens);
                return false;
            }
        }
        pi_strlist_free(&tokens);
    }
    return true;
}

static bool resource_has_extension(const pi_ca_resources_t *resources, const char *name) {
    return pi_strlist_contains(&resources->extensions, name) != 0;
}

static void runtime_load_resources(pi_ca_runtime_t *runtime) {
    const pi_ca_cli_options_t *options = runtime->options;
    pi_ca_resources_free(&runtime->resources);
    pi_ca_resources_init(&runtime->resources);
    pi_ca_resources_load(&runtime->resources, runtime->cwd, runtime->agent_dir, &runtime->settings,
                         options->no_context_files, options->no_skills, options->no_prompt_templates,
                         options->no_extensions, &options->skills, &options->prompt_templates,
                         &options->extensions, &options->theme_paths);
    if (options->no_themes) {
        pi_strlist_free(&runtime->resources.themes);
        pi_strlist_init(&runtime->resources.themes);
    }
}

static void runtime_disconnect_mcp(pi_ca_runtime_t *runtime) {
    for (size_t i = 0; i < runtime->mcp_count; ++i) {
        free(runtime->mcp[i].name);
        free(runtime->mcp[i].exposure);
        pi_json_free(runtime->mcp[i].tool_exposure);
        pi_mcp_client_free(runtime->mcp[i].client);
        pi_json_free(runtime->mcp[i].tools);
    }
    free(runtime->mcp);
    runtime->mcp = NULL;
    runtime->mcp_count = 0;
    runtime->mcp_cap = 0;
}

static void runtime_connect_mcp(pi_ca_runtime_t *runtime) {
    if (runtime->options->no_mcp || runtime->options->no_tools) return;
    if (!resource_has_extension(&runtime->resources, "builtin:mcp")) return;
    pi_json *servers = NULL;
    pi_ca_mcp_load_servers(runtime->agent_dir, runtime->cwd, runtime->settings.project_trusted, &servers, NULL);
    if (servers == NULL || servers->type != PI_JSON_OBJECT) { pi_json_free(servers); return; }
    for (size_t i = 0; i < servers->u.object.count; ++i) {
        const pi_json_pair *pair = &servers->u.object.pairs[i];
        const char *name = pair->key;
        const pi_json *config = pair->value;
        if (config == NULL || config->type != PI_JSON_OBJECT) continue;
        pi_mcp_client_t *client = NULL;
        const char *url = pi_json_value_string(config, "url", NULL);
        if (url != NULL && url[0] != '\0') {
            client = pi_mcp_client_new_http(name, url, pi_json_object_get(config, "headers"));
        } else {
            const char *command = pi_json_value_string(config, "command", NULL);
            if (command == NULL || command[0] == '\0') continue;
            client = pi_mcp_client_new_stdio(name, command, pi_json_object_get(config, "args"),
                                             pi_json_object_get(config, "env"),
                                             pi_json_value_string(config, "cwd", NULL));
        }
        if (client == NULL) continue;
        char *error = NULL;
        if (pi_mcp_client_initialize(client, &error) != 0) {
            if (runtime->options->verbose && error != NULL) fprintf(stderr, "MCP %s: %s\n", name, error);
            free(error);
            pi_mcp_client_free(client);
            continue;
        }
        pi_json *tools = NULL;
        if (pi_mcp_client_list_tools(client, &tools, &error) != 0) {
            free(error);
            pi_mcp_client_free(client);
            continue;
        }
        pi_ca_mcp_connection_t connection;
        memset(&connection, 0, sizeof(connection));
        connection.name = pi_strdup(name);
        connection.client = client;
        connection.tools = tools;
        connection.connected = true;
        const char *exposure = pi_json_value_string(config, "exposure", "codemode");
        connection.exposure = pi_strdup(valid_mcp_exposure(exposure) ? exposure : "codemode");
        pi_json *tool_exposure = pi_json_object_get(config, "toolExposure");
        connection.tool_exposure = tool_exposure != NULL ? pi_json_copy(tool_exposure) : NULL;
        runtime_mcp_add(runtime, connection);
    }
    pi_json_free(servers);
    if (runtime_mcp_has_exposure(runtime, "codemode") && runtime_mcp_auto_enable_codemode(runtime)) {
        runtime->selection.codemode = true;
    }
    if (runtime_mcp_has_exposure(runtime, "deferred")) {
        runtime->selection.tool_search = true;
    }
}

static int runtime_agent_event(const char *event_type, const pi_json *event, void *user_data);
static int runtime_tool_callback(const char *tool_name, const pi_json *args, pi_json **result_content, pi_json **result_details, bool *is_error, void *user_data);

static void runtime_ensure_agent(pi_ca_runtime_t *runtime, char **error) {
    if (runtime->model == NULL) return;
    if (runtime->agent != NULL) {
        pi_agent_set_model(runtime->agent, runtime->model);
        pi_agent_set_thinking_level(runtime->agent, runtime->thinking_level);
        return;
    }
    pi_agent_options_t agent_options;
    memset(&agent_options, 0, sizeof(agent_options));
    agent_options.stream = true;
    agent_options.retry_enabled = runtime->auto_retry;
    agent_options.max_retries = (int)pi_ca_settings_int(&runtime->settings, "retry.maxRetries", 3);
    agent_options.base_delay_ms = (int)pi_ca_settings_int(&runtime->settings, "retry.baseDelayMs", 2000);
    agent_options.retry_enabled = pi_ca_settings_bool(&runtime->settings, "retry.enabled", true);
    agent_options.thinking_level = runtime->thinking_level;
    agent_options.api_key = runtime->api_key;
    agent_options.base_url = runtime->model->base_url;
    agent_options.timeout_ms = (uint64_t)pi_ca_settings_int(&runtime->settings, "httpIdleTimeoutMs", 300000);
    if (agent_options.timeout_ms == 0) agent_options.timeout_ms = 600000;
    agent_options.on_event = runtime_agent_event;
    agent_options.user_data = runtime;
    agent_options.on_tool = runtime_tool_callback;
    agent_options.tool_user_data = runtime;
    runtime->agent = pi_agent_new(runtime->model, &agent_options);
    if (runtime->agent == NULL) {
        if (error != NULL) *error = pi_strdup("Failed to create agent");
    }
}

static bool runtime_mcp_has_resources(const pi_ca_runtime_t *runtime) {
    for (size_t i = 0; i < runtime->mcp_count; ++i) {
        pi_json *caps = runtime->mcp[i].client != NULL ? runtime->mcp[i].client->capabilities : NULL;
        if (caps != NULL && caps->type == PI_JSON_OBJECT && pi_json_object_get(caps, "resources") != NULL) return true;
    }
    return false;
}

static bool runtime_mcp_resource_tools_enabled(const pi_ca_runtime_t *runtime) {
    if (runtime->options->no_mcp || runtime->options->no_tools) return false;
    if (!runtime_mcp_has_resources(runtime)) return false;
    if (runtime->options->exclude_tools != NULL) {
        pi_strlist_t tokens = pi_str_split(runtime->options->exclude_tools, ",");
        for (size_t i = 0; i < tokens.count; ++i) {
            char *token = pi_str_trim(tokens.items[i]);
            if (runtime_wildcard_match(token, "mcp__resources") ||
                strcmp(token, "list_mcp_resources") == 0 ||
                strcmp(token, "list_mcp_resource_templates") == 0 ||
                strcmp(token, "read_mcp_resource") == 0) {
                pi_strlist_free(&tokens);
                return false;
            }
        }
        pi_strlist_free(&tokens);
    }
    return true;
}

static void runtime_configure_tools(pi_ca_runtime_t *runtime) {
    if (runtime->agent == NULL) return;
    pi_agent_clear_tools(runtime->agent);
    size_t count = 0;
    const pi_ca_tool_def_t *tools = pi_ca_tools_all(&count);
    for (size_t i = 0; i < count; ++i) {
        if (!pi_ca_tool_selection_enabled(&runtime->selection, tools[i].name)) continue;
        char *perr = NULL;
        pi_json *params = pi_json_parse(tools[i].parameters_json, strlen(tools[i].parameters_json), &perr);
        free(perr);
        pi_agent_set_tool(runtime->agent, tools[i].name, tools[i].description, params);
        pi_json_free(params);
    }
    for (size_t i = 0; i < runtime->mcp_count; ++i) {
        pi_ca_mcp_connection_t *conn = &runtime->mcp[i];
        if (conn->tools == NULL || conn->tools->type != PI_JSON_ARRAY) continue;
        for (size_t j = 0; j < conn->tools->u.array.count; ++j) {
            const pi_json *tool = conn->tools->u.array.items[j];
            const char *tool_name = pi_json_value_string(tool, "name", "");
            const char *exposure = runtime_mcp_effective_exposure(conn, tool_name);
            if (strcmp(exposure, "direct") != 0) continue;
            char *full = pi_mcp_tool_full_name(conn->name, tool_name);
            if (!mcp_tool_selected(runtime->options, full)) { free(full); continue; }
            const char *description = pi_json_value_string(tool, "description", "");
            pi_json *schema = pi_mcp_normalize_input_schema(pi_json_object_get(tool, "inputSchema"));
            pi_agent_set_tool(runtime->agent, full, description, schema);
            pi_json_free(schema);
            free(full);
        }
    }
    for (size_t i = 0; i < runtime->loaded_tools.count; ++i) {
        const char *loaded_name = runtime->loaded_tools.items[i];
        const pi_ca_tool_def_t *def = pi_ca_tools_find(loaded_name);
        if (def != NULL) {
            char *perr = NULL;
            pi_json *params = pi_json_parse(def->parameters_json, strlen(def->parameters_json), &perr);
            free(perr);
            pi_agent_set_tool(runtime->agent, def->name, def->description, params);
            pi_json_free(params);
            continue;
        }
        const pi_json *mcp_tool = runtime_find_mcp_tool(runtime, loaded_name);
        if (mcp_tool != NULL) {
            pi_json *schema = pi_mcp_normalize_input_schema(pi_json_object_get(mcp_tool, "inputSchema"));
            pi_agent_set_tool(runtime->agent, loaded_name, pi_json_value_string(mcp_tool, "description", ""), schema);
            pi_json_free(schema);
        }
    }
    if (runtime_mcp_resource_tools_enabled(runtime)) {
        const char *list_schema = "{\"type\":\"object\",\"properties\":{\"server\":{\"type\":\"string\"}}}";
        const char *read_schema = "{\"type\":\"object\",\"properties\":{\"server\":{\"type\":\"string\"},\"uri\":{\"type\":\"string\"}},\"required\":[\"uri\"]}";
        pi_json *s1 = pi_json_parse(list_schema, strlen(list_schema), NULL);
        pi_json *s2 = pi_json_parse(read_schema, strlen(read_schema), NULL);
        pi_agent_set_tool(runtime->agent, "list_mcp_resources", "List resources exposed by connected MCP servers", s1);
        pi_agent_set_tool(runtime->agent, "list_mcp_resource_templates", "List resource templates exposed by connected MCP servers", s1);
        pi_agent_set_tool(runtime->agent, "read_mcp_resource", "Read one MCP resource by server and URI", s2);
        pi_json_free(s1);
        pi_json_free(s2);
    }
}

static pi_json *runtime_build_system_sections(pi_ca_runtime_t *runtime) {
    char *custom = read_optional_text_or_file(runtime->options->system_prompt);
    pi_buf_t append_buf;
    pi_buf_init(&append_buf);
    for (size_t i = 0; i < runtime->options->append_system_prompts.count; ++i) {
        char *text = read_optional_text_or_file(runtime->options->append_system_prompts.items[i]);
        if (text != NULL) {
            if (append_buf.len > 0) pi_buf_append(&append_buf, "\n\n");
            pi_buf_append(&append_buf, text);
            free(text);
        }
    }
    pi_json *sections = pi_ca_build_system_sections(&runtime->resources, runtime->cwd, custom,
                                                    append_buf.len > 0 ? pi_buf_cstr(&append_buf) : NULL,
                                                    runtime->model != NULL ? runtime->model->name : NULL,
                                                    runtime->model != NULL ? runtime->model->provider : NULL,
                                                    runtime->model != NULL ? runtime->model->id : NULL,
                                                    &runtime->selection, NULL);
    free(custom);
    pi_buf_free(&append_buf);
    return sections;
}

static char *runtime_build_prompt(pi_ca_runtime_t *runtime) {
    char *custom = read_optional_text_or_file(runtime->options->system_prompt);
    pi_buf_t append;
    pi_buf_init(&append);
    for (size_t i = 0; i < runtime->options->append_system_prompts.count; ++i) {
        char *text = read_optional_text_or_file(runtime->options->append_system_prompts.items[i]);
        if (text != NULL) {
            if (append.len > 0) pi_buf_append(&append, "\n\n");
            pi_buf_append(&append, text);
            free(text);
        }
    }
    char *prompt = pi_ca_build_system_prompt(&runtime->resources, runtime->cwd, custom,
                                             append.len > 0 ? pi_buf_cstr(&append) : NULL,
                                             runtime->model != NULL ? runtime->model->name : NULL,
                                             runtime->model != NULL ? runtime->model->provider : NULL,
                                             runtime->model != NULL ? runtime->model->id : NULL,
                                             &runtime->selection, NULL);
    free(custom);
    pi_buf_free(&append);
    return prompt;
}

static pi_json *runtime_last_system_message(pi_ca_runtime_t *runtime) {
    if (runtime == NULL || runtime->session == NULL) return NULL;
    pi_json *path = pi_ca_session_active_path(runtime->session);
    pi_json *result = NULL;
    for (size_t i = path->u.array.count; i > 0; --i) {
        pi_json *entry = path->u.array.items[i - 1];
        if (strcmp(pi_json_value_string(entry, "type", ""), "message") != 0) continue;
        pi_json *message = pi_json_object_get(entry, "message");
        if (message == NULL || strcmp(pi_json_value_string(message, "role", ""), "system") != 0) continue;
        const char *content = pi_json_value_string(message, "content", NULL);
        (void)content;
        result = pi_json_copy(message);
        break;
    }
    pi_json_free(path);
    return result;
}

static void runtime_sync_agent_system_message(pi_ca_runtime_t *runtime) {
    if (runtime == NULL || runtime->agent == NULL) return;
    pi_json *message = runtime_last_system_message(runtime);
    if (message != NULL) {
        pi_agent_set_system_message(runtime->agent, message);
        pi_json_free(message);
    }
}

int pi_ca_runtime_reload_agent(pi_ca_runtime_t *runtime) {
    if (runtime->model == NULL) return 0;
    char *error = NULL;
    runtime_ensure_agent(runtime, &error);
    if (error != NULL) { free(error); return -1; }
    runtime_configure_tools(runtime);
    char *prompt = runtime_build_prompt(runtime);
    pi_agent_set_system_prompt(runtime->agent, prompt);
    free(prompt);
    runtime_sync_agent_system_message(runtime);
    return 0;
}

static void runtime_ensure_system_entry(pi_ca_runtime_t *runtime) {
    pi_json *sections = runtime_build_system_sections(runtime);
    pi_json *previous = runtime_last_system_message(runtime);
    if (previous != NULL) {
        pi_json *prev_sections = pi_json_object_get(previous, "sections");
        if (prev_sections != NULL && pi_json_equal(prev_sections, sections)) {
            pi_json_free(previous);
            pi_json_free(sections);
            runtime_sync_agent_system_message(runtime);
            return;
        }
        pi_json_free(previous);
    }
    pi_json *tools = pi_ca_tools_definitions(&runtime->selection, NULL);
    pi_ca_session_append_system_message(runtime->session, "", sections, tools, NULL);
    pi_json_free(sections);
    pi_json_free(tools);
    runtime_sync_agent_system_message(runtime);
}

static int runtime_tool_callback(const char *tool_name, const pi_json *args,
                                 pi_json **result_content, pi_json **result_details,
                                 bool *is_error, void *user_data) {
    pi_ca_runtime_t *runtime = user_data;
    *result_content = NULL;
    *result_details = NULL;
    *is_error = false;
    if (strncmp(tool_name, "mcp__", 5) == 0) {
        for (size_t i = 0; i < runtime->mcp_count; ++i) {
            char *prefix = pi_asprintf("mcp__%s__", runtime->mcp[i].name);
            bool match = pi_str_startswith(tool_name, prefix);
            size_t plen = strlen(prefix);
            free(prefix);
            if (!match) continue;
            const char *short_name = tool_name + plen;
            pi_json *result = NULL;
            char *error = NULL;
            if (pi_mcp_client_call_tool(runtime->mcp[i].client, short_name, args, &result, &error) != 0) {
                *is_error = true;
                *result_content = pi_json_new_array();
                pi_json *block = pi_json_new_object();
                pi_json_object_set_cstr(block, "type", "text");
                pi_json_object_set_cstr(block, "text", error != NULL ? error : "MCP tool call failed");
                pi_json_array_push(*result_content, block);
                free(error);
                return 0;
            }
            free(error);
            pi_json *content = pi_json_object_get(result, "content");
            pi_json *converted = pi_json_new_array();
            if (content != NULL && content->type == PI_JSON_ARRAY) {
                for (size_t b = 0; b < content->u.array.count; ++b) {
                    pi_json *block = content->u.array.items[b];
                    const char *btype = pi_json_value_string(block, "type", "");
                    if (strcmp(btype, "text") == 0) {
                        pi_json_array_push(converted, pi_json_copy(block));
                    } else if (strcmp(btype, "image") == 0) {
                        pi_json *image = pi_json_new_object();
                        pi_json_object_set_cstr(image, "type", "image");
                        pi_json_object_set_cstr(image, "data", pi_json_value_string(block, "data", ""));
                        pi_json_object_set_cstr(image, "mimeType", pi_json_value_string(block, "mimeType", "image/png"));
                        pi_json_array_push(converted, image);
                    } else if (strcmp(btype, "resource") == 0) {
                        pi_json *text = pi_json_new_object();
                        pi_json_object_set_cstr(text, "type", "text");
                        pi_json *resource = pi_json_object_get(block, "resource");
                        pi_json_object_set_cstr(text, "text", resource != NULL ? pi_json_value_string(resource, "text", "") : "");
                        pi_json_array_push(converted, text);
                    }
                }
            }
            *result_content = converted;
            *is_error = pi_json_value_bool(result, "isError", 0);
            pi_json *structured = pi_json_object_get(result, "structuredContent");
            if (structured != NULL) {
                *result_details = pi_json_new_object();
                pi_json_object_set(*result_details, "structuredContent", pi_json_copy(structured));
            }
            pi_json_free(result);
            return 0;
        }
    }
    if (strcmp(tool_name, "list_mcp_resources") == 0 ||
        strcmp(tool_name, "list_mcp_resource_templates") == 0 ||
        strcmp(tool_name, "read_mcp_resource") == 0) {
        const char *wanted_server = pi_json_value_string(args, "server", NULL);
        if (strcmp(tool_name, "read_mcp_resource") == 0) {
            const char *uri = pi_json_value_string(args, "uri", NULL);
            if (uri == NULL) {
                *is_error = true;
                *result_content = pi_json_new_array();
                pi_json *block = pi_json_new_object();
                pi_json_object_set_cstr(block, "type", "text");
                pi_json_object_set_cstr(block, "text", "read_mcp_resource requires uri");
                pi_json_array_push(*result_content, block);
                return 0;
            }
            for (size_t i = 0; i < runtime->mcp_count; ++i) {
                if (wanted_server != NULL && strcmp(runtime->mcp[i].name, wanted_server) != 0) continue;
                pi_json *res = NULL;
                char *error = NULL;
                if (pi_mcp_client_read_resource(runtime->mcp[i].client, uri, &res, &error) == 0) {
                    char *text = pi_json_dump(res, -1, NULL);
                    *result_content = pi_json_new_array();
                    pi_json *block = pi_json_new_object();
                    pi_json_object_set_cstr(block, "type", "text");
                    pi_json_object_set_cstr(block, "text", text != NULL ? text : "{}");
                    pi_json_array_push(*result_content, block);
                    free(text);
                    pi_json_free(res);
                    free(error);
                    return 0;
                }
                free(error);
            }
            *is_error = true;
            *result_content = pi_json_new_array();
            pi_json *block = pi_json_new_object();
            pi_json_object_set_cstr(block, "type", "text");
            pi_json_object_set_cstr(block, "text", "MCP resource not found");
            pi_json_array_push(*result_content, block);
            return 0;
        }
        pi_json *all = pi_json_new_array();
        for (size_t i = 0; i < runtime->mcp_count; ++i) {
            if (wanted_server != NULL && strcmp(runtime->mcp[i].name, wanted_server) != 0) continue;
            pi_json *items = NULL;
            char *error = NULL;
            int rc = strcmp(tool_name, "list_mcp_resources") == 0
                ? pi_mcp_client_list_resources(runtime->mcp[i].client, &items, &error)
                : pi_mcp_client_list_resource_templates(runtime->mcp[i].client, &items, &error);
            if (rc == 0) {
                pi_json *entry = pi_json_new_object();
                pi_json_object_set_cstr(entry, "server", runtime->mcp[i].name);
                pi_json_object_set(entry, "items", items != NULL ? items : pi_json_new_array());
                pi_json_array_push(all, entry);
            }
            free(error);
        }
        char *text = pi_json_dump(all, -1, NULL);
        pi_json_free(all);
        *result_content = pi_json_new_array();
        pi_json *block = pi_json_new_object();
        pi_json_object_set_cstr(block, "type", "text");
        pi_json_object_set_cstr(block, "text", text != NULL ? text : "[]");
        pi_json_array_push(*result_content, block);
        free(text);
        return 0;
    }
    pi_ca_tool_context_t context;
    memset(&context, 0, sizeof(context));
    context.cwd = runtime->cwd;
    context.codemode_store = runtime->codemode_store;
    context.verbose = runtime->options->verbose;
    context.call_tool = runtime_tool_callback;
    context.tool_user_data = runtime;
    pi_json *all_tools = pi_ca_tools_definitions(NULL, NULL);
    for (size_t ci = 0; ci < runtime->mcp_count; ++ci) {
        const pi_ca_mcp_connection_t *conn = &runtime->mcp[ci];
        if (conn->tools == NULL || conn->tools->type != PI_JSON_ARRAY) continue;
        for (size_t ti = 0; ti < conn->tools->u.array.count; ++ti) {
            const pi_json *tool = conn->tools->u.array.items[ti];
            const char *mcp_tool_name = pi_json_value_string(tool, "name", "");
            const char *exposure = runtime_mcp_effective_exposure(conn, mcp_tool_name);
            if (strcmp(exposure, "hidden") == 0) continue;
            char *full = pi_mcp_tool_full_name(conn->name, mcp_tool_name);
            if (!mcp_tool_selected(runtime->options, full)) { free(full); continue; }
            pi_json *entry = pi_json_new_object();
            pi_json_object_set_cstr(entry, "name", full);
            pi_json_object_set(entry, "description", pi_json_new_cstr(pi_json_value_string(tool, "description", "")));
            pi_json *schema = pi_mcp_normalize_input_schema(pi_json_object_get(tool, "inputSchema"));
            pi_json_object_set(entry, "parameters", schema);
            pi_json_array_push(all_tools, entry);
            free(full);
        }
    }
    context.all_tools = all_tools;
    pi_json *store_before = strcmp(tool_name, "codemode") == 0 ? pi_json_copy(runtime->codemode_store) : NULL;
    pi_ca_tool_result_t result;
    char *error = NULL;
    pi_ca_tools_execute(tool_name, args, &context, &result, &error);
    if (strcmp(tool_name, "tool_search") == 0 && error == NULL) {
        const char *query = pi_json_value_string(args, "query", "");
        size_t tool_count = 0;
        const pi_ca_tool_def_t *tools_list = pi_ca_tools_all(&tool_count);
        bool changed = false;
        char *lower_q = pi_str_lower(query);
        for (size_t i = 0; i < tool_count; ++i) {
            if (strcmp(tools_list[i].name, "tool_search") == 0) continue;
            if (pi_strlist_contains(&runtime->loaded_tools, tools_list[i].name)) continue;
            char *hay = pi_asprintf("%s %s", tools_list[i].name, tools_list[i].description);
            char *lower_h = pi_str_lower(hay);
            free(hay);
            bool match = strstr(lower_h, lower_q) != NULL || pi_fuzzy_match(lower_q, lower_h).matches;
            free(lower_h);
            if (!match) continue;
            pi_strlist_push(&runtime->loaded_tools, tools_list[i].name);
            pi_json *params = pi_json_parse(tools_list[i].parameters_json, strlen(tools_list[i].parameters_json), NULL);
            if (runtime->agent != NULL) pi_agent_set_tool(runtime->agent, tools_list[i].name, tools_list[i].description, params);
            pi_json_free(params);
            changed = true;
        }
        pi_buf_t mcp_matches;
        pi_buf_init(&mcp_matches);
        for (size_t ci = 0; ci < runtime->mcp_count; ++ci) {
            const pi_ca_mcp_connection_t *conn = &runtime->mcp[ci];
            if (conn->tools == NULL || conn->tools->type != PI_JSON_ARRAY) continue;
            for (size_t ti = 0; ti < conn->tools->u.array.count; ++ti) {
                const pi_json *tool = conn->tools->u.array.items[ti];
                const char *mcp_tool_name = pi_json_value_string(tool, "name", "");
                if (strcmp(runtime_mcp_effective_exposure(conn, mcp_tool_name), "deferred") != 0) continue;
                if (!pi_mcp_input_schema_declarable(pi_json_object_get(tool, "inputSchema"))) continue;
                char *full = pi_mcp_tool_full_name(conn->name, mcp_tool_name);
                if (!mcp_tool_selected(runtime->options, full) || pi_strlist_contains(&runtime->loaded_tools, full)) {
                    free(full);
                    continue;
                }
                const char *description = pi_json_value_string(tool, "description", "");
                char *hay = pi_asprintf("%s %s", full, description);
                char *lower_h = pi_str_lower(hay);
                free(hay);
                bool match = strstr(lower_h, lower_q) != NULL || pi_fuzzy_match(lower_q, lower_h).matches;
                free(lower_h);
                if (!match) { free(full); continue; }
                pi_strlist_push(&runtime->loaded_tools, full);
                pi_json *params = pi_mcp_normalize_input_schema(pi_json_object_get(tool, "inputSchema"));
                if (runtime->agent != NULL) pi_agent_set_tool(runtime->agent, full, description, params);
                pi_json_free(params);
                if (mcp_matches.len > 0) pi_buf_append_char(&mcp_matches, '\n');
                pi_buf_appendf(&mcp_matches, "- %s: %s", full, description);
                changed = true;
                free(full);
            }
        }
        if (mcp_matches.len > 0 && result.content != NULL && result.content->type == PI_JSON_ARRAY && result.content->u.array.count > 0) {
            pi_json *first = result.content->u.array.items[0];
            if (first != NULL && strcmp(pi_json_value_string(first, "type", ""), "text") == 0) {
                const char *existing = pi_json_value_string(first, "text", "");
                char *combined = NULL;
                if (existing[0] == '\0' || strcmp(existing, "No matching tools") == 0) {
                    combined = pi_strdup(pi_buf_cstr(&mcp_matches));
                } else {
                    combined = pi_asprintf("%s\n%s", existing, pi_buf_cstr(&mcp_matches));
                }
                pi_json_object_set_cstr(first, "text", combined);
                free(combined);
            }
        }
        pi_buf_free(&mcp_matches);
        free(lower_q);
        if (changed) {
            pi_json *tools_json = pi_json_new_array();
            for (size_t i = 0; i < runtime->loaded_tools.count; ++i) pi_json_array_push_cstr(tools_json, runtime->loaded_tools.items[i]);
            pi_json *data = pi_json_new_object();
            pi_json_object_set(data, "tools", tools_json);
            pi_ca_session_append_custom(runtime->session, "tool-search-loaded", data);
            pi_json_free(data);
        }
    }
    if (error != NULL && (result.content == NULL || result.content->u.array.count == 0)) {
        pi_json_free(result.content);
        result.content = pi_json_new_array();
        pi_json *block = pi_json_new_object();
        pi_json_object_set_cstr(block, "type", "text");
        pi_json_object_set_cstr(block, "text", error);
        pi_json_array_push(result.content, block);
        result.is_error = true;
    }
    free(error);
    *result_content = result.content;
    *result_details = result.details;
    *is_error = result.is_error;
    if (store_before != NULL) {
        pi_json *set = pi_json_new_object();
        pi_json *del = pi_json_new_array();
        if (runtime->codemode_store != NULL && runtime->codemode_store->type == PI_JSON_OBJECT) {
            for (size_t i = 0; i < runtime->codemode_store->u.object.count; ++i) {
                const pi_json_pair *pair = &runtime->codemode_store->u.object.pairs[i];
                pi_json *old = pi_json_object_get(store_before, pair->key);
                if (old == NULL || !pi_json_equal(old, pair->value)) {
                    pi_json_object_set(set, pair->key, pi_json_copy(pair->value));
                }
            }
            for (size_t i = 0; i < store_before->u.object.count; ++i) {
                const pi_json_pair *pair = &store_before->u.object.pairs[i];
                if (!pi_json_has(runtime->codemode_store, pair->key)) pi_json_array_push_cstr(del, pair->key);
            }
        }
        if (pi_json_object_count(set) > 0 || pi_json_array_count(del) > 0) {
            pi_json *data = pi_json_new_object();
            pi_json_object_set(data, "set", set);
            pi_json_object_set(data, "delete", del);
            pi_ca_session_append_custom(runtime->session, "codemode-store", data);
            pi_json_free(data);
        } else {
            pi_json_free(set);
            pi_json_free(del);
        }
        pi_json_free(store_before);
    }
    pi_json_free(all_tools);
    return 0;
}

static int runtime_agent_event(const char *event_type, const pi_json *event, void *user_data) {
    pi_ca_runtime_t *runtime = user_data;
    if (runtime->abort_requested && pi_agent_is_streaming(runtime->agent)) {
        pi_agent_abort(runtime->agent);
    }
    if (strcmp(event_type, "message_end") == 0) {
        pi_json *message = pi_json_object_get(event, "message");
        if (message != NULL) {
            const char *role = pi_json_value_string(message, "role", "");
            pthread_mutex_lock(&runtime->state_mutex);
            if (strcmp(role, "user") == 0 || strcmp(role, "assistant") == 0 || strcmp(role, "toolResult") == 0) {
                pi_ca_session_append_message(runtime->session, message);
            }
            if (strcmp(role, "assistant") == 0) {
                pi_json_free(runtime->last_assistant);
                runtime->last_assistant = pi_json_copy(message);
                const char *stop = pi_json_value_string(message, "stopReason", "");
                if (strcmp(stop, "error") == 0) {
                    free(runtime->last_error);
                    runtime->last_error = pi_strdup(pi_json_value_string(message, "errorMessage", "Provider error"));
                }
            }
            pthread_mutex_unlock(&runtime->state_mutex);
        }
    }
    if (strcmp(event_type, "tool_execution_start") == 0 || strcmp(event_type, "tool_execution_end") == 0 ||
        strcmp(event_type, "message_update") == 0) {
        /* forwarded below */
    }
    pi_json *copy = pi_json_copy(event);
    if (copy == NULL) copy = pi_json_new_object();
    pi_ca_runtime_emit(runtime, event_type, copy);
    return 0;
}

static pi_ai_model_t *runtime_resolve_model_pattern(pi_ca_runtime_t *runtime, const char *pattern, char **thinking_out, char **error) {
    char *clean = pi_strdup(pattern != NULL ? pattern : "");
    if (thinking_out != NULL) *thinking_out = NULL;
    char *colon = strrchr(clean, ':');
    if (colon != NULL && strchr(colon, '/') == NULL) {
        const char *suffix = colon + 1;
        if (valid_thinking_level(suffix)) {
            if (thinking_out != NULL) *thinking_out = pi_strdup(suffix);
            *colon = '\0';
        }
    }
    pi_ai_model_t *model = pi_ca_catalog_find(&runtime->catalog, clean, runtime->options->provider,
                                              runtime->api_key, NULL, error);
    free(clean);
    return model;
}

static pi_ai_model_t *runtime_pick_default_model(pi_ca_runtime_t *runtime) {
    const char *default_model = pi_ca_settings_string(&runtime->settings, "defaultModel", NULL);
    const char *default_provider = pi_ca_settings_string(&runtime->settings, "defaultProvider", NULL);
    if (default_model != NULL && default_model[0] != '\0') {
        char *error = NULL;
        pi_ai_model_t *model = pi_ca_catalog_find(&runtime->catalog, default_model, default_provider,
                                                  runtime->api_key, NULL, &error);
        free(error);
        if (model != NULL) return model;
    }
    const char *env_provider = getenv("PI_PROVIDER");
    const char *env_model = getenv("PI_MODEL");
    if (env_provider != NULL && env_model != NULL) {
        char *error = NULL;
        pi_ai_model_t *model = pi_ca_catalog_find(&runtime->catalog, env_model, env_provider,
                                                  runtime->api_key, NULL, &error);
        free(error);
        if (model != NULL) return model;
    }
    static const struct { const char *provider; const char *model; } defaults[] = {
        {"amazon-bedrock", "us.anthropic.claude-opus-5-5"},
        {"ant-ling", "Ling-3.1-flash"},
        {"anthropic", "claude-opus-5-5"},
        {"openai", "gpt-6.2-sol"},
        {"azure", "gpt-6.2-sol"},
        {"openai-codex", "gpt-6.2-sol"},
        {"radius", "deepseek-v4.1-flash"},
        {"nvidia", "nvidia/nemotron-3.5-super-vl-120b-a12b"},
        {"deepseek", "deepseek-v4-pro"},
        {"google", "gemini-4-argon"},
        {"google-vertex", "gemini-4-argon"},
        {"google-ai-ultra", "gemini-helium"},
        {"github-copilot", "gpt-6.1-sol"},
        {"openrouter", "moonshotai/kimi-k2.7-code"},
        {"vercel-ai-gateway", "zai/glm-5.3"},
        {"xai", "grok-4.7"},
        {"groq", "openai/gpt-oss-120b"},
        {"cerebras", "gpt-oss-120b"},
        {"zai", "glm-5.3"},
        {"zai-coding-cn", "glm-5.3"},
        {"mistral", "mistral-medium-latest"},
        {"minimax", "MiniMax-M3"},
        {"minimax-cn", "MiniMax-M3"},
        {"moonshotai", "kimi-k2.7-code"},
        {"moonshotai-cn", "kimi-k2.7-code"},
        {"huggingface", "moonshotai/Kimi-K2.7-Code"},
        {"fireworks", "accounts/fireworks/models/kimi-k3"},
        {"together", "moonshotai/Kimi-K3"},
        {"baseten", "zai-org/GLM-5.3"},
        {"opencode", "kimi-k3.1-pro"},
        {"opencode-go", "kimi-k3.1-pro"},
        {"kimi-coding", "kimi-for-coding"},
        {"meta", "muse-spark-1.3"},
        {"cloudflare-workers-ai", "@cf/zai-org/glm-5.3"},
        {"cloudflare-ai-gateway", "workers-ai/@cf/zai-org/glm-5.3"},
        {"qwen-token-plan", "qwen3.8-max"},
        {"qwen-token-plan-cn", "qwen3.8-max"},
        {"qwen-token-plan-individual", "qwen3.8-max"},
        {"qwen-token-plan-individual-cn", "qwen3.8-max"},
        {"xiaomi", "mimo-v2.6-pro"},
        {"xiaomi-token-plan-cn", "mimo-v2.6-pro"},
        {"xiaomi-token-plan-ams", "mimo-v2.6-pro"},
        {"xiaomi-token-plan-sgp", "mimo-v2.6-pro"},
        {NULL, NULL}
    };
    for (size_t i = 0; defaults[i].provider != NULL; ++i) {
        char *key = pi_ca_catalog_api_key(&runtime->catalog, defaults[i].provider, runtime->api_key);
        if (key != NULL && key[0] != '\0') {
            pi_ai_model_t *model = pi_ai_model_find_exact(&runtime->catalog.models, defaults[i].provider, defaults[i].model);
            if (model != NULL) {
                free(key);
                return pi_ai_model_copy(model);
            }
        }
        free(key);
    }
    const char *env_base = getenv("PITH_BASE_URL");
    if (env_base != NULL && env_base[0] != '\0') {
        const char *env_model_name = getenv("PITH_MODEL");
        const char *provider_name = env_provider != NULL && env_provider[0] != '\0' ? env_provider : "custom";
        pi_ai_model_t *custom = pi_ca_catalog_custom(&runtime->catalog, provider_name,
                                                     env_model_name != NULL ? env_model_name : "default",
                                                     runtime->api_key, env_base);
        if (custom != NULL) return custom;
    }
    return NULL;
}

static char *select_initial_session_path(pi_ca_runtime_t *runtime, char **error) {
    const pi_ca_cli_options_t *options = runtime->options;
    if (options->fork_arg != NULL) {
        char *source = NULL;
        if (pi_path_is_absolute(options->fork_arg) || pi_path_exists(options->fork_arg) ||
            strchr(options->fork_arg, '/') != NULL || pi_str_endswith(options->fork_arg, ".jsonl")) {
            source = pi_path_absolute(options->fork_arg);
            if (!pi_path_exists(source)) {
                free(source);
                source = NULL;
            }
        }
        if (source == NULL) source = pi_ca_session_find_path(runtime->cwd, runtime->agent_dir,
                                                             options->session_dir, options->fork_arg, error);
        if (source == NULL) return NULL;
        pi_ca_session_t *original = pi_ca_session_load(source, NULL);
        if (original == NULL) {
            if (error != NULL) *error = pi_asprintf("Invalid session file: %s", source);
            free(source);
            return NULL;
        }
        pi_ca_session_t *forked = pi_ca_session_fork(original, runtime->cwd, runtime->session_dir,
                                                     runtime->agent_dir, options->session_id_arg,
                                                     options->name, error);
        pi_ca_session_free(original);
        free(source);
        if (forked == NULL) return NULL;
        runtime->session = forked;
        return pi_strdup(pi_ca_session_path(forked));
    }
    if (options->session_arg != NULL) {
        const char *arg = options->session_arg;
        bool path_like = pi_path_is_absolute(arg) || strchr(arg, '/') != NULL ||
                         pi_str_endswith(arg, ".jsonl") || arg[0] == '.' || pi_path_exists(arg);
        char *path = NULL;
        if (path_like) {
            path = pi_path_absolute(arg);
            if (pi_path_exists(path)) {
                struct stat st;
                stat(path, &st);
                if (st.st_size == 0) {
                    pi_ca_session_options_t sopts;
                    memset(&sopts, 0, sizeof(sopts));
                    sopts.session_path = path;
                    sopts.cwd = runtime->cwd;
                    sopts.session_id = options->session_id_arg;
                    sopts.name = options->name;
                    runtime->session = pi_ca_session_new(&sopts);
                    return path;
                }
                runtime->session = pi_ca_session_load(path, options->cwd);
                if (runtime->session == NULL) {
                    if (error != NULL) *error = pi_asprintf("Session file is not a valid pi session: %s", path);
                    free(path);
                    return NULL;
                }
                return path;
            }
            pi_ca_session_options_t sopts;
            memset(&sopts, 0, sizeof(sopts));
            sopts.session_path = path;
            sopts.cwd = runtime->cwd;
            sopts.session_id = options->session_id_arg;
            sopts.name = options->name;
            runtime->session = pi_ca_session_new(&sopts);
            return path;
        }
        char *local_dir = options->session_dir != NULL && options->session_dir[0] != '\0'
            ? pi_strdup(options->session_dir)
            : pi_ca_default_session_dir(runtime->cwd, runtime->agent_dir);
        char *local_error = NULL;
        path = pi_ca_session_find_path(runtime->cwd, runtime->agent_dir, local_dir, arg, &local_error);
        free(local_error);
        free(local_dir);
        if (path == NULL) {
            char *global_path = pi_ca_session_find_path(runtime->cwd, runtime->agent_dir, options->session_dir, arg, error);
            if (global_path == NULL) return NULL;
            bool custom_dir = options->session_dir != NULL && options->session_dir[0] != '\0';
            if (!custom_dir) {
                pi_ca_session_t *original = pi_ca_session_load(global_path, NULL);
                const char *original_cwd = original != NULL ? pi_ca_session_cwd(original) : "";
                printf("Session found in different project: %s\n", original_cwd);
                fflush(stdout);
                printf("Fork this session into current directory? [y/N] ");
                fflush(stdout);
                char answer[128];
                if (fgets(answer, sizeof(answer), stdin) == NULL) answer[0] = '\0';
                char *trimmed_answer = pi_str_trim(answer);
                bool yes = strcasecmp(trimmed_answer, "y") == 0 || strcasecmp(trimmed_answer, "yes") == 0;
                if (!yes) {
                    printf("Aborted.\n");
                    fflush(stdout);
                    pi_ca_session_free(original);
                    free(global_path);
                    runtime->session_aborted = true;
                    if (error != NULL) *error = pi_strdup("Aborted.");
                    return NULL;
                }
                if (original == NULL) {
                    if (error != NULL) *error = pi_asprintf("Invalid session file: %s", global_path);
                    free(global_path);
                    return NULL;
                }
                pi_ca_session_t *forked = pi_ca_session_fork(original, runtime->cwd, runtime->session_dir,
                                                             runtime->agent_dir, NULL, options->name, error);
                pi_ca_session_free(original);
                free(global_path);
                if (forked == NULL) return NULL;
                runtime->session = forked;
                return pi_strdup(pi_ca_session_path(forked));
            }
            path = global_path;
        }
        runtime->session = pi_ca_session_load(path, options->cwd);
        if (runtime->session == NULL) {
            if (error != NULL) *error = pi_asprintf("Invalid session file: %s", path);
            free(path);
            return NULL;
        }
        return path;
    }
    if (options->continue_session || options->resume_session) {
        char *path = pi_ca_session_continue_path(runtime->cwd, runtime->agent_dir, runtime->session_dir);
        if (path != NULL) {
            runtime->session = pi_ca_session_load(path, options->continue_session && !options->resume_session ? runtime->cwd : options->cwd);
            if (runtime->session != NULL) return path;
            free(path);
        }
    }
    if (options->session_id_arg != NULL) {
        char *path = pi_ca_session_find_path(runtime->cwd, runtime->agent_dir, options->session_dir,
                                             options->session_id_arg, NULL);
        if (path != NULL && pi_path_exists(path)) {
            runtime->session = pi_ca_session_load(path, options->cwd);
            if (runtime->session != NULL) return path;
            free(path);
        } else {
            free(path);
        }
    }
    pi_ca_session_options_t sopts;
    memset(&sopts, 0, sizeof(sopts));
    sopts.no_session = options->no_session;
    sopts.session_dir = runtime->session_dir;
    sopts.agent_dir = runtime->agent_dir;
    sopts.session_id = options->session_id_arg;
    sopts.name = options->name;
    sopts.cwd = runtime->cwd;
    runtime->session = pi_ca_session_new(&sopts);
    if (runtime->session == NULL) {
        if (error != NULL) *error = pi_strdup("Could not create session");
        return NULL;
    }
    return pi_strdup(pi_ca_session_path(runtime->session));
}

static bool settings_tool_name_matches(const char *pattern, const char *name, bool signed_entry) {
    if (!signed_entry) return strcmp(pattern, name) == 0;
    if (strchr(pattern, '*') == NULL) return strcmp(pattern, name) == 0;
    if (pi_fuzzy_match(pattern, name).matches && strchr(pattern, '*') != NULL) {
        const char *star = strchr(pattern, '*');
        size_t prefix = (size_t)(star - pattern);
        if (strncmp(pattern, name, prefix) == 0) return true;
    }
    if (strcmp(pattern, "*") == 0) return true;
    return false;
}

static void apply_settings_tool_list(pi_ca_tool_selection_t *selection, const pi_json *array) {
    if (array == NULL) return;
    if (array->type != PI_JSON_ARRAY) {
        memset(selection, 0, sizeof(*selection));
        return;
    }
    if (array->u.array.count == 0) {
        memset(selection, 0, sizeof(*selection));
        return;
    }
    bool has_plain = false;
    for (size_t i = 0; i < array->u.array.count; ++i) {
        const pi_json *item = array->u.array.items[i];
        if (item == NULL || item->type != PI_JSON_STRING) continue;
        const char *text = item->u.string.ptr;
        if (text[0] != '+' && text[0] != '-') has_plain = true;
    }
    if (has_plain) memset(selection, 0, sizeof(*selection));
    size_t count = 0;
    const pi_ca_tool_def_t *tools = pi_ca_tools_all(&count);
    for (size_t i = 0; i < array->u.array.count; ++i) {
        const pi_json *item = array->u.array.items[i];
        if (item == NULL || item->type != PI_JSON_STRING) continue;
        const char *text = item->u.string.ptr;
        if (text[0] == '\0') continue;
        bool add = true;
        bool signed_entry = false;
        if (text[0] == '+') { text++; signed_entry = true; }
        else if (text[0] == '-') { add = false; text++; signed_entry = true; }
        for (size_t t = 0; t < count; ++t) {
            if (!settings_tool_name_matches(text, tools[t].name, signed_entry)) continue;
            bool *field = NULL;
            if (strcmp(tools[t].name, "read") == 0) field = &selection->read;
            else if (strcmp(tools[t].name, "write") == 0) field = &selection->write;
            else if (strcmp(tools[t].name, "edit") == 0) field = &selection->edit;
            else if (strcmp(tools[t].name, "bash") == 0) field = &selection->bash;
            else if (strcmp(tools[t].name, "powershell") == 0) field = &selection->powershell;
            else if (strcmp(tools[t].name, "grep") == 0) field = &selection->grep;
            else if (strcmp(tools[t].name, "find") == 0) field = &selection->find;
            else if (strcmp(tools[t].name, "ls") == 0) field = &selection->ls;
            else if (strcmp(tools[t].name, "codemode") == 0) field = &selection->codemode;
            else if (strcmp(tools[t].name, "tool_search") == 0) field = &selection->tool_search;
            if (field != NULL) *field = add;
        }
    }
}

static int runtime_reset_tool_selection(pi_ca_runtime_t *runtime, char **error) {
    const pi_ca_cli_options_t *options = runtime->options;
    pi_ca_tool_selection_default(&runtime->selection);
    pi_json *setting_tools = pi_ca_settings_get(&runtime->settings, "defaultTools");
    if (setting_tools != NULL) apply_settings_tool_list(&runtime->selection, setting_tools);
    pi_json_free(setting_tools);
    if (options->tools_list != NULL) {
        if (options->tools_list[0] == '\0' || pi_str_trim_dup(options->tools_list)[0] == '\0') {
            memset(&runtime->selection, 0, sizeof(runtime->selection));
        } else if (pi_ca_tool_selection_apply(&runtime->selection, options->tools_list, true, error) != 0) {
            return -1;
        }
    }
    if (options->no_builtin_tools) pi_ca_tool_selection_disable_builtin(&runtime->selection);
    if (options->no_tools) pi_ca_tool_selection_disable_all(&runtime->selection);
    if (options->exclude_tools != NULL) pi_ca_tool_selection_exclude(&runtime->selection, options->exclude_tools);
    return 0;
}

static bool model_matches_scope_token(const pi_ai_model_t *model, const char *token) {
    if (model == NULL || token == NULL || token[0] == '\0') return false;
    if (token[0] == '=') {
        char *full = pi_asprintf("%s/%s", model->provider != NULL ? model->provider : "",
                                 model->id != NULL ? model->id : "");
        bool matched = pi_str_iequals(full, token + 1);
        free(full);
        return matched;
    }
    char *pattern = pi_strdup(token);
    char *colon = strrchr(pattern, ':');
    if (colon != NULL && valid_thinking_level(colon + 1)) *colon = '\0';
    char *full = pi_asprintf("%s/%s", model->provider != NULL ? model->provider : "",
                             model->id != NULL ? model->id : "");
    char *hay = pi_asprintf("%s/%s %s", model->provider != NULL ? model->provider : "",
                            model->id != NULL ? model->id : "", model->name != NULL ? model->name : "");
    char *lower_hay = pi_str_lower(hay);
    char *lower_pattern = pi_str_lower(pattern);
    bool matched = false;
    if (pi_glob_has_magic(pattern)) {
        if (pi_glob_match(pattern, model->id != NULL ? model->id : "", PI_GLOB_CASE_INSENSITIVE) ||
            pi_glob_match(pattern, full, PI_GLOB_CASE_INSENSITIVE) ||
            pi_glob_match(pattern, hay, PI_GLOB_CASE_INSENSITIVE)) matched = true;
    } else if (strstr(lower_hay, lower_pattern) != NULL || pi_fuzzy_match(lower_pattern, lower_hay).matches) {
        matched = true;
    }
    free(full);
    free(hay);
    free(lower_hay);
    free(lower_pattern);
    free(pattern);
    return matched;
}

bool pi_ca_model_matches_scope_token(const pi_ai_model_t *model, const char *token) {
    return model_matches_scope_token(model, token);
}

size_t pi_ca_runtime_scoped_models(const pi_ca_runtime_t *runtime, const pi_ai_model_t ***out) {
    const pi_ai_model_t **items = NULL;
    size_t count = 0, cap = 0;
    if (out != NULL) *out = NULL;
    if (runtime == NULL || out == NULL) return 0;
    const char *scope = runtime->models_scope;
    if (scope == NULL || scope[0] == '\0') {
        for (size_t i = 0; i < runtime->catalog.models.count; ++i) {
            if (count == cap) {
                cap = cap == 0 ? 32 : cap * 2;
                items = pi_realloc(items, cap * sizeof(*items));
            }
            items[count++] = &runtime->catalog.models.items[i];
        }
    } else {
        pi_strlist_t tokens;
        pi_strlist_init(&tokens);
        pi_glob_split_patterns(scope, &tokens);
        for (size_t t = 0; t < tokens.count; ++t) {
            for (size_t i = 0; i < runtime->catalog.models.count; ++i) {
                const pi_ai_model_t *candidate = &runtime->catalog.models.items[i];
                if (!model_matches_scope_token(candidate, tokens.items[t])) continue;
                bool seen = false;
                for (size_t k = 0; k < count; ++k) {
                    if (strcmp(items[k]->provider, candidate->provider) == 0 &&
                        strcmp(items[k]->id, candidate->id) == 0) { seen = true; break; }
                }
                if (seen) continue;
                if (count == cap) {
                    cap = cap == 0 ? 32 : cap * 2;
                    items = pi_realloc(items, cap * sizeof(*items));
                }
                items[count++] = candidate;
            }
        }
        pi_strlist_free(&tokens);
    }
    *out = items;
    return count;
}

static void runtime_scan_session_selection(const pi_ca_runtime_t *runtime,
                                           char **model_provider, char **model_id,
                                           char **thinking_level) {
    if (model_provider != NULL) *model_provider = NULL;
    if (model_id != NULL) *model_id = NULL;
    if (thinking_level != NULL) *thinking_level = NULL;
    if (runtime == NULL || runtime->session == NULL) return;
    pi_json *path = pi_ca_session_active_path(runtime->session);
    for (size_t i = 0; i < path->u.array.count; ++i) {
        pi_json *entry = path->u.array.items[i];
        const char *type = pi_json_value_string(entry, "type", "");
        if (strcmp(type, "model_change") == 0) {
            const char *provider = pi_json_value_string(entry, "provider", NULL);
            const char *id = pi_json_value_string(entry, "modelId", NULL);
            if (provider != NULL && id != NULL) {
                free(*model_provider);
                free(*model_id);
                *model_provider = pi_strdup(provider);
                *model_id = pi_strdup(id);
            }
        } else if (strcmp(type, "thinking_level_change") == 0) {
            const char *level = pi_json_value_string(entry, "thinkingLevel", NULL);
            if (level != NULL) {
                free(*thinking_level);
                *thinking_level = pi_strdup(level);
            }
        }
    }
    pi_json_free(path);
}

int pi_ca_runtime_init(pi_ca_runtime_t *runtime, const pi_ca_cli_options_t *options, char **error) {
    pi_ca_runtime_init_struct(runtime);
    runtime->options = options;
    runtime->telemetry = pi_telemetry_new();
    runtime->codemode_store = pi_json_new_object();
    runtime->cwd = pi_path_absolute(options->cwd != NULL && options->cwd[0] != '\0' ? options->cwd : ".");
    runtime->agent_dir = options->agent_dir != NULL && options->agent_dir[0] != '\0'
        ? pi_path_absolute(options->agent_dir) : pi_ca_default_agent_dir();
    if (options->session_dir != NULL && options->session_dir[0] != '\0') {
        runtime->session_dir = pi_path_absolute(options->session_dir);
    } else if (getenv("PI_CODING_AGENT_SESSION_DIR") != NULL && getenv("PI_CODING_AGENT_SESSION_DIR")[0] != '\0') {
        runtime->session_dir = pi_path_absolute(getenv("PI_CODING_AGENT_SESSION_DIR"));
    }
    runtime->persist_session = !options->no_session;
    const char *explicit_config = options->config_path != NULL ? options->config_path : options->config_file_legacy;
    pi_ca_settings_init(&runtime->settings, runtime->cwd, runtime->agent_dir, explicit_config,
                        options->approve, options->no_approve);
    if (runtime->session_dir == NULL) {
        const char *setting_dir = pi_ca_settings_string(&runtime->settings, "sessionDir", NULL);
        if (setting_dir != NULL && setting_dir[0] != '\0') {
            runtime->session_dir = pi_path_absolute(setting_dir);
        }
    }
    if (chdir(runtime->cwd) != 0) {
        if (error != NULL) *error = pi_asprintf("Cannot change to working directory: %s", runtime->cwd);
        return -1;
    }
    if (options->session_id_arg != NULL && !pi_ca_session_valid_id(options->session_id_arg)) {
        if (error != NULL) *error = pi_strdup("Session id must be non-empty, contain only alphanumeric characters, '-', '_', and '.', and start and end with an alphanumeric character");
        return -1;
    }
    char *selected_path = select_initial_session_path(runtime, error);
    free(selected_path);
    if (runtime->session == NULL) return -1;
    const char *session_cwd = pi_ca_session_cwd(runtime->session);
    if (options->cwd == NULL && session_cwd != NULL && session_cwd[0] != '\0' && strcmp(session_cwd, runtime->cwd) != 0) {
        free(runtime->cwd);
        runtime->cwd = pi_path_absolute(session_cwd);
        chdir(runtime->cwd);
        pi_ca_settings_free(&runtime->settings);
        pi_ca_settings_init(&runtime->settings, runtime->cwd, runtime->agent_dir, explicit_config,
                            options->approve, options->no_approve);
    }
    if (options->name != NULL && options->name[0] != '\0') {
        if (strcmp(pi_ca_session_name(runtime->session), options->name) != 0) {
            pi_ca_session_append_session_info(runtime->session, options->name);
        }
    }
    pi_ca_catalog_init(&runtime->catalog, runtime->agent_dir);
    runtime->api_key = options->api_key != NULL ? pi_strdup(options->api_key) : NULL;
    char *recorded_provider = NULL;
    char *recorded_model = NULL;
    char *recorded_thinking = NULL;
    runtime_scan_session_selection(runtime, &recorded_provider, &recorded_model, &recorded_thinking);
    free(runtime->models_scope);
    if (options->models_scope != NULL && options->models_scope[0] != '\0') {
        runtime->models_scope = pi_strdup(options->models_scope);
    } else {
        runtime->models_scope = runtime_settings_models_scope(&runtime->settings);
    }
    char *model_thinking = NULL;
    if (options->model != NULL && options->model[0] != '\0') {
        runtime->model = runtime_resolve_model_pattern(runtime, options->model, &model_thinking, error);
        if (runtime->model == NULL) {
            free(recorded_provider); free(recorded_model); free(recorded_thinking);
            return -1;
        }
    } else if (runtime->models_scope != NULL && runtime->models_scope[0] != '\0') {
        const pi_ai_model_t **scoped = NULL;
        size_t scoped_count = pi_ca_runtime_scoped_models(runtime, &scoped);
        for (size_t i = 0; i < scoped_count; ++i) {
            const pi_ai_model_t *candidate = scoped[i];
            char *key = pi_ca_catalog_api_key(&runtime->catalog, candidate->provider, runtime->api_key);
            bool available = key != NULL && key[0] != '\0';
            free(key);
            if (available) {
                runtime->model = pi_ai_model_copy(candidate);
                break;
            }
        }
        free(scoped);
        if (runtime->model == NULL && !options->interactive && !(options->mode != NULL && strcmp(options->mode, "rpc") == 0)) {
            if (error != NULL) {
                if (options->models_scope != NULL && options->models_scope[0] != '\0') {
                    *error = pi_asprintf("No available models match --models: %s", options->models_scope);
                } else {
                    *error = pi_asprintf("No available models match enabledModels: %s", runtime->models_scope);
                }
            }
            free(recorded_provider); free(recorded_model); free(recorded_thinking);
            return -1;
        }
    } else if (recorded_provider != NULL && recorded_model != NULL) {
        pi_ai_model_t *recorded = pi_ai_model_find_exact(&runtime->catalog.models, recorded_provider, recorded_model);
        if (recorded != NULL) runtime->model = pi_ai_model_copy(recorded);
        else runtime->model = runtime_pick_default_model(runtime);
    } else {
        runtime->model = runtime_pick_default_model(runtime);
    }
    if (runtime->model == NULL && !options->interactive && !(options->mode != NULL && strcmp(options->mode, "rpc") == 0)) {
        if (error != NULL && *error == NULL) *error = pi_strdup("No model configured. Provide --model and --provider or configure credentials.");
        free(recorded_provider); free(recorded_model); free(recorded_thinking);
        return -1;
    }
    if (runtime->model != NULL && (runtime->api_key == NULL || runtime->api_key[0] == '\0')) {
        free(runtime->api_key);
        runtime->api_key = pi_ca_catalog_api_key(&runtime->catalog, runtime->model->provider, NULL);
    }
    const char *thinking = options->thinking;
    if (thinking == NULL || thinking[0] == '\0') thinking = model_thinking;
    if ((thinking == NULL || thinking[0] == '\0') && recorded_thinking != NULL) thinking = recorded_thinking;
    char *per_model_thinking = NULL;
    if ((thinking == NULL || thinking[0] == '\0') && runtime->model != NULL) {
        pi_json *per_model = pi_ca_settings_get(&runtime->settings, "modelThinkingLevels");
        if (per_model != NULL && per_model->type == PI_JSON_OBJECT) {
            char *key = pi_asprintf("%s/%s", runtime->model->provider != NULL ? runtime->model->provider : "",
                                    runtime->model->id != NULL ? runtime->model->id : "");
            const char *stored = pi_json_value_string(per_model, key, NULL);
            if (stored != NULL && stored[0] != '\0') {
                per_model_thinking = pi_strdup(stored);
                thinking = per_model_thinking;
            }
            free(key);
        }
        pi_json_free(per_model);
    }
    if (thinking == NULL || thinking[0] == '\0') {
        thinking = pi_ca_settings_string(&runtime->settings, "defaultThinkingLevel", "medium");
    }
    if (runtime->model == NULL) thinking = "off";
    if (!valid_thinking_level(thinking)) {
        if (error != NULL) *error = pi_asprintf("Invalid thinking level: %s", thinking);
        free(per_model_thinking);
        free(model_thinking);
        return -1;
    }
    thinking = clamp_thinking_level(runtime->model, thinking);
    runtime->thinking_level = pi_strdup(thinking);
    free(per_model_thinking);
    free(model_thinking);
    if (runtime->model != NULL) {
        bool model_recorded = recorded_provider != NULL && recorded_model != NULL &&
                              strcmp(recorded_provider, runtime->model->provider) == 0 &&
                              strcmp(recorded_model, runtime->model->id) == 0;
        if (!model_recorded) {
            pi_ca_session_append_model_change(runtime->session, runtime->model->provider, runtime->model->id);
        }
    }
    if (recorded_thinking == NULL || strcmp(recorded_thinking, runtime->thinking_level) != 0) {
        pi_ca_session_append_thinking_change(runtime->session, runtime->thinking_level);
    }
    free(recorded_provider);
    free(recorded_model);
    free(recorded_thinking);

    runtime_load_resources(runtime);
    if (runtime_reset_tool_selection(runtime, error) != 0) return -1;
    runtime->auto_compaction = pi_ca_settings_bool(&runtime->settings, "compaction.enabled", true);
    runtime_connect_mcp(runtime);
    runtime_load_codemode_store(runtime);
    if (pi_ca_runtime_reload_agent(runtime) != 0) {
        if (error != NULL) *error = pi_strdup("Could not initialize agent");
        return -1;
    }
    return 0;
}

int pi_ca_runtime_rebind_cwd(pi_ca_runtime_t *runtime, const char *cwd, char **error) {
    if (runtime == NULL || runtime->options == NULL) {
        if (error != NULL) *error = pi_strdup("No runtime to rebind");
        return -1;
    }
    if (cwd == NULL || cwd[0] == '\0') {
        if (error != NULL) *error = pi_strdup("No working directory selected");
        return -1;
    }
    char *target = pi_path_absolute(cwd);
    if (!pi_path_is_dir(target)) {
        if (error != NULL) *error = pi_asprintf("Working directory does not exist: %s", target);
        free(target);
        return -1;
    }
    if (runtime->cwd != NULL && strcmp(target, runtime->cwd) == 0) {
        free(target);
        return 0;
    }
    if (chdir(target) != 0) {
        if (error != NULL) *error = pi_asprintf("Cannot change to working directory: %s", target);
        free(target);
        return -1;
    }
    free(runtime->cwd);
    runtime->cwd = target;

    const pi_ca_cli_options_t *options = runtime->options;
    const char *explicit_config = options->config_path != NULL ? options->config_path : options->config_file_legacy;
    pi_ca_settings_free(&runtime->settings);
    pi_ca_settings_init(&runtime->settings, runtime->cwd, runtime->agent_dir, explicit_config,
                        options->approve, options->no_approve);
    if (!(options->models_scope != NULL && options->models_scope[0] != '\0')) {
        free(runtime->models_scope);
        runtime->models_scope = runtime_settings_models_scope(&runtime->settings);
    }
    runtime_load_resources(runtime);
    if (runtime_reset_tool_selection(runtime, error) != 0) return -1;
    runtime->auto_compaction = pi_ca_settings_bool(&runtime->settings, "compaction.enabled", true);
    runtime_disconnect_mcp(runtime);
    runtime_connect_mcp(runtime);
    return 0;
}

void pi_ca_runtime_reload_session_state(pi_ca_runtime_t *runtime) {
    if (runtime == NULL || runtime->session == NULL) return;
    pi_strlist_free(&runtime->loaded_tools);
    pi_strlist_init(&runtime->loaded_tools);
    runtime_load_codemode_store(runtime);
}

void pi_ca_runtime_free(pi_ca_runtime_t *runtime) {
    if (runtime == NULL) return;
    pi_ca_settings_free(&runtime->settings);
    pi_ca_catalog_free(&runtime->catalog);
    pi_ca_resources_free(&runtime->resources);
    pi_ca_session_free(runtime->session);
    pi_ai_model_free(runtime->model);
    pi_agent_free(runtime->agent);
    free(runtime->thinking_level);
    free(runtime->api_key);
    free(runtime->models_scope);
    free(runtime->cwd);
    free(runtime->agent_dir);
    free(runtime->session_dir);
    free(runtime->steering_mode);
    free(runtime->follow_up_mode);
    pi_json_free(runtime->codemode_store);
    pi_strlist_free(&runtime->loaded_tools);
    runtime_disconnect_mcp(runtime);
    free(runtime->last_error);
    pi_json_free(runtime->last_assistant);
    pi_telemetry_free(runtime->telemetry);
    pthread_mutex_destroy(&runtime->output_mutex);
    pthread_mutex_destroy(&runtime->state_mutex);
    pthread_cond_destroy(&runtime->state_cond);
    memset(runtime, 0, sizeof(*runtime));
}

static char *estimate_context_text(pi_ca_runtime_t *runtime) {
    pi_json *messages = pi_ca_session_context_messages(runtime->session);
    pi_buf_t text;
    pi_buf_init(&text);
    for (size_t i = 0; i < messages->u.array.count; ++i) {
        pi_json *msg = messages->u.array.items[i];
        const char *role = pi_json_value_string(msg, "role", "");
        pi_buf_append(&text, role);
        pi_buf_append_char(&text, ':');
        pi_json *content = pi_json_object_get(msg, "content");
        char *body = pi_ai_content_text_alloc(content);
        pi_buf_append(&text, body);
        pi_buf_append_char(&text, '\n');
        free(body);
    }
    pi_json_free(messages);
    return pi_buf_steal(&text);
}

static size_t estimate_content_chars(const pi_json *content) {
    if (content == NULL) return 0;
    if (content->type == PI_JSON_STRING) return content->u.string.len;
    if (content->type != PI_JSON_ARRAY) return 0;
    size_t chars = 0;
    for (size_t i = 0; i < content->u.array.count; ++i) {
        const pi_json *block = content->u.array.items[i];
        const char *type = pi_json_value_string(block, "type", "");
        if (strcmp(type, "text") == 0) {
            const pi_json *value = pi_json_object_get(block, "text");
            if (value != NULL && value->type == PI_JSON_STRING) chars += value->u.string.len;
        } else if (strcmp(type, "image") == 0) {
            chars += 4800;
        }
    }
    return chars;
}

static long long estimate_message_tokens(const pi_json *message) {
    if (message == NULL || message->type != PI_JSON_OBJECT) return 0;
    const char *role = pi_json_value_string(message, "role", "");
    size_t chars = 0;
    if (strcmp(role, "system") == 0) {
        chars += estimate_content_chars(pi_json_object_get(message, "content"));
        const pi_json *sections = pi_json_object_get(message, "sections");
        if (sections != NULL && sections->type == PI_JSON_OBJECT) {
            for (size_t i = 0; i < sections->u.object.count; ++i) {
                const pi_json *value = sections->u.object.pairs[i].value;
                if (value != NULL && value->type == PI_JSON_STRING) chars += value->u.string.len;
            }
        }
        const pi_json *tools_added = pi_json_object_get(message, "toolsAdded");
        if (tools_added != NULL) {
            char *json = pi_json_dump(tools_added, 0, NULL);
            if (json != NULL) {
                chars += strlen(json);
                free(json);
            }
        }
    } else if (strcmp(role, "user") == 0 || strcmp(role, "custom") == 0 ||
               strcmp(role, "toolResult") == 0) {
        chars += estimate_content_chars(pi_json_object_get(message, "content"));
    } else if (strcmp(role, "assistant") == 0) {
        const pi_json *content = pi_json_object_get(message, "content");
        if (content != NULL && content->type == PI_JSON_ARRAY) {
            for (size_t i = 0; i < content->u.array.count; ++i) {
                const pi_json *block = content->u.array.items[i];
                const char *type = pi_json_value_string(block, "type", "");
                if (strcmp(type, "text") == 0) {
                    const pi_json *value = pi_json_object_get(block, "text");
                    if (value != NULL && value->type == PI_JSON_STRING) chars += value->u.string.len;
                } else if (strcmp(type, "thinking") == 0) {
                    const pi_json *value = pi_json_object_get(block, "thinking");
                    if (value != NULL && value->type == PI_JSON_STRING) chars += value->u.string.len;
                } else if (strcmp(type, "toolCall") == 0) {
                    const pi_json *name = pi_json_object_get(block, "name");
                    if (name != NULL && name->type == PI_JSON_STRING) chars += name->u.string.len;
                    const pi_json *arguments = pi_json_object_get(block, "arguments");
                    if (arguments != NULL) {
                        if (arguments->type == PI_JSON_STRING) {
                            chars += arguments->u.string.len;
                        } else {
                            char *json = pi_json_dump(arguments, 0, NULL);
                            if (json != NULL) {
                                chars += strlen(json);
                                free(json);
                            }
                        }
                    }
                }
            }
        }
    } else if (strcmp(role, "bashExecution") == 0) {
        if (pi_json_value_bool(message, "excludeFromContext", 0)) return 0;
        const pi_json *command = pi_json_object_get(message, "command");
        const pi_json *output = pi_json_object_get(message, "output");
        if (command != NULL && command->type == PI_JSON_STRING) chars += command->u.string.len;
        if (output != NULL && output->type == PI_JSON_STRING) chars += output->u.string.len;
    } else if (strcmp(role, "branchSummary") == 0 || strcmp(role, "compactionSummary") == 0) {
        const pi_json *summary = pi_json_object_get(message, "summary");
        if (summary != NULL && summary->type == PI_JSON_STRING) chars += summary->u.string.len;
    }
    return (long long)((chars + 3) / 4);
}

static long long estimate_context_tokens(pi_ca_runtime_t *runtime) {
    pi_json *messages = pi_ca_session_context_messages(runtime->session);
    long long usage_tokens = 0;
    size_t usage_index = SIZE_MAX;
    if (messages != NULL && messages->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < messages->u.array.count; ++i) {
            const pi_json *message = messages->u.array.items[i];
            if (message == NULL || strcmp(pi_json_value_string(message, "role", ""), "assistant") != 0) continue;
            const char *stop = pi_json_value_string(message, "stopReason", "");
            if (strcmp(stop, "aborted") == 0 || strcmp(stop, "error") == 0) continue;
            const pi_json *usage = pi_json_object_get(message, "usage");
            if (usage == NULL || usage->type != PI_JSON_OBJECT) continue;
            long long total = pi_json_value_int(usage, "totalTokens", 0);
            if (total <= 0) {
                total = pi_json_value_int(usage, "input", 0) + pi_json_value_int(usage, "output", 0) +
                        pi_json_value_int(usage, "cacheRead", 0) + pi_json_value_int(usage, "cacheWrite", 0);
            }
            if (total > 0) {
                usage_tokens = total;
                usage_index = i;
            }
        }
    }
    long long tokens = 0;
    if (messages != NULL && messages->type == PI_JSON_ARRAY) {
        size_t start = usage_index == SIZE_MAX ? 0 : usage_index + 1;
        tokens = usage_index == SIZE_MAX ? 0 : usage_tokens;
        for (size_t i = start; i < messages->u.array.count; ++i) {
            tokens += estimate_message_tokens(messages->u.array.items[i]);
        }
    }
    pi_json_free(messages);
    return tokens;
}

long long pi_ca_runtime_context_tokens(pi_ca_runtime_t *runtime) {
    if (runtime == NULL || runtime->session == NULL) return 0;
    return estimate_context_tokens(runtime);
}

int pi_ca_runtime_compact(pi_ca_runtime_t *runtime, const char *reason,
                          const char *custom_instructions, pi_json **result, char **error) {
    if (runtime == NULL || runtime->session == NULL) return -1;
    if (error != NULL) *error = NULL;
    pi_json *start_event = pi_json_new_object();
    pi_json_object_set_cstr(start_event, "reason", reason != NULL ? reason : "manual");
    pi_ca_runtime_emit(runtime, "compaction_start", start_event);
    long long tokens_before = estimate_context_tokens(runtime);
    pi_json *path = pi_ca_session_active_path(runtime->session);
    char *summary = NULL;
    pi_ai_usage_t usage;
    memset(&usage, 0, sizeof(usage));
    if (runtime->model != NULL && path->u.array.count > 1) {
        char *transcript = estimate_context_text(runtime);
        pi_buf_t prompt;
        pi_buf_init(&prompt);
        pi_buf_append(&prompt, "Summarize the following conversation carefully. Preserve user goals, decisions, files changed, errors, and open tasks.\n");
        if (custom_instructions != NULL && custom_instructions[0] != '\0') {
            pi_buf_appendf(&prompt, "Additional instructions: %s\n", custom_instructions);
        }
        pi_buf_append(&prompt, "\nConversation:\n");
        pi_buf_append(&prompt, transcript);
        pi_json *messages = pi_json_new_array();
        pi_json *msg = pi_json_new_object();
        pi_json_object_set_cstr(msg, "role", "user");
        pi_json_object_set_cstr(msg, "content", pi_buf_cstr(&prompt));
        pi_json_array_push(messages, msg);
        pi_ai_request_t request;
        memset(&request, 0, sizeof(request));
        request.api_key = runtime->api_key;
        request.messages = messages;
        request.stream = false;
        request.timeout_ms = 60000;
        request.max_tokens = 2048;
        pi_ai_response_t response;
        pi_ai_response_init(&response);
        int rc = pi_ai_complete(runtime->model, &request, &response);
        if (rc == 0 && response.content != NULL) {
            char *text = pi_ai_content_text_alloc(response.content);
            if (text != NULL && text[0] != '\0') summary = pi_strdup(text);
            free(text);
            usage = response.usage;
        }
        pi_ai_response_free(&response);
        pi_json_free(messages);
        pi_buf_free(&prompt);
        free(transcript);
    }
    if (summary == NULL) {
        size_t chars = 0;
        char *text = estimate_context_text(runtime);
        size_t len = strlen(text);
        size_t take = len > 1200 ? 1200 : len;
        (void)chars;
        pi_buf_t buf;
        pi_buf_init(&buf);
        pi_buf_appendf(&buf, "Conversation summary: %zu prior messages condensed.", path->u.array.count);
        if (take > 0) {
            pi_buf_append(&buf, " Context excerpt: ");
            pi_buf_append_n(&buf, text, take);
        }
        summary = pi_buf_steal(&buf);
        free(text);
    }
    char *first_kept = NULL;
    if (path->u.array.count > 0) {
        pi_json *last = path->u.array.items[path->u.array.count - 1];
        const char *id = pi_json_value_string(last, "id", NULL);
        if (id != NULL && id[0] != '\0') first_kept = pi_strdup(id);
    }
    pi_json *details = pi_json_new_object();
    pi_json *system_message = pi_json_new_object();
    pi_json_object_set_cstr(system_message, "role", "system");
    char *prompt_text = runtime_build_prompt(runtime);
    pi_json *sections = pi_json_new_object();
    pi_json_object_set_cstr(sections, "preamble", prompt_text);
    pi_json_object_set(system_message, "content", pi_json_new_cstr(""));
    pi_json_object_set(system_message, "sections", sections);
    pi_json_object_set_int(system_message, "timestamp", (long long)pi_now_ms());
    pi_json *usage_json = pi_ai_usage_to_json(&usage);
    pi_ca_session_append_compaction(runtime->session, summary, first_kept != NULL ? first_kept : "",
                                    tokens_before, usage_json, details, system_message);
    pi_json_free(usage_json);
    pi_json_free(details);
    pi_json_free(system_message);
    free(prompt_text);
    long long tokens_after = estimate_context_tokens(runtime);
    pi_json *result_obj = pi_json_new_object();
    pi_json_object_set_cstr(result_obj, "summary", summary);
    pi_json_object_set_cstr(result_obj, "firstKeptEntryId", first_kept != NULL ? first_kept : "");
    pi_json_object_set_int(result_obj, "tokensBefore", tokens_before);
    pi_json_object_set_int(result_obj, "estimatedTokensAfter", tokens_after);
    pi_json_object_set(result_obj, "usage", pi_ai_usage_to_json(&usage));
    pi_json_object_set(result_obj, "details", pi_json_new_object());
    pi_json *end_event = pi_json_new_object();
    pi_json_object_set_cstr(end_event, "reason", reason != NULL ? reason : "manual");
    pi_json_object_set(end_event, "result", pi_json_copy(result_obj));
    pi_json_object_set_bool(end_event, "aborted", 0);
    pi_json_object_set_bool(end_event, "willRetry", 0);
    pi_ca_runtime_emit(runtime, "compaction_end", end_event);
    if (result != NULL) *result = pi_json_copy(result_obj);
    pi_json_free(result_obj);
    free(summary);
    free(first_kept);
    pi_json_free(path);
    return 0;
}

int pi_ca_runtime_prompt(pi_ca_runtime_t *runtime, const pi_json *content,
                         pi_json **last_message, char **error) {
    if (error != NULL) *error = NULL;
    free(runtime->last_error);
    runtime->last_error = NULL;
    runtime->abort_requested = false;
    runtime->prompt_active = true;
    if (runtime->model == NULL) {
        runtime->prompt_active = false;
        if (error != NULL) *error = pi_strdup("No model selected");
        return -1;
    }
    pi_ca_runtime_reload_agent(runtime);
    if (runtime->model == NULL || runtime->agent == NULL) {
        runtime->prompt_active = false;
        if (error != NULL) *error = pi_strdup("No model configured");
        return -1;
    }
    if (runtime->auto_compaction && runtime->model->context_window > 0) {
        long long tokens = estimate_context_tokens(runtime);
        long long reserve = pi_ca_settings_int(&runtime->settings, "compaction.reserveTokens", 16384);
        if (reserve >= runtime->model->context_window) reserve = runtime->model->context_window / 4;
        if (tokens + reserve > runtime->model->context_window && pi_ca_session_entry_count(runtime->session) > 2) {
            pi_json *compact_result = NULL;
            pi_ca_runtime_compact(runtime, "threshold", NULL, &compact_result, NULL);
            pi_json_free(compact_result);
            pi_ca_runtime_reload_agent(runtime);
        }
    }
    runtime_ensure_system_entry(runtime);
    pi_json *messages = pi_ca_session_context_messages(runtime->session);
    pi_agent_set_messages(runtime->agent, messages);
    pi_json_free(messages);
    int rc = pi_agent_prompt_content(runtime->agent, content);
    runtime->prompt_active = false;
    if (last_message != NULL) {
        *last_message = runtime->last_assistant != NULL ? pi_json_copy(runtime->last_assistant) : NULL;
    }
    if (rc != 0 || runtime->last_error != NULL) {
        if (error != NULL) *error = pi_strdup(runtime->last_error != NULL ? runtime->last_error : "Agent run failed");
        return -1;
    }
    return 0;
}

char *pi_ca_runtime_last_text(const pi_ca_runtime_t *runtime) {
    if (runtime == NULL || runtime->last_assistant == NULL) return pi_strdup("");
    const pi_json *content = pi_json_object_get(runtime->last_assistant, "content");
    return pi_ai_content_text_alloc(content);
}

int pi_ca_runtime_embed_messages(pi_ca_runtime_t *runtime, pi_json **messages_out) {
    if (messages_out != NULL) *messages_out = pi_ca_session_context_messages(runtime->session);
    return 0;
}

/* pick up callbacks: create agent anew when options changed? callbacks were passed in runtime_ensure_agent
   above; we need to set them there. */


typedef struct rpc_prompt_job {
    pi_ca_runtime_t *runtime;
    pi_json *content;
} rpc_prompt_job_t;

static void *rpc_prompt_worker(void *arg) {
    rpc_prompt_job_t *job = arg;
    pi_ca_runtime_t *runtime = job->runtime;
    pthread_mutex_lock(&runtime->state_mutex);
    while (!runtime->rpc_worker_go) {
        pthread_cond_wait(&runtime->state_cond, &runtime->state_mutex);
    }
    pthread_mutex_unlock(&runtime->state_mutex);
    pi_json *last = NULL;
    char *error = NULL;
    pi_ca_runtime_prompt(runtime, job->content, &last, &error);
    pi_json_free(last);
    free(error);
    pi_json_free(job->content);
    free(job);
    pthread_mutex_lock(&runtime->state_mutex);
    runtime->rpc_worker_active = false;
    runtime->rpc_worker_done = true;
    pthread_cond_broadcast(&runtime->state_cond);
    pthread_mutex_unlock(&runtime->state_mutex);
    return NULL;
}

static void rpc_wait_for_worker(pi_ca_runtime_t *runtime) {
    pthread_mutex_lock(&runtime->state_mutex);
    while (runtime->rpc_worker_active) {
        pthread_cond_wait(&runtime->state_cond, &runtime->state_mutex);
    }
    pthread_mutex_unlock(&runtime->state_mutex);
}

static void rpc_emit_queue_update(pi_ca_runtime_t *runtime) {
    pi_json *queue = runtime->agent != NULL ? pi_agent_get_queue(runtime->agent) : pi_json_new_object();
    if (pi_json_object_get(queue, "steering") == NULL) pi_json_object_set(queue, "steering", pi_json_new_array());
    if (pi_json_object_get(queue, "followUp") == NULL) pi_json_object_set(queue, "followUp", pi_json_new_array());
    pi_ca_runtime_emit(runtime, "queue_update", queue);
}

static void runtime_sync_agent_messages(pi_ca_runtime_t *runtime) {
    if (runtime == NULL || runtime->agent == NULL) return;
    pi_json *messages = pi_ca_session_context_messages(runtime->session);
    pi_agent_set_messages(runtime->agent, messages);
    pi_json_free(messages);
}

int pi_ca_runtime_rpc_loop(pi_ca_runtime_t *runtime) {
    runtime->rpc_events = true;
    char *line = NULL;
    size_t capacity = 0;
    ssize_t length;
    while ((length = getline(&line, &capacity, stdin)) >= 0) {
        while (length > 0 && (line[length - 1] == '\n' || line[length - 1] == '\r')) line[--length] = '\0';
        if (length == 0) continue;
        char *parse_error = NULL;
        pi_json *command = pi_json_parse(line, (size_t)length, &parse_error);
        if (command == NULL) {
            pi_json *response = pi_json_new_object();
            pi_json_object_set_cstr(response, "type", "response");
            pi_json_object_set_cstr(response, "command", "parse");
            pi_json_object_set_bool(response, "success", 0);
            char *msg = pi_asprintf("Failed to parse command: %s", parse_error != NULL ? parse_error : "invalid JSON");
            pi_json_object_set_cstr(response, "error", msg);
            free(msg);
            free(parse_error);
            emit_raw_json(runtime, response);
            pi_json_free(response);
            continue;
        }
        free(parse_error);
        const char *type = pi_json_value_string(command, "type", "");
        const char *id = pi_json_value_string(command, "id", NULL);
        bool success = true;
        pi_json *data = NULL;
        char *error = NULL;
        bool send_response = true;
        rpc_prompt_job_t *pending_job = NULL;
        bool queue_changed = false;
        if (strcmp(type, "prompt") == 0) {
            const char *message = pi_json_value_string(command, "message", NULL);
            if (message == NULL) {
                success = false;
                error = pi_strdup("Missing message");
            } else if (runtime->model == NULL) {
                success = false;
                error = pi_strdup("No model selected");
            } else {
                char *expanded_text = pi_ca_expand_prompt_template(&runtime->resources, message, NULL);
                const char *effective = expanded_text != NULL ? expanded_text : message;
                pthread_mutex_lock(&runtime->state_mutex);
                bool active = runtime->rpc_worker_active;
                pthread_mutex_unlock(&runtime->state_mutex);
                if (active) {
                    const char *behavior = pi_json_value_string(command, "streamingBehavior", NULL);
                    if (behavior == NULL) {
                        success = false;
                        error = pi_strdup("Agent is already streaming; specify streamingBehavior");
                    } else if (strcmp(behavior, "steer") == 0 || strcmp(behavior, "followUp") == 0) {
                        if (runtime->agent != NULL) {
                            if (strcmp(behavior, "steer") == 0) pi_agent_steer(runtime->agent, effective);
                            else pi_agent_follow_up(runtime->agent, effective);
                        }
                        data = pi_json_new_object();
                        pi_json_object_set_cstr(data, "disposition", "queued");
                        queue_changed = true;
                    } else {
                        success = false;
                        error = pi_strdup("Invalid streamingBehavior");
                    }
                } else {
                    pi_json *images = pi_json_object_get(command, "images");
                    pi_json *content = NULL;
                    if (images != NULL && images->type == PI_JSON_ARRAY && images->u.array.count > 0) {
                        content = pi_json_new_array();
                        pi_json *text_block = pi_json_new_object();
                        pi_json_object_set_cstr(text_block, "type", "text");
                        pi_json_object_set_cstr(text_block, "text", effective);
                        pi_json_array_push(content, text_block);
                        for (size_t i = 0; i < images->u.array.count; ++i) {
                            const pi_json *img = images->u.array.items[i];
                            pi_json *block = pi_json_new_object();
                            pi_json_object_set_cstr(block, "type", "image");
                            pi_json_object_set_cstr(block, "data", pi_json_value_string(img, "data", ""));
                            pi_json_object_set_cstr(block, "mimeType", pi_json_value_string(img, "mimeType", "image/png"));
                            pi_json_array_push(content, block);
                        }
                    } else {
                        content = pi_json_new_cstr(effective);
                    }
                    rpc_prompt_job_t *job = pi_malloc(sizeof(*job));
                    job->runtime = runtime;
                    job->content = content;
                    pthread_mutex_lock(&runtime->state_mutex);
                    runtime->rpc_worker_active = true;
                    runtime->rpc_worker_done = false;
                    runtime->rpc_worker_go = false;
                    pthread_mutex_unlock(&runtime->state_mutex);
                    pthread_attr_t attr;
                    pthread_attr_init(&attr);
                    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
                    pthread_t thread;
                    if (pthread_create(&thread, &attr, rpc_prompt_worker, job) != 0) {
                        pthread_attr_destroy(&attr);
                        pthread_mutex_lock(&runtime->state_mutex);
                        runtime->rpc_worker_active = false;
                        runtime->rpc_worker_done = true;
                        pthread_mutex_unlock(&runtime->state_mutex);
                        pi_json_free(job->content);
                        free(job);
                        success = false;
                        error = pi_strdup("Could not start prompt worker");
                    } else {
                        pthread_attr_destroy(&attr);
                        pending_job = job;
                        data = pi_json_new_object();
                        pi_json_object_set_cstr(data, "disposition", "started");
                    }
                }
                free(expanded_text);
            }
        } else if (strcmp(type, "steer") == 0) {
            const char *message = pi_json_value_string(command, "message", NULL);
            if (message == NULL) { success = false; error = pi_strdup("Missing message"); }
            else {
                char *expanded_text = pi_ca_expand_prompt_template(&runtime->resources, message, NULL);
                if (runtime->agent != NULL) pi_agent_steer(runtime->agent, expanded_text != NULL ? expanded_text : message);
                free(expanded_text);
                data = pi_json_new_object();
                pi_json_object_set_cstr(data, "disposition", "queued");
                queue_changed = true;
            }
        } else if (strcmp(type, "follow_up") == 0) {
            const char *message = pi_json_value_string(command, "message", NULL);
            if (message == NULL) { success = false; error = pi_strdup("Missing message"); }
            else {
                char *expanded_text = pi_ca_expand_prompt_template(&runtime->resources, message, NULL);
                if (runtime->agent != NULL) pi_agent_follow_up(runtime->agent, expanded_text != NULL ? expanded_text : message);
                free(expanded_text);
                data = pi_json_new_object();
                pi_json_object_set_cstr(data, "disposition", "queued");
                queue_changed = true;
            }
        } else if (strcmp(type, "abort") == 0) {
            runtime->abort_requested = true;
            if (runtime->agent != NULL) pi_agent_abort(runtime->agent);
            rpc_wait_for_worker(runtime);
        } else if (strcmp(type, "clear_queue") == 0) {
            if (runtime->agent != NULL) data = pi_agent_clear_queue(runtime->agent);
            else {
                data = pi_json_new_object();
                pi_json_object_set(data, "steering", pi_json_new_array());
                pi_json_object_set(data, "followUp", pi_json_new_array());
            }
            queue_changed = true;
        } else if (strcmp(type, "new_session") == 0) {
            rpc_wait_for_worker(runtime);
            pi_ca_session_options_t sopts;
            memset(&sopts, 0, sizeof(sopts));
            sopts.no_session = !runtime->persist_session;
            sopts.session_dir = runtime->session_dir;
            sopts.agent_dir = runtime->agent_dir;
            sopts.cwd = runtime->cwd;
            sopts.parent_session = pi_json_value_string(command, "parentSession", NULL);
            pi_ca_session_t *new_session = pi_ca_session_new(&sopts);
            if (new_session == NULL) { success = false; error = pi_strdup("Could not create session"); }
            else {
                pi_ca_session_free(runtime->session);
                runtime->session = new_session;
                runtime_load_codemode_store(runtime);
                runtime_sync_agent_messages(runtime);
                data = pi_json_new_object();
                pi_json_object_set_bool(data, "cancelled", 0);
            }
        } else if (strcmp(type, "get_state") == 0) {
            data = pi_json_new_object();
            if (runtime->model != NULL) {
                pi_json_object_set(data, "model", pi_ai_model_to_json(runtime->model));
            } else {
                pi_json *unknown = pi_json_new_object();
                pi_json_object_set_cstr(unknown, "name", "unknown");
                pi_json_object_set_cstr(unknown, "api", "unknown");
                pi_json_object_set_cstr(unknown, "provider", "unknown");
                pi_json_object_set_cstr(unknown, "baseUrl", "");
                pi_json_object_set_bool(unknown, "reasoning", 0);
                pi_json_object_set(unknown, "input", pi_json_new_array());
                pi_json *cost = pi_json_new_object();
                pi_json_object_set_double(cost, "input", 0);
                pi_json_object_set_double(cost, "output", 0);
                pi_json_object_set_double(cost, "cacheRead", 0);
                pi_json_object_set_double(cost, "cacheWrite", 0);
                pi_json_object_set(unknown, "cost", cost);
                pi_json_object_set_int(unknown, "contextWindow", 0);
                pi_json_object_set_int(unknown, "maxTokens", 0);
                pi_json_object_set(data, "model", unknown);
            }
            pi_json_object_set_cstr(data, "thinkingLevel", runtime->thinking_level != NULL ? runtime->thinking_level : "off");
            pi_json_object_set_bool(data, "isStreaming", runtime->rpc_worker_active || (runtime->agent != NULL && pi_agent_is_streaming(runtime->agent)));
            pi_json_object_set_bool(data, "isCompacting", 0);
            pi_json_object_set_cstr(data, "steeringMode", runtime->steering_mode);
            pi_json_object_set_cstr(data, "followUpMode", runtime->follow_up_mode);
            const char *path = pi_ca_session_path(runtime->session);
            if (path[0] != '\0') pi_json_object_set_cstr(data, "sessionFile", path);
            pi_json_object_set_cstr(data, "sessionId", pi_ca_session_id(runtime->session));
            if (pi_ca_session_name(runtime->session)[0] != '\0') pi_json_object_set_cstr(data, "sessionName", pi_ca_session_name(runtime->session));
            pi_json_object_set_bool(data, "autoCompactionEnabled", runtime->auto_compaction);
            long long message_count = 0;
            if (runtime->session != NULL) {
                pi_json *session_messages = pi_ca_session_context_messages(runtime->session);
                if (session_messages != NULL && session_messages->type == PI_JSON_ARRAY) {
                    message_count = (long long)session_messages->u.array.count;
                }
                pi_json_free(session_messages);
            }
            pi_json_object_set_int(data, "messageCount", message_count);
            pi_json_object_set_int(data, "pendingMessageCount", runtime->agent != NULL ? (long long)pi_agent_pending_count(runtime->agent) : 0);
        } else if (strcmp(type, "get_messages") == 0) {
            data = pi_json_new_object();
            pi_json_object_set(data, "messages", pi_ca_session_context_messages(runtime->session));
        } else if (strcmp(type, "set_model") == 0) {
            const char *provider = pi_json_value_string(command, "provider", NULL);
            const char *model_id = pi_json_value_string(command, "modelId", NULL);
            pi_ai_model_t *model = pi_ai_model_find_exact(&runtime->catalog.models, provider, model_id);
            if (model == NULL) {
                success = false;
                error = pi_asprintf("Model not found: %s/%s", provider != NULL ? provider : "", model_id != NULL ? model_id : "");
            } else {
                char *key = pi_ca_catalog_api_key(&runtime->catalog, model->provider, runtime->options->api_key);
                if (key == NULL || key[0] == '\0') {
                    success = false;
                    error = pi_asprintf("Model not found: %s/%s", provider != NULL ? provider : "", model_id != NULL ? model_id : "");
                } else {
                    pi_ai_model_free(runtime->model);
                    runtime->model = pi_ai_model_copy(model);
                    free(runtime->api_key);
                    runtime->api_key = key;
                    key = NULL;
                    if (runtime->agent == NULL) pi_ca_runtime_reload_agent(runtime);
                    else pi_agent_set_model(runtime->agent, runtime->model);
                    char *preferred = pi_ca_model_switch_thinking(&runtime->settings,
                                                                  runtime->model->provider,
                                                                  runtime->model->id,
                                                                  runtime->thinking_level);
                    const char *effective = clamp_thinking_level(runtime->model, preferred);
                    free(preferred);
                    if (runtime->thinking_level == NULL || strcmp(runtime->thinking_level, effective) != 0) {
                        free(runtime->thinking_level);
                        runtime->thinking_level = pi_strdup(effective);
                        if (runtime->agent != NULL) pi_agent_set_thinking_level(runtime->agent, runtime->thinking_level);
                        pi_ca_session_append_thinking_change(runtime->session, runtime->thinking_level);
                        pi_json *ev = pi_json_new_object();
                        pi_json_object_set_cstr(ev, "level", runtime->thinking_level);
                        pi_ca_runtime_emit(runtime, "thinking_level_changed", ev);
                    }
                    pi_ca_session_append_model_change(runtime->session, runtime->model->provider, runtime->model->id);
                    data = pi_ai_model_to_json(runtime->model);
                }
                free(key);
            }
        } else if (strcmp(type, "cycle_model") == 0) {
            const pi_ai_model_t **available = NULL;
            size_t available_count = 0;
            size_t available_cap = 0;
            const pi_ai_model_t **scoped = NULL;
            size_t scoped_count = pi_ca_runtime_scoped_models(runtime, &scoped);
            for (size_t i = 0; i < scoped_count; ++i) {
                const pi_ai_model_t *candidate = scoped[i];
                char *key = pi_ca_catalog_api_key(&runtime->catalog, candidate->provider, runtime->options->api_key);
                bool has_key = key != NULL && key[0] != '\0';
                free(key);
                if (!has_key) continue;
                if (available_count == available_cap) {
                    available_cap = available_cap == 0 ? 16 : available_cap * 2;
                    available = pi_realloc(available, available_cap * sizeof(*available));
                }
                available[available_count++] = candidate;
            }
            free(scoped);
            if (available_count <= 1) {
                data = pi_json_new_null();
            } else {
                size_t current = 0;
                for (size_t i = 0; i < available_count; ++i) {
                    if (runtime->model != NULL && strcmp(available[i]->provider, runtime->model->provider) == 0 &&
                        strcmp(available[i]->id, runtime->model->id) == 0) { current = i; break; }
                }
                const pi_ai_model_t *next = available[(current + 1) % available_count];
                pi_ai_model_free(runtime->model);
                runtime->model = pi_ai_model_copy(next);
                free(runtime->api_key);
                runtime->api_key = pi_ca_catalog_api_key(&runtime->catalog, runtime->model->provider,
                                                          runtime->options->api_key);
                if (runtime->agent == NULL) pi_ca_runtime_reload_agent(runtime);
                else pi_agent_set_model(runtime->agent, runtime->model);
                char *preferred = pi_ca_model_switch_thinking(&runtime->settings,
                                                              runtime->model->provider,
                                                              runtime->model->id,
                                                              runtime->thinking_level);
                const char *effective = clamp_thinking_level(runtime->model, preferred);
                free(preferred);
                if (runtime->thinking_level == NULL || strcmp(runtime->thinking_level, effective) != 0) {
                    free(runtime->thinking_level);
                    runtime->thinking_level = pi_strdup(effective);
                    if (runtime->agent != NULL) pi_agent_set_thinking_level(runtime->agent, runtime->thinking_level);
                    pi_ca_session_append_thinking_change(runtime->session, runtime->thinking_level);
                    pi_json *ev = pi_json_new_object();
                    pi_json_object_set_cstr(ev, "level", runtime->thinking_level);
                    pi_ca_runtime_emit(runtime, "thinking_level_changed", ev);
                }
                pi_ca_session_append_model_change(runtime->session, runtime->model->provider, runtime->model->id);
                data = pi_json_new_object();
                pi_json_object_set(data, "model", pi_ai_model_to_json(runtime->model));
                pi_json_object_set_cstr(data, "thinkingLevel", runtime->thinking_level);
                pi_json_object_set_bool(data, "isScoped", runtime->models_scope != NULL && runtime->models_scope[0] != '\0');
            }
            free(available);
        } else if (strcmp(type, "get_available_models") == 0) {
            data = pi_json_new_object();
            pi_json_object_set(data, "models", pi_ca_catalog_available_json_for(&runtime->catalog, runtime->options->api_key));
        } else if (strcmp(type, "set_thinking_level") == 0) {
            const char *level = pi_json_value_string(command, "level", NULL);
            const char *effective = clamp_thinking_level(runtime->model, level);
            if (runtime->thinking_level == NULL || strcmp(runtime->thinking_level, effective) != 0) {
                free(runtime->thinking_level);
                runtime->thinking_level = pi_strdup(effective);
                if (runtime->agent != NULL) pi_agent_set_thinking_level(runtime->agent, effective);
                pi_ca_session_append_thinking_change(runtime->session, effective);
                pi_json *ev = pi_json_new_object();
                pi_json_object_set_cstr(ev, "level", effective);
                pi_ca_runtime_emit(runtime, "thinking_level_changed", ev);
            }
        } else if (strcmp(type, "cycle_thinking_level") == 0) {
            const char *levels[8];
            size_t level_count = available_thinking_levels(runtime->model, levels, 8);
            if (level_count <= 1) data = pi_json_new_null();
            else {
                size_t current = 0;
                for (size_t i = 0; i < level_count; ++i) {
                    if (strcmp(levels[i], runtime->thinking_level) == 0) { current = i; break; }
                }
                const char *next = levels[(current + 1) % level_count];
                free(runtime->thinking_level);
                runtime->thinking_level = pi_strdup(next);
                if (runtime->agent != NULL) pi_agent_set_thinking_level(runtime->agent, next);
                pi_ca_session_append_thinking_change(runtime->session, next);
                pi_json *ev = pi_json_new_object();
                pi_json_object_set_cstr(ev, "level", next);
                pi_ca_runtime_emit(runtime, "thinking_level_changed", ev);
                data = pi_json_new_object();
                pi_json_object_set_cstr(data, "level", next);
            }
        } else if (strcmp(type, "get_available_thinking_levels") == 0) {
            data = pi_json_new_object();
            pi_json *levels = pi_json_new_array();
            const char *available_levels[8];
            size_t level_count = available_thinking_levels(runtime->model, available_levels, 8);
            for (size_t i = 0; i < level_count; ++i) pi_json_array_push_cstr(levels, available_levels[i]);
            pi_json_object_set(data, "levels", levels);
        } else if (strcmp(type, "set_steering_mode") == 0 || strcmp(type, "set_follow_up_mode") == 0) {
            const char *mode = pi_json_value_string(command, "mode", NULL);
            bool steering = strcmp(type, "set_steering_mode") == 0;
            if (mode != NULL && (strcmp(mode, "all") == 0 || strcmp(mode, "one-at-a-time") == 0)) {
                char **target = steering ? &runtime->steering_mode : &runtime->follow_up_mode;
                free(*target);
                *target = pi_strdup(mode);
                if (runtime->agent != NULL) pi_agent_set_queue_modes(runtime->agent, steering ? mode : NULL, steering ? NULL : mode);
            }
        } else if (strcmp(type, "compact") == 0) {
            const char *instructions = pi_json_value_string(command, "customInstructions", NULL);
            pi_json *result = NULL;
            if (pi_ca_runtime_compact(runtime, "manual", instructions, &result, &error) != 0) success = false;
            else data = result;
        } else if (strcmp(type, "set_auto_compaction") == 0) {
            runtime->auto_compaction = pi_json_value_bool(command, "enabled", 1);
        } else if (strcmp(type, "set_auto_retry") == 0) {
            runtime->auto_retry = pi_json_value_bool(command, "enabled", 1);
        } else if (strcmp(type, "abort_retry") == 0 || strcmp(type, "abort_bash") == 0) {
            /* nothing to abort synchronously */
        } else if (strcmp(type, "bash") == 0) {
            const char *bash_command = pi_json_value_string(command, "command", NULL);
            if (bash_command == NULL) { success = false; error = pi_strdup("Missing command"); }
            else {
                pi_json *args = pi_json_new_object();
                pi_json_object_set_cstr(args, "command", bash_command);
                pi_ca_tool_context_t ctx;
                memset(&ctx, 0, sizeof(ctx));
                ctx.cwd = runtime->cwd;
                pi_ca_tool_result_t tool_result;
                char *tool_error = NULL;
                pi_ca_tools_execute("bash", args, &ctx, &tool_result, &tool_error);
                pi_json *structured = tool_result.details != NULL ? pi_json_object_get(tool_result.details, "structuredContent") : NULL;
                data = pi_json_new_object();
                const char *output = structured != NULL ? pi_json_value_string(structured, "output", "") : "";
                pi_json_object_set_cstr(data, "output", output);
                pi_json_object_set_int(data, "exitCode", structured != NULL ? pi_json_value_int(structured, "exit_code", -1) : -1);
                pi_json_object_set_bool(data, "cancelled", 0);
                bool truncated = structured != NULL ? pi_json_value_bool(structured, "truncated", 0) : false;
                pi_json_object_set_bool(data, "truncated", truncated);
                if (truncated && structured != NULL) {
                    const char *full = pi_json_value_string(structured, "full_output_path", NULL);
                    if (full != NULL) pi_json_object_set_cstr(data, "fullOutputPath", full);
                }
                if (id != NULL) {
                    pi_json *update = pi_json_new_object();
                    pi_json_object_set_cstr(update, "id", id);
                    pi_json_object_set_cstr(update, "delta", output);
                    pi_ca_runtime_emit(runtime, "bash_execution_update", update);
                }
                bool exclude = pi_json_value_bool(command, "excludeFromContext", 0);
                pi_json *message = pi_json_new_object();
                pi_json_object_set_cstr(message, "role", "bashExecution");
                pi_json_object_set_cstr(message, "command", bash_command);
                pi_json_object_set_cstr(message, "output", output);
                pi_json_object_set_int(message, "exitCode", structured != NULL ? pi_json_value_int(structured, "exit_code", -1) : -1);
                pi_json_object_set_bool(message, "cancelled", 0);
                pi_json_object_set_bool(message, "truncated", truncated);
                if (exclude) pi_json_object_set_bool(message, "excludeFromContext", 1);
                pi_json_object_set_int(message, "timestamp", (long long)pi_now_ms());
                pi_ca_session_append_message(runtime->session, message);
                pi_json_free(message);
                runtime_sync_agent_messages(runtime);
                if (tool_result.details != NULL) {
                    const char *full_err = pi_json_value_string(structured, "full_output_error", NULL);
                    if (full_err != NULL) pi_json_object_set_cstr(data, "fullOutputError", full_err);
                }
                pi_json_free(args);
                pi_ca_tool_result_free(&tool_result);
                free(tool_error);
            }
        } else if (strcmp(type, "get_session_stats") == 0) {
            data = pi_json_new_object();
            const char *path = pi_ca_session_path(runtime->session);
            if (path[0] != '\0') pi_json_object_set_cstr(data, "sessionFile", path);
            pi_json_object_set_cstr(data, "sessionId", pi_ca_session_id(runtime->session));
            long long user_count = 0, assistant_count = 0, tool_calls = 0, tool_results = 0, total_messages = 0;
            long long input = 0, output = 0, cache_read = 0, cache_write = 0;
            double cost = 0;
            const pi_json *entries = pi_ca_session_entries(runtime->session);
            for (size_t i = 0; entries != NULL && i < entries->u.array.count; ++i) {
                pi_json *entry = entries->u.array.items[i];
                const char *etype = pi_json_value_string(entry, "type", "");
                if (strcmp(etype, "usage") == 0) {
                    pi_json *usage = pi_json_object_get(entry, "usage");
                    if (usage != NULL) {
                        input += pi_json_value_int(usage, "input", 0);
                        output += pi_json_value_int(usage, "output", 0);
                        cache_read += pi_json_value_int(usage, "cacheRead", 0);
                        cache_write += pi_json_value_int(usage, "cacheWrite", 0);
                        pi_json *c = pi_json_object_get(usage, "cost");
                        if (c != NULL) cost += pi_json_value_double(c, "total", 0);
                    }
                    continue;
                }
                if (strcmp(etype, "compaction") == 0 || strcmp(etype, "branch_summary") == 0) {
                    pi_json *usage = pi_json_object_get(entry, "usage");
                    if (usage != NULL) {
                        input += pi_json_value_int(usage, "input", 0);
                        output += pi_json_value_int(usage, "output", 0);
                        cache_read += pi_json_value_int(usage, "cacheRead", 0);
                        cache_write += pi_json_value_int(usage, "cacheWrite", 0);
                        pi_json *c = pi_json_object_get(usage, "cost");
                        if (c != NULL) cost += pi_json_value_double(c, "total", 0);
                    }
                }
                if (strcmp(etype, "message") != 0) continue;
                total_messages++;
                pi_json *msg = pi_json_object_get(entry, "message");
                if (msg == NULL) continue;
                const char *role = pi_json_value_string(msg, "role", "");
                if (strcmp(role, "user") == 0) user_count++;
                else if (strcmp(role, "toolResult") == 0) {
                    tool_results++;
                    pi_json *usage = pi_json_object_get(msg, "usage");
                    if (usage != NULL) {
                        input += pi_json_value_int(usage, "input", 0);
                        output += pi_json_value_int(usage, "output", 0);
                        cache_read += pi_json_value_int(usage, "cacheRead", 0);
                        cache_write += pi_json_value_int(usage, "cacheWrite", 0);
                    }
                } else if (strcmp(role, "assistant") == 0) {
                    assistant_count++;
                    pi_json *content = pi_json_object_get(msg, "content");
                    if (content != NULL && content->type == PI_JSON_ARRAY) {
                        for (size_t j = 0; j < content->u.array.count; ++j) {
                            if (strcmp(pi_json_value_string(content->u.array.items[j], "type", ""), "toolCall") == 0) tool_calls++;
                        }
                    }
                    pi_json *usage = pi_json_object_get(msg, "usage");
                    if (usage != NULL) {
                        input += pi_json_value_int(usage, "input", 0);
                        output += pi_json_value_int(usage, "output", 0);
                        cache_read += pi_json_value_int(usage, "cacheRead", 0);
                        cache_write += pi_json_value_int(usage, "cacheWrite", 0);
                        pi_json *c = pi_json_object_get(usage, "cost");
                        if (c != NULL) cost += pi_json_value_double(c, "total", 0);
                    }
                }
            }
            pi_json_object_set_int(data, "userMessages", user_count);
            pi_json_object_set_int(data, "assistantMessages", assistant_count);
            pi_json_object_set_int(data, "toolCalls", tool_calls);
            pi_json_object_set_int(data, "toolResults", tool_results);
            pi_json_object_set_int(data, "totalMessages", total_messages);
            pi_json *tokens = pi_json_new_object();
            pi_json_object_set_int(tokens, "input", input);
            pi_json_object_set_int(tokens, "output", output);
            pi_json_object_set_int(tokens, "cacheRead", cache_read);
            pi_json_object_set_int(tokens, "cacheWrite", cache_write);
            pi_json_object_set_int(tokens, "total", input + output + cache_read + cache_write);
            pi_json_object_set(data, "tokens", tokens);
            pi_json_object_set_double(data, "cost", cost);
            if (runtime->model != NULL && runtime->model->context_window > 0) {
                long long tokens_est = estimate_context_tokens(runtime);
                pi_json *context_usage = pi_json_new_object();
                pi_json_object_set_int(context_usage, "tokens", tokens_est);
                pi_json_object_set_int(context_usage, "contextWindow", runtime->model->context_window);
                pi_json_object_set_double(context_usage, "percent", (double)tokens_est * 100.0 / (double)runtime->model->context_window);
                pi_json_object_set(data, "contextUsage", context_usage);
            }
        } else if (strcmp(type, "export_html") == 0) {
            const char *output_path = pi_json_value_string(command, "outputPath", NULL);
            char *out = NULL;
            if (pi_ca_session_export_html(runtime->session, output_path, &error) != 0) success = false;
            else {
                if (output_path != NULL && output_path[0] != '\0') out = pi_path_absolute(output_path);
                else {
                    const char *sp = pi_ca_session_path(runtime->session);
                    if (sp[0] != '\0') {
                        size_t len = strlen(sp);
                        char *base = pi_strndup(sp, len > 6 ? len - 6 : len);
                        out = pi_asprintf("%s.html", base);
                        free(base);
                    } else {
                        out = pi_asprintf("%s/session-%s.html", runtime->cwd, pi_ca_session_id(runtime->session));
                    }
                }
                data = pi_json_new_object();
                pi_json_object_set_cstr(data, "path", out);
                free(out);
            }
        } else if (strcmp(type, "switch_session") == 0) {
            rpc_wait_for_worker(runtime);
            const char *session_path = pi_json_value_string(command, "sessionPath", NULL);
            if (session_path == NULL) { success = false; error = pi_strdup("Missing sessionPath"); }
            else {
                pi_ca_session_t *loaded = pi_ca_session_load(session_path, NULL);
                if (loaded == NULL) { success = false; error = pi_asprintf("Cannot load session: %s", session_path); }
                else {
                    pi_ca_session_free(runtime->session);
                    runtime->session = loaded;
                    runtime_load_codemode_store(runtime);
                    runtime_sync_agent_messages(runtime);
                    data = pi_json_new_object();
                    pi_json_object_set_bool(data, "cancelled", 0);
                }
            }
        } else if (strcmp(type, "fork") == 0) {
            rpc_wait_for_worker(runtime);
            const char *entry_id = pi_json_value_string(command, "entryId", NULL);
            pi_json *entry = pi_ca_session_get_entry(runtime->session, entry_id);
            if (entry == NULL) { success = false; error = pi_strdup("Invalid entry ID for forking"); }
            else {
                pi_json *message = pi_json_object_get(entry, "message");
                bool is_user = strcmp(pi_json_value_string(entry, "type", ""), "message") == 0 &&
                               message != NULL && strcmp(pi_json_value_string(message, "role", ""), "user") == 0;
                if (!is_user) { success = false; error = pi_strdup("Invalid entry ID for forking"); }
                else {
                    char *text = pi_ai_content_text_alloc(pi_json_object_get(message, "content"));
                    const char *parent_id = pi_json_value_string(entry, "parentId", NULL);
                    pi_ca_session_t *forked = pi_ca_session_fork_at(runtime->session, parent_id,
                                                                    runtime->session_dir, runtime->agent_dir, &error);
                    if (forked == NULL) success = false;
                    else {
                        pi_ca_session_free(runtime->session);
                        runtime->session = forked;
                        runtime_load_codemode_store(runtime);
                        runtime_sync_agent_messages(runtime);
                        data = pi_json_new_object();
                        pi_json_object_set_cstr(data, "text", text);
                        pi_json_object_set_bool(data, "cancelled", 0);
                    }
                    free(text);
                }
            }
        } else if (strcmp(type, "clone") == 0) {
            rpc_wait_for_worker(runtime);
            const char *leaf = pi_ca_session_leaf(runtime->session);
            if (leaf[0] == '\0') {
                success = false;
                error = pi_strdup("Cannot clone session: no current entry selected");
            } else {
                pi_ca_session_t *forked = pi_ca_session_fork_at(runtime->session, leaf,
                                                                runtime->session_dir, runtime->agent_dir, &error);
                if (forked == NULL) success = false;
                else {
                    pi_ca_session_free(runtime->session);
                    runtime->session = forked;
                    runtime_load_codemode_store(runtime);
                    runtime_sync_agent_messages(runtime);
                    data = pi_json_new_object();
                    pi_json_object_set_bool(data, "cancelled", 0);
                }
            }
        } else if (strcmp(type, "get_fork_messages") == 0) {
            data = pi_json_new_object();
            pi_json *messages = pi_json_new_array();
            const pi_json *all = pi_ca_session_entries(runtime->session);
            for (size_t i = 0; i < all->u.array.count; ++i) {
                pi_json *entry = all->u.array.items[i];
                if (strcmp(pi_json_value_string(entry, "type", ""), "message") != 0) continue;
                pi_json *msg = pi_json_object_get(entry, "message");
                if (msg == NULL || strcmp(pi_json_value_string(msg, "role", ""), "user") != 0) continue;
                char *text = pi_ai_content_text_alloc(pi_json_object_get(msg, "content"));
                if (text[0] != '\0') {
                    pi_json *item = pi_json_new_object();
                    pi_json_object_set_cstr(item, "entryId", pi_json_value_string(entry, "id", ""));
                    pi_json_object_set_cstr(item, "text", text);
                    pi_json_array_push(messages, item);
                }
                free(text);
            }
            pi_json_object_set(data, "messages", messages);
        } else if (strcmp(type, "get_entries") == 0) {
            const char *since = pi_json_value_string(command, "since", NULL);
            if (since != NULL && since[0] != '\0' && pi_ca_session_get_entry(runtime->session, since) == NULL) {
                success = false;
                error = pi_asprintf("Entry not found: %s", since);
            } else {
                data = pi_json_new_object();
                pi_json *entries = pi_json_new_array();
                const pi_json *all = pi_ca_session_entries(runtime->session);
                bool include = since == NULL || since[0] == '\0';
                for (size_t i = 0; i < all->u.array.count; ++i) {
                    pi_json *entry = all->u.array.items[i];
                    if (!include) {
                        if (strcmp(pi_json_value_string(entry, "id", ""), since) == 0) include = true;
                        continue;
                    }
                    pi_json_array_push(entries, pi_json_copy(entry));
                }
                pi_json_object_set(data, "entries", entries);
                const char *leaf = pi_ca_session_leaf(runtime->session);
                if (leaf[0] != '\0') pi_json_object_set_cstr(data, "leafId", leaf);
                else pi_json_object_set(data, "leafId", pi_json_new_null());
            }
        } else if (strcmp(type, "get_tree") == 0) {
            data = pi_ca_session_get_tree(runtime->session);
        } else if (strcmp(type, "get_last_assistant_text") == 0) {
            data = pi_json_new_object();
            pi_json *context = pi_ca_session_context_messages(runtime->session);
            char *text = NULL;
            for (size_t i = context->u.array.count; i > 0; --i) {
                pi_json *msg = context->u.array.items[i - 1];
                if (strcmp(pi_json_value_string(msg, "role", ""), "assistant") != 0) continue;
                char *candidate = pi_ai_content_text_alloc(pi_json_object_get(msg, "content"));
                if (candidate[0] != '\0') { text = candidate; break; }
                free(candidate);
            }
            pi_json_free(context);
            if (text != NULL) pi_json_object_set_cstr(data, "text", text);
            free(text);
        } else if (strcmp(type, "set_session_name") == 0) {
            const char *raw_name = pi_json_value_string(command, "name", "");
            char *trimmed = pi_str_trim_dup(raw_name != NULL ? raw_name : "");
            if (trimmed[0] == '\0') {
                success = false;
                error = pi_strdup("Session name cannot be empty");
            } else {
                pi_ca_session_append_session_info(runtime->session, trimmed);
                pi_json *ev = pi_json_new_object();
                pi_json_object_set_cstr(ev, "name", trimmed);
                pi_ca_runtime_emit(runtime, "session_info_changed", ev);
            }
            free(trimmed);
        } else if (strcmp(type, "get_commands") == 0) {
            data = pi_json_new_object();
            pi_json *commands = pi_json_new_array();
            if (!runtime->options->no_mcp && resource_has_extension(&runtime->resources, "builtin:mcp")) {
                pi_json *entry = pi_json_new_object();
                pi_json_object_set_cstr(entry, "name", "mcp");
                pi_json_object_set_cstr(entry, "description", "Manage MCP servers: sign in, reconnect, enable or disable, and change exposure");
                pi_json_object_set_cstr(entry, "source", "extension");
                pi_json *info = pi_json_new_object();
                pi_json_object_set_cstr(info, "path", "builtin:mcp");
                pi_json_object_set_cstr(info, "source", "builtin");
                pi_json_object_set_cstr(info, "scope", "temporary");
                pi_json_object_set_cstr(info, "origin", "top-level");
                pi_json_object_set(entry, "sourceInfo", info);
                pi_json_array_push(commands, entry);
            }
            for (size_t i = 0; i < runtime->resources.template_count; ++i) {
                const pi_ca_prompt_template_t *tpl = &runtime->resources.templates[i];
                pi_json *entry = pi_json_new_object();
                pi_json_object_set_cstr(entry, "name", tpl->name);
                pi_json_object_set_cstr(entry, "description", tpl->description);
                pi_json_object_set_cstr(entry, "source", "prompt");
                pi_json *info = pi_json_new_object();
                pi_json_object_set_cstr(info, "path", tpl->file_path);
                pi_json_object_set_cstr(info, "source", tpl->source != NULL ? tpl->source : "local");
                pi_json_object_set_cstr(info, "scope", tpl->scope != NULL ? tpl->scope : "temporary");
                pi_json_object_set_cstr(info, "origin", "top-level");
                if (tpl->source_base_dir != NULL && tpl->source_base_dir[0] != '\0') {
                    pi_json_object_set_cstr(info, "baseDir", tpl->source_base_dir);
                }
                pi_json_object_set(entry, "sourceInfo", info);
                pi_json_array_push(commands, entry);
            }
            for (size_t i = 0; i < runtime->resources.skill_count; ++i) {
                const pi_ca_skill_t *skill = &runtime->resources.skills[i];
                pi_json *entry = pi_json_new_object();
                char *name = pi_asprintf("skill:%s", skill->name);
                pi_json_object_set_cstr(entry, "name", name);
                free(name);
                pi_json_object_set_cstr(entry, "description", skill->description);
                pi_json_object_set_cstr(entry, "source", "skill");
                pi_json *info = pi_json_new_object();
                pi_json_object_set_cstr(info, "path", skill->file_path);
                pi_json_object_set_cstr(info, "source", skill->source != NULL ? skill->source : "local");
                pi_json_object_set_cstr(info, "scope", skill->scope != NULL ? skill->scope : "temporary");
                pi_json_object_set_cstr(info, "origin", "top-level");
                if (skill->source_base_dir != NULL && skill->source_base_dir[0] != '\0') {
                    pi_json_object_set_cstr(info, "baseDir", skill->source_base_dir);
                }
                pi_json_object_set(entry, "sourceInfo", info);
                pi_json_array_push(commands, entry);
            }
            pi_json_object_set(data, "commands", commands);
        } else {
            success = false;
            error = pi_asprintf("Unknown command: %s", type);
        }
        if (send_response) {
            pi_json *response = pi_json_new_object();
            pi_json_object_set_cstr(response, "type", "response");
            if (id != NULL) pi_json_object_set_cstr(response, "id", id);
            pi_json_object_set_cstr(response, "command", type);
            pi_json_object_set_bool(response, "success", success);
            if (success && data != NULL) pi_json_object_set(response, "data", data);
            else pi_json_free(data);
            if (!success && error != NULL) pi_json_object_set_cstr(response, "error", error);
            emit_raw_json(runtime, response);
            pi_json_free(response);
        }
        if (pending_job != NULL) {
            pthread_mutex_lock(&runtime->state_mutex);
            runtime->rpc_worker_go = true;
            pthread_cond_broadcast(&runtime->state_cond);
            pthread_mutex_unlock(&runtime->state_mutex);
        }
        if (queue_changed) rpc_emit_queue_update(runtime);
        free(error);
        pi_json_free(command);
    }
    free(line);
    rpc_wait_for_worker(runtime);
    return 0;
}
