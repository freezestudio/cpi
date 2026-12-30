#define _GNU_SOURCE
/**
 * @file pith_config.c
 * @brief Configuration management implementation
 */

#include "pith/pith.h"
#include "pith/pith_error.h"
#include "pith/pith_util.h"
#include "pith/base/json.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

/* ============================================================================
 * Configuration Structure
 * ============================================================================ */

typedef struct pith_config {
    char *agent_dir;
    char *cwd;
    char *session_dir;
    char *model;
    char *provider;
    char *session_id;
    pi_json *default_tools;
    bool tool_execution;
    bool allow_write;
    bool allow_edit;
    bool allow_bash;
    bool allow_grep;
    bool allow_find;
    bool allow_ls;
    bool read_only_mode;
    bool debug_mode;
    size_t max_tokens;
    size_t context_window;
    int thinking_level;
    int cache_enabled;
    int max_turns;
    bool use_thinking;
} pith_config_t;

/* ============================================================================
 * Configuration Functions
 * ============================================================================ */

pith_config_t *pith_config_new(void) {
    pith_config_t *config = NULL;
    
    config = (pith_config_t *)malloc(sizeof(pith_config_t));
    if (config == NULL) {
        return NULL;
    }
    
    /* Default values */
    config->agent_dir = NULL;
    config->cwd = NULL;
    config->session_dir = NULL;
    config->model = NULL;
    config->provider = NULL;
    config->session_id = NULL;
    config->default_tools = NULL;
    config->tool_execution = true;
    config->allow_write = true;
    config->allow_edit = true;
    config->allow_bash = true;
    config->allow_grep = true;
    config->allow_find = true;
    config->allow_ls = true;
    config->read_only_mode = false;
    config->debug_mode = false;
    config->max_tokens = 16384;
    config->context_window = 8192;
    config->thinking_level = 1;
    config->cache_enabled = 1;
    config->max_turns = 100;
    config->use_thinking = true;
    
    return config;
}

void pith_config_free(pith_config_t *config) {
    if (config == NULL) {
        return;
    }
    
    free(config->agent_dir);
    free(config->cwd);
    free(config->session_dir);
    free(config->model);
    free(config->provider);
    free(config->session_id);
    pi_json_free(config->default_tools);
    free(config);
}

/* ============================================================================
 * JSON field helpers
 * ============================================================================ */

/* Use the ordered JSON parser rather than substring matching so whitespace,
 * escaped strings, and booleans in ordinary settings files are handled. */
static int config_string_field(pi_json *root, const char *key, char **destination) {
    const char *value = NULL;
    size_t len = 0U;
    if (!pi_json_get_string(root, key, &value, &len)) {
        return 0;
    }
    if (memchr(value, '\0', len) != NULL) {
        return -1;
    }
    char *copy = (char *)malloc(len + 1U);
    if (copy == NULL) {
        return -1;
    }
    memcpy(copy, value, len);
    copy[len] = '\0';
    free(*destination);
    *destination = copy;
    return 1;
}

static int config_bool_field(pi_json *root, const char *key, bool *destination) {
    pi_json *value = pi_json_object_get(root, key);
    if (value == NULL) {
        return 0;
    }
    if (value->type == PI_JSON_BOOL) {
        *destination = value->u.boolean != 0;
        return 1;
    }
    /* Accept the legacy numeric representation as well. */
    if (value->type == PI_JSON_INT) {
        *destination = value->u.integer != 0;
        return 1;
    }
    if (value->type == PI_JSON_UINT) {
        *destination = value->u.uinteger != 0;
        return 1;
    }
    return 0;
}

static int config_int_field(pi_json *root, const char *key, int *destination) {
    long long value = 0LL;
    if (!pi_json_get_int(root, key, &value) || value < (long long)INT_MIN ||
        value > (long long)INT_MAX) {
        return 0;
    }
    *destination = (int)value;
    return 1;
}

static int config_size_field(pi_json *root, const char *key, size_t *destination) {
    long long value = 0LL;
    if (!pi_json_get_int(root, key, &value) || value < 0LL ||
        (unsigned long long)value > (unsigned long long)SIZE_MAX) {
        return 0;
    }
    *destination = (size_t)value;
    return 1;
}

static int config_object_set(pi_json *object, const char *key, pi_json *value) {
    if (value == NULL) {
        return 0;
    }
    if (!pi_json_object_set(object, key, value)) {
        pi_json_free(value);
        return 0;
    }
    return 1;
}

pith_config_t *pith_config_load(const char *path) {
    if (path == NULL) {
        return pith_config_new();
    }

    char content[65536];
    size_t content_len = 0;
    if (pith_file_read(path, content, sizeof(content), &content_len) != PITH_OK) {
        /* Preserve the historical behavior for a missing/unreadable file. */
        return pith_config_new();
    }

    pith_config_t *config = pith_config_new();
    if (config == NULL) {
        return NULL;
    }
    char *parse_error = NULL;
    pi_json *root = pi_json_parse(content, content_len, &parse_error);
    free(parse_error);
    if (root == NULL || root->type != PI_JSON_OBJECT) {
        pi_json_free(root);
        return config;
    }

    (void)config_string_field(root, "agent_dir", &config->agent_dir);
    (void)config_string_field(root, "cwd", &config->cwd);
    (void)config_string_field(root, "session_dir", &config->session_dir);
    (void)config_string_field(root, "model", &config->model);
    (void)config_string_field(root, "provider", &config->provider);
    (void)config_string_field(root, "session_id", &config->session_id);

    (void)config_bool_field(root, "tool_execution", &config->tool_execution);
    (void)config_bool_field(root, "allow_write", &config->allow_write);
    (void)config_bool_field(root, "allow_edit", &config->allow_edit);
    (void)config_bool_field(root, "allow_bash", &config->allow_bash);
    (void)config_bool_field(root, "allow_grep", &config->allow_grep);
    (void)config_bool_field(root, "allow_find", &config->allow_find);
    (void)config_bool_field(root, "allow_ls", &config->allow_ls);
    (void)config_bool_field(root, "read_only_mode", &config->read_only_mode);
    (void)config_bool_field(root, "debug_mode", &config->debug_mode);
    (void)config_bool_field(root, "use_thinking", &config->use_thinking);
    /* Accept the upstream spellings when using a pi settings file. */
    (void)config_bool_field(root, "readOnly", &config->read_only_mode);
    (void)config_bool_field(root, "debugMode", &config->debug_mode);

    (void)config_size_field(root, "max_tokens", &config->max_tokens);
    (void)config_size_field(root, "context_window", &config->context_window);
    (void)config_int_field(root, "thinking_level", &config->thinking_level);
    (void)config_int_field(root, "cache_enabled", &config->cache_enabled);
    (void)config_int_field(root, "max_turns", &config->max_turns);

    pi_json *default_tools = pi_json_object_get(root, "defaultTools");
    if (default_tools != NULL) {
        /* Preserve malformed/non-array values too: upstream resolves them to
         * an empty tool selection rather than silently restoring defaults. */
        pi_json *copy = pi_json_copy(default_tools);
        if (copy != NULL) {
            pi_json_free(config->default_tools);
            config->default_tools = copy;
        }
    }

    pi_json_free(root);
    return config;
}

int pith_config_save(const pith_config_t *config, const char *path) {
    if (config == NULL || path == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }

    pi_json *root = pi_json_new_object();
    if (root == NULL) {
        return PITH_ERR_CONFIG_ERROR;
    }
    int ok =
        config_object_set(root, "agent_dir", pi_json_new_string(
            config->agent_dir != NULL ? config->agent_dir : "",
            config->agent_dir != NULL ? strlen(config->agent_dir) : 0U)) &&
        config_object_set(root, "cwd", pi_json_new_string(
            config->cwd != NULL ? config->cwd : "",
            config->cwd != NULL ? strlen(config->cwd) : 0U)) &&
        config_object_set(root, "session_dir", pi_json_new_string(
            config->session_dir != NULL ? config->session_dir : "",
            config->session_dir != NULL ? strlen(config->session_dir) : 0U)) &&
        config_object_set(root, "model", pi_json_new_string(
            config->model != NULL ? config->model : "",
            config->model != NULL ? strlen(config->model) : 0U)) &&
        config_object_set(root, "provider", pi_json_new_string(
            config->provider != NULL ? config->provider : "",
            config->provider != NULL ? strlen(config->provider) : 0U)) &&
        config_object_set(root, "session_id", pi_json_new_string(
            config->session_id != NULL ? config->session_id : "",
            config->session_id != NULL ? strlen(config->session_id) : 0U)) &&
        config_object_set(root, "tool_execution", pi_json_new_bool(config->tool_execution)) &&
        config_object_set(root, "allow_write", pi_json_new_bool(config->allow_write)) &&
        config_object_set(root, "allow_edit", pi_json_new_bool(config->allow_edit)) &&
        config_object_set(root, "allow_bash", pi_json_new_bool(config->allow_bash)) &&
        config_object_set(root, "allow_grep", pi_json_new_bool(config->allow_grep)) &&
        config_object_set(root, "allow_find", pi_json_new_bool(config->allow_find)) &&
        config_object_set(root, "allow_ls", pi_json_new_bool(config->allow_ls)) &&
        config_object_set(root, "read_only_mode", pi_json_new_bool(config->read_only_mode)) &&
        config_object_set(root, "debug_mode", pi_json_new_bool(config->debug_mode)) &&
        config_object_set(root, "max_tokens", pi_json_new_uint((unsigned long long)config->max_tokens)) &&
        config_object_set(root, "context_window", pi_json_new_uint((unsigned long long)config->context_window)) &&
        config_object_set(root, "thinking_level", pi_json_new_int(config->thinking_level)) &&
        config_object_set(root, "cache_enabled", pi_json_new_int(config->cache_enabled)) &&
        config_object_set(root, "max_turns", pi_json_new_int(config->max_turns)) &&
        config_object_set(root, "use_thinking", pi_json_new_bool(config->use_thinking));
    if (ok && config->default_tools != NULL) {
        ok = config_object_set(root, "defaultTools", pi_json_copy(config->default_tools));
    }
    if (!ok) {
        pi_json_free(root);
        return PITH_ERR_CONFIG_ERROR;
    }

    char *error = NULL;
    char *json = pi_json_dump(root, 2, &error);
    pi_json_free(root);
    if (json == NULL) {
        free(error);
        return PITH_ERR_CONFIG_ERROR;
    }
    free(error);
    int ret = pith_file_write(path, json);
    free(json);
    return ret;
}

int pith_config_get(const pith_config_t *config, const char *key,
                    char *value, size_t value_size) {
    if (config == NULL || key == NULL || value == NULL || value_size == 0) {
        return PITH_ERR_INVALID_ARGS;
    }
    
    if (strcmp(key, "agent_dir") == 0) {
        strncpy(value, config->agent_dir ? config->agent_dir : "", value_size - 1);
        value[value_size - 1] = '\0';
    } else if (strcmp(key, "cwd") == 0) {
        strncpy(value, config->cwd ? config->cwd : "", value_size - 1);
        value[value_size - 1] = '\0';
    } else if (strcmp(key, "session_dir") == 0) {
        strncpy(value, config->session_dir ? config->session_dir : "", value_size - 1);
        value[value_size - 1] = '\0';
    } else if (strcmp(key, "model") == 0) {
        strncpy(value, config->model ? config->model : "", value_size - 1);
        value[value_size - 1] = '\0';
    } else if (strcmp(key, "provider") == 0) {
        strncpy(value, config->provider ? config->provider : "", value_size - 1);
        value[value_size - 1] = '\0';
    } else if (strcmp(key, "session_id") == 0) {
        strncpy(value, config->session_id ? config->session_id : "", value_size - 1);
        value[value_size - 1] = '\0';
    } else if (strcmp(key, "defaultTools") == 0) {
        if (config->default_tools == NULL) {
            value[0] = '\0';
            return PITH_OK;
        }
        char *error = NULL;
        char *json = pi_json_dump(config->default_tools, -1, &error);
        free(error);
        if (json == NULL) {
            return PITH_ERR_CONFIG_ERROR;
        }
        strncpy(value, json, value_size - 1);
        value[value_size - 1] = '\0';
        free(json);
    } else {
        return PITH_ERR_INVALID_ARGS;
    }
    
    return PITH_OK;
}

int pith_config_set(pith_config_t *config, const char *key, const char *value) {
    if (config == NULL || key == NULL || value == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    
    if (strcmp(key, "agent_dir") == 0) {
        free(config->agent_dir);
        config->agent_dir = pith_util_strdup(value);
    } else if (strcmp(key, "cwd") == 0) {
        free(config->cwd);
        config->cwd = pith_util_strdup(value);
    } else if (strcmp(key, "session_dir") == 0) {
        free(config->session_dir);
        config->session_dir = pith_util_strdup(value);
    } else if (strcmp(key, "model") == 0) {
        free(config->model);
        config->model = pith_util_strdup(value);
    } else if (strcmp(key, "provider") == 0) {
        free(config->provider);
        config->provider = pith_util_strdup(value);
    } else if (strcmp(key, "session_id") == 0) {
        free(config->session_id);
        config->session_id = pith_util_strdup(value);
    } else if (strcmp(key, "defaultTools") == 0) {
        char *error = NULL;
        pi_json *parsed = pi_json_parse(value, strlen(value), &error);
        free(error);
        if (parsed == NULL || parsed->type != PI_JSON_ARRAY) {
            pi_json_free(parsed);
            return PITH_ERR_INVALID_ARGS;
        }
        pi_json_free(config->default_tools);
        config->default_tools = parsed;
        return PITH_OK;
    } else {
        return PITH_ERR_INVALID_ARGS;
    }
    
    /* Verify the value was stored (strdup may fail under memory pressure) */
    if (strcmp(key, "agent_dir") == 0 && config->agent_dir == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    if (strcmp(key, "cwd") == 0 && config->cwd == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    if (strcmp(key, "session_dir") == 0 && config->session_dir == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    if (strcmp(key, "model") == 0 && config->model == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    if (strcmp(key, "provider") == 0 && config->provider == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    if (strcmp(key, "session_id") == 0 && config->session_id == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    
    return PITH_OK;
}

bool pith_config_get_bool(const pith_config_t *config, const char *key,
                          bool default_value) {
    if (config == NULL || key == NULL) {
        return default_value;
    }
    
    if (strcmp(key, "tool_execution") == 0) {
        return config->tool_execution;
    } else if (strcmp(key, "allow_write") == 0) {
        return config->allow_write;
    } else if (strcmp(key, "allow_edit") == 0) {
        return config->allow_edit;
    } else if (strcmp(key, "allow_bash") == 0) {
        return config->allow_bash;
    } else if (strcmp(key, "allow_grep") == 0) {
        return config->allow_grep;
    } else if (strcmp(key, "allow_find") == 0) {
        return config->allow_find;
    } else if (strcmp(key, "allow_ls") == 0) {
        return config->allow_ls;
    } else if (strcmp(key, "read_only_mode") == 0) {
        return config->read_only_mode;
    } else if (strcmp(key, "debug_mode") == 0) {
        return config->debug_mode;
    } else {
        return default_value;
    }
}
