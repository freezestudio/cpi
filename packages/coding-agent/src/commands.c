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

static void print_package_help(const char *command) {
    if (strcmp(command, "install") == 0) {
        printf("Usage:\n"
               "  pi install <source> [-l] [--approve|--no-approve]\n\n"
               "Install a package and add it to settings.\n\n"
               "Options:\n"
               "  -l, --local       Install project-locally (.pi/settings.json)\n"
               "  -a, --approve     Trust project-local files for this command\n"
               "  -na, --no-approve Ignore project-local files for this command\n\n"
               "Examples:\n"
               "  pi install npm:@foo/bar\n"
               "  pi install git:github.com/user/repo\n"
               "  pi install git:git@github.com:user/repo\n"
               "  pi install https://github.com/user/repo\n"
               "  pi install ssh://git@github.com/user/repo\n"
               "  pi install ./local/path\n\n");
    } else if (strcmp(command, "remove") == 0 || strcmp(command, "uninstall") == 0) {
        printf("Usage:\n"
               "  pi remove <source> [-l] [--approve|--no-approve]\n\n"
               "Remove a package and its source from settings.\n"
               "Alias: pi uninstall <source> [-l]\n\n"
               "Options:\n"
               "  -l, --local       Remove from project settings (.pi/settings.json)\n"
               "  -a, --approve     Trust project-local files for this command\n"
               "  -na, --no-approve Ignore project-local files for this command\n\n"
               "Examples:\n"
               "  pi remove npm:@foo/bar\n"
               "  pi uninstall npm:@foo/bar\n\n");
    } else if (strcmp(command, "update") == 0) {
        printf("Usage:\n"
               "  pi update [source|self|pi] [--self|--extensions|--models|--all] [--extension <source>] [--approve|--no-approve] [--force]\n\n"
               "Update pi, installed packages, or model catalogs.\n\n"
               "Options:\n"
               "  --self                  Update pi only (default when no target is given)\n"
               "  --extensions            Update installed packages only\n"
               "  --models                Refresh model catalogs only\n"
               "  --all                   Update pi and installed packages\n"
               "  --extension <source>    Update one package only\n"
               "  -a, --approve           Trust project-local files for this command\n"
               "  -na, --no-approve       Ignore project-local files for this command\n"
               "  --force                 Reinstall pi even if the current version is latest\n\n"
               "Short forms:\n"
               "  pi update                Update pi only\n"
               "  pi update --all          Update pi and all extensions\n"
               "  pi update --models       Refresh model catalogs only\n"
               "  pi update <source>       Update one package\n"
               "  pi update pi             Update pi only (self works as alias to pi)\n\n");
    } else if (strcmp(command, "list") == 0) {
        printf("Usage:\n"
               "  pi list [--approve|--no-approve]\n\n"
               "List installed packages from user and project settings.\n\n"
               "Options:\n"
               "  -a, --approve      Trust project-local files for this command\n"
               "  -na, --no-approve  Ignore project-local files for this command\n\n");
    } else if (strcmp(command, "config") == 0) {
        printf("Usage:\n"
               "  pi config [-l] [--approve|--no-approve]\n\n"
               "Open the resource configuration TUI to enable or disable package resources.\n"
               "Without -l, starts in global settings (~/.pi/agent/settings.json).\n"
               "Press Tab in the TUI to switch between global and project-local modes.\n\n"
               "Options:\n"
               "  -l, --local       Edit project overrides (.pi/settings.json)\n"
               "  -a, --approve     Trust project-local files for this command with -l\n"
               "  -na, --no-approve Ignore project-local files for this command with -l\n\n");
    } else {
        printf("Usage: pi %s [options]\n", command);
    }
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
            strcmp(argv[i], "--all") == 0 || strcmp(argv[i], "--self") == 0 ||
            strcmp(argv[i], "-a") == 0 || strcmp(argv[i], "--approve") == 0 ||
            strcmp(argv[i], "-na") == 0 || strcmp(argv[i], "--no-approve") == 0) continue;
        if (strcmp(argv[i], "--extension") == 0 && i + 1 < argc) { i++; continue; }
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_package_help(command);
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
                fprintf(stderr, "No matching package found for %s\n", source);
                rc = 1;
            } else if (pi_write_json_file(path, settings) == 0) {
                printf("Removed %s\n", source);
            } else {
                rc = 1;
            }
        }
    } else if (strcmp(command, "list") == 0) {
        pi_json *user_packages = pi_json_object_get(settings, "packages");
        char *cwd = pi_cwd();
        char *project_settings_path = pi_path_join(cwd, ".pi/settings.json");
        free(cwd);
        pi_json *project_settings_json = load_json_object(project_settings_path);
        pi_json *project_packages = pi_json_object_get(project_settings_json, "packages");
        size_t user_count = user_packages != NULL && user_packages->type == PI_JSON_ARRAY ? user_packages->u.array.count : 0;
        size_t project_count = project_packages != NULL && project_packages->type == PI_JSON_ARRAY ? project_packages->u.array.count : 0;
        if (user_count == 0 && project_count == 0) {
            printf("No packages installed.\n");
        } else {
            if (user_count > 0) {
                printf("User packages:\n");
                for (size_t i = 0; i < user_count; ++i) {
                    const pi_json *entry = user_packages->u.array.items[i];
                    if (entry == NULL) continue;
                    const char *source = entry->type == PI_JSON_STRING ? entry->u.string.ptr
                        : (entry->type == PI_JSON_OBJECT ? pi_json_value_string(entry, "source", NULL) : NULL);
                    if (source != NULL && source[0] != '\0') printf("  %s\n", source);
                }
            }
            if (project_count > 0) {
                if (user_count > 0) printf("\n");
                printf("Project packages:\n");
                for (size_t i = 0; i < project_count; ++i) {
                    const pi_json *entry = project_packages->u.array.items[i];
                    if (entry == NULL) continue;
                    const char *source = entry->type == PI_JSON_STRING ? entry->u.string.ptr
                        : (entry->type == PI_JSON_OBJECT ? pi_json_value_string(entry, "source", NULL) : NULL);
                    if (source != NULL && source[0] != '\0') printf("  %s\n", source);
                }
            }
        }
        pi_json_free(project_settings_json);
        free(project_settings_path);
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

static void print_auth_help(void) {
    printf(
        "Usage:\n"
        "  pi auth login <provider> [--api-key] [--no-browser]\n"
        "  pi auth logout <provider>\n"
        "  pi auth print-api-key [--provider <provider>] [--model <model>]\n"
        "  pi auth print-bearer-token [--provider <provider>] [--model <model>] [--min-expiry <duration>]\n"
        "  pi auth check [--provider <provider>] [--model <model>] [--json] [--credentials] [--no-refresh]\n\n"
        "Log in to and out of model providers, print their credentials for external clients, or check that they are ready.\n"
        "Credentials are stored in ~/.pi/agent/auth.json.\n\n"
        "Commands:\n"
        "  login <provider>        Sign in with an account in the browser, or save an API key, then exit\n"
        "  logout <provider>       Remove the stored credentials; environment variables and models.json stay\n"
        "  print-api-key           Print the resolved API key\n"
        "  print-bearer-token      Print a resolved OAuth bearer token (refreshes if expired)\n"
        "  check                   Print ready, not_ready, or invalid; exit with 0, 1, or 2\n\n"
        "Options for print-api-key, print-bearer-token, and check (at least one is required):\n"
        "  --provider <provider>   Resolve credentials for a provider\n"
        "  --model <model>         Resolve credentials from a model\n\n"
        "Options for login:\n"
        "  --api-key               Save an API key instead of signing in with an account\n"
        "  --no-browser            Do not open a browser; use another sign-in method, e.g. device code\n\n"
        "Other options:\n"
        "  --min-expiry <duration> Minimum remaining token lifetime for print-bearer-token, e.g. 30m or 1h\n"
        "  --json                  Print the check result as JSON\n"
        "  --credentials           Emit the credential from check, or include it in JSON output\n"
        "  --no-refresh            Do not refresh expired OAuth credentials during check\n");
}

static const char *provider_display_name(const char *provider) {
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
    return provider;
}

static const char *AUTH_LOGIN_PROVIDERS =
    "amazon-bedrock, ant-ling, anthropic, azure, baseten, cerebras, cloudflare-ai-gateway, "
    "cloudflare-workers-ai, deepseek, fireworks, github-copilot, google, google-ai-ultra, "
    "google-vertex, groq, huggingface, kimi-coding, meta, minimax, minimax-cn, mistral, moonshotai, "
    "moonshotai-cn, nvidia, openai, openai-codex, opencode, opencode-go, openrouter, qwen-token-plan, "
    "qwen-token-plan-cn, qwen-token-plan-individual, qwen-token-plan-individual-cn, radius, together, "
    "typesafe, vercel-ai-gateway, xai, xiaomi, xiaomi-token-plan-ams, xiaomi-token-plan-cn, "
    "xiaomi-token-plan-sgp, zai, zai-coding-cn";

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

static char *stored_auth_type(const char *auth_path, const char *provider) {
    pi_json *auth = load_json_object(auth_path);
    pi_json *entry = provider != NULL ? pi_json_object_get(auth, provider) : NULL;
    const char *type = entry != NULL ? pi_json_value_string(entry, "type", "api_key") : "api_key";
    char *result = pi_strdup(type != NULL ? type : "api_key");
    pi_json_free(auth);
    return result;
}

static char *stored_credential_ids(const char *auth_path) {
    pi_json *auth = load_json_object(auth_path);
    pi_strlist_t ids;
    pi_strlist_init(&ids);
    for (size_t i = 0; i < auth->u.object.count; ++i) {
        pi_strlist_push(&ids, auth->u.object.pairs[i].key);
    }
    for (size_t i = 1; i < ids.count; ++i) {
        size_t j = i;
        while (j > 0 && strcmp(ids.items[j - 1], ids.items[i]) > 0) j--;
        if (j != i) {
            char *v = ids.items[i];
            memmove(&ids.items[j + 1], &ids.items[j], (i - j) * sizeof(char *));
            ids.items[j] = v;
        }
    }
    pi_buf_t buf;
    pi_buf_init(&buf);
    for (size_t i = 0; i < ids.count; ++i) {
        if (i > 0) pi_buf_append(&buf, ", ");
        pi_buf_append(&buf, ids.items[i]);
    }
    if (buf.len == 0) pi_buf_append(&buf, "none");
    char *result = pi_strdup(pi_buf_cstr(&buf));
    pi_buf_free(&buf);
    pi_strlist_free(&ids);
    pi_json_free(auth);
    return result;
}

static int auth_login_command(const pi_ca_cli_options_t *options, int argc, char **argv, int start) {
    const char *provider = NULL;
    bool use_api_key = false;
    bool no_browser = false;
    for (int i = start + 2; i < argc; ++i) {
        const char *arg = argv[i];
        if (strcmp(arg, "--api-key") == 0) use_api_key = true;
        else if (strcmp(arg, "--no-browser") == 0) no_browser = true;
        else if (strcmp(arg, "--offline") == 0) continue;
        else if (arg[0] == '-' || provider != NULL) {
            fprintf(stderr, "Error: Usage: pi auth login <provider> [--api-key] [--no-browser]\n");
            return 1;
        } else provider = arg;
    }
    if (provider == NULL || provider[0] == '\0') {
        fprintf(stderr, "Error: Usage: pi auth login <provider> [--api-key] [--no-browser]\n");
        return 1;
    }
    if (use_api_key && no_browser) {
        fprintf(stderr, "Error: --no-browser only applies to account sign-in; omit it with --api-key.\n");
        return 1;
    }
    char *agent_dir = resolve_agent_dir(options);
    pi_ca_model_catalog_t catalog;
    pi_ca_catalog_init(&catalog, agent_dir);
    free(agent_dir);
    if (!pi_ca_catalog_has_provider(&catalog, provider)) {
        fprintf(stderr, "Unknown provider \"%s\".\n", provider);
        fprintf(stderr, "Providers: %s\n", AUTH_LOGIN_PROVIDERS);
        pi_ca_catalog_free(&catalog);
        return 1;
    }
    pi_ca_catalog_free(&catalog);
    if (!use_api_key) {
        fprintf(stderr, "Error: interactive OAuth login is not available in this build; use --api-key\n");
        return 1;
    }
    char *auth_path = auth_json_path(options);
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
        printf("Saved API key for %s. Credentials saved to %s\n", provider_display_name(provider), auth_path);
    }
    pi_json_free(auth);
    free(line);
    free(auth_path);
    return rc;
}

static int auth_logout_command(const pi_ca_cli_options_t *options, int argc, char **argv, int start) {
    const char *provider = NULL;
    for (int i = start + 2; i < argc; ++i) {
        const char *arg = argv[i];
        if (strcmp(arg, "--offline") == 0) continue;
        if (arg[0] == '-' || provider != NULL) {
            fprintf(stderr, "Error: Usage: pi auth logout <provider>\n");
            return 1;
        }
        provider = arg;
    }
    if (provider == NULL || provider[0] == '\0') {
        fprintf(stderr, "Error: Usage: pi auth logout <provider>\n");
        return 1;
    }
    char *auth_path = auth_json_path(options);
    pi_json *auth = load_json_object(auth_path);
    pi_json *entry = pi_json_object_get(auth, provider);
    char *agent_dir = resolve_agent_dir(options);
    pi_ca_model_catalog_t catalog;
    pi_ca_catalog_init(&catalog, agent_dir);
    free(agent_dir);
    bool known = pi_ca_catalog_has_provider(&catalog, provider);
    pi_ca_catalog_free(&catalog);
    if (entry == NULL && !known) {
        fprintf(stderr, "Unknown provider \"%s\".\n", provider);
        char *ids = stored_credential_ids(auth_path);
        fprintf(stderr, "Stored credentials: %s\n", ids);
        free(ids);
        pi_json_free(auth);
        free(auth_path);
        return 1;
    }
    if (entry == NULL) {
        printf("No stored credentials for %s. Environment variables and models.json config are unchanged.\n",
               provider_display_name(provider));
        pi_json_free(auth);
        free(auth_path);
        return 0;
    }
    char *type = pi_strdup(pi_json_value_string(entry, "type", "api_key"));
    pi_json_object_remove(auth, provider);
    int rc = pi_write_json_file(auth_path, auth) == 0 ? 0 : 1;
    if (rc == 0) {
        if (strcmp(type, "oauth") == 0) printf("Logged out of %s.\n", provider_display_name(provider));
        else printf("Removed stored API key for %s. Environment variables and models.json config are unchanged.\n",
                    provider_display_name(provider));
    }
    free(type);
    pi_json_free(auth);
    free(auth_path);
    return rc;
}

static int auth_command(const pi_ca_cli_options_t *options, int argc, char **argv, int start) {
    if (start + 1 >= argc || strcmp(argv[start + 1], "help") == 0 ||
        strcmp(argv[start + 1], "--help") == 0 || strcmp(argv[start + 1], "-h") == 0) {
        print_auth_help();
        return 0;
    }
    const char *sub = argv[start + 1];
    if (strcmp(sub, "login") == 0) return auth_login_command(options, argc, argv, start);
    if (strcmp(sub, "logout") == 0) return auth_logout_command(options, argc, argv, start);
    bool is_check = strcmp(sub, "check") == 0;
    bool is_print_key = strcmp(sub, "print-api-key") == 0;
    bool is_bearer = strcmp(sub, "print-bearer-token") == 0;
    if (!is_check && !is_print_key && !is_bearer) {
        fprintf(stderr, "Error: Unknown auth command \"%s\". Use \"pi auth login\", \"pi auth logout\", "
                        "\"pi auth print-api-key\", \"pi auth print-bearer-token\", or \"pi auth check\".\n", sub);
        return 1;
    }
    const char *provider = NULL;
    const char *model = NULL;
    bool json_output = false;
    bool credentials = false;
    const char *min_expiry = NULL;
    for (int i = start + 2; i < argc; ++i) {
        const char *arg = argv[i];
        if (strcmp(arg, "--provider") == 0 && i + 1 < argc) { provider = argv[++i]; continue; }
        if (strcmp(arg, "--model") == 0 && i + 1 < argc) { model = argv[++i]; continue; }
        if (strcmp(arg, "--min-expiry") == 0) {
            if (!is_bearer || i + 1 >= argc) {
                fprintf(stderr, "Error: --min-expiry is only supported by print-bearer-token\n");
                return is_check ? 2 : 1;
            }
            min_expiry = argv[++i];
            char *parsed = parse_duration_ms(min_expiry);
            if (parsed == NULL || parsed[0] == '\0') {
                free(parsed);
                fprintf(stderr, "Error: --min-expiry must use a duration such as 30m or 1h\n");
                return is_check ? 2 : 1;
            }
            free(parsed);
            continue;
        }
        if (strcmp(arg, "--json") == 0 || strcmp(arg, "--credentials") == 0 || strcmp(arg, "--no-refresh") == 0) {
            if (!is_check) {
                fprintf(stderr, "Error: %s is only supported by auth check\n", arg);
                return 1;
            }
            if (strcmp(arg, "--json") == 0) json_output = true;
            else if (strcmp(arg, "--credentials") == 0) credentials = true;
            continue;
        }
        if (arg[0] == '-') {
            fprintf(stderr, "Error: Unknown option %s for \"auth %s\".\n", arg, sub);
            return is_check ? 2 : 1;
        }
        fprintf(stderr, "Error: Auth commands only accept --provider and --model\n");
        return is_check ? 2 : 1;
    }
    if (is_check && (provider == NULL || provider[0] == '\0') && (model == NULL || model[0] == '\0')) {
        fprintf(stderr, "Error: Auth checks require --provider <provider> or --model <model>\n");
        return 2;
    }
    if (!is_check && (provider == NULL || provider[0] == '\0') && (model == NULL || model[0] == '\0')) {
        fprintf(stderr, "Error: Credential printing requires --provider <provider> or --model <model>\n");
        return 1;
    }
    char *auth_path = auth_json_path(options);
    char *agent_dir = resolve_agent_dir(options);
    pi_ca_model_catalog_t catalog;
    pi_ca_catalog_init(&catalog, agent_dir);
    free(agent_dir);
    char *resolved_provider = provider != NULL && provider[0] != '\0' ? pi_strdup(provider) : NULL;
    bool model_resolution_failed = false;
    if (model != NULL && model[0] != '\0') {
        char *error = NULL;
        pi_ai_model_t *found = pi_ca_catalog_find(&catalog, model, provider, NULL, NULL, &error);
        if (found == NULL) model_resolution_failed = true;
        else {
            free(resolved_provider);
            resolved_provider = pi_strdup(found->provider);
            pi_ai_model_free(found);
        }
        free(error);
    }
    int rc = 0;
    if (is_check) {
        const char *status = "not_ready";
        const char *reason = NULL;
        const char *auth_type = NULL;
        char *key = NULL;
        if (model_resolution_failed) {
            status = "invalid";
            reason = "invalid_state";
            if (resolved_provider == NULL) resolved_provider = pi_strdup(model);
            rc = 2;
        } else if (resolved_provider == NULL || !pi_ca_catalog_has_provider(&catalog, resolved_provider)) {
            status = "not_ready";
            reason = "provider_not_found";
            rc = 1;
        } else {
            key = pi_ca_catalog_api_key(&catalog, resolved_provider, NULL);
            if (key == NULL || key[0] == '\0') {
                status = "not_ready";
                reason = "credentials_not_configured";
                rc = 1;
            } else {
                status = "ready";
                char *type = stored_auth_type(auth_path, resolved_provider);
                auth_type = strcmp(type, "oauth") == 0 ? "oauth" : "api_key";
                free(type);
                rc = 0;
            }
        }
        if (json_output) {
            pi_json *object = pi_json_new_object();
            pi_json_object_set_cstr(object, "status", status);
            if (resolved_provider != NULL) pi_json_object_set_cstr(object, "provider", resolved_provider);
            if (strcmp(status, "ready") == 0) pi_json_object_set_cstr(object, "authType", auth_type);
            else if (reason != NULL) pi_json_object_set_cstr(object, "reason", reason);
            if (credentials && strcmp(status, "ready") == 0 && key != NULL) {
                pi_json_object_set_cstr(object, "credentials", key);
            }
            char *dump = pi_json_dump(object, -1, NULL);
            if (dump != NULL) printf("%s\n", dump);
            free(dump);
            pi_json_free(object);
        } else if (credentials && strcmp(status, "ready") == 0 && key != NULL) {
            printf("%s\n", key);
        } else {
            printf("%s\n", status);
        }
        free(key);
    } else if (is_print_key) {
        char *key = NULL;
        if (model_resolution_failed) {
            fprintf(stderr, "Error: Model \"%s\" not found. Use --list-models to see available models.\n", model);
            rc = 1;
        } else if (resolved_provider == NULL || !pi_ca_catalog_has_provider(&catalog, resolved_provider)) {
            fprintf(stderr, "Error: Unknown provider \"%s\". Use --list-models to see available providers.\n",
                    resolved_provider != NULL ? resolved_provider : "");
            rc = 1;
        } else {
            key = pi_ca_catalog_api_key(&catalog, resolved_provider, NULL);
            if (key == NULL || key[0] == '\0') {
                fprintf(stderr, "Error: No usable API key is configured\n");
                rc = 1;
            } else {
                printf("%s\n", key);
            }
        }
        free(key);
    } else {
        /* print-bearer-token */
        if (model_resolution_failed) {
            fprintf(stderr, "Error: Model \"%s\" not found. Use --list-models to see available models.\n", model);
            rc = 1;
        } else if (resolved_provider == NULL || !pi_ca_catalog_has_provider(&catalog, resolved_provider)) {
            fprintf(stderr, "Error: Unknown provider \"%s\". Use --list-models to see available providers.\n",
                    resolved_provider != NULL ? resolved_provider : "");
            rc = 1;
        } else {
            pi_json *auth = load_json_object(auth_path);
            pi_json *entry = pi_json_object_get(auth, resolved_provider);
            const char *token = NULL;
            if (entry != NULL) {
                token = pi_json_value_string(entry, "access", NULL);
                if (token == NULL) token = pi_json_value_string(entry, "accessToken", NULL);
                if (token == NULL) token = pi_json_value_string(entry, "token", NULL);
            }
            if (token == NULL) {
                char *type = stored_auth_type(auth_path, resolved_provider);
                if (strcmp(type, "oauth") != 0)
                    fprintf(stderr, "Error: Provider \"%s\" is not configured with an OAuth bearer token\n", resolved_provider);
                else
                    fprintf(stderr, "Error: No usable OAuth bearer token is configured\n");
                free(type);
                rc = 1;
            } else {
                bool expired = false;
                pi_json *expires = pi_json_object_get(entry, "expires");
                if (expires != NULL && (expires->type == PI_JSON_INT || expires->type == PI_JSON_FLOAT)) {
                    long long expires_ms = pi_json_value_int(entry, "expires", 0);
                    long long min_ms = min_expiry != NULL ? 30LL * 60LL * 1000LL : 0;
                    if (min_expiry != NULL) {
                        char *parsed_min = parse_duration_ms(min_expiry);
                        if (parsed_min != NULL) { min_ms = strtoll(parsed_min, NULL, 10); free(parsed_min); }
                    }
                    if (expires_ms > 0 && expires_ms - min_ms <= (long long)pi_now_ms()) expired = true;
                }
                if (expired) {
                    fprintf(stderr, "Error: bearer token is expired\n");
                    rc = 1;
                } else {
                    printf("%s\n", token);
                }
            }
            pi_json_free(auth);
        }
    }
    free(resolved_provider);
    pi_ca_catalog_free(&catalog);
    free(auth_path);
    return rc;
}

/* ---- mcp CLI ---- */

static void print_mcp_help(void) {
    printf(
        "Usage:\n"
        "  pi mcp add <server> [options] -- <command> [args...]\n"
        "  pi mcp add <server> [options] --url <url>\n"
        "  pi mcp remove <server> [-l]\n"
        "  pi mcp list [--json]\n"
        "  pi mcp login <server> [-l] [--timeout <seconds>]\n"
        "  pi mcp logout <server> [-l]\n\n"
        "Configure and check MCP servers and sign in to OAuth servers without starting a session.\n"
        "Reads ~/.pi/agent/mcp.json and, in trusted projects, .pi/mcp.json.\n\n"
        "Commands:\n"
        "  add <server>            Add or replace a server in mcp.json\n"
        "  remove <server>         Remove a server from mcp.json\n"
        "  list                    Show state, tools, and errors (exits 1 on failure)\n"
        "  login <server>          Sign in through the browser\n"
        "  logout <server>         Delete the stored OAuth credentials\n\n"
        "Options for add, remove, login, and logout:\n"
        "  -l, --local             Use .pi/mcp.json in the current project instead of the global file\n\n"
        "Options for add:\n"
        "  --url <url>             Streamable HTTP server URL (instead of a command)\n"
        "  --env <KEY=VALUE>       Environment variable for a stdio server (repeatable)\n"
        "  --cwd <dir>             Working directory for a stdio server\n"
        "  --header <KEY=VALUE>    HTTP header (repeatable)\n"
        "  --bearer-token-env-var <NAME>\n"
        "                          Send \"Authorization: Bearer ${NAME}\"\n"
        "  --oauth-client-id <id>  Pre-registered OAuth client id\n"
        "  --oauth-client-secret <secret>\n"
        "                          OAuth client secret (may be ${NAME} or !command)\n"
        "  --oauth-callback-port <port>\n"
        "                          Fixed OAuth callback port\n"
        "  --oauth-client-name <name>\n"
        "                          Client name sent when registering with the OAuth server\n"
        "  --oauth-client-registration <mode>\n"
        "                          auto (default), cimd, or dcr\n"
        "  --exposure <mode>       codemode (default), deferred, direct, or hidden\n"
        "  --description <text>    What the server offers, shown in the system prompt\n\n"
        "Other options:\n"
        "  --json                  Print the list as JSON\n"
        "  --timeout <seconds>     Time limit for the whole sign-in (default: 300)\n");
}

static bool mcp_project_trusted(const pi_ca_cli_options_t *options, const char *agent_dir, const char *cwd) {
    pi_ca_settings_t settings;
    pi_ca_settings_init(&settings, cwd, agent_dir, NULL, options->approve, options->no_approve);
    bool trusted = settings.project_trusted;
    pi_ca_settings_free(&settings);
    return trusted;
}

static bool mcp_entry_is_override(const pi_json *entry) {
    if (entry == NULL || entry->type != PI_JSON_OBJECT) return false;
    if (pi_json_has(entry, "command") || pi_json_has(entry, "url") || pi_json_has(entry, "type")) return false;
    return pi_json_has(entry, "enabled") || pi_json_has(entry, "exposure") || pi_json_has(entry, "toolExposure");
}

static char *mcp_transport_description(const pi_json *config) {
    if (config == NULL || config->type != PI_JSON_OBJECT) return pi_strdup("");
    const char *url = pi_json_value_string(config, "url", NULL);
    if (url != NULL && url[0] != '\0') return pi_strdup(url);
    const char *command = pi_json_value_string(config, "command", NULL);
    if (command == NULL) return pi_strdup("");
    pi_buf_t buf;
    pi_buf_init(&buf);
    pi_buf_append(&buf, command);
    pi_json *args = pi_json_object_get(config, "args");
    if (args != NULL && args->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < args->u.array.count; ++i) {
            const pi_json *arg = args->u.array.items[i];
            if (arg != NULL && arg->type == PI_JSON_STRING) {
                pi_buf_append_char(&buf, ' ');
                pi_buf_append_n(&buf, arg->u.string.ptr, arg->u.string.len);
            }
        }
    }
    return pi_buf_steal(&buf);
}

typedef struct mcp_cli_report {
    char *name;
    char *scope;
    char *source;
    char *override;
    bool enabled;
    char *exposure;
    char *transport;
    char *state;
    char *error;
    bool resources;
    pi_json *config;
    pi_json *tools;
} mcp_cli_report_t;

typedef struct mcp_cli_reports {
    mcp_cli_report_t *items;
    size_t count;
    size_t cap;
    pi_json *errors;
} mcp_cli_reports_t;

static void mcp_reports_free(mcp_cli_reports_t *reports) {
    for (size_t i = 0; i < reports->count; ++i) {
        mcp_cli_report_t *r = &reports->items[i];
        free(r->name); free(r->scope); free(r->source); free(r->override);
        free(r->exposure); free(r->transport); free(r->state); free(r->error);
        pi_json_free(r->config); pi_json_free(r->tools);
    }
    free(reports->items);
    pi_json_free(reports->errors);
    memset(reports, 0, sizeof(*reports));
}

static mcp_cli_report_t *mcp_reports_add(mcp_cli_reports_t *reports, const char *name, const char *scope,
                                         const char *source, const pi_json *config) {
    if (reports->count == reports->cap) {
        reports->cap = reports->cap == 0 ? 8 : reports->cap * 2;
        reports->items = pi_realloc(reports->items, reports->cap * sizeof(*reports->items));
    }
    mcp_cli_report_t *r = &reports->items[reports->count++];
    memset(r, 0, sizeof(*r));
    r->name = pi_strdup(name != NULL ? name : "");
    r->scope = pi_strdup(scope);
    r->source = pi_strdup(source);
    r->enabled = pi_json_value_bool(config, "enabled", 1);
    const char *exposure = pi_json_value_string(config, "exposure", "codemode");
    r->exposure = pi_strdup(exposure != NULL && exposure[0] != '\0' ? exposure : "codemode");
    r->transport = mcp_transport_description(config);
    r->config = pi_json_copy(config);
    r->tools = pi_json_new_array();
    r->state = pi_strdup(r->enabled ? "disconnected" : "disabled");
    return r;
}

static mcp_cli_report_t *mcp_reports_find(mcp_cli_reports_t *reports, const char *name) {
    for (size_t i = 0; i < reports->count; ++i) {
        if (strcmp(reports->items[i].name, name) == 0) return &reports->items[i];
    }
    return NULL;
}

static void mcp_load_config_reports(mcp_cli_reports_t *reports, const char *path,
                                    const char *scope, const char *override_path, bool allow_overrides) {
    if (path == NULL || !pi_path_exists(path)) return;
    pi_json *config = pi_mcp_config_load(path);
    pi_json *servers = config != NULL ? pi_json_object_get(config, "mcpServers") : NULL;
    if (servers == NULL || servers->type != PI_JSON_OBJECT) { pi_json_free(config); return; }
    for (size_t i = 0; i < servers->u.object.count; ++i) {
        const pi_json_pair *pair = &servers->u.object.pairs[i];
        const pi_json *entry = pair->value;
        if (entry == NULL || entry->type != PI_JSON_OBJECT) continue;
        if (allow_overrides && override_path == NULL && mcp_entry_is_override(entry)) {
            mcp_cli_report_t *base = mcp_reports_find(reports, pair->key);
            if (base == NULL) {
                char *msg = pi_asprintf("%s: server \"%s\" needs \"command\" or \"url\", or a global server to override", path, pair->key);
                pi_json_array_push_cstr(reports->errors, msg);
                free(msg);
                continue;
            }
            free(base->override);
            base->override = pi_strdup(path);
            if (pi_json_has(entry, "enabled")) base->enabled = pi_json_value_bool(entry, "enabled", base->enabled);
            free(base->state);
            base->state = pi_strdup(base->enabled ? "disconnected" : "disabled");
            const char *exposure = pi_json_value_string(entry, "exposure", NULL);
            if (exposure != NULL && exposure[0] != '\0') {
                free(base->exposure);
                base->exposure = pi_strdup(exposure);
            }
            pi_json *base_cfg = base->config;
            if (pi_json_has(entry, "enabled")) pi_json_object_set_bool(base_cfg, "enabled", base->enabled);
            if (exposure != NULL) pi_json_object_set_cstr(base_cfg, "exposure", exposure);
            continue;
        }
        mcp_cli_report_t *existing = mcp_reports_find(reports, pair->key);
        if (existing != NULL) {
            free(existing->scope); existing->scope = pi_strdup(scope);
            free(existing->source); existing->source = pi_strdup(path);
            free(existing->override); existing->override = NULL;
            existing->enabled = pi_json_value_bool(entry, "enabled", 1);
            const char *exposure = pi_json_value_string(entry, "exposure", "codemode");
            free(existing->exposure); existing->exposure = pi_strdup(exposure != NULL && exposure[0] != '\0' ? exposure : "codemode");
            free(existing->transport); existing->transport = mcp_transport_description(entry);
            pi_json_free(existing->config); existing->config = pi_json_copy(entry);
            free(existing->state); existing->state = pi_strdup(existing->enabled ? "disconnected" : "disabled");
        } else {
            mcp_reports_add(reports, pair->key, scope, path, entry);
        }
    }
    pi_json_free(config);
}

static void mcp_report_probe(mcp_cli_report_t *r, bool *failed) {
    if (!r->enabled) return;
    const pi_json *config = r->config;
    const char *url = pi_json_value_string(config, "url", NULL);
    pi_mcp_client_t *client = NULL;
    if (url != NULL && url[0] != '\0') {
        client = pi_mcp_client_new_http(r->name, url, pi_json_object_get(config, "headers"));
    } else {
        const char *command = pi_json_value_string(config, "command", NULL);
        if (command != NULL && command[0] != '\0') {
            client = pi_mcp_client_new_stdio(r->name, command, pi_json_object_get(config, "args"),
                                             pi_json_object_get(config, "env"),
                                             pi_json_value_string(config, "cwd", NULL));
        }
    }
    if (client == NULL) {
        free(r->state); r->state = pi_strdup("error");
        free(r->error); r->error = pi_strdup("Invalid MCP server configuration");
        if (failed != NULL) *failed = true;
        return;
    }
    char *error = NULL;
    if (pi_mcp_client_initialize(client, &error) != 0) {
        free(r->state); r->state = pi_strdup("error");
        free(r->error); r->error = pi_strdup(error != NULL ? error : "Failed to connect");
        free(error);
        pi_mcp_client_free(client);
        if (failed != NULL) *failed = true;
        return;
    }
    pi_json *tools = NULL;
    if (pi_mcp_client_list_tools(client, &tools, &error) != 0) {
        free(r->state); r->state = pi_strdup("error");
        free(r->error); r->error = pi_strdup(error != NULL ? error : "Failed to list tools");
        free(error);
        pi_json_free(tools);
        pi_mcp_client_free(client);
        if (failed != NULL) *failed = true;
        return;
    }
    pi_json_free(r->tools);
    r->tools = pi_json_new_array();
    if (tools != NULL && tools->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < tools->u.array.count; ++i) {
            const char *name = pi_json_value_string(tools->u.array.items[i], "name", "");
            if (name[0] != '\0') pi_json_array_push_cstr(r->tools, name);
        }
    }
    pi_json_free(tools);
    pi_json *caps = client->capabilities;
    if (caps != NULL && caps->type == PI_JSON_OBJECT && pi_json_object_get(caps, "resources") != NULL) r->resources = true;
    free(r->state); r->state = pi_strdup("connected");
    pi_mcp_client_free(client);
}

static int mcp_list_command(const pi_ca_cli_options_t *options, const char *agent_dir, const char *cwd,
                            bool json_output) {
    char *global_path = pi_path_join(agent_dir, "mcp.json");
    char *project_path = pi_path_join(cwd, ".pi/mcp.json");
    bool project_trusted = mcp_project_trusted(options, agent_dir, cwd);
    mcp_cli_reports_t reports;
    memset(&reports, 0, sizeof(reports));
    reports.errors = pi_json_new_array();
    mcp_load_config_reports(&reports, global_path, "global", NULL, false);
    if (project_trusted) mcp_load_config_reports(&reports, project_path, "project", NULL, true);
    bool failed = pi_json_array_count(reports.errors) > 0;
    for (size_t i = 0; i < reports.count; ++i) {
        mcp_report_probe(&reports.items[i], &failed);
    }
    char *note = NULL;
    if (!project_trusted && pi_path_exists(project_path)) {
        note = pi_asprintf("%s is ignored because the project is not trusted. Start pi in the project to trust it.", project_path);
    }
    if (json_output) {
        pi_json *root = pi_json_new_object();
        pi_json *servers = pi_json_new_array();
        for (size_t i = 0; i < reports.count; ++i) {
            mcp_cli_report_t *r = &reports.items[i];
            pi_json *item = pi_json_new_object();
            pi_json_object_set_cstr(item, "name", r->name);
            pi_json_object_set_cstr(item, "scope", r->scope);
            pi_json_object_set_cstr(item, "source", r->source);
            if (r->override != NULL) pi_json_object_set_cstr(item, "override", r->override);
            pi_json_object_set_bool(item, "enabled", r->enabled);
            pi_json_object_set_cstr(item, "exposure", r->exposure);
            pi_json_object_set_cstr(item, "transport", r->transport);
            pi_json_object_set_cstr(item, "state", r->state);
            pi_json_object_set(item, "tools", pi_json_copy(r->tools));
            if (r->resources) pi_json_object_set_bool(item, "resources", 1);
            if (r->error != NULL) pi_json_object_set_cstr(item, "error", r->error);
            pi_json_array_push(servers, item);
        }
        pi_json_object_set(root, "servers", servers);
        pi_json_object_set(root, "errors", pi_json_copy(reports.errors));
        if (note != NULL) pi_json_object_set_cstr(root, "note", note);
        char *dump = pi_json_dump(root, 2, NULL);
        if (dump != NULL) printf("%s\n", dump);
        free(dump);
        pi_json_free(root);
    } else {
        if (reports.count == 0 && pi_json_array_count(reports.errors) == 0) {
            printf("No MCP servers configured. Add them to %s or .pi/mcp.json.\n", global_path);
        }
        for (size_t i = 0; i < reports.count; ++i) {
            mcp_cli_report_t *r = &reports.items[i];
            size_t tool_count = (size_t)pi_json_array_count(r->tools);
            if (strcmp(r->state, "connected") == 0) {
                printf("%s: connected, %zu tool%s (%s, %s)\n", r->name, tool_count, tool_count == 1 ? "" : "s",
                       r->exposure, r->scope);
            } else {
                printf("%s: %s (%s, %s)\n", r->name, r->state, r->exposure, r->scope);
            }
            printf("  %s\n", r->transport);
            if (r->override != NULL) printf("  project override: %s\n", r->override);
            if (tool_count > 0) {
                printf("  tools: ");
                for (size_t t = 0; t < tool_count; ++t) {
                    if (t > 0) printf(", ");
                    const pi_json *tool_item = pi_json_array_get(r->tools, t);
                    if (tool_item != NULL && tool_item->type == PI_JSON_STRING) {
                        printf("%.*s", (int)tool_item->u.string.len, tool_item->u.string.ptr);
                    }
                }
                printf("\n");
            }
            if (r->resources) printf("  offers resources\n");
            if (r->error != NULL) printf("  %s\n", r->error);
        }
        for (size_t i = 0; i < pi_json_array_count(reports.errors); ++i) {
            printf("config error: %s\n", pi_json_value_string(pi_json_array_get(reports.errors, i), "", ""));
        }
        if (note != NULL) printf("%s\n", note);
    }
    free(note);
    free(global_path);
    free(project_path);
    mcp_reports_free(&reports);
    return failed ? 1 : 0;
}

static int mcp_command(const pi_ca_cli_options_t *options, int argc, char **argv, int start) {
    if (start + 1 >= argc || strcmp(argv[start + 1], "--help") == 0 || strcmp(argv[start + 1], "-h") == 0 ||
        strcmp(argv[start + 1], "help") == 0) {
        print_mcp_help();
        return 0;
    }
    const char *sub = argv[start + 1];
    char *agent_dir = resolve_agent_dir(options);
    char *cwd = pi_cwd();
    int rc = 0;
    if (strcmp(sub, "add") == 0) {
        if (start + 2 >= argc || argv[start + 2][0] == '-') {
            fprintf(stderr, "Error: Usage: pi mcp add <server> [options] (--url <url> | -- <command> [args...])\n");
            free(agent_dir); free(cwd);
            return 1;
        }
        const char *name = argv[start + 2];
        bool local = false;
        const char *url = NULL;
        const char *server_cwd = NULL;
        const char *exposure = NULL;
        const char *description = NULL;
        const char *bearer_env = NULL;
        const char *oauth_client_id = NULL;
        const char *oauth_client_secret = NULL;
        const char *oauth_callback_port = NULL;
        const char *oauth_client_name = NULL;
        const char *oauth_client_registration = NULL;
        pi_json *headers = pi_json_new_object();
        pi_json *env = pi_json_new_object();
        pi_strlist_t command_args;
        pi_strlist_init(&command_args);
        bool after_separator = false;
        for (int i = start + 3; i < argc; ++i) {
            if (after_separator) { pi_strlist_push(&command_args, argv[i]); continue; }
            if (strcmp(argv[i], "--") == 0) { after_separator = true; continue; }
            if (strcmp(argv[i], "--local") == 0 || strcmp(argv[i], "-l") == 0) { local = true; continue; }
            if (strcmp(argv[i], "--json") == 0) continue;
            if (strcmp(argv[i], "--url") == 0 && i + 1 < argc) { url = argv[++i]; continue; }
            if (strcmp(argv[i], "--cwd") == 0 && i + 1 < argc) { server_cwd = argv[++i]; continue; }
            if (strcmp(argv[i], "--exposure") == 0 && i + 1 < argc) { exposure = argv[++i]; continue; }
            if (strcmp(argv[i], "--description") == 0 && i + 1 < argc) { description = argv[++i]; continue; }
            if (strcmp(argv[i], "--bearer-token-env-var") == 0 && i + 1 < argc) { bearer_env = argv[++i]; continue; }
            if (strcmp(argv[i], "--oauth-client-id") == 0 && i + 1 < argc) { oauth_client_id = argv[++i]; continue; }
            if (strcmp(argv[i], "--oauth-client-secret") == 0 && i + 1 < argc) { oauth_client_secret = argv[++i]; continue; }
            if (strcmp(argv[i], "--oauth-callback-port") == 0 && i + 1 < argc) { oauth_callback_port = argv[++i]; continue; }
            if (strcmp(argv[i], "--oauth-client-name") == 0 && i + 1 < argc) { oauth_client_name = argv[++i]; continue; }
            if (strcmp(argv[i], "--oauth-client-registration") == 0 && i + 1 < argc) { oauth_client_registration = argv[++i]; continue; }
            if (strcmp(argv[i], "--env") == 0 && i + 1 < argc) {
                const char *pair = argv[++i];
                const char *eq = strchr(pair, '=');
                if (eq == NULL || eq == pair) { fprintf(stderr, "Error: --env expects KEY=VALUE, got \"%s\".\n", pair); rc = 1; break; }
                char *key = pi_strndup(pair, (size_t)(eq - pair));
                pi_json_object_set_cstr(env, key, eq + 1);
                free(key);
                continue;
            }
            if (strcmp(argv[i], "--header") == 0 && i + 1 < argc) {
                const char *pair = argv[++i];
                const char *colon = strchr(pair, ':');
                if (colon == NULL || colon == pair) { fprintf(stderr, "Error: --header expects KEY=VALUE, got \"%s\".\n", pair); rc = 1; break; }
                char *key = pi_strndup(pair, (size_t)(colon - pair));
                const char *value = colon + 1;
                while (*value == ' ') value++;
                pi_json_object_set_cstr(headers, key, value);
                free(key);
                continue;
            }
            if (argv[i][0] == '-') {
                fprintf(stderr, "Error: Unknown option %s.\nUse \"pi mcp --help\" for usage.\n", argv[i]);
                rc = 1;
                break;
            }
            pi_strlist_push(&command_args, argv[i]);
        }
        if (rc != 0 || (url == NULL && command_args.count == 0) || (url != NULL && command_args.count > 0)) {
            if (rc == 0) fprintf(stderr, "Error: Usage: pi mcp add <server> [options] (--url <url> | -- <command> [args...])\n");
            pi_json_free(headers); pi_json_free(env); pi_strlist_free(&command_args);
            free(agent_dir); free(cwd);
            return 1;
        }
        if (exposure != NULL && strcmp(exposure, "codemode") != 0 && strcmp(exposure, "deferred") != 0 &&
            strcmp(exposure, "direct") != 0 && strcmp(exposure, "hidden") != 0) {
            fprintf(stderr, "Error: Invalid exposure \"%s\". Expected codemode, deferred, direct, or hidden.\n", exposure);
            pi_json_free(headers); pi_json_free(env); pi_strlist_free(&command_args);
            free(agent_dir); free(cwd);
            return 1;
        }
        char *config_path = local ? pi_path_join(cwd, ".pi/mcp.json") : pi_path_join(agent_dir, "mcp.json");
        pi_json *config = pi_mcp_config_load(config_path);
        pi_json *existing_servers = pi_json_object_get(config, "mcpServers");
        bool replaced = existing_servers != NULL && existing_servers->type == PI_JSON_OBJECT && pi_json_has(existing_servers, name);
        pi_json *oauth = pi_json_new_object();
        if (oauth_client_id != NULL) pi_json_object_set_cstr(oauth, "clientId", oauth_client_id);
        if (oauth_client_secret != NULL) pi_json_object_set_cstr(oauth, "clientSecret", oauth_client_secret);
        if (oauth_callback_port != NULL) pi_json_object_set_int(oauth, "callbackPort", strtoll(oauth_callback_port, NULL, 10));
        if (oauth_client_name != NULL) pi_json_object_set_cstr(oauth, "clientName", oauth_client_name);
        if (oauth_client_registration != NULL) pi_json_object_set_cstr(oauth, "clientRegistration", oauth_client_registration);
        bool has_authorization = false;
        for (size_t i = 0; i < headers->u.object.count; ++i) {
            char *lower = pi_str_lower(headers->u.object.pairs[i].key);
            if (strcmp(lower, "authorization") == 0) has_authorization = true;
            free(lower);
        }
        if (url != NULL) {
            if (bearer_env != NULL) {
                char *value = pi_asprintf("Bearer ${%s}", bearer_env);
                pi_json_object_set_cstr(headers, "Authorization", value);
                free(value);
                has_authorization = true;
            }
            pi_mcp_config_add_http(config, name, url, pi_json_object_count(headers) > 0 ? headers : NULL);
        } else {
            pi_json *args_json = pi_json_new_array();
            for (size_t i = 1; i < command_args.count; ++i) pi_json_array_push_cstr(args_json, command_args.items[i]);
            pi_mcp_config_add_stdio(config, name, command_args.items[0], args_json, pi_json_object_count(env) > 0 ? env : NULL, server_cwd);
            pi_json_free(args_json);
        }
        pi_json *servers = pi_json_object_get(config, "mcpServers");
        pi_json *entry = servers != NULL ? pi_json_object_get(servers, name) : NULL;
        if (entry != NULL && entry->type == PI_JSON_OBJECT) {
            if (exposure != NULL) pi_json_object_set_cstr(entry, "exposure", exposure);
            if (description != NULL) pi_json_object_set_cstr(entry, "description", description);
            if (pi_json_object_count(oauth) > 0) pi_json_object_set(entry, "oauth", oauth);
        }
        char *dir = pi_path_dirname(config_path);
        pi_mkdir_p(dir);
        free(dir);
        if (pi_mcp_config_save(config_path, config) != 0) {
            fprintf(stderr, "Error: Could not update %s\n", config_path);
            rc = 1;
        } else {
            const char *scope = local ? "project" : "global";
            printf("%s %s MCP server \"%s\" in %s.\n", replaced ? "Replaced" : "Added", scope, name, config_path);
            if (local && !mcp_project_trusted(options, agent_dir, cwd)) {
                printf("The project is not trusted, so %s is ignored until you start pi in the project and trust it.\n", config_path);
            }
            bool may_need_sign_in = url != NULL && !has_authorization;
            if (may_need_sign_in) printf("Check it with: pi mcp list. If it requires sign-in: pi mcp login %s\n", name);
            else printf("Check it with: pi mcp list\n");
        }
        pi_json_free(oauth);
        pi_json_free(config);
        pi_json_free(headers);
        pi_json_free(env);
        pi_strlist_free(&command_args);
        free(config_path);
    } else if (strcmp(sub, "remove") == 0) {
        bool local = false;
        const char *name = NULL;
        for (int i = start + 2; i < argc; ++i) {
            if (strcmp(argv[i], "--local") == 0 || strcmp(argv[i], "-l") == 0) local = true;
            else if (argv[i][0] == '-' || name != NULL) {
                fprintf(stderr, "Error: Usage: pi mcp remove <server> [-l]\n");
                free(agent_dir); free(cwd);
                return 1;
            } else name = argv[i];
        }
        if (name == NULL) {
            fprintf(stderr, "Error: Usage: pi mcp remove <server> [-l]\n");
            free(agent_dir); free(cwd);
            return 1;
        }
        char *config_path = local ? pi_path_join(cwd, ".pi/mcp.json") : pi_path_join(agent_dir, "mcp.json");
        pi_json *config = pi_mcp_config_load(config_path);
        if (pi_mcp_config_remove(config, name) != 0) {
            fprintf(stderr, "No %s MCP server named \"%s\" in %s.\n", local ? "project" : "global", name, config_path);
            rc = 1;
        } else if (pi_mcp_config_save(config_path, config) != 0) {
            fprintf(stderr, "Error: Could not update %s\n", config_path);
            rc = 1;
        } else {
            printf("Removed %s MCP server \"%s\" from %s.\n", local ? "project" : "global", name, config_path);
        }
        pi_json_free(config);
        free(config_path);
    } else if (strcmp(sub, "list") == 0) {
        bool json_output = false;
        for (int i = start + 2; i < argc; ++i) {
            if (strcmp(argv[i], "--json") == 0) json_output = true;
            else {
                fprintf(stderr, "Error: Unknown option %s.\nUse \"pi mcp --help\" for usage.\n", argv[i]);
                free(agent_dir); free(cwd);
                return 1;
            }
        }
        rc = mcp_list_command(options, agent_dir, cwd, json_output);
    } else if (strcmp(sub, "login") == 0 || strcmp(sub, "logout") == 0) {
        bool local = false;
        const char *name = NULL;
        for (int i = start + 2; i < argc; ++i) {
            if (strcmp(argv[i], "--local") == 0 || strcmp(argv[i], "-l") == 0) local = true;
            else if (strcmp(argv[i], "--timeout") == 0 && i + 1 < argc) i++;
            else if (argv[i][0] == '-' || name != NULL) {
                fprintf(stderr, "Error: Usage: pi mcp %s <server> [-l]\n", sub);
                free(agent_dir); free(cwd);
                return 1;
            } else name = argv[i];
        }
        if (name == NULL) {
            fprintf(stderr, "Error: Usage: pi mcp %s <server> [-l]\n", sub);
            rc = 1;
        } else {
            char *config_path = local ? pi_path_join(cwd, ".pi/mcp.json") : pi_path_join(agent_dir, "mcp.json");
            pi_json *config = pi_mcp_config_load(config_path);
            pi_json *servers = pi_json_object_get(config, "mcpServers");
            pi_json *entry = servers != NULL && servers->type == PI_JSON_OBJECT ? pi_json_object_get(servers, name) : NULL;
            if (entry == NULL) {
                fprintf(stderr, "No MCP server named \"%s\". Configured: ", name);
                size_t count = servers != NULL && servers->type == PI_JSON_OBJECT ? servers->u.object.count : 0;
                if (count == 0) printf("none");
                for (size_t i = 0; i < count; ++i) printf("%s%s", i ? ", " : "", servers->u.object.pairs[i].key);
                printf(".\n");
                rc = 1;
            } else if (pi_json_value_string(entry, "url", NULL) == NULL) {
                fprintf(stderr, "Error: MCP server \"%s\" does not use OAuth. Only HTTP servers without an Authorization header do.\n", name);
                rc = 1;
            } else if (strcmp(sub, "login") == 0) {
                fprintf(stderr, "Error: MCP OAuth sign-in is not available in this build\n");
                rc = 1;
            } else {
                printf("No stored credentials for MCP server \"%s\".\n", name);
                rc = 0;
            }
            pi_json_free(config);
            free(config_path);
        }
    } else {
        fprintf(stderr, "Error: Unknown mcp command \"%s\".\nUse \"pi mcp --help\" for usage.\n", sub);
        rc = 1;
    }
    free(agent_dir);
    free(cwd);
    return rc;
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
