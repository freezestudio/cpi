#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "coding_agent.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void print_help(void) {
    printf(
        "Usage: pi [options] [--] [@files...] [messages...]\n"
        "       pi <command> [options]\n\n"
        "Commands:\n"
        "  install <source>            Install a Pi package\n"
        "  remove <source>             Remove a Pi package (alias: uninstall)\n"
        "  update [target]             Update Pi or packages\n"
        "  list                        List configured packages\n"
        "  config                      Show configured resources\n"
        "  auth <command>              Manage provider credentials\n"
        "  mcp <command>               Manage MCP servers\n\n"
        "Input and output:\n"
        "  -p, --print                 Run supplied prompts and print the final answer\n"
        "      --mode <mode>           Output mode: text, json, or rpc\n"
        "      --export <in> [out]     Export a session to HTML\n"
        "      --list-models [search]  List available models and exit\n\n"
        "Models:\n"
        "      --provider <name>       Restrict model lookup to one provider\n"
        "      --model <pattern>       Select model by id/name with optional :thinking\n"
        "      --api-key <key>         Non-persistent API key override\n"
        "      --thinking <level>      off, minimal, low, medium, high, xhigh, or max\n"
        "      --models <patterns>     Comma-separated model scope patterns\n\n"
        "Sessions:\n"
        "  -c, --continue              Continue the most recent session\n"
        "  -r, --resume                Resume a recent session\n"
        "      --session <path|id>     Open a session by path or id\n"
        "      --session-id <id>       Create or open a session with this id\n"
        "      --fork <path|id>        Fork a session into a new session\n"
        "      --session-dir <dir>     Override session storage directory\n"
        "      --agent-dir <dir>       Override agent config directory\n"
        "      --no-session            Use an in-memory session\n"
        "  -n, --name <name>           Set the session display name\n\n"
        "Tools:\n"
        "  -t, --tools <list>          Select built-in/extension/custom tools\n"
        "  -xt, --exclude-tools <list> Disable tools by name or pattern\n"
        "  -nbt, --no-builtin-tools    Disable default built-in tools\n"
        "  -nt, --no-tools             Disable all tools\n"
        "      --no-mcp                Disable MCP support\n\n"
        "Resources:\n"
        "  -e, --extension <path>      Load an extension (repeatable)\n"
        "  -ne, --no-extensions        Disable discovered extensions\n"
        "      --skill <path>          Load a skill (repeatable)\n"
        "  -ns, --no-skills            Disable discovered skills\n"
        "      --prompt-template <p>   Load a prompt template (repeatable)\n"
        "  -np, --no-prompt-templates  Disable discovered templates\n"
        "      --theme <path>          Load a theme (repeatable)\n"
        "      --use-theme <name>      Select a theme\n"
        "      --no-themes             Disable discovered themes\n"
        "  -nc, --no-context-files     Disable AGENTS.md/CLAUDE.md discovery\n\n"
        "Prompts and process:\n"
        "      --system-prompt <text|path>\n"
        "      --append-system-prompt <text|path>\n"
        "      --tui-mode <mode>       fullscreen or regular\n"
        "  -a, --approve               Trust project-local configuration for this process\n"
        "  -na, --no-approve           Ignore project-local configuration for this process\n"
        "      --offline               Disable automatic network activity\n"
        "      --verbose               Show verbose startup information\n"
        "  -h, --help                  Show help\n"
        "  -v, --version               Show version\n\n"
        "Examples:\n"
        "  pi -p \"Summarize this repository\"\n"
        "  git diff | pi -p \"Review this change\"\n"
        "  pi --mode json \"Inspect this repository\"\n"
        "  pi --mode rpc --no-session\n");
}

static char *resolve_path_arg(const char *value, const char *base) {
    if (value == NULL) return NULL;
    char *expanded = pi_path_expand_home(value);
    char *out = pi_path_absolute_at(expanded, base);
    free(expanded);
    return out;
}

static char *maybe_file_arg(const char *value, const char *base) {
    if (value == NULL) return NULL;
    char *expanded = pi_path_expand_home(value);
    char *candidate = pi_path_is_absolute(expanded) ? pi_strdup(expanded) : pi_path_join(base, expanded);
    free(expanded);
    if (pi_path_is_file(candidate)) return candidate;
    free(candidate);
    return pi_strdup(value);
}

static void read_stdin_all(char **out) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    char chunk[8192];
    for (;;) {
        size_t n = fread(chunk, 1, sizeof(chunk), stdin);
        if (n > 0) pi_buf_append_n(&buf, chunk, n);
        if (n < sizeof(chunk)) break;
    }
    *out = pi_buf_steal(&buf);
}

static bool is_subcommand(const char *arg) {
    static const char *commands[] = {"install", "remove", "uninstall", "update", "list", "config", "auth", "mcp", NULL};
    for (size_t i = 0; commands[i] != NULL; ++i) {
        if (strcmp(arg, commands[i]) == 0) return true;
    }
    return false;
}

static bool take_global_value(const char *arg, const char *next, const char *name, const char **out) {
    size_t len = strlen(name);
    if (strcmp(arg, name) == 0) {
        *out = next;
        return true;
    }
    if (strncmp(arg, name, len) == 0 && arg[len] == '=') {
        *out = arg + len + 1;
        return true;
    }
    return false;
}

static int try_subcommand(pi_ca_cli_options_t *options, int argc, char **argv, int *exit_code) {
    char *invocation_cwd = pi_cwd();
    int i = 1;
    while (i < argc) {
        const char *arg = argv[i];
        if (arg[0] != '-' || arg[1] == '\0') break;
        const char *value = NULL;
        if (take_global_value(arg, i + 1 < argc ? argv[i + 1] : NULL, "--agent-dir", &value)) {
            if (value == NULL) { free(invocation_cwd); return 0; }
            free(options->agent_dir);
            options->agent_dir = resolve_path_arg(value, invocation_cwd);
            i += strcmp(arg, "--agent-dir") == 0 ? 2 : 1;
        } else if (take_global_value(arg, i + 1 < argc ? argv[i + 1] : NULL, "--cwd", &value)) {
            if (value == NULL) { free(invocation_cwd); return 0; }
            free(options->cwd);
            options->cwd = resolve_path_arg(value, invocation_cwd);
            i += strcmp(arg, "--cwd") == 0 ? 2 : 1;
        } else if (strcmp(arg, "-d") == 0 || strcmp(arg, "--debug") == 0) {
            options->debug = true;
            i++;
        } else if (strcmp(arg, "--offline") == 0) {
            options->offline = true;
            i++;
        } else if (strcmp(arg, "--approve") == 0 || strcmp(arg, "-a") == 0) {
            options->approve = true;
            i++;
        } else if (strcmp(arg, "--no-approve") == 0 || strcmp(arg, "-na") == 0) {
            options->no_approve = true;
            i++;
        } else if (strcmp(arg, "--verbose") == 0) {
            options->verbose = true;
            i++;
        } else {
            break;
        }
    }
    if (i >= argc || !is_subcommand(argv[i])) {
        free(invocation_cwd);
        return 0;
    }
    const char *sub = argv[i];
    pi_strlist_t sub_args;
    pi_strlist_init(&sub_args);
    pi_strlist_push(&sub_args, argv[0]);
    pi_strlist_push(&sub_args, sub);
    for (int j = i + 1; j < argc; ++j) pi_strlist_push(&sub_args, argv[j]);
    pi_strlist_push_owned(&sub_args, NULL);
    int handled = 0;
    int rc = pi_ca_run_subcommands(options, (int)sub_args.count - 1, sub_args.items, &handled);
    pi_strlist_free(&sub_args);
    free(invocation_cwd);
    if (handled) {
        *exit_code = rc;
        return 1;
    }
    return 0;
}

static int parse_cli(int argc, char **argv, pi_ca_cli_options_t *options, bool *show_help, bool *show_version, char **error) {
    char *invocation_cwd = pi_cwd();
    if (show_help) *show_help = false;
    if (show_version) *show_version = false;
    if (error) *error = NULL;
    int i = 1;
    bool stop_options = false;
    while (i < argc) {
        const char *arg = argv[i];
        if (stop_options) {
            if (arg[0] == '@' && arg[1] != '\0') pi_strlist_push(&options->file_args, arg + 1);
            else pi_strlist_push(&options->messages, arg);
            i++;
            continue;
        }
        if (strcmp(arg, "--") == 0) {
            stop_options = true;
            i++;
            continue;
        }
        if (strcmp(arg, "tool") == 0 && options->messages.count == 0 && options->file_args.count == 0 &&
            !options->legacy_tool_command && i + 1 < argc) {
            const pi_ca_tool_def_t *legacy_tool = pi_ca_tools_find(argv[i + 1]);
            if (legacy_tool != NULL) {
                options->legacy_tool_command = true;
                for (int j = i + 1; j < argc; ++j) pi_strlist_push(&options->tool_args, argv[j]);
                break;
            }
        }
        if (arg[0] != '-' || arg[1] == '\0') {
            if (arg[0] == '@' && arg[1] != '\0') pi_strlist_push(&options->file_args, arg + 1);
            else pi_strlist_push(&options->messages, arg);
            i++;
            continue;
        }
        const char *value = NULL;
        #define REQUIRE_VALUE() do { \
            const char *eq = strchr(arg, '='); \
            if (eq != NULL) { value = eq + 1; i++; } \
            else if (i + 1 < argc) { value = argv[i + 1]; i += 2; } \
            else { *error = pi_asprintf("Option requires a value: %s", arg); free(invocation_cwd); return -1; } \
        } while (0)
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) { *show_help = true; i++; continue; }
        if (strcmp(arg, "-v") == 0 || strcmp(arg, "-V") == 0 || strcmp(arg, "--version") == 0) { *show_version = true; i++; continue; }
        if (strcmp(arg, "-p") == 0 || strcmp(arg, "--print") == 0) { options->print = true; i++; continue; }
        if (strcmp(arg, "-j") == 0 || strcmp(arg, "--print-json") == 0) { options->print_json = true; i++; continue; }
        if (strcmp(arg, "-d") == 0 || strcmp(arg, "--debug") == 0) { options->debug = true; i++; continue; }
        if (strcmp(arg, "-c") == 0 || strcmp(arg, "--continue") == 0) { options->continue_session = true; i++; continue; }
        if (strcmp(arg, "-r") == 0 || strcmp(arg, "--resume") == 0) { options->resume_session = true; i++; continue; }
        if (strcmp(arg, "-nt") == 0 || strcmp(arg, "--no-tools") == 0) { options->no_tools = true; i++; continue; }
        if (strcmp(arg, "-nbt") == 0 || strcmp(arg, "--no-builtin-tools") == 0) { options->no_builtin_tools = true; i++; continue; }
        if (strcmp(arg, "-ne") == 0 || strcmp(arg, "--no-extensions") == 0) { options->no_extensions = true; i++; continue; }
        if (strcmp(arg, "-ns") == 0 || strcmp(arg, "--no-skills") == 0) { options->no_skills = true; i++; continue; }
        if (strcmp(arg, "-np") == 0 || strcmp(arg, "--no-prompt-templates") == 0) { options->no_prompt_templates = true; i++; continue; }
        if (strcmp(arg, "-nc") == 0 || strcmp(arg, "--no-context-files") == 0) { options->no_context_files = true; i++; continue; }
        if (strcmp(arg, "-na") == 0 || strcmp(arg, "--no-approve") == 0) { options->no_approve = true; i++; continue; }
        if (strcmp(arg, "-a") == 0 || strcmp(arg, "--approve") == 0) { options->approve = true; i++; continue; }
        if (strcmp(arg, "--verbose") == 0) { options->verbose = true; i++; continue; }
        if (strcmp(arg, "--offline") == 0) { options->offline = true; i++; continue; }
        if (strcmp(arg, "--no-session") == 0) { options->no_session = true; i++; continue; }
        if (strcmp(arg, "--no-mcp") == 0) { options->no_mcp = true; i++; continue; }
        if (strcmp(arg, "--no-themes") == 0) { options->no_themes = true; i++; continue; }
        if (strcmp(arg, "--version") == 0) { *show_version = true; i++; continue; }
        if (strcmp(arg, "--mode") == 0 || strncmp(arg, "--mode=", 7) == 0) {
            REQUIRE_VALUE();
            free(options->mode);
            options->mode = pi_strdup(value);
            continue;
        }
        if (strcmp(arg, "--provider") == 0 || strncmp(arg, "--provider=", 11) == 0 || strcmp(arg, "-P") == 0) {
            REQUIRE_VALUE();
            free(options->provider);
            options->provider = pi_strdup(value);
            continue;
        }
        if (strcmp(arg, "--model") == 0 || strncmp(arg, "--model=", 8) == 0 || strcmp(arg, "-m") == 0) {
            REQUIRE_VALUE();
            free(options->model);
            options->model = pi_strdup(value);
            continue;
        }
        if (strcmp(arg, "--api-key") == 0 || strncmp(arg, "--api-key=", 10) == 0) {
            REQUIRE_VALUE();
            free(options->api_key);
            options->api_key = pi_strdup(value);
            continue;
        }
        if (strcmp(arg, "--thinking") == 0 || strncmp(arg, "--thinking=", 11) == 0) {
            REQUIRE_VALUE();
            free(options->thinking);
            options->thinking = pi_strdup(value);
            continue;
        }
        if (strcmp(arg, "--models") == 0 || strncmp(arg, "--models=", 9) == 0) {
            REQUIRE_VALUE();
            free(options->models_scope);
            options->models_scope = pi_strdup(value);
            continue;
        }
        if (strcmp(arg, "--list-models") == 0 || strncmp(arg, "--list-models=", 14) == 0) {
            options->list_models = true;
            const char *eq = strchr(arg, '=');
            if (eq != NULL) {
                free(options->list_models_search);
                options->list_models_search = pi_strdup(eq + 1);
                i++;
            } else if (i + 1 < argc && argv[i + 1][0] != '-') {
                free(options->list_models_search);
                options->list_models_search = pi_strdup(argv[i + 1]);
                i += 2;
            } else i++;
            continue;
        }
        if (strcmp(arg, "--export") == 0 || strncmp(arg, "--export=", 9) == 0) {
            const char *eq = strchr(arg, '=');
            if (eq != NULL) { value = eq + 1; i++; }
            else if (i + 1 < argc) { value = argv[i + 1]; i += 2; }
            else { *error = pi_strdup("Option requires a value: --export"); free(invocation_cwd); return -1; }
            free(options->export_input);
            options->export_input = resolve_path_arg(value, invocation_cwd);
            if (i < argc && argv[i][0] != '-') {
                free(options->export_output);
                options->export_output = resolve_path_arg(argv[i], invocation_cwd);
                i++;
            }
            continue;
        }
        if (strcmp(arg, "--session") == 0 || strncmp(arg, "--session=", 10) == 0) {
            REQUIRE_VALUE();
            if (strchr(value, '/') != NULL || pi_str_endswith(value, ".jsonl") || pi_path_exists(value) ||
                strncmp(value, "./", 2) == 0 || strncmp(value, "../", 3) == 0) {
                free(options->session_arg);
                options->session_arg = resolve_path_arg(value, invocation_cwd);
            } else {
                free(options->session_arg);
                options->session_arg = pi_strdup(value);
            }
            continue;
        }
        if (strcmp(arg, "--session-id") == 0 || strncmp(arg, "--session-id=", 13) == 0) {
            REQUIRE_VALUE();
            free(options->session_id_arg);
            options->session_id_arg = pi_strdup(value);
            continue;
        }
        if (strcmp(arg, "--fork") == 0 || strncmp(arg, "--fork=", 7) == 0) {
            REQUIRE_VALUE();
            if (strchr(value, '/') != NULL || pi_str_endswith(value, ".jsonl") || pi_path_exists(value)) {
                free(options->fork_arg);
                options->fork_arg = resolve_path_arg(value, invocation_cwd);
            } else {
                free(options->fork_arg);
                options->fork_arg = pi_strdup(value);
            }
            continue;
        }
        if (strcmp(arg, "--session-dir") == 0 || strncmp(arg, "--session-dir=", 14) == 0) {
            REQUIRE_VALUE();
            free(options->session_dir);
            options->session_dir = resolve_path_arg(value, invocation_cwd);
            continue;
        }
        if (strcmp(arg, "--agent-dir") == 0 || strncmp(arg, "--agent-dir=", 12) == 0) {
            REQUIRE_VALUE();
            free(options->agent_dir);
            options->agent_dir = resolve_path_arg(value, invocation_cwd);
            continue;
        }
        if (strcmp(arg, "--cwd") == 0 || strncmp(arg, "--cwd=", 6) == 0) {
            REQUIRE_VALUE();
            free(options->cwd);
            options->cwd = resolve_path_arg(value, invocation_cwd);
            continue;
        }
        if (strcmp(arg, "-n") == 0 || strcmp(arg, "--name") == 0 || strncmp(arg, "--name=", 7) == 0) {
            REQUIRE_VALUE();
            free(options->name);
            options->name = pi_strdup(value);
            continue;
        }
        if (strcmp(arg, "-t") == 0 || strcmp(arg, "--tools") == 0 || strncmp(arg, "--tools=", 8) == 0 || strcmp(arg, "-t=") == 0) {
            REQUIRE_VALUE();
            free(options->tools_list);
            options->tools_list = pi_strdup(value);
            continue;
        }
        if (strcmp(arg, "-xt") == 0 || strcmp(arg, "-x") == 0 || strcmp(arg, "--exclude-tools") == 0 ||
            strncmp(arg, "--exclude-tools=", 16) == 0) {
            REQUIRE_VALUE();
            free(options->exclude_tools);
            options->exclude_tools = pi_strdup(value);
            continue;
        }
        if (strcmp(arg, "-e") == 0 || strcmp(arg, "--extension") == 0 || strncmp(arg, "--extension=", 12) == 0) {
            REQUIRE_VALUE();
            if (pi_str_startswith(value, "builtin:")) pi_strlist_push(&options->extensions, value);
            else {
                char *resolved = resolve_path_arg(value, invocation_cwd);
                pi_strlist_push_owned(&options->extensions, resolved);
            }
            continue;
        }
        if (strcmp(arg, "--skill") == 0 || strncmp(arg, "--skill=", 8) == 0) {
            REQUIRE_VALUE();
            pi_strlist_push_owned(&options->skills, resolve_path_arg(value, invocation_cwd));
            continue;
        }
        if (strcmp(arg, "--prompt-template") == 0 || strncmp(arg, "--prompt-template=", 18) == 0) {
            REQUIRE_VALUE();
            pi_strlist_push_owned(&options->prompt_templates, resolve_path_arg(value, invocation_cwd));
            continue;
        }
        if (strcmp(arg, "--theme") == 0 || strncmp(arg, "--theme=", 8) == 0) {
            REQUIRE_VALUE();
            pi_strlist_push_owned(&options->theme_paths, resolve_path_arg(value, invocation_cwd));
            continue;
        }
        if (strcmp(arg, "--use-theme") == 0 || strncmp(arg, "--use-theme=", 12) == 0) {
            REQUIRE_VALUE();
            free(options->use_theme);
            options->use_theme = pi_strdup(value);
            continue;
        }
        if (strcmp(arg, "--system-prompt") == 0 || strncmp(arg, "--system-prompt=", 16) == 0) {
            REQUIRE_VALUE();
            free(options->system_prompt);
            options->system_prompt = maybe_file_arg(value, invocation_cwd);
            continue;
        }
        if (strcmp(arg, "--append-system-prompt") == 0 || strncmp(arg, "--append-system-prompt=", 23) == 0) {
            REQUIRE_VALUE();
            pi_strlist_push_owned(&options->append_system_prompts, maybe_file_arg(value, invocation_cwd));
            continue;
        }
        if (strcmp(arg, "--tui-mode") == 0 || strncmp(arg, "--tui-mode=", 11) == 0) {
            REQUIRE_VALUE();
            free(options->tui_mode);
            options->tui_mode = pi_strdup(value);
            continue;
        }
        if (strcmp(arg, "-C") == 0 || strcmp(arg, "--config") == 0 || strncmp(arg, "--config=", 9) == 0 ||
            strcmp(arg, "-F") == 0 || strcmp(arg, "--config-file") == 0) {
            REQUIRE_VALUE();
            free(options->config_path);
            options->config_path = resolve_path_arg(value, invocation_cwd);
            continue;
        }
        *error = pi_asprintf("Unknown option: %s", arg);
        free(invocation_cwd);
        return -1;
    }
    free(invocation_cwd);
    return 0;
}

static int validate_options(const pi_ca_cli_options_t *options, char **error) {
    if (options->mode != NULL && strcmp(options->mode, "text") != 0 &&
        strcmp(options->mode, "json") != 0 && strcmp(options->mode, "rpc") != 0) {
        *error = pi_asprintf("Invalid mode: %s (expected text, json, or rpc)", options->mode);
        return -1;
    }
    if (options->fork_arg != NULL) {
        const char *conflict = NULL;
        if (options->continue_session) conflict = "--continue";
        else if (options->resume_session) conflict = "--resume";
        else if (options->session_arg != NULL) conflict = "--session";
        else if (options->no_session) conflict = "--no-session";
        if (conflict != NULL) {
            *error = pi_asprintf("--fork cannot be combined with %s", conflict);
            return -1;
        }
    }
    if (options->session_id_arg != NULL) {
        const char *conflict = NULL;
        if (options->session_arg != NULL) conflict = "--session";
        else if (options->continue_session) conflict = "--continue";
        else if (options->resume_session) conflict = "--resume";
        if (conflict != NULL) {
            *error = pi_asprintf("--session-id cannot be combined with %s", conflict);
            return -1;
        }
        if (!pi_ca_session_valid_id(options->session_id_arg)) {
            *error = pi_strdup("Session id must be non-empty, contain only alphanumeric characters, '-', '_', and '.', and start and end with an alphanumeric character");
            return -1;
        }
    }
    if (options->provider != NULL && (options->model == NULL || options->model[0] == '\0')) {
        *error = pi_strdup("--provider requires --model");
        return -1;
    }
    if (options->api_key != NULL && (options->model == NULL || options->model[0] == '\0') &&
        (options->models_scope == NULL || options->models_scope[0] == '\0')) {
        *error = pi_strdup("--api-key requires --model or --models");
        return -1;
    }
    if (options->mode != NULL && strcmp(options->mode, "rpc") == 0 && options->file_args.count > 0) {
        *error = pi_strdup("@file arguments are not supported in RPC mode");
        return -1;
    }
    if (options->tui_mode != NULL && strcmp(options->tui_mode, "fullscreen") != 0 &&
        strcmp(options->tui_mode, "regular") != 0) {
        *error = pi_asprintf("Invalid TUI mode: %s", options->tui_mode);
        return -1;
    }
    return 0;
}

static void apply_tool_settings_selection(pi_ca_tool_selection_t *selection, const pi_ca_settings_t *settings) {
    pi_json *setting_tools = pi_ca_settings_get(settings, "defaultTools");
    if (setting_tools != NULL && setting_tools->type != PI_JSON_ARRAY) {
        memset(selection, 0, sizeof(*selection));
    }
    if (setting_tools != NULL && setting_tools->type == PI_JSON_ARRAY && setting_tools->u.array.count == 0) {
        memset(selection, 0, sizeof(*selection));
    }
    if (setting_tools != NULL && setting_tools->type == PI_JSON_ARRAY) {
        bool has_plain = false;
        for (size_t i = 0; i < setting_tools->u.array.count; ++i) {
            pi_json *item = setting_tools->u.array.items[i];
            if (item != NULL && item->type == PI_JSON_STRING && item->u.string.ptr[0] != '+' && item->u.string.ptr[0] != '-') has_plain = true;
        }
        if (has_plain) memset(selection, 0, sizeof(*selection));
        size_t count = 0;
        const pi_ca_tool_def_t *tools = pi_ca_tools_all(&count);
        for (size_t i = 0; i < setting_tools->u.array.count; ++i) {
            pi_json *item = setting_tools->u.array.items[i];
            if (item == NULL || item->type != PI_JSON_STRING) continue;
            const char *text = item->u.string.ptr;
            if (text[0] == '\0') continue;
            bool add = true;
            bool signed_entry = false;
            if (text[0] == '+') { text++; signed_entry = true; }
            else if (text[0] == '-') { add = false; text++; signed_entry = true; }
            for (size_t t = 0; t < count; ++t) {
                bool match = false;
                if (!signed_entry) match = strcmp(text, tools[t].name) == 0;
                else if (strchr(text, '*') == NULL) match = strcmp(text, tools[t].name) == 0;
                else {
                    const char *star = strchr(text, '*');
                    size_t prefix = (size_t)(star - text);
                    match = strncmp(text, tools[t].name, prefix) == 0;
                }
                if (!match) continue;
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
    pi_json_free(setting_tools);
}

static int run_legacy_tool(const pi_ca_cli_options_t *options) {
    char *error = NULL;
    pi_ca_settings_t settings;
    pi_ca_settings_init(&settings, options->cwd != NULL ? options->cwd : ".", options->agent_dir,
                        options->config_path != NULL ? options->config_path : options->config_file_legacy,
                        options->approve, options->no_approve);
    if (options->cwd != NULL && chdir(options->cwd) != 0) {
        fprintf(stderr, "Error: cannot change directory: %s\n", options->cwd);
        pi_ca_settings_free(&settings);
        return 1;
    }
    pi_ca_tool_selection_t selection;
    pi_ca_tool_selection_default(&selection);
    apply_tool_settings_selection(&selection, &settings);
    if (options->tools_list != NULL) {
        char *trimmed = pi_str_trim_dup(options->tools_list);
        if (trimmed[0] == '\0') memset(&selection, 0, sizeof(selection));
        else if (pi_ca_tool_selection_apply(&selection, options->tools_list, true, &error) != 0) {
            fprintf(stderr, "Error: %s\n", error != NULL ? error : "Invalid tool selection list");
            free(error);
            free(trimmed);
            pi_ca_settings_free(&settings);
            return 1;
        }
        free(trimmed);
    }
    if (options->no_builtin_tools) pi_ca_tool_selection_disable_builtin(&selection);
    if (options->no_tools) pi_ca_tool_selection_disable_all(&selection);
    if (options->exclude_tools != NULL) pi_ca_tool_selection_exclude(&selection, options->exclude_tools);
    pi_ca_settings_free(&settings);
    if (options->tool_args.count == 0) {
        fprintf(stderr, "Usage: pi tool <name> [JSON arguments]\n");
        return 1;
    }
    const char *name = options->tool_args.items[0];
    if (!pi_ca_tool_selection_enabled(&selection, name)) {
        fprintf(stderr, "Tool is disabled: %s\n", name);
        return 1;
    }
    pi_buf_t raw;
    pi_buf_init(&raw);
    for (size_t i = 1; i < options->tool_args.count; ++i) {
        if (i > 1) pi_buf_append_char(&raw, ' ');
        pi_buf_append(&raw, options->tool_args.items[i]);
    }
    pi_json *args = NULL;
    const char *raw_text = pi_buf_cstr(&raw);
    if (raw.len == 0) {
        args = pi_json_new_object();
    } else if (raw_text[0] == '{') {
        char *perr = NULL;
        args = pi_json_parse(raw_text, raw.len, &perr);
        if (args == NULL) {
            fprintf(stderr, "Error: invalid JSON arguments: %s\n", perr != NULL ? perr : "parse error");
            free(perr);
            pi_buf_free(&raw);
            return 1;
        }
    } else {
        args = pi_json_new_object();
        if (strcmp(name, "read") == 0 || strcmp(name, "ls") == 0) pi_json_object_set_cstr(args, "path", raw_text);
        else if (strcmp(name, "bash") == 0) pi_json_object_set_cstr(args, "command", raw_text);
        else if (strcmp(name, "grep") == 0 || strcmp(name, "find") == 0) pi_json_object_set_cstr(args, "pattern", raw_text);
        else pi_json_object_set_cstr(args, "path", raw_text);
    }
    pi_buf_free(&raw);
    pi_ca_tool_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    char *cwd = pi_cwd();
    ctx.cwd = cwd;
    pi_ca_tool_result_t result;
    char *tool_error = NULL;
    int rc = pi_ca_tools_execute(name, args, &ctx, &result, &tool_error);
    pi_json_free(args);
    free(cwd);
    if (result.content != NULL) {
        for (size_t i = 0; i < result.content->u.array.count; ++i) {
            pi_json *block = result.content->u.array.items[i];
            if (strcmp(pi_json_value_string(block, "type", ""), "text") == 0) {
                const char *text = pi_json_value_string(block, "text", "");
                if (result.is_error) fprintf(stderr, "%s", text);
                else printf("%s", text);
            }
        }
    }
    if (tool_error != NULL && (!result.content || result.content->u.array.count == 0)) {
        fprintf(stderr, "%s", tool_error);
    }
    free(tool_error);
    int exit_code = (rc != 0 || result.is_error) ? 1 : 0;
    pi_ca_tool_result_free(&result);
    return exit_code;
}

static int run_list_models(const pi_ca_cli_options_t *options) {
    char *agent_dir = options->agent_dir != NULL && options->agent_dir[0] != '\0'
        ? pi_path_absolute(options->agent_dir) : pi_ca_default_agent_dir();
    pi_ca_model_catalog_t catalog;
    pi_ca_catalog_init(&catalog, agent_dir);
    free(agent_dir);
    const char *search = options->list_models_search;
    for (size_t i = 0; i < catalog.models.count; ++i) {
        pi_ai_model_t *model = &catalog.models.items[i];
        if (search != NULL && search[0] != '\0') {
            char *hay = pi_asprintf("%s/%s %s", model->provider, model->id, model->name);
            bool match = pi_fuzzy_match(search, hay).matches || strstr(hay, search) != NULL;
            free(hay);
            if (!match) continue;
        }
        printf("%s/%s\t%s\n", model->provider, model->id, model->name);
    }
    pi_ca_catalog_free(&catalog);
    return 0;
}

static int run_export(const pi_ca_cli_options_t *options) {
    char *agent_dir = options->agent_dir != NULL && options->agent_dir[0] != '\0'
        ? pi_path_absolute(options->agent_dir) : pi_ca_default_agent_dir();
    char *cwd = options->cwd != NULL && options->cwd[0] != '\0' ? pi_path_absolute(options->cwd) : pi_cwd();
    char *error = NULL;
    char *path = NULL;
    if (pi_path_exists(options->export_input)) path = pi_strdup(options->export_input);
    else path = pi_ca_session_find_path(cwd, agent_dir, options->session_dir, options->export_input, &error);
    if (path == NULL) {
        fprintf(stderr, "Error: %s\n", error != NULL ? error : "session not found");
        free(error);
        free(agent_dir);
        free(cwd);
        return 1;
    }
    pi_ca_session_t *session = pi_ca_session_load(path, NULL);
    free(path);
    if (session == NULL) {
        fprintf(stderr, "Error: invalid session file\n");
        free(agent_dir);
        free(cwd);
        return 1;
    }
    if (pi_ca_session_export_html(session, options->export_output, &error) != 0) {
        fprintf(stderr, "Error: %s\n", error != NULL ? error : "export failed");
        free(error);
        pi_ca_session_free(session);
        free(agent_dir);
        free(cwd);
        return 1;
    }
    char *dest = NULL;
    if (options->export_output != NULL) dest = pi_path_absolute(options->export_output);
    else {
        const char *sp = pi_ca_session_path(session);
        if (sp[0] != '\0') {
            size_t len = strlen(sp);
            char *base = pi_strndup(sp, len > 6 ? len - 6 : len);
            dest = pi_asprintf("%s.html", base);
            free(base);
        } else {
            dest = pi_asprintf("%s/session-%s.html", cwd, pi_ca_session_id(session));
        }
    }
    printf("%s\n", dest);
    free(dest);
    pi_ca_session_free(session);
    free(agent_dir);
    free(cwd);
    return 0;
}

typedef struct file_prompt {
    char *text;
    pi_json *images;
} file_prompt_t;

static int process_file_args(const pi_ca_cli_options_t *options, const char *cwd, file_prompt_t *out, char **error) {
    memset(out, 0, sizeof(*out));
    pi_buf_t text;
    pi_buf_init(&text);
    out->images = pi_json_new_array();
    for (size_t i = 0; i < options->file_args.count; ++i) {
        char *expanded = pi_path_expand_home(options->file_args.items[i]);
        char *path = pi_path_is_absolute(expanded) ? pi_strdup(expanded) : pi_path_join(cwd, expanded);
        free(expanded);
        if (!pi_path_is_file(path)) {
            *error = pi_asprintf("File not found: %s", path);
            free(path);
            pi_buf_free(&text);
            pi_json_free(out->images);
            out->images = NULL;
            return -1;
        }
        struct stat st;
        if (stat(path, &st) == 0 && st.st_size == 0) {
            free(path);
            continue;
        }
        const char *mime = pi_mime_type(path);
        if (pi_str_startswith(mime, "image/")) {
            size_t len = 0;
            char *bytes = pi_read_file(path, &len);
            if (bytes == NULL) {
                *error = pi_asprintf("Could not read file: %s", path);
                free(path);
                pi_buf_free(&text);
                pi_json_free(out->images);
                out->images = NULL;
                return -1;
            }
            char *encoded = pi_base64_encode((const unsigned char *)bytes, len);
            free(bytes);
            pi_json *image = pi_json_new_object();
            pi_json_object_set_cstr(image, "type", "image");
            pi_json_object_set_cstr(image, "data", encoded);
            pi_json_object_set_cstr(image, "mimeType", mime);
            pi_json_array_push(out->images, image);
            free(encoded);
            pi_buf_appendf(&text, "<file name=\"%s\"></file>\n", path);
        } else {
            char *content = pi_read_file(path, NULL);
            if (content == NULL) {
                *error = pi_asprintf("Could not read file: %s", path);
                free(path);
                pi_buf_free(&text);
                pi_json_free(out->images);
                out->images = NULL;
                return -1;
            }
            if (pi_str_startswith(content, "\xEF\xBB\xBF")) memmove(content, content + 3, strlen(content + 3) + 1);
            pi_buf_appendf(&text, "<file name=\"%s\">\n%s\n</file>\n", path, content);
            free(content);
        }
        free(path);
    }
    out->text = pi_buf_steal(&text);
    return 0;
}

static int run_prompt_modes(pi_ca_runtime_t *runtime, const pi_ca_cli_options_t *options, bool json_mode, char **exit_error) {
    char *stdin_text = NULL;
    if (!isatty(STDIN_FILENO)) {
        char *raw = NULL;
        read_stdin_all(&raw);
        char *trimmed = pi_str_trim_dup(raw);
        free(raw);
        if (trimmed[0] != '\0') stdin_text = trimmed;
        else free(trimmed);
    }
    char *cwd = pi_cwd();
    file_prompt_t files;
    if (process_file_args(options, cwd, &files, exit_error) != 0) {
        free(cwd);
        free(stdin_text);
        return -1;
    }
    free(cwd);
    pi_buf_t combined;
    pi_buf_init(&combined);
    if (stdin_text != NULL) pi_buf_append(&combined, stdin_text);
    if (files.text != NULL) pi_buf_append(&combined, files.text);
    size_t message_index = 0;
    if (options->messages.count > 0) {
        pi_buf_append(&combined, options->messages.items[0]);
        message_index = 1;
    }
    bool has_combined = combined.len > 0;
    pi_json *initial_content = NULL;
    if (has_combined || pi_json_array_count(files.images) > 0) {
        if (pi_json_array_count(files.images) > 0) {
            initial_content = pi_json_new_array();
            if (combined.len > 0) {
                pi_json *text_block = pi_json_new_object();
                pi_json_object_set_cstr(text_block, "type", "text");
                pi_json_object_set_cstr(text_block, "text", pi_buf_cstr(&combined));
                pi_json_array_push(initial_content, text_block);
            }
            for (size_t i = 0; i < files.images->u.array.count; ++i) {
                pi_json_array_push(initial_content, pi_json_copy(files.images->u.array.items[i]));
            }
        } else {
            initial_content = pi_json_new_cstr(pi_buf_cstr(&combined));
        }
    }
    pi_json_free(files.images);
    free(files.text);
    pi_buf_free(&combined);
    free(stdin_text);

    if (json_mode) {
        runtime->json_events = true;
        pi_json *header = pi_json_copy(pi_ca_session_header(runtime->session));
        if (header != NULL) {
            char *line = pi_json_dump(header, -1, NULL);
            if (line != NULL) {
                printf("%s\n", line);
                fflush(stdout);
                free(line);
            }
            pi_json_free(header);
        }
    }
    char *last_text = NULL;
    char *error = NULL;
    bool had_initial = initial_content != NULL;
    if (initial_content != NULL) {
        pi_json *last = NULL;
        int rc = pi_ca_runtime_prompt(runtime, initial_content, &last, &error);
        pi_json_free(last);
        pi_json_free(initial_content);
        if (rc != 0) {
            if (exit_error != NULL) *exit_error = error != NULL ? error : pi_strdup("Agent run failed");
            else free(error);
            free(last_text);
            return -1;
        }
    }
    for (size_t i = message_index; i < options->messages.count; ++i) {
        pi_json *content = pi_json_new_cstr(options->messages.items[i]);
        pi_json *last = NULL;
        int rc = pi_ca_runtime_prompt(runtime, content, &last, &error);
        pi_json_free(last);
        pi_json_free(content);
        if (rc != 0) {
            if (exit_error != NULL) *exit_error = error != NULL ? error : pi_strdup("Agent run failed");
            else free(error);
            free(last_text);
            return -1;
        }
    }
    free(last_text);
    last_text = pi_ca_runtime_last_text(runtime);
    if (json_mode) {
        free(last_text);
        return 0;
    }
    if (options->print_json) {
        pi_json *object = pi_json_new_object();
        pi_json_object_set_cstr(object, "text", last_text);
        char *dump = pi_json_dump(object, -1, NULL);
        if (dump != NULL) printf("%s\n", dump);
        free(dump);
        pi_json_free(object);
    } else if (had_initial || message_index < options->messages.count) {
        size_t len = strlen(last_text);
        printf("%s", last_text);
        if (len > 0 && last_text[len - 1] != '\n') printf("\n");
    }
    free(last_text);
    return 0;
}

int pi_cli_main(int argc, char **argv) {
    pi_ca_cli_options_t options;
    pi_ca_cli_options_init(&options);
    int exit_code = 0;
    if (try_subcommand(&options, argc, argv, &exit_code)) {
        pi_ca_cli_options_free(&options);
        return exit_code;
    }
    bool show_help = false;
    bool show_version = false;
    char *error = NULL;
    if (parse_cli(argc, argv, &options, &show_help, &show_version, &error) != 0) {
        fprintf(stderr, "Error: %s\n", error != NULL ? error : "Invalid arguments");
        free(error);
        pi_ca_cli_options_free(&options);
        return 1;
    }
    if (show_help) {
        print_help();
        pi_ca_cli_options_free(&options);
        return 0;
    }
    if (show_version) {
        printf("pi %s\n", PI_VERSION);
        pi_ca_cli_options_free(&options);
        return 0;
    }
    if (validate_options(&options, &error) != 0) {
        fprintf(stderr, "Error: %s\n", error != NULL ? error : "Invalid options");
        free(error);
        pi_ca_cli_options_free(&options);
        return 1;
    }
    if (options.list_models) {
        int rc = run_list_models(&options);
        pi_ca_cli_options_free(&options);
        return rc;
    }
    if (options.export_input != NULL) {
        int rc = run_export(&options);
        pi_ca_cli_options_free(&options);
        return rc;
    }
    if (options.offline) setenv("PI_OFFLINE", "1", 1);
    if (options.legacy_tool_command) {
        int rc = run_legacy_tool(&options);
        pi_ca_cli_options_free(&options);
        return rc;
    }
    bool stdin_tty = isatty(STDIN_FILENO) != 0;
    bool stdout_tty = isatty(STDOUT_FILENO) != 0;
    bool rpc_mode = options.mode != NULL && strcmp(options.mode, "rpc") == 0;
    bool json_mode = options.mode != NULL && strcmp(options.mode, "json") == 0;
    bool text_mode = options.mode != NULL && strcmp(options.mode, "text") == 0;
    bool print_mode = !rpc_mode && !json_mode && (options.print || !stdin_tty || !stdout_tty || (text_mode && (!stdin_tty || !stdout_tty)));
    if (options.mode == NULL && options.print) options.mode = pi_strdup("text");
    pi_ca_runtime_t runtime;
    if (pi_ca_runtime_init(&runtime, &options, &error) != 0) {
        fprintf(stderr, "Error: %s\n", error != NULL ? error : "Initialization failed");
        free(error);
        pi_ca_cli_options_free(&options);
        return 1;
    }
    int rc = 0;
    if (rpc_mode) {
        rc = pi_ca_runtime_rpc_loop(&runtime);
    } else if (print_mode || json_mode) {
        char *run_error = NULL;
        if (run_prompt_modes(&runtime, &options, json_mode, &run_error) != 0) {
            fprintf(stderr, "Error: %s\n", run_error != NULL ? run_error : "Agent run failed");
            free(run_error);
            rc = 1;
        }
    } else {
        rc = pi_ca_runtime_interactive(&runtime);
    }
    pi_ca_runtime_free(&runtime);
    pi_ca_cli_options_free(&options);
    return rc;
}
