#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "coding_agent.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pi_json *read_json_or_null(const char *path) {
    if (path == NULL || !pi_path_exists(path)) return NULL;
    char *error = NULL;
    pi_json *value = pi_read_json_file(path, &error);
    free(error);
    if (value != NULL && value->type != PI_JSON_OBJECT) {
        pi_json_free(value);
        return NULL;
    }
    return value;
}

static void merge_arrays_unique(pi_json *target, const pi_json *source) {
    if (target == NULL || target->type != PI_JSON_ARRAY || source == NULL || source->type != PI_JSON_ARRAY) return;
    for (size_t i = 0; i < source->u.array.count; ++i) {
        bool exists = false;
        for (size_t j = 0; j < target->u.array.count; ++j) {
            if (pi_json_equal(target->u.array.items[j], source->u.array.items[i])) { exists = true; break; }
        }
        if (!exists) pi_json_array_push(target, pi_json_copy(source->u.array.items[i]));
    }
}

static const char *RESOURCE_ARRAY_KEYS[] = {
    "extensions", "skills", "prompts", "themes", "packages", NULL
};

static bool is_resource_array_key(const char *key) {
    for (size_t i = 0; RESOURCE_ARRAY_KEYS[i] != NULL; ++i) {
        if (strcmp(key, RESOURCE_ARRAY_KEYS[i]) == 0) return true;
    }
    return false;
}

static const char *DEEP_MERGE_KEYS[] = {
    "compaction", "branchSummary", "notices", "terminal", "images", "markdown", "retry", "codemode", "warnings", NULL
};

static bool is_deep_merge_key(const char *key) {
    for (size_t i = 0; DEEP_MERGE_KEYS[i] != NULL; ++i) {
        if (strcmp(key, DEEP_MERGE_KEYS[i]) == 0) return true;
    }
    return false;
}

static void merge_settings(pi_json *target, const pi_json *source, bool project_layer) {
    if (target == NULL || target->type != PI_JSON_OBJECT || source == NULL || source->type != PI_JSON_OBJECT) return;
    for (size_t i = 0; i < source->u.object.count; ++i) {
        const pi_json_pair *pair = &source->u.object.pairs[i];
        if (strcmp(pair->key, "defaultTools") == 0 && project_layer) {
            pi_json *existing = pi_json_object_get(target, "defaultTools");
            if (existing != NULL && existing->type == PI_JSON_ARRAY && pair->value->type == PI_JSON_ARRAY) {
                bool signed_only = true;
                for (size_t j = 0; j < pair->value->u.array.count; ++j) {
                    const char *entry = pi_json_value_string(pair->value->u.array.items[j], "", "");
                    if (entry[0] != '+' && entry[0] != '-') signed_only = false;
                }
                if (signed_only) {
                    for (size_t j = 0; j < pair->value->u.array.count; ++j) {
                        const pi_json *item = pair->value->u.array.items[j];
                        if (item->type == PI_JSON_STRING) {
                            pi_json_array_push(existing, pi_json_copy(item));
                        }
                    }
                    continue;
                }
            }
        }
        if (is_resource_array_key(pair->key)) {
            pi_json *existing = pi_json_object_get(target, pair->key);
            if (existing != NULL && existing->type == PI_JSON_ARRAY && pair->value->type == PI_JSON_ARRAY) {
                merge_arrays_unique(existing, pair->value);
                continue;
            }
        }
        if (is_deep_merge_key(pair->key)) {
            pi_json *existing = pi_json_object_get(target, pair->key);
            if (existing != NULL && existing->type == PI_JSON_OBJECT && pair->value->type == PI_JSON_OBJECT) {
                for (size_t j = 0; j < pair->value->u.object.count; ++j) {
                    const pi_json_pair *sub = &pair->value->u.object.pairs[j];
                    pi_json_object_set(existing, sub->key, pi_json_copy(sub->value));
                }
                continue;
            }
        }
        pi_json_object_set(target, pair->key, pi_json_copy(pair->value));
    }
}

void pi_ca_settings_init(pi_ca_settings_t *settings, const char *cwd, const char *agent_dir,
                         const char *explicit_config, bool approve, bool no_approve) {
    memset(settings, 0, sizeof(*settings));
    settings->agent_dir = agent_dir != NULL && agent_dir[0] != '\0' ? pi_path_absolute(agent_dir) : pi_ca_default_agent_dir();
    char *cwd_abs = pi_path_absolute(cwd != NULL ? cwd : ".");
    settings->project_dir = pi_path_join(cwd_abs, ".pi");
    free(cwd_abs);
    settings->merged = pi_json_new_object();
    char *agent_settings_path = pi_path_join(settings->agent_dir, "settings.json");
    settings->agents = read_json_or_null(agent_settings_path);
    free(agent_settings_path);
    if (settings->agents == NULL) settings->agents = pi_json_new_object();
    if (explicit_config != NULL && explicit_config[0] != '\0') {
        pi_json *explicit_json = read_json_or_null(explicit_config);
        if (explicit_json != NULL) merge_settings(settings->agents, explicit_json, false);
        pi_json_free(explicit_json);
    }
    merge_settings(settings->merged, settings->agents, false);
    char *project_settings_path = pi_path_join(settings->project_dir, "settings.json");
    pi_json *project_json = read_json_or_null(project_settings_path);
    free(project_settings_path);
    if (project_json != NULL) {
        const char *trust_setting = pi_json_value_string(settings->merged, "defaultProjectTrust", "ask");
        bool trust = approve ? true : (no_approve ? false : strcmp(trust_setting, "always") == 0);
        settings->project_trusted = trust;
        if (trust) {
            merge_settings(settings->merged, project_json, true);
            settings->project = project_json;
        } else {
            pi_json *session_dir = pi_json_object_get(project_json, "sessionDir");
            if (session_dir != NULL && !pi_json_has(settings->merged, "sessionDir")) {
                pi_json_object_set(settings->merged, "sessionDir", pi_json_copy(session_dir));
            }
            pi_json_free(project_json);
        }
    }
    settings->loaded = true;
}

void pi_ca_settings_free(pi_ca_settings_t *settings) {
    if (settings == NULL) return;
    pi_json_free(settings->merged);
    pi_json_free(settings->agents);
    pi_json_free(settings->project);
    free(settings->agent_dir);
    free(settings->project_dir);
    memset(settings, 0, sizeof(*settings));
}

static const pi_json *settings_get_raw(const pi_ca_settings_t *settings, const char *key) {
    if (settings == NULL || key == NULL) return NULL;
    const pi_json *current = settings->merged;
    char *copy = pi_strdup(key);
    char *save = NULL;
    for (char *token = strtok_r(copy, ".", &save); token != NULL; token = strtok_r(NULL, ".", &save)) {
        if (current == NULL || current->type != PI_JSON_OBJECT) { free(copy); return NULL; }
        current = pi_json_object_get(current, token);
    }
    free(copy);
    return current;
}


pi_json *pi_ca_settings_get(const pi_ca_settings_t *settings, const char *key) {
    const pi_json *value = settings_get_raw(settings, key);
    return value != NULL ? pi_json_copy(value) : NULL;
}

const char *pi_ca_settings_string(const pi_ca_settings_t *settings, const char *key, const char *def) {
    const pi_json *value = settings_get_raw(settings, key);
    if (value != NULL && value->type == PI_JSON_STRING) return value->u.string.ptr;
    return def;
}

bool pi_ca_settings_bool(const pi_ca_settings_t *settings, const char *key, bool def) {
    const pi_json *value = settings_get_raw(settings, key);
    if (value != NULL && value->type == PI_JSON_BOOL) return value->u.boolean != 0;
    return def;
}

long long pi_ca_settings_int(const pi_ca_settings_t *settings, const char *key, long long def) {
    const pi_json *value = settings_get_raw(settings, key);
    if (value == NULL) return def;
    if (value->type == PI_JSON_INT) return value->u.integer;
    if (value->type == PI_JSON_UINT) return (long long)value->u.uinteger;
    if (value->type == PI_JSON_FLOAT) return (long long)value->u.real;
    return def;
}

char *pi_ca_model_switch_thinking(const pi_ca_settings_t *settings, const char *provider,
                                  const char *model_id, const char *current) {
    if (settings != NULL && provider != NULL && model_id != NULL) {
        pi_json *per_model = pi_ca_settings_get(settings, "modelThinkingLevels");
        if (per_model != NULL && per_model->type == PI_JSON_OBJECT) {
            char *key = pi_asprintf("%s/%s", provider, model_id);
            const char *stored = pi_json_value_string(per_model, key, NULL);
            if (stored != NULL && stored[0] != '\0') {
                char *result = pi_strdup(stored);
                free(key);
                pi_json_free(per_model);
                return result;
            }
            free(key);
        }
        pi_json_free(per_model);
        const char *configured = pi_ca_settings_string(settings, "defaultThinkingLevel", NULL);
        if (configured != NULL && configured[0] != '\0') return pi_strdup(configured);
    }
    if (current != NULL && current[0] != '\0') return pi_strdup(current);
    return pi_strdup("medium");
}

int pi_ca_settings_write_agent(const char *agent_dir, pi_json *settings) {
    if (agent_dir == NULL || settings == NULL) return -1;
    pi_mkdir_p(agent_dir);
    char *path = pi_path_join(agent_dir, "settings.json");
    int rc = pi_write_json_file(path, settings);
    free(path);
    return rc;
}

char *pi_ca_resolve_setting_value(const char *value, const char *base_dir) {
    if (value == NULL) return NULL;
    if (value[0] == '!' ) {
        pi_exec_result_t result;
        pi_shell_run(value + 1, base_dir, 10000, &result);
        char *out = NULL;
        if (result.exit_code == 0 && result.output != NULL) {
            out = pi_str_trim_dup(result.output);
        }
        pi_exec_result_free(&result);
        return out;
    }
    if (value[0] == '$' && value[1] != '\0' && strchr(value, '/') == NULL) {
        const char *env = getenv(value + 1);
        return env != NULL ? pi_strdup(env) : NULL;
    }
    char *expanded = pi_path_expand_home(value);
    if (pi_path_is_absolute(expanded)) return expanded;
    char *joined = pi_path_join(base_dir != NULL ? base_dir : ".", expanded);
    free(expanded);
    return joined;
}

/* ---- model catalog ---- */

void pi_ca_catalog_init(pi_ca_model_catalog_t *catalog, const char *agent_dir) {
    memset(catalog, 0, sizeof(*catalog));
    catalog->agent_dir = agent_dir != NULL && agent_dir[0] != '\0' ? pi_path_absolute(agent_dir) : pi_ca_default_agent_dir();
    catalog->auth_path = pi_path_join(catalog->agent_dir, "auth.json");
    catalog->models_path = pi_path_join(catalog->agent_dir, "models.json");
    pi_ai_model_list_init(&catalog->models);
    pi_ai_models_load_builtin(&catalog->models);
    pi_ai_models_load_file(catalog->models_path, &catalog->models);
}

void pi_ca_catalog_free(pi_ca_model_catalog_t *catalog) {
    if (catalog == NULL) return;
    pi_ai_model_list_free(&catalog->models);
    free(catalog->agent_dir);
    free(catalog->auth_path);
    free(catalog->models_path);
    memset(catalog, 0, sizeof(*catalog));
}

static char *models_config_api_key(const pi_ca_model_catalog_t *catalog, const char *provider) {
    if (catalog == NULL || provider == NULL) return NULL;
    char *error = NULL;
    pi_json *config = pi_read_json_file(catalog->models_path, &error);
    free(error);
    if (config == NULL) return NULL;
    char *key = NULL;
    pi_json *providers = pi_json_object_get(config, "providers");
    pi_json *entry = providers != NULL ? pi_json_object_get(providers, provider) : NULL;
    if (entry != NULL) {
        const char *stored = pi_json_value_string(entry, "apiKey", NULL);
        if (stored != NULL && stored[0] != '\0') {
            if (stored[0] == '$') {
                const char *env = getenv(stored + 1);
                if (env != NULL) key = pi_strdup(env);
            } else if (stored[0] == '!') {
                pi_exec_result_t result;
                pi_shell_run(stored + 1, NULL, 10000, &result);
                if (result.exit_code == 0 && result.output != NULL) key = pi_str_trim_dup(result.output);
                pi_exec_result_free(&result);
            } else {
                key = pi_strdup(stored);
            }
        }
    }
    pi_json_free(config);
    return key;
}

char *pi_ca_catalog_api_key(const pi_ca_model_catalog_t *catalog, const char *provider,
                            const char *explicit_key) {
    if (explicit_key != NULL && explicit_key[0] != '\0') return pi_strdup(explicit_key);
    char *from_config = models_config_api_key(catalog, provider);
    if (from_config != NULL && from_config[0] != '\0') return from_config;
    free(from_config);
    return pi_ai_resolve_api_key(provider, NULL, catalog != NULL ? catalog->auth_path : NULL);
}

static pi_ai_model_t *custom_model(const char *provider, const char *model_id, const char *base_url) {
    pi_ai_model_t *model = pi_malloc(sizeof(*model));
    memset(model, 0, sizeof(*model));
    model->provider = pi_strdup(provider != NULL ? provider : "custom");
    model->id = pi_strdup(model_id);
    model->name = pi_strdup(model_id);
    model->api = pi_strdup("openai-completions");
    model->base_url = pi_strdup(base_url);
    model->reasoning = false;
    model->image_input = true;
    model->context_window = 128000;
    model->max_tokens = 16384;
    return model;
}

pi_ai_model_t *pi_ca_catalog_custom(pi_ca_model_catalog_t *catalog, const char *provider,
                                    const char *model_id, const char *api_key,
                                    const char *base_url) {
    (void)catalog;
    (void)api_key;
    if (model_id == NULL) return NULL;
    const char *effective_base = base_url;
    const char *env_base = getenv("PITH_BASE_URL");
    if ((effective_base == NULL || effective_base[0] == '\0') && env_base != NULL && env_base[0] != '\0') {
        effective_base = env_base;
    }
    if (provider != NULL) {
        const char *default_base = pi_ai_default_base_url(provider);
        if (effective_base == NULL || effective_base[0] == '\0') effective_base = default_base;
    }
    if (effective_base == NULL || effective_base[0] == '\0') return NULL;
    return custom_model(provider != NULL ? provider : "custom", model_id, effective_base);
}

pi_ai_model_t *pi_ca_catalog_find(pi_ca_model_catalog_t *catalog, const char *pattern,
                                  const char *provider, const char *api_key,
                                  const char *base_url_override, char **error) {
    if (error != NULL) *error = NULL;
    if (catalog == NULL) {
        if (error != NULL) *error = pi_strdup("Model catalog is not initialized");
        return NULL;
    }
    if (pattern == NULL || pattern[0] == '\0') {
        if (error != NULL) *error = pi_strdup("Model is required");
        return NULL;
    }
    char *clean = pi_strdup(pattern);
    char *colon = strrchr(clean, ':');
    if (colon != NULL && strchr(colon, '/') == NULL) *colon = '\0';
    char *provider_hint = provider != NULL && provider[0] != '\0' ? pi_strdup(provider) : NULL;
    const char *id_part = clean;
    char *slash = strchr(clean, '/');
    if (slash != NULL && (provider_hint == NULL)) {
        provider_hint = pi_strndup(clean, (size_t)(slash - clean));
        id_part = slash + 1;
    }
    pi_ai_model_t *found = pi_ai_model_find_exact(&catalog->models, provider_hint, id_part);
    if (found == NULL) found = pi_ai_model_find(&catalog->models, id_part, provider_hint, api_key);
    pi_ai_model_t *result = NULL;
    if (found != NULL) {
        result = pi_ai_model_copy(found);
        const char *base = base_url_override;
        const char *env_base = getenv("PITH_BASE_URL");
        if ((base == NULL || base[0] == '\0') && env_base != NULL && env_base[0] != '\0') base = env_base;
        if (base != NULL && base[0] != '\0') {
            free(result->base_url);
            result->base_url = pi_strdup(base);
        }
    } else {
        const char *env_base_check = getenv("PITH_BASE_URL");
        bool has_base_override = (base_url_override != NULL && base_url_override[0] != '\0') ||
                                 (env_base_check != NULL && env_base_check[0] != '\0');
        const char *default_base = provider_hint != NULL ? pi_ai_default_base_url(provider_hint) : NULL;
        if (has_base_override || default_base == NULL) {
            result = pi_ca_catalog_custom(catalog, provider_hint, id_part, api_key, base_url_override);
        }
        if (result == NULL) {
            if (error != NULL) *error = pi_asprintf("Model not found: %s", pattern);
            free(provider_hint);
            free(clean);
            return NULL;
        }
    }
    free(provider_hint);
    free(clean);
    return result;
}

bool pi_ca_catalog_has_provider(const pi_ca_model_catalog_t *catalog, const char *provider) {
    if (provider == NULL || provider[0] == '\0') return false;
    if (catalog != NULL) {
        for (size_t i = 0; i < catalog->models.count; ++i) {
            const pi_ai_model_t *model = &catalog->models.items[i];
            if (model->provider != NULL && strcmp(model->provider, provider) == 0) return true;
        }
    }
    if (pi_ai_provider_env_var(provider) != NULL) return true;
    if (pi_ai_default_base_url(provider) != NULL) return true;
    return false;
}

const char *pi_ca_provider_display_name(const char *provider) {
    static const struct { const char *id; const char *name; } names[] = {
        {"openai", "OpenAI"}, {"openai-codex", "OpenAI Codex"}, {"anthropic", "Anthropic"},
        {"google", "Google"}, {"google-ai-ultra", "Google AI Ultra"}, {"google-vertex", "Google Vertex"},
        {"azure", "Azure OpenAI"}, {"amazon-bedrock", "Amazon Bedrock"}, {"deepseek", "DeepSeek"},
        {"nvidia", "NVIDIA"}, {"github-copilot", "GitHub Copilot"}, {"mistral", "Mistral"},
        {"groq", "Groq"}, {"cerebras", "Cerebras"}, {"xai", "xAI"}, {"openrouter", "OpenRouter"},
        {"vercel-ai-gateway", "Vercel AI Gateway"}, {"zai", "ZAI"}, {"zai-coding-cn", "ZAI Coding CN"},
        {"opencode", "OpenCode"}, {"opencode-go", "OpenCode Go"}, {"radius", "Radius"},
        {"huggingface", "Hugging Face"}, {"fireworks", "Fireworks"}, {"together", "Together AI"},
        {"baseten", "Baseten"}, {"kimi-coding", "Kimi For Coding"}, {"meta", "Meta"},
        {"minimax", "MiniMax"}, {"minimax-cn", "MiniMax CN"}, {"moonshotai", "Moonshot AI"},
        {"moonshotai-cn", "Moonshot AI CN"}, {"ant-ling", "Ant Ling"}, {"typesafe", "Typesafe"},
        {"cloudflare-workers-ai", "Cloudflare Workers AI"}, {"cloudflare-ai-gateway", "Cloudflare AI Gateway"},
        {"xiaomi", "Xiaomi MiMo"}, {"qwen-token-plan", "Qwen Token Plan"},
        {"qwen-token-plan-cn", "Qwen Token Plan CN"},
        {"qwen-token-plan-individual", "Qwen Token Plan Individual"},
        {"qwen-token-plan-individual-cn", "Qwen Token Plan Individual CN"},
        {NULL, NULL}
    };
    for (size_t i = 0; names[i].id != NULL; ++i) {
        if (strcmp(names[i].id, provider) == 0) return names[i].name;
    }
    return provider != NULL ? provider : "unknown";
}

pi_json *pi_ca_catalog_available_json(const pi_ca_model_catalog_t *catalog) {
    return pi_ca_catalog_available_json_for(catalog, NULL);
}

pi_json *pi_ca_catalog_available_json_for(const pi_ca_model_catalog_t *catalog, const char *explicit_key) {
    pi_json *array = pi_json_new_array();
    if (catalog == NULL) return array;
    for (size_t i = 0; i < catalog->models.count; ++i) {
        const pi_ai_model_t *model = &catalog->models.items[i];
        char *key = pi_ca_catalog_api_key(catalog, model->provider, explicit_key);
        bool available = key != NULL && key[0] != '\0';
        free(key);
        if (!available) continue;
        pi_json_array_push(array, pi_ai_model_to_json(model));
    }
    return array;
}
