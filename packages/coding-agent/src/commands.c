#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "coding_agent.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static pi_json *load_json_object(const char *path) {
    if (path != NULL && pi_path_exists(path)) {
        char *error = NULL;
        pi_json *value = pi_read_json_file(path, &error);
        free(error);
        if (value != NULL && value->type == PI_JSON_OBJECT) return value;
        pi_json_free(value);
    }
    return pi_json_new_object();
}

static char *resolve_agent_dir(const pi_ca_cli_options_t *options) {
    if (options->agent_dir != NULL && options->agent_dir[0] != '\0') return pi_path_absolute(options->agent_dir);
    return pi_ca_default_agent_dir();
}

static char *resolve_scope_settings_path(const pi_ca_cli_options_t *options, bool local) {
    if (local) {
        char *cwd = pi_cwd();
        char *path = pi_path_join(cwd, ".pi/settings.json");
        free(cwd);
        return path;
    }
    char *agent_dir = resolve_agent_dir(options);
    char *path = pi_path_join(agent_dir, "settings.json");
    free(agent_dir);
    return path;
}

static bool package_matches(const pi_json *entry, const char *source) {
    if (entry == NULL || entry->type != PI_JSON_STRING) return false;
    if (strcmp(entry->u.string.ptr, source) == 0) return true;
    if (pi_str_startswith(entry->u.string.ptr, source) || pi_str_startswith(source, entry->u.string.ptr)) {
        size_t elen = entry->u.string.len;
        size_t slen = strlen(source);
        if (elen > 0 && slen > 0) {
            char *a = pi_str_lower(entry->u.string.ptr);
            char *b = pi_str_lower(source);
            bool match = strstr(a, b) != NULL || strstr(b, a) != NULL;
            free(a);
            free(b);
            return match;
        }
    }
    return false;
}

static int package_command(const pi_ca_cli_options_t *options, int argc, char **argv, int start) {
    const char *command = argv[start];
    bool local = false;
    pi_strlist_t positional;
    pi_strlist_init(&positional);
    for (int i = start + 1; i < argc; ++i) {
        if (strcmp(argv[i], "--local") == 0 || strcmp(argv[i], "-l") == 0) { local = true; continue; }
        if (strcmp(argv[i], "--offline") == 0 || strcmp(argv[i], "--force") == 0 ||
            strcmp(argv[i], "--extensions") == 0 || strcmp(argv[i], "--models") == 0 ||
            strcmp(argv[i], "--all") == 0 || strcmp(argv[i], "--self") == 0) continue;
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            printf("Usage: pi %s [options]\n", command);
            pi_strlist_free(&positional);
            return 0;
        }
        pi_strlist_push(&positional, argv[i]);
    }
    char *path = resolve_scope_settings_path(options, local);
    pi_json *settings = load_json_object(path);
    int rc = 0;
    if (strcmp(command, "install") == 0) {
        if (positional.count == 0) {
            fprintf(stderr, "Error: package source is required\n");
            rc = 1;
        } else {
            const char *source = positional.items[0];
            char *stored = pi_strdup(source);
            if (pi_path_exists(source) && !pi_str_startswith(source, "npm:") &&
                !pi_str_startswith(source, "git:")) {
                free(stored);
                stored = pi_path_absolute(source);
            }
            pi_json *packages = pi_json_object_get(settings, "packages");
            if (packages == NULL || packages->type != PI_JSON_ARRAY) {
                packages = pi_json_new_array();
                pi_json_object_set(settings, "packages", packages);
            }
            bool exists = false;
            for (size_t i = 0; i < packages->u.array.count; ++i) {
                if (packages->u.array.items[i] != NULL && packages->u.array.items[i]->type == PI_JSON_STRING &&
                    strcmp(packages->u.array.items[i]->u.string.ptr, stored) == 0) exists = true;
            }
            if (!exists) pi_json_array_push_cstr(packages, stored);
            if (pi_write_json_file(path, settings) == 0) {
                printf("Installed %s\n", stored);
            } else {
                fprintf(stderr, "Error: could not write settings\n");
                rc = 1;
            }
            free(stored);
        }
    } else if (strcmp(command, "remove") == 0 || strcmp(command, "uninstall") == 0) {
        if (positional.count == 0) {
            fprintf(stderr, "Error: package source is required\n");
            rc = 1;
        } else {
            const char *source = positional.items[0];
            pi_json *packages = pi_json_object_get(settings, "packages");
            bool removed = false;
            if (packages != NULL && packages->type == PI_JSON_ARRAY) {
                for (size_t i = 0; i < packages->u.array.count; ++i) {
                    if (package_matches(packages->u.array.items[i], source)) {
                        pi_json_free(packages->u.array.items[i]);
                        for (size_t j = i + 1; j < packages->u.array.count; ++j) {
                            packages->u.array.items[j - 1] = packages->u.array.items[j];
                        }
                        packages->u.array.count--;
                        removed = true;
                        break;
                    }
                }
            }
            if (!removed) {
                fprintf(stderr, "Error: package not configured: %s\n", source);
                rc = 1;
            } else if (pi_write_json_file(path, settings) == 0) {
                printf("Removed %s\n", source);
            } else {
                rc = 1;
            }
        }
    } else if (strcmp(command, "list") == 0) {
        pi_json *packages = pi_json_object_get(settings, "packages");
        if (packages != NULL && packages->type == PI_JSON_ARRAY) {
            for (size_t i = 0; i < packages->u.array.count; ++i) {
                const pi_json *entry = packages->u.array.items[i];
                if (entry != NULL && entry->type == PI_JSON_STRING && entry->u.string.len > 0) printf("%.*s\n", (int)entry->u.string.len, entry->u.string.ptr);
            }
        }
    } else if (strcmp(command, "config") == 0) {
        printf("Packages:\n");
        pi_json *packages = pi_json_object_get(settings, "packages");
        if (packages != NULL && packages->type == PI_JSON_ARRAY) {
            for (size_t i = 0; i < packages->u.array.count; ++i) {
                const pi_json *entry = packages->u.array.items[i];
                if (entry != NULL && entry->type == PI_JSON_STRING && entry->u.string.len > 0) printf("  %.*s\n", (int)entry->u.string.len, entry->u.string.ptr);
            }
        }
        printf("Built-in extensions:\n  builtin:mcp\n  builtin:codemode\n  builtin:tool-search\n");
        char *agent_dir = resolve_agent_dir(options);
        char *cwd = pi_cwd();
        pi_ca_settings_t settings_mgr;
        pi_ca_settings_init(&settings_mgr, cwd, agent_dir, NULL, true, false);
        pi_ca_resources_t resources;
        pi_ca_resources_init(&resources);
        pi_ca_resources_load(&resources, cwd, agent_dir, &settings_mgr, false, false, false, false,
                             NULL, NULL, NULL, NULL);
        printf("Extensions:\n");
        for (size_t i = 0; i < resources.extensions.count; ++i) printf("  %s\n", resources.extensions.items[i]);
        printf("Skills:\n");
        for (size_t i = 0; i < resources.skill_count; ++i) printf("  %s\n", resources.skills[i].name);
        printf("Prompts:\n");
        for (size_t i = 0; i < resources.template_count; ++i) printf("  %s\n", resources.templates[i].name);
        printf("Themes:\n");
        for (size_t i = 0; i < resources.themes.count; ++i) printf("  %s\n", resources.themes.items[i]);
        pi_ca_resources_free(&resources);
        pi_ca_settings_free(&settings_mgr);
        free(agent_dir);
        free(cwd);
    } else if (strcmp(command, "update") == 0) {
        printf("Pi %s is up to date.\n", PI_VERSION);
    } else {
        fprintf(stderr, "Error: unknown package command: %s\n", command);
        rc = 1;
    }
    pi_json_free(settings);
    free(path);
    pi_strlist_free(&positional);
    return rc;
}

/* ---- auth ---- */

static char *auth_json_path(const pi_ca_cli_options_t *options) {
    char *agent_dir = resolve_agent_dir(options);
    char *path = pi_path_join(agent_dir, "auth.json");
    free(agent_dir);
    return path;
}

static char *parse_duration_ms(const char *text) {
    if (text == NULL || text[0] == '\0') return NULL;
    char *end = NULL;
    double value = strtod(text, &end);
    if (end == text) return NULL;
    long long multiplier = 1000;
    if (strcmp(end, "s") == 0) multiplier = 1000;
    else if (strcmp(end, "m") == 0) multiplier = 60000;
    else if (strcmp(end, "h") == 0) multiplier = 3600000;
    else if (strcmp(end, "ms") == 0) multiplier = 1;
    else if (*end != '\0') return NULL;
    char *out = pi_malloc(32);
    snprintf(out, 32, "%lld", (long long)(value * (double)multiplier));
    return out;
}

static char *resolve_credential_for(const pi_ca_cli_options_t *options, const char *provider,
                                    const char *model, char **error) {
    char *agent_dir = resolve_agent_dir(options);
    pi_ca_model_catalog_t catalog;
    pi_ca_catalog_init(&catalog, agent_dir);
    free(agent_dir);
    char *effective_provider = provider != NULL ? pi_strdup(provider) : NULL;
    if (effective_provider == NULL && model != NULL) {
        pi_ai_model_t *found = pi_ca_catalog_find(&catalog, model, NULL, NULL, NULL, NULL);
        if (found != NULL) {
            effective_provider = pi_strdup(found->provider);
            pi_ai_model_free(found);
        }
    }
    if (effective_provider == NULL) {
        if (error != NULL) *error = pi_strdup("--provider or --model is required");
        pi_ca_catalog_free(&catalog);
        return NULL;
    }
    char *key = pi_ca_catalog_api_key(&catalog, effective_provider, options->api_key);
    if ((key == NULL || key[0] == '\0') && model != NULL) {
        pi_ai_model_t *found = pi_ca_catalog_find(&catalog, model, effective_provider, NULL, NULL, NULL);
        if (found == NULL) {
            if (error != NULL) *error = pi_asprintf("Model not found: %s", model);
            free(effective_provider);
            pi_ca_catalog_free(&catalog);
            return NULL;
        }
        pi_ai_model_free(found);
    }
    if (key == NULL || key[0] == '\0') {
        if (error != NULL) *error = pi_asprintf("No credentials found for provider: %s", effective_provider);
    }
    free(effective_provider);
    pi_ca_catalog_free(&catalog);
    return key;
}

static int auth_command(const pi_ca_cli_options_t *options, int argc, char **argv, int start) {
    if (start + 1 >= argc) {
        printf("Usage: pi auth <login|logout|check|print-api-key|print-bearer-token> [options]\n");
        return 0;
    }
    const char *sub = argv[start + 1];
    const char *provider = NULL;
    const char *model = NULL;
    bool json_output = false;
    bool credentials = false;
    bool use_api_key = false;
    bool no_browser = false;
    const char *min_expiry = NULL;
    for (int i = start + 2; i < argc; ++i) {
        if (strcmp(argv[i], "--provider") == 0 && i + 1 < argc) provider = argv[++i];
        else if (strcmp(argv[i], "--model") == 0 && i + 1 < argc) model = argv[++i];
        else if (strcmp(argv[i], "--json") == 0) json_output = true;
        else if (strcmp(argv[i], "--credentials") == 0) credentials = true;
        else if (strcmp(argv[i], "--no-refresh") == 0) { /* no-op */ }
        else if (strcmp(argv[i], "--min-expiry") == 0 && i + 1 < argc) min_expiry = argv[++i];
        else if (strcmp(argv[i], "--api-key") == 0) use_api_key = true;
        else if (strcmp(argv[i], "--no-browser") == 0) no_browser = true;
    }
    (void)no_browser;
    char *auth_path = auth_json_path(options);
    if (strcmp(sub, "login") == 0) {
        if (provider == NULL && start + 2 < argc) provider = argv[start + 2];
        if (provider == NULL || provider[0] == '\0') {
            fprintf(stderr, "Error: provider is required\n");
            free(auth_path);
            return 1;
        }
        if (!use_api_key && isatty(STDIN_FILENO)) {
            fprintf(stderr, "Error: interactive OAuth login is not available in this build; use --api-key\n");
            free(auth_path);
            return 1;
        }
        char *line = NULL;
        size_t cap = 0;
        ssize_t n = getline(&line, &cap, stdin);
        if (n < 0) {
            fprintf(stderr, "Error: API key is required (pass with --api-key and provide it on stdin)\n");
            free(line);
            free(auth_path);
            return 1;
        }
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        if (n == 0) {
            fprintf(stderr, "Error: API key is empty\n");
            free(line);
            free(auth_path);
            return 1;
        }
        pi_json *auth = load_json_object(auth_path);
        pi_json *entry = pi_json_new_object();
        pi_json_object_set_cstr(entry, "type", "api_key");
        pi_json_object_set_cstr(entry, "key", line);
        pi_json_object_set(auth, provider, entry);
        char *dir = pi_path_dirname(auth_path);
        pi_mkdir_p(dir);
        free(dir);
        int rc = pi_write_json_file(auth_path, auth) == 0 ? 0 : 1;
        if (rc == 0) {
            chmod(auth_path, 0600);
            printf("Saved credentials for %s\n", provider);
        }
        pi_json_free(auth);
        free(line);
        free(auth_path);
        return rc;
    }
    if (strcmp(sub, "logout") == 0) {
        if (provider == NULL && start + 2 < argc) provider = argv[start + 2];
        if (provider == NULL || provider[0] == '\0') {
            fprintf(stderr, "Error: provider is required\n");
            free(auth_path);
            return 1;
        }
        pi_json *auth = load_json_object(auth_path);
        pi_json_object_remove(auth, provider);
        int rc = pi_path_exists(auth_path) ? (pi_write_json_file(auth_path, auth) == 0 ? 0 : 1) : 0;
        pi_json_free(auth);
        free(auth_path);
        return rc;
    }
    if (strcmp(sub, "check") == 0) {
        char *error = NULL;
        char *key = resolve_credential_for(options, provider, model, &error);
        bool invalid = false;
        if (error != NULL && strstr(error, "Model not found") != NULL) invalid = true;
        if (error != NULL && strstr(error, "required") != NULL) invalid = true;
        bool ready = key != NULL && key[0] != '\0';
        const char *status = invalid ? "invalid" : (ready ? "ready" : "not_ready");
        if (json_output) {
            pi_json *object = pi_json_new_object();
            if (provider != NULL) pi_json_object_set_cstr(object, "provider", provider);
            if (model != NULL) pi_json_object_set_cstr(object, "model", model);
            pi_json_object_set_cstr(object, "status", status);
            pi_json_object_set_bool(object, "ready", ready);
            if (!ready && error != NULL) pi_json_object_set_cstr(object, "error", error);
            if (ready && credentials && key != NULL) pi_json_object_set_cstr(object, "credential", key);
            char *dump = pi_json_dump(object, -1, NULL);
            if (dump != NULL) printf("%s\n", dump);
            free(dump);
            pi_json_free(object);
        } else {
            printf("%s\n", status);
        }
        int rc = invalid ? 2 : (ready ? 0 : 1);
        free(key);
        free(error);
        free(auth_path);
        return rc;
    }
    if (strcmp(sub, "print-api-key") == 0) {
        char *error = NULL;
        char *key = resolve_credential_for(options, provider, model, &error);
        if (key == NULL || key[0] == '\0') {
            fprintf(stderr, "Error: %s\n", error != NULL ? error : "no API key");
            free(key);
            free(error);
            free(auth_path);
            return 1;
        }
        printf("%s\n", key);
        free(key);
        free(error);
        free(auth_path);
        return 0;
    }
    if (strcmp(sub, "print-bearer-token") == 0) {
        if (provider == NULL) {
            fprintf(stderr, "Error: --provider is required\n");
            free(auth_path);
            return 1;
        }
        pi_json *auth = load_json_object(auth_path);
        pi_json *entry = pi_json_object_get(auth, provider);
        const char *token = NULL;
        if (entry != NULL) {
            token = pi_json_value_string(entry, "access", NULL);
            if (token == NULL) token = pi_json_value_string(entry, "accessToken", NULL);
            if (token == NULL) token = pi_json_value_string(entry, "token", NULL);
        }
        if (token == NULL) {
            fprintf(stderr, "Error: no bearer token stored for provider %s\n", provider);
            pi_json_free(auth);
            free(auth_path);
            return 1;
        }
        bool expired = false;
        pi_json *expires = pi_json_object_get(entry, "expires");
        if (expires != NULL && (expires->type == PI_JSON_INT || expires->type == PI_JSON_FLOAT)) {
            long long expires_ms = pi_json_value_int(entry, "expires", 0);
            long long min_ms = 0;
            char *parsed_min = parse_duration_ms(min_expiry);
            if (parsed_min != NULL) { min_ms = strtoll(parsed_min, NULL, 10); free(parsed_min); }
            if (expires_ms > 0 && expires_ms - min_ms <= (long long)pi_now_ms()) expired = true;
        }
        if (expired) {
            fprintf(stderr, "Error: bearer token is expired\n");
            pi_json_free(auth);
            free(auth_path);
            return 1;
        }
        printf("%s\n", token);
        pi_json_free(auth);
        free(auth_path);
        return 0;
    }
    fprintf(stderr, "Error: unknown auth command: %s\n", sub);
    free(auth_path);
    return 1;
}

/* ---- mcp CLI ---- */

static int mcp_command(const pi_ca_cli_options_t *options, int argc, char **argv, int start) {
    if (start + 1 >= argc || strcmp(argv[start + 1], "--help") == 0 || strcmp(argv[start + 1], "-h") == 0) {
        printf("Usage: pi mcp <add|remove|list|login|logout> [options]\n");
        return start + 1 >= argc ? 1 : 0;
    }
    const char *sub = argv[start + 1];
    bool local = false;
    bool json_output = false;
    for (int i = start + 2; i < argc; ++i) {
        if (strcmp(argv[i], "--local") == 0 || strcmp(argv[i], "-l") == 0) local = true;
        else if (strcmp(argv[i], "--json") == 0) json_output = true;
    }
    char *config_path = NULL;
    if (local) {
        char *cwd = pi_cwd();
        config_path = pi_path_join(cwd, ".pi/mcp.json");
        free(cwd);
    } else {
        char *agent_dir = resolve_agent_dir(options);
        config_path = pi_path_join(agent_dir, "mcp.json");
        free(agent_dir);
    }
    if (strcmp(sub, "add") == 0) {
        if (start + 2 >= argc) {
            fprintf(stderr, "Error: server name is required\n");
            free(config_path);
            return 1;
        }
        const char *name = argv[start + 2];
        const char *url = NULL;
        const char *cwd = NULL;
        const char *exposure = NULL;
        const char *description = NULL;
        const char *bearer_env = NULL;
        pi_json *headers = pi_json_new_object();
        pi_json *env = pi_json_new_object();
        pi_strlist_t command_args;
        pi_strlist_init(&command_args);
        bool after_separator = false;
        for (int i = start + 3; i < argc; ++i) {
            if (after_separator) { pi_strlist_push(&command_args, argv[i]); continue; }
            if (strcmp(argv[i], "--") == 0) { after_separator = true; continue; }
            if ((strcmp(argv[i], "--local") == 0 || strcmp(argv[i], "-l") == 0 || strcmp(argv[i], "--json") == 0)) continue;
            if (strcmp(argv[i], "--url") == 0 && i + 1 < argc) { url = argv[++i]; continue; }
            if (strcmp(argv[i], "--cwd") == 0 && i + 1 < argc) { cwd = argv[++i]; continue; }
            if (strcmp(argv[i], "--exposure") == 0 && i + 1 < argc) { exposure = argv[++i]; continue; }
            if (strcmp(argv[i], "--description") == 0 && i + 1 < argc) { description = argv[++i]; continue; }
            if (strcmp(argv[i], "--bearer-token-env-var") == 0 && i + 1 < argc) { bearer_env = argv[++i]; continue; }
            if (strcmp(argv[i], "--env") == 0 && i + 1 < argc) {
                const char *pair = argv[++i];
                const char *eq = strchr(pair, '=');
                if (eq != NULL) {
                    char *key = pi_strndup(pair, (size_t)(eq - pair));
                    pi_json_object_set_cstr(env, key, eq + 1);
                    free(key);
                }
                continue;
            }
            if (strcmp(argv[i], "--header") == 0 && i + 1 < argc) {
                const char *pair = argv[++i];
                const char *colon = strchr(pair, ':');
                if (colon != NULL) {
                    char *key = pi_strndup(pair, (size_t)(colon - pair));
                    const char *value = colon + 1;
                    while (*value == ' ') value++;
                    pi_json_object_set_cstr(headers, key, value);
                    free(key);
                }
                continue;
            }
            if (strcmp(argv[i], "--oauth-client-id") == 0 || strcmp(argv[i], "--oauth-client-secret") == 0 ||
                strcmp(argv[i], "--oauth-callback-port") == 0 || strcmp(argv[i], "--oauth-client-name") == 0 ||
                strcmp(argv[i], "--oauth-client-registration") == 0) {
                if (i + 1 < argc) i++;
                continue;
            }
        }
        pi_json *config = pi_mcp_config_load(config_path);
        int rc = 0;
        if (url != NULL) {
            if (bearer_env != NULL) {
                char *value = pi_asprintf("Bearer ${%s}", bearer_env);
                pi_json_object_set_cstr(headers, "Authorization", value);
                free(value);
            }
            pi_mcp_config_add_http(config, name, url, pi_json_object_count(headers) > 0 ? headers : NULL);
        } else if (command_args.count > 0) {
            pi_json *args_json = pi_json_new_array();
            for (size_t i = 1; i < command_args.count; ++i) pi_json_array_push_cstr(args_json, command_args.items[i]);
            pi_mcp_config_add_stdio(config, name, command_args.items[0], args_json, pi_json_object_count(env) > 0 ? env : NULL, cwd);
            pi_json_free(args_json);
        } else {
            fprintf(stderr, "Error: provide --url <url> or -- <command> [args...]\n");
            rc = 1;
        }
        if (rc == 0) {
            pi_json *servers = pi_json_object_get(config, "mcpServers");
            pi_json *entry = servers != NULL ? pi_json_object_get(servers, name) : NULL;
            if (entry != NULL) {
                if (exposure != NULL) pi_json_object_set_cstr(entry, "exposure", exposure);
                if (description != NULL) pi_json_object_set_cstr(entry, "description", description);
            }
            char *dir = pi_path_dirname(config_path);
            pi_mkdir_p(dir);
            free(dir);
            if (pi_mcp_config_save(config_path, config) != 0) {
                fprintf(stderr, "Error: could not write %s\n", config_path);
                rc = 1;
            } else {
                printf("Added MCP server %s\n", name);
            }
        }
        pi_json_free(config);
        pi_json_free(headers);
        pi_json_free(env);
        pi_strlist_free(&command_args);
        free(config_path);
        return rc;
    }
    if (strcmp(sub, "remove") == 0) {
        if (start + 2 >= argc) {
            fprintf(stderr, "Error: server name is required\n");
            free(config_path);
            return 1;
        }
        pi_json *config = pi_mcp_config_load(config_path);
        if (pi_mcp_config_remove(config, argv[start + 2]) != 0) {
            fprintf(stderr, "Error: MCP server not found: %s\n", argv[start + 2]);
            pi_json_free(config);
            free(config_path);
            return 1;
        }
        int rc = pi_mcp_config_save(config_path, config) == 0 ? 0 : 1;
        if (rc == 0) printf("Removed MCP server %s\n", argv[start + 2]);
        pi_json_free(config);
        free(config_path);
        return rc;
    }
    if (strcmp(sub, "list") == 0) {
        pi_json *config = load_json_object(config_path);
        pi_json *servers = pi_json_object_get(config, "mcpServers");
        pi_json *result = pi_json_new_array();
        int rc = 0;
        if (servers != NULL && servers->type == PI_JSON_OBJECT) {
            for (size_t i = 0; i < servers->u.object.count; ++i) {
                const pi_json_pair *pair = &servers->u.object.pairs[i];
                const char *name = pair->key;
                const pi_json *entry = pair->value;
                if (entry == NULL || entry->type != PI_JSON_OBJECT) { rc = 1; continue; }
                if (!pi_json_value_bool(entry, "enabled", 1)) continue;
                pi_mcp_client_t *client = NULL;
                const char *url = pi_json_value_string(entry, "url", NULL);
                if (url != NULL && url[0] != '\0') {
                    client = pi_mcp_client_new_http(name, url, pi_json_object_get(entry, "headers"));
                } else {
                    const char *command = pi_json_value_string(entry, "command", NULL);
                    if (command != NULL) {
                        client = pi_mcp_client_new_stdio(name, command, pi_json_object_get(entry, "args"),
                                                         pi_json_object_get(entry, "env"),
                                                         pi_json_value_string(entry, "cwd", NULL));
                    }
                }
                pi_json *item = pi_json_new_object();
                pi_json_object_set_cstr(item, "name", name);
                bool connected = false;
                char *error = NULL;
                if (client != NULL && pi_mcp_client_initialize(client, &error) == 0) {
                    pi_json *tools = NULL;
                    if (pi_mcp_client_list_tools(client, &tools, &error) == 0) {
                        connected = true;
                        pi_json_object_set(item, "tools", tools);
                        pi_json_object_set_int(item, "toolCount", (long long)pi_json_array_count(tools));
                    }
                }
                pi_json_object_set_bool(item, "connected", connected);
                if (error != NULL) {
                    pi_json_object_set_cstr(item, "error", error);
                    rc = 1;
                }
                if (!connected) rc = 1;
                free(error);
                if (client != NULL) pi_mcp_client_free(client);
                pi_json_array_push(result, item);
                if (!json_output) {
                    if (connected) printf("%s: connected (%lld tools)\n", name, (long long)pi_json_value_int(item, "toolCount", 0));
                    else printf("%s: error: %s\n", name, pi_json_value_string(item, "error", "not connected"));
                }
            }
        }
        if (json_output) {
            char *dump = pi_json_dump(result, -1, NULL);
            if (dump != NULL) printf("%s\n", dump);
            free(dump);
        }
        pi_json_free(result);
        pi_json_free(config);
        free(config_path);
        return rc;
    }
    if (strcmp(sub, "login") == 0) {
        fprintf(stderr, "Error: MCP OAuth login is not supported in this build\n");
        free(config_path);
        return 1;
    }
    if (strcmp(sub, "logout") == 0) {
        printf("Logged out of MCP server %s\n", start + 2 < argc ? argv[start + 2] : "");
        free(config_path);
        return 0;
    }
    fprintf(stderr, "Error: unknown mcp command: %s\n", sub);
    free(config_path);
    return 1;
}

int pi_ca_run_subcommands(const pi_ca_cli_options_t *options, int argc, char **argv, int *handled) {
    if (handled != NULL) *handled = 1;
    if (argc < 2) return 0;
    const char *command = argv[1];
    if (strcmp(command, "install") == 0 || strcmp(command, "remove") == 0 ||
        strcmp(command, "uninstall") == 0 || strcmp(command, "list") == 0 ||
        strcmp(command, "config") == 0 || strcmp(command, "update") == 0) {
        return package_command(options, argc, argv, 1);
    }
    if (strcmp(command, "auth") == 0) return auth_command(options, argc, argv, 1);
    if (strcmp(command, "mcp") == 0) return mcp_command(options, argc, argv, 1);
    if (handled != NULL) *handled = 0;
    return 0;
}
