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
    fputs(
        "pi - AI coding assistant with read, bash, edit, write tools\n\n"
        "Usage:\n"
        "  pi [options] [--] [@files...] [messages...]\n\n"
        "Commands:\n"
        "  pi install <source> [-l]     Install extension source and add to settings\n"
        "  pi remove <source> [-l]      Remove extension source from settings\n"
        "  pi uninstall <source> [-l]   Alias for remove\n"
        "  pi update [source|self|pi]   Update pi, extensions, or model catalogs\n"
        "  pi list                      List installed extensions from settings\n"
        "  pi config [-l]               Open TUI to enable/disable package resources (Tab switches scope)\n"
        "  pi auth <command>            Log in or out, print credentials, or check provider readiness\n"
        "  pi mcp <command>             Manage MCP servers\n"
        "  pi <command> --help          Show help for install/remove/uninstall/update/list/config/auth/mcp\n\n"
        "Options:\n"
        "  --provider <name>              Provider to search for --model (requires --model)\n"
        "  --model <pattern>              Model pattern or ID (supports \"provider/id\" and optional \":<thinking>\")\n"
        "  --api-key <key>                API key (defaults to env vars)\n"
        "  --system-prompt <text>         System prompt (default: coding assistant prompt)\n"
        "  --append-system-prompt <text>  Append text or file contents to the system prompt (can be used multiple times)\n"
        "  --mode <mode>                  Output mode: text (default), json, or rpc\n"
        "  --print, -p                    Non-interactive mode: process prompt and exit\n"
        "  --continue, -c                 Continue the most recent session for the current directory\n"
        "  --resume, -r                   Pick a session to resume\n"
        "  --session <path|id>            Open a session by file path or full/partial ID\n"
        "  --session-id <id>              Use the current directory's existing session with the ID, creating it otherwise\n"
        "  --fork <path|id>               Fork a session by file path or full/partial ID into the current directory\n"
        "  --session-dir <dir>            Directory for session storage and lookup (overrides PI_CODING_AGENT_SESSION_DIR and the sessionDir setting)\n"
        "  --agent-dir <dir>              Config directory for settings, auth, and resources (overrides PI_CODING_AGENT_DIR)\n"
        "  --no-session                   Don't save session (ephemeral)\n"
        "  --name, -n <name>              Set session display name\n"
        "  --models <patterns>            Comma-separated model patterns for Ctrl+P cycling\n"
        "                                 Supports globs (anthropic/*, *sonnet*) and fuzzy matching\n"
        "  --no-tools, -nt                Disable all tools by default (built-in and extension)\n"
        "  --no-builtin-tools, -nbt       Disable built-in tools by default but keep extension/custom tools enabled\n"
        "  --tools, -t <tools>            Comma-separated allowlist of tool names or patterns (*) to enable\n"
        "                                 Keeps MCP tools unless an entry starts with mcp__\n"
        "                                 Only +name/-name entries add to or remove from the defaults\n"
        "  --exclude-tools, -xt <tools>   Comma-separated denylist of tool names or patterns (*) to disable\n"
        , stdout);
    fputs(
        "                                 Applies to all tools, MCP tools included\n"
        "  --thinking <level>             Set thinking level: off, minimal, low, medium, high, xhigh, max\n"
        "  --extension, -e <path>         Load an extension file or builtin:<name> (can be used multiple times)\n"
        "  --no-extensions, -ne           Disable extension discovery and built-in extensions (explicit -e paths still work)\n"
        "  --no-mcp                       Disable built-in MCP support: no servers connect and no MCP tools\n"
        "  --skill <path>                 Load a skill file or directory (can be used multiple times)\n"
        "  --no-skills, -ns               Disable skills discovery and loading\n"
        "  --prompt-template <path>       Load a prompt template file or directory (can be used multiple times)\n"
        "  --no-prompt-templates, -np     Disable prompt template discovery and loading\n"
        "  --theme <path>                 Load a theme file or directory (can be used multiple times)\n"
        "  --use-theme <name[/name]>      Set the initial interactive theme for this run\n"
        "  --no-themes                    Disable theme discovery and loading\n"
        "  --no-context-files, -nc        Disable AGENTS.md and CLAUDE.md discovery and loading\n"
        "  --export <file> [output]       Export session file to HTML and exit\n"
        "  --list-models [search]         List available models (with optional fuzzy search)\n"
        "  --verbose                      Force verbose startup (overrides quietStartup setting)\n"
        "  --tui-mode <mode>              TUI mode: fullscreen (default) or regular\n"
        "  --approve, -a                  Trust project-local files for this run\n"
        "  --no-approve, -na              Ignore project-local files for this run\n"
        "  --offline                      Disable startup network operations (same as PI_OFFLINE=1)\n"
        "  --                             End option parsing; treat remaining arguments as messages/files\n"
        "  --help, -h                     Show this help\n"
        "  --version, -v                  Show version number\n\n"
        "Examples:\n"
        "  # Print a provider API key for an external client\n"
        "  pi auth print-api-key --provider openai\n\n"
        "  # Print an OAuth bearer token for an external client (refreshes if expired)\n"
        "  pi auth print-bearer-token --provider openai-codex\n\n"
        "  # Interactive mode\n"
        "  pi\n\n"
        "  # Interactive mode with initial prompt\n"
        "  pi \"List all .ts files in src/\"\n\n"
        "  # Include files in initial message\n"
        "  pi @prompt.md @image.png \"What color is the sky?\"\n\n"
        "  # Non-interactive mode (process and exit)\n"
        "  pi -p \"List all .ts files in src/\"\n\n"
        "  # Prompt beginning with a dash\n"
        "  pi -p -- \"- Summarize these points\"\n\n"
        "  # Multiple messages (interactive)\n"
        "  pi \"Read package.json\" \"What dependencies do we have?\"\n\n"
        "  # Continue previous session\n"
        "  pi --continue \"What did we discuss?\"\n\n"
        "  # Start a named session\n"
        "  pi --name \"Refactor auth module\"\n\n"
        "  # Use different model\n"
        "  pi --provider openai --model gpt-4o-mini \"Help me refactor this code\"\n\n"
        "  # Use model with provider prefix (no --provider needed)\n"
        "  pi --model openai/gpt-4o \"Help me refactor this code\"\n\n"
        "  # Use model with thinking level shorthand\n"
        "  pi --model sonnet:high \"Solve this complex problem\"\n\n"
        "  # Limit model cycling to specific models\n"
        , stdout);
    fputs(
        "  pi --models claude-sonnet,claude-haiku,gpt-4o\n\n"
        "  # Limit to a specific provider with glob pattern\n"
        "  pi --models \"github-copilot/*\"\n\n"
        "  # Start with a specific thinking level\n"
        "  pi --thinking high \"Solve this complex problem\"\n\n"
        "  # Read-only mode (no file modifications possible)\n"
        "  pi --tools read,grep,find,ls -p \"Review the code in src/\"\n\n"
        "  # Add codemode to the default tools\n"
        "  pi --tools +codemode\n\n"
        "  # Codemode with only the tools of one MCP server\n"
        "  pi --tools read,bash,codemode,'mcp__radius__*'\n\n"
        "  # Disable one tool while keeping the rest available\n"
        "  pi --exclude-tools ask_question\n\n"
        "  # Export a session file to HTML\n"
        "  pi --export ~/.pi/agent/sessions/--path--/session.jsonl\n"
        "  pi --export session.jsonl output.html\n\n"
        "Environment Variables:\n"
        "  ANTHROPIC_AUTH_TOKEN             - Anthropic bearer auth token\n"
        "  ANTHROPIC_API_KEY                - Anthropic Claude API key\n"
        "  ANTHROPIC_OAUTH_TOKEN            - Anthropic OAuth token (alternative to API key)\n"
        "  ANT_LING_API_KEY                 - Ant Ling API key\n"
        "  OPENAI_API_KEY                   - OpenAI GPT API key\n"
        "  AZURE_OPENAI_API_KEY             - Azure OpenAI API key\n"
        "  AZURE_OPENAI_BASE_URL            - Azure OpenAI/Cognitive Services base URL\n"
        "  DEEPSEEK_API_KEY                 - DeepSeek API key\n"
        "  NVIDIA_API_KEY                   - NVIDIA NIM API key\n"
        "  GEMINI_API_KEY                   - Google Gemini API key\n"
        "  GROQ_API_KEY                     - Groq API key\n"
        "  CEREBRAS_API_KEY                 - Cerebras API key\n"
        "  XAI_API_KEY                      - xAI Grok API key\n"
        "  FIREWORKS_API_KEY                - Fireworks API key\n"
        "  TOGETHER_API_KEY                 - Together AI API key\n"
        "  BASETEN_API_KEY                  - Baseten API key\n"
        "  OPENROUTER_API_KEY               - OpenRouter API key\n"
        "  AI_GATEWAY_API_KEY               - Vercel AI Gateway API key\n"
        "  ZAI_API_KEY                      - ZAI Coding Plan API key (Global)\n"
        "  ZAI_CODING_CN_API_KEY            - ZAI Coding Plan API key (China)\n"
        "  MISTRAL_API_KEY                  - Mistral API key\n"
        "  MINIMAX_API_KEY                  - MiniMax API key\n"
        "  MOONSHOT_API_KEY                 - Moonshot AI API key\n"
        "  OPENCODE_API_KEY                 - OpenCode Zen/OpenCode Go API key\n"
        "  KIMI_API_KEY                     - Kimi For Coding API key\n"
        "  META_API_KEY                     - Meta Model API key\n"
        "  CLOUDFLARE_API_KEY               - Cloudflare API token (Workers AI and AI Gateway)\n"
        "  CLOUDFLARE_ACCOUNT_ID            - Cloudflare account id (required for both)\n"
        "  CLOUDFLARE_GATEWAY_ID            - Cloudflare AI Gateway slug (required for AI Gateway)\n"
        "  QWEN_TOKEN_PLAN_TEAM_API_KEY     - Qwen Token Plan Team API key (international region)\n"
        "  QWEN_TOKEN_PLAN_TEAM_CN_API_KEY  - Qwen Token Plan Team API key (China region)\n"
        "  QWEN_TOKEN_PLAN_INDIVIDUAL_API_KEY - Qwen Token Plan Individual API key (international region)\n"
        "  QWEN_TOKEN_PLAN_INDIVIDUAL_CN_API_KEY - Qwen Token Plan Individual API key (China region)\n"
        "  XIAOMI_API_KEY                   - Xiaomi MiMo API key (api.xiaomimimo.com billing)\n"
        "  XIAOMI_TOKEN_PLAN_CN_API_KEY     - Xiaomi MiMo Token Plan API key (China region)\n"
        "  XIAOMI_TOKEN_PLAN_AMS_API_KEY    - Xiaomi MiMo Token Plan API key (Amsterdam region)\n"
        "  XIAOMI_TOKEN_PLAN_SGP_API_KEY    - Xiaomi MiMo Token Plan API key (Singapore region)\n"
        "  AWS_PROFILE                      - AWS profile for Amazon Bedrock\n"
        "  AWS_ACCESS_KEY_ID                - AWS access key for Amazon Bedrock\n"
        "  AWS_SECRET_ACCESS_KEY            - AWS secret key for Amazon Bedrock\n"
        "  AWS_BEARER_TOKEN_BEDROCK         - Bedrock API key (bearer token)\n"
        "  AWS_REGION                       - AWS region for Amazon Bedrock (e.g., us-east-1)\n"
        , stdout);
    fputs(
        "  PI_CODING_AGENT_DIR              - Config directory (default: ~/.pi/agent, overridden by --agent-dir)\n"
        "  PI_CODING_AGENT_SESSION_DIR      - Session storage directory (overridden by --session-dir)\n"
        "  PI_PACKAGE_DIR                   - Override package directory (for Nix/Guix store paths)\n"
        "  PI_OFFLINE                       - Disable startup network operations when set to 1/true/yes\n\n"
        "Built-in Tool Names:\n"
        "  read       - Read file contents\n"
        "  bash       - Execute bash commands\n"
        "  powershell - Execute PowerShell commands on Windows\n"
        "  edit       - Edit files with find/replace\n"
        "  write      - Write files (creates/overwrites)\n"
        "  grep       - Search file contents (read-only, off by default)\n"
        "  find       - Find files by glob pattern (read-only, off by default)\n"
        "  ls         - List directory contents (read-only, off by default)\n"
        , stdout);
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
                options->export_output = pi_strdup(argv[i]);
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
        *error = pi_asprintf("Invalid mode \"%s\". Valid values: text, json, rpc", options->mode);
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

static void format_token_count(long count, char *out, size_t size) {
    if (count >= 1000000) {
        double millions = (double)count / 1000000.0;
        if (count % 1000000 == 0) snprintf(out, size, "%ldM", count / 1000000);
        else snprintf(out, size, "%.1fM", millions);
    } else if (count >= 1000) {
        double thousands = (double)count / 1000.0;
        if (count % 1000 == 0) snprintf(out, size, "%ldK", count / 1000);
        else snprintf(out, size, "%.1fK", thousands);
    } else {
        snprintf(out, size, "%ld", count);
    }
}

static int compare_models_for_list(const void *a, const void *b) {
    const pi_ai_model_t *ma = *(const pi_ai_model_t *const *)a;
    const pi_ai_model_t *mb = *(const pi_ai_model_t *const *)b;
    int cmp = strcmp(ma->provider != NULL ? ma->provider : "", mb->provider != NULL ? mb->provider : "");
    if (cmp != 0) return cmp;
    return strcmp(ma->id != NULL ? ma->id : "", mb->id != NULL ? mb->id : "");
}

static int run_list_models(const pi_ca_cli_options_t *options) {
    char *agent_dir = options->agent_dir != NULL && options->agent_dir[0] != '\0'
        ? pi_path_absolute(options->agent_dir) : pi_ca_default_agent_dir();
    pi_ca_model_catalog_t catalog;
    pi_ca_catalog_init(&catalog, agent_dir);
    const char *search = options->list_models_search;
    const pi_ai_model_t **available = NULL;
    size_t available_count = 0;
    size_t available_cap = 0;
    for (size_t i = 0; i < catalog.models.count; ++i) {
        pi_ai_model_t *model = &catalog.models.items[i];
        char *key = pi_ca_catalog_api_key(&catalog, model->provider, options->api_key);
        bool has_key = key != NULL && key[0] != '\0';
        free(key);
        if (!has_key) continue;
        if (search != NULL && search[0] != '\0') {
            char *hay = pi_asprintf("%s %s %s", model->provider != NULL ? model->provider : "",
                                    model->id != NULL ? model->id : "",
                                    model->name != NULL ? model->name : "");
            bool match = pi_fuzzy_match(search, hay).matches;
            free(hay);
            if (!match) continue;
        }
        if (available_count == available_cap) {
            available_cap = available_cap == 0 ? 16 : available_cap * 2;
            available = pi_realloc(available, available_cap * sizeof(*available));
        }
        available[available_count++] = model;
    }
    if (available_count == 0) {
        if (search != NULL && search[0] != '\0' && catalog.models.count > 0) {
            bool any_available = false;
            for (size_t i = 0; i < catalog.models.count; ++i) {
                char *key = pi_ca_catalog_api_key(&catalog, catalog.models.items[i].provider, options->api_key);
                if (key != NULL && key[0] != '\0') any_available = true;
                free(key);
                if (any_available) break;
            }
            if (any_available) {
                printf("No models matching \"%s\"\n", search);
                free(available);
                pi_ca_catalog_free(&catalog);
                free(agent_dir);
                return 0;
            }
        }
        const char *package_dir = getenv("PI_PACKAGE_DIR");
        if (package_dir == NULL || package_dir[0] == '\0') package_dir = agent_dir;
        printf("No models available. Use /login to log into a provider via OAuth or API key. See:\n");
        printf("  %s/docs/providers.md\n", package_dir);
        printf("  %s/docs/models.md\n", package_dir);
        free(available);
        pi_ca_catalog_free(&catalog);
        free(agent_dir);
        return 0;
    }
    qsort(available, available_count, sizeof(*available), compare_models_for_list);
    const char *headers[6] = {"provider", "model", "context", "max-out", "thinking", "images"};
    size_t widths[6];
    for (int c = 0; c < 6; ++c) widths[c] = strlen(headers[c]);
    char **all_cells = pi_malloc(available_count * 6 * sizeof(char *));
    memset(all_cells, 0, available_count * 6 * sizeof(char *));
    for (size_t i = 0; i < available_count; ++i) {
        const pi_ai_model_t *model = available[i];
        char context[32];
        char max_out[32];
        format_token_count(model->context_window, context, sizeof(context));
        format_token_count(model->max_tokens, max_out, sizeof(max_out));
        char *row[6] = {
            pi_strdup(model->provider != NULL ? model->provider : ""),
            pi_strdup(model->id != NULL ? model->id : ""),
            pi_strdup(context),
            pi_strdup(max_out),
            pi_strdup(model->reasoning ? "yes" : "no"),
            pi_strdup(model->image_input ? "yes" : "no")
        };
        for (int c = 0; c < 6; ++c) {
            all_cells[i * 6 + (size_t)c] = row[c];
            size_t len = strlen(row[c]);
            if (len > widths[c]) widths[c] = len;
        }
    }
    for (int c = 0; c < 6; ++c) {
        printf("%-*s%s", (int)widths[c], headers[c], c == 5 ? "\n" : "  ");
    }
    for (size_t i = 0; i < available_count; ++i) {
        for (int c = 0; c < 6; ++c) {
            const char *cell = all_cells[i * 6 + (size_t)c];
            printf("%-*s%s", (int)widths[c], cell, c == 5 ? "\n" : "  ");
        }
    }
    for (size_t i = 0; i < available_count * 6; ++i) free(all_cells[i]);
    free(all_cells);
    free(available);
    pi_ca_catalog_free(&catalog);
    free(agent_dir);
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
    if (session == NULL) {
        fprintf(stderr, "Error: invalid session file\n");
        free(path);
        free(agent_dir);
        free(cwd);
        return 1;
    }
    char *dest = options->export_output != NULL ? pi_strdup(options->export_output) : NULL;
    if (dest == NULL) {
        const char *base_start = strrchr(path, '/');
        base_start = base_start != NULL ? base_start + 1 : path;
        char *input_base = pi_strdup(base_start);
        size_t blen = strlen(input_base);
        if (blen > 6 && strcmp(input_base + blen - 6, ".jsonl") == 0) input_base[blen - 6] = '\0';
        dest = pi_asprintf("pi-session-%s.html", input_base);
        free(input_base);
    }
    if (pi_ca_session_export_html(session, dest, &error) != 0) {
        fprintf(stderr, "Error: %s\n", error != NULL ? error : "export failed");
        free(error);
        free(dest);
        pi_ca_session_free(session);
        free(path);
        free(agent_dir);
        free(cwd);
        return 1;
    }
    printf("Exported to: %s\n", dest);
    free(dest);
    pi_ca_session_free(session);
    free(path);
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
#ifdef _WIN32
    /* Keep protocol streams (JSON/RPC/MCP/stdio) byte-exact: no CRLF translation. */
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#endif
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
        printf("%s\n", PI_VERSION);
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
    options.interactive = !rpc_mode && !json_mode && !print_mode;
    if (options.mode == NULL && options.print) options.mode = pi_strdup("text");
    pi_ca_runtime_t runtime;
    if (pi_ca_runtime_init(&runtime, &options, &error) != 0) {
        if (runtime.session_aborted) {
            free(error);
            pi_ca_runtime_free(&runtime);
            pi_ca_cli_options_free(&options);
            return 0;
        }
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
