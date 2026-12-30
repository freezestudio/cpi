/**
 * @file cli/main.c
 * @brief Command-line entry point and direct built-in tool invocation
 */

#define _GNU_SOURCE

#include "pith/pith.h"
#include "pith/base/json.h"

#include <ctype.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>

#define BUILTIN_TOOL_COUNT 7U

enum {
    OPT_NO_BUILTIN_TOOLS = 1000,
    OPT_NO_TOOLS,
    OPT_AGENT_DIR,
    OPT_CWD,
    OPT_CONTINUE,
    OPT_RESUME,
    OPT_NAME,
    OPT_SESSION,
    OPT_SESSION_ID,
    OPT_FORK,
    OPT_SESSION_DIR,
    OPT_NO_SESSION,
    OPT_MODE,
    OPT_SYSTEM_PROMPT,
    OPT_APPEND_SYSTEM_PROMPT,
    OPT_API_KEY,
    OPT_NO_CONTEXT_FILES,
    OPT_NO_MCP,
    OPT_APPROVE,
    OPT_NO_APPROVE,
    OPT_OFFLINE
};

static struct option long_options[] = {
    {"help", no_argument, NULL, 'h'},
    {"version", no_argument, NULL, 'V'},
    {"print", no_argument, NULL, 'p'},
    {"model", required_argument, NULL, 'm'},
    {"provider", required_argument, NULL, 'P'},
    {"agent-dir", required_argument, NULL, OPT_AGENT_DIR},
    {"cwd", required_argument, NULL, OPT_CWD},
    {"tools", required_argument, NULL, 't'},
    {"exclude-tools", required_argument, NULL, 'e'},
    {"no-tools", no_argument, NULL, OPT_NO_TOOLS},
    {"no-builtin-tools", no_argument, NULL, OPT_NO_BUILTIN_TOOLS},
    {"print-json", no_argument, NULL, 'j'},
    {"debug", no_argument, NULL, 'd'},
    {"config", required_argument, NULL, 'C'},
    {"config-file", required_argument, NULL, 'F'},
    {"continue", no_argument, NULL, OPT_CONTINUE},
    {"resume", no_argument, NULL, OPT_RESUME},
    {"name", required_argument, NULL, OPT_NAME},
    {"session", required_argument, NULL, OPT_SESSION},
    {"session-id", required_argument, NULL, OPT_SESSION_ID},
    {"fork", required_argument, NULL, OPT_FORK},
    {"session-dir", required_argument, NULL, OPT_SESSION_DIR},
    {"no-session", no_argument, NULL, OPT_NO_SESSION},
    {"mode", required_argument, NULL, OPT_MODE},
    {"system-prompt", required_argument, NULL, OPT_SYSTEM_PROMPT},
    {"append-system-prompt", required_argument, NULL, OPT_APPEND_SYSTEM_PROMPT},
    {"api-key", required_argument, NULL, OPT_API_KEY},
    {"no-context-files", no_argument, NULL, OPT_NO_CONTEXT_FILES},
    {"no-mcp", no_argument, NULL, OPT_NO_MCP},
    {"approve", no_argument, NULL, OPT_APPROVE},
    {"no-approve", no_argument, NULL, OPT_NO_APPROVE},
    {"offline", no_argument, NULL, OPT_OFFLINE},
    {0, 0, NULL, 0}
};

typedef struct {
    bool enabled[BUILTIN_TOOL_COUNT];
} tool_selection_t;

static void print_help(void) {
    printf("Usage: pith [options] [prompt]\n"
           "       pith [options] tool NAME [JSON_ARGS]\n\n");
    printf("Options:\n");
    printf("  -h, --help              Show this help message\n");
    printf("  -V, --version           Show version information\n");
    printf("  -p, --print            Print the agent response and exit\n");
    printf("  -m, --model NAME        Set model in the configuration\n");
    printf("  -P, --provider NAME     Set provider in the configuration\n");
    printf("      --agent-dir DIR     Set agent directory in the configuration\n");
    printf("      --cwd DIR           Set working directory for this invocation\n");
    printf("  -c, --continue          Continue the most recent session\n");
    printf("      --resume            Resume newest session (picker unavailable)\n");
    printf("  -n NAME, --name NAME    Set the session name\n");
    printf("      --session PATH|ID   Load a session JSONL file or session id\n");
    printf("      --session-id ID     Create or load a session with this id\n");
    printf("      --fork SOURCE       Fork an existing session\n");
    printf("      --session-dir DIR   Store session JSONL files in DIR\n");
    printf("      --no-session        Do not persist a session\n");
    printf("      --mode MODE         Select text or json output (rpc is unavailable)\n");
    printf("  -t, --tools LIST        Enable specific tools (comma-separated)\n");
    printf("  -e LIST, -xt LIST, --exclude-tools LIST\n");
    printf("                           Exclude specific tools/patterns\n");
    printf("  -nt, --no-tools         Disable all built-in tools\n");
    printf("  -nbt, --no-builtin-tools  Disable built-in tools (MCP is unaffected)\n");
    printf("  -j, --print-json        Output JSON (properly escaped)\n");
    printf("  -d, --debug             Enable debug logging\n");
    printf("  -C, --config PATH       Use specified config file\n");
    printf("  -F, --config-file PATH  Load config from file (alias)\n");
    printf("\n");
    printf("Direct tool examples:\n");
    printf("  pith tool read '{\"path\":\"README.md\"}'\n");
    printf("  pith tool bash '{\"command\":\"printf hello\"}'\n");
    printf("  pith --cwd /tmp tool ls '{}'\n");
    printf("\n");
    printf("Provider-backed agent execution (positional prompt):\n");
    printf("  export OPENAI_API_KEY=... && pith --provider openai --model gpt-4o \"hello\"\n");
    printf("  Custom endpoint: PITH_BASE_URL=http://127.0.0.1:8080/v1 "
           "pith --provider myapi --model mymodel \"hello\"\n");
    printf("API keys: OPENAI_API_KEY, ANTHROPIC_API_KEY, PITH_API_KEY.\n");
    printf("The interactive TUI is not implemented by this C core.\n");
}

static void print_version(void) {
    int major, minor, patch;
    pith_version(&major, &minor, &patch);
    printf("pith-c version %d.%d.%d\n", major, minor, patch);
}

static int json_set(pi_json *object, const char *key, pi_json *value) {
    if (value == NULL) {
        return 0;
    }
    if (!pi_json_object_set(object, key, value)) {
        pi_json_free(value);
        return 0;
    }
    return 1;
}

static int print_json_object(pi_json *object) {
    char *error = NULL;
    char *json = pi_json_dump(object, -1, &error);
    pi_json_free(object);
    if (json == NULL) {
        fprintf(stderr, "JSON serialization failed: %s\n",
                error != NULL ? error : "out of memory");
        free(error);
        return 1;
    }
    free(error);
    printf("%s\n", json);
    free(json);
    return 0;
}

static int run_print(const char *text, int print_json) {
    if (!print_json) {
        printf("%s\n", text);
        return 0;
    }
    pi_json *object = pi_json_new_object();
    if (object == NULL ||
        !json_set(object, "text", pi_json_new_string(text, strlen(text)))) {
        pi_json_free(object);
        fprintf(stderr, "Could not create JSON output\n");
        return 1;
    }
    return print_json_object(object);
}

static int tool_index(const char *name) {
    static const char *names[BUILTIN_TOOL_COUNT] = {
        "read", "write", "edit", "bash", "grep", "find", "ls"
    };
    for (size_t i = 0; i < BUILTIN_TOOL_COUNT; ++i) {
        if (strcmp(names[i], name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

/* Tool allow/exclude patterns use '*' for any characters, including multiple
 * '*' characters. Signed --tools entries are exact names and reject '*'. */
static int tool_pattern_match(const char *pattern, const char *name) {
    const char *p = pattern;
    const char *n = name;
    const char *star = NULL;
    const char *retry = NULL;
    while (*n != '\0') {
        if (*p == '*') {
            star = p++;
            retry = n;
        } else if (*p == *n) {
            ++p;
            ++n;
        } else if (star != NULL) {
            p = star + 1;
            n = ++retry;
        } else {
            return 0;
        }
    }
    while (*p == '*') {
        ++p;
    }
    return *p == '\0';
}

static char *trim_tool_token(char *token) {
    while (*token != '\0' && isspace((unsigned char)*token)) {
        ++token;
    }
    char *end = token + strlen(token);
    while (end > token && isspace((unsigned char)end[-1])) {
        --end;
    }
    *end = '\0';
    return token;
}

static int selection_apply(tool_selection_t *selection, const char *list,
                           int replace, int exclude) {
    if (list == NULL) {
        return 0;
    }
    char *copy = (char *)malloc(strlen(list) + 1U);
    if (copy == NULL) {
        return -1;
    }
    strcpy(copy, list);

    int has_plain = 0;
    int has_signed = 0;
    int has_entries = 0;
    for (char *token = strtok(copy, ","); token != NULL; token = strtok(NULL, ",")) {
        token = trim_tool_token(token);
        if (*token == '\0') {
            continue;
        }
        has_entries = 1;
        if (*token == '+' || *token == '-') {
            has_signed = 1;
        } else {
            has_plain = 1;
        }
    }
    if (replace && has_plain && has_signed) {
        free(copy);
        return -1;
    }
    if (replace && (!has_entries || has_plain)) {
        memset(selection->enabled, 0, sizeof(selection->enabled));
    }

    /* strtok state was consumed by the first pass; make a fresh copy. */
    strcpy(copy, list);
    for (char *token = strtok(copy, ","); token != NULL; token = strtok(NULL, ",")) {
        token = trim_tool_token(token);
        if (*token == '\0') {
            continue;
        }
        int enable = !exclude;
        const char *pattern = token;
        if (*pattern == '+' || *pattern == '-') {
            enable = *pattern == '+';
            pattern++;
        }
        if (exclude && (*token == '+' || *token == '-')) {
            /* Exclude lists use names/patterns, not signed operations. */
            free(copy);
            return -1;
        }
        if (replace && (has_signed || !has_plain)) {
            /* Signed entries modify the default selection; wildcards are not
             * accepted for signed entries, matching the CLI contract. */
            if (strchr(pattern, '*') != NULL) {
                free(copy);
                return -1;
            }
            int index = tool_index(pattern);
            if (index >= 0) {
                /* Unknown extension/custom names are harmless in this
                 * built-in-only core, just as they are upstream. */
                selection->enabled[index] = enable;
            }
        } else {
            for (size_t i = 0; i < BUILTIN_TOOL_COUNT; ++i) {
                static const char *names[BUILTIN_TOOL_COUNT] = {
                    "read", "write", "edit", "bash", "grep", "find", "ls"
                };
                if (tool_pattern_match(pattern, names[i])) {
                    selection->enabled[i] = enable;
                }
            }
        }
    }
    free(copy);
    return 0;
}

/* Apply the settings-file defaultTools array. Plain names replace the
 * built-in defaults; signed entries modify that selection. Unlike the CLI
 * list, settings files may mix plain and signed entries. */
static int selection_apply_config(tool_selection_t *selection,
                                  const pith_config_t *config) {
    char json[65536];
    if (pith_config_get(config, "defaultTools", json, sizeof(json)) != PITH_OK ||
        json[0] == '\0') {
        return 0;
    }
    char *error = NULL;
    pi_json *root = pi_json_parse(json, strlen(json), &error);
    free(error);
    if (root == NULL) {
        return -1;
    }
    /* As upstream, a non-array defaultTools value resolves to an empty
     * selection; non-string array entries are ignored. */
    if (root->type != PI_JSON_ARRAY || root->u.array.count == 0U) {
        memset(selection->enabled, 0, sizeof(selection->enabled));
        pi_json_free(root);
        return 0;
    }

    int has_plain = 0;
    for (size_t i = 0U; i < root->u.array.count; ++i) {
        pi_json *entry = root->u.array.items[i];
        if (entry->type != PI_JSON_STRING) {
            continue;
        }
        const char *text = entry->u.string.ptr;
        if (text[0] != '+' && text[0] != '-') {
            has_plain = 1;
        }
    }
    if (has_plain) {
        memset(selection->enabled, 0, sizeof(selection->enabled));
        for (size_t i = 0U; i < root->u.array.count; ++i) {
            pi_json *entry = root->u.array.items[i];
            if (entry->type != PI_JSON_STRING) {
                continue;
            }
            const char *text = entry->u.string.ptr;
            if (text[0] == '+' || text[0] == '-') {
                continue;
            }
            /* defaultTools contains exact names, unlike CLI --tools patterns. */
            int tool = tool_index(text);
            if (tool >= 0) {
                selection->enabled[tool] = true;
            }
        }
    }
    for (size_t i = 0U; i < root->u.array.count; ++i) {
        pi_json *entry = root->u.array.items[i];
        if (entry->type != PI_JSON_STRING) {
            continue;
        }
        const char *text = entry->u.string.ptr;
        if (text[0] != '+' && text[0] != '-') {
            continue;
        }
        int enable = text[0] == '+';
        const char *name = text + 1;
        int index = tool_index(name);
        if (index >= 0) {
            selection->enabled[index] = enable != 0;
        }
        /* Unknown extension/MCP names, including wildcard-looking exact
         * names, are ignored by this built-in-only core. */
    }
    pi_json_free(root);
    return 0;
}

static char *join_arguments(int argc, char *argv[], int start) {
    if (start >= argc) {
        return NULL;
    }
    size_t length = 0U;
    for (int i = start; i < argc; ++i) {
        size_t part = strlen(argv[i]);
        if (part > SIZE_MAX - length - 1U) {
            return NULL;
        }
        length += part + (i > start ? 1U : 0U);
    }
    char *joined = (char *)malloc(length + 1U);
    if (joined == NULL) {
        return NULL;
    }
    joined[0] = '\0';
    for (int i = start; i < argc; ++i) {
        if (i > start) {
            strcat(joined, " ");
        }
        strcat(joined, argv[i]);
    }
    return joined;
}

static int run_tool_command(int argc, char *argv[], int start,
                            const tool_selection_t *selection, int print_json) {
    if (start + 1 >= argc) {
        fprintf(stderr, "Usage: pith tool NAME [JSON_ARGS]\n");
        return 1;
    }
    const char *name = argv[start + 1];
    int index = tool_index(name);
    if (index < 0) {
        fprintf(stderr, "Unknown built-in tool: %s\n", name);
        return 1;
    }
    if (!selection->enabled[index]) {
        fprintf(stderr, "Tool is disabled: %s\n", name);
        return 1;
    }
    char *args = join_arguments(argc, argv, start + 2);
    if (args == NULL) {
        args = (char *)malloc(3U);
        if (args != NULL) {
            strcpy(args, "{}");
        }
    }
    if (args == NULL) {
        fprintf(stderr, "Out of memory\n");
        return 1;
    }

    pith_tool_result_t *result = pith_tool_execute_by_name(name, args);
    free(args);
    if (result == NULL) {
        fprintf(stderr, "Tool execution failed\n");
        return 1;
    }
    pith_tool_result_status_t status = pith_tool_result_get_status(result);
    const char *output = pith_tool_result_get_output(result);
    const char *error = pith_tool_result_get_error(result);
    int exit_code = status == PITH_TOOL_RESULT_SUCCESS ? 0 :
                    (status == PITH_TOOL_RESULT_TIMEOUT ? 2 : 1);

    if (print_json) {
        pi_json *object = pi_json_new_object();
        int ok = object != NULL &&
            json_set(object, "status", pi_json_new_int((long long)status)) &&
            json_set(object, "output", output != NULL ?
                pi_json_new_string(output, strlen(output)) : pi_json_new_null()) &&
            json_set(object, "error", error != NULL ?
                pi_json_new_string(error, strlen(error)) : pi_json_new_null()) &&
            json_set(object, "duration_ms",
                pi_json_new_uint(pith_tool_result_get_duration(result)));
        if (!ok) {
            pi_json_free(object);
            pith_tool_result_free(result);
            fprintf(stderr, "Could not create JSON output\n");
            return 1;
        }
        int json_result = print_json_object(object);
        if (json_result != 0) {
            pith_tool_result_free(result);
            return json_result;
        }
    } else {
        if (output != NULL && *output != '\0') {
            printf("%s\n", output);
        }
        if (error != NULL && *error != '\0') {
            fprintf(stderr, "%s\n", error);
        }
    }
    pith_tool_result_free(result);
    return exit_code;
}

static char *cli_path_join(const char *left, const char *right) {
    if (left == NULL || right == NULL) {
        return NULL;
    }
    size_t left_len = strlen(left);
    size_t right_len = strlen(right);
    int separator = left_len > 0U && left[left_len - 1U] != '/' &&
                    left[left_len - 1U] != '\\';
    if (left_len > SIZE_MAX - right_len - (size_t)separator - 1U) {
        return NULL;
    }
    char *result = (char *)malloc(left_len + right_len + (size_t)separator + 1U);
    if (result == NULL) {
        return NULL;
    }
    memcpy(result, left, left_len);
    size_t offset = left_len;
    if (separator) {
        result[offset++] = '/';
    }
    memcpy(result + offset, right, right_len + 1U);
    return result;
}

/* Lexically normalize an absolute POSIX path without requiring the target to
 * exist. This matches path.resolve() for dot segments and repeated separators;
 * it deliberately does not resolve symlinks. */
static char *cli_path_normalize(const char *path) {
    if (path == NULL) {
        return NULL;
    }
#ifdef _WIN32
    char *copy = (char *)malloc(strlen(path) + 1U);
    if (copy != NULL) {
        strcpy(copy, path);
    }
    return copy;
#else
    size_t len = strlen(path);
    if (len > (SIZE_MAX / sizeof(char *)) - 1U) {
        return NULL;
    }
    char *work = (char *)malloc(len + 1U);
    char **parts = (char **)malloc((len + 1U) * sizeof(*parts));
    char *result = (char *)malloc(len + 2U);
    if (work == NULL || parts == NULL || result == NULL) {
        free(work);
        free(parts);
        free(result);
        return NULL;
    }
    strcpy(work, path);
    int absolute = path[0] == '/';
    size_t part_count = 0U;
    char *cursor = work;
    while (*cursor != '\0') {
        while (*cursor == '/') {
            ++cursor;
        }
        if (*cursor == '\0') {
            break;
        }
        char *part = cursor;
        while (*cursor != '\0' && *cursor != '/') {
            ++cursor;
        }
        if (*cursor == '/') {
            *cursor++ = '\0';
        }
        if (strcmp(part, ".") == 0) {
            continue;
        }
        if (strcmp(part, "..") == 0) {
            if (part_count > 0U) {
                --part_count;
            } else if (!absolute) {
                parts[part_count++] = part;
            }
            continue;
        }
        parts[part_count++] = part;
    }
    size_t output = 0U;
    if (absolute) {
        result[output++] = '/';
    }
    for (size_t i = 0U; i < part_count; ++i) {
        size_t part_len = strlen(parts[i]);
        if (output > 0U && result[output - 1U] != '/') {
            result[output++] = '/';
        }
        memcpy(result + output, parts[i], part_len);
        output += part_len;
    }
    if (output == 0U) {
        result[output++] = absolute ? '/' : '.';
    }
    result[output] = '\0';
    free(work);
    free(parts);
    return result;
#endif
}

static char *cli_path_expand_tilde(const char *path) {
    if (path == NULL) {
        return NULL;
    }
    int bare = strcmp(path, "~") == 0;
    int prefixed = path[0] == '~' &&
                   (path[1] == '/' ||
#ifdef _WIN32
                    path[1] == '\\'
#else
                    0
#endif
                   );
    if (!bare && !prefixed) {
        char *copy = (char *)malloc(strlen(path) + 1U);
        if (copy != NULL) {
            strcpy(copy, path);
        }
        return copy;
    }
    char home[4096];
    if (pith_get_home_dir(home, sizeof(home)) != PITH_OK) {
        return NULL;
    }
    return bare ? cli_path_join(home, "") : cli_path_join(home, path + 2);
}

static char *cli_path_absolute(const char *path) {
    if (path == NULL) {
        return NULL;
    }
    char absolute[4096];
    if (pith_path_make_absolute(path, absolute, sizeof(absolute)) != PITH_OK) {
        return NULL;
    }
    return cli_path_normalize(absolute);
}

/* Path arguments are resolved before --cwd or a restored session changes the
 * process working directory. This keeps relative --agent-dir/--session-dir
 * values anchored to the directory from which pith was invoked. */
static char *cli_path_absolute_at(const char *path, const char *base) {
    if (path == NULL || base == NULL) {
        return NULL;
    }
    char *expanded = cli_path_expand_tilde(path);
    if (expanded == NULL) {
        return NULL;
    }
    if (pith_path_is_absolute(expanded)) {
        char *absolute = cli_path_absolute(expanded);
        free(expanded);
        return absolute;
    }
    char *joined = cli_path_join(base, expanded);
    free(expanded);
    if (joined == NULL) {
        return NULL;
    }
    char *absolute = cli_path_absolute(joined);
    free(joined);
    return absolute;
}

static int cli_make_dirs(const char *path) {
    char *copy = (char *)malloc(strlen(path) + 1U);
    if (copy == NULL) {
        return -1;
    }
    strcpy(copy, path);
    for (char *p = copy + 1; *p != '\0'; ++p) {
        if (*p != '/' && *p != '\\') {
            continue;
        }
        char separator = *p;
        *p = '\0';
        if (copy[0] != '\0' && !pith_dir_exists(copy) &&
            pith_dir_create(copy) != PITH_OK) {
            free(copy);
            return -1;
        }
        *p = separator;
    }
    int ret = pith_dir_exists(copy) ? 0 :
              (pith_dir_create(copy) == PITH_OK ? 0 : -1);
    free(copy);
    return ret;
}

static char *cli_default_agent_dir(const char *invocation_cwd) {
    const char *configured = getenv("PI_CODING_AGENT_DIR");
    if (configured != NULL && configured[0] != '\0') {
        return cli_path_absolute_at(configured, invocation_cwd);
    }
    char home[4096];
    if (pith_get_home_dir(home, sizeof(home)) != PITH_OK) {
        return NULL;
    }
    return cli_path_join(home, ".pi/agent");
}

static char *cli_default_session_dir(const char *agent_dir, const char *cwd) {
    char *sessions = cli_path_join(agent_dir, "sessions");
    if (sessions == NULL) {
        return NULL;
    }
    const char *relative_cwd = cwd != NULL ? cwd : "";
    if (relative_cwd[0] == '/' || relative_cwd[0] == '\\') {
        ++relative_cwd;
    }
    size_t len = strlen(relative_cwd);
    /* Pi uses --<path with separators/colons replaced by hyphens>--. */
    char *safe = (char *)malloc(len + 5U);
    if (safe == NULL) {
        free(sessions);
        return NULL;
    }
    safe[0] = '-';
    safe[1] = '-';
    for (size_t i = 0U; i < len; ++i) {
        char c = relative_cwd[i];
        safe[i + 2U] = (c == '/' || c == '\\' || c == ':') ? '-' : c;
    }
    safe[len + 2U] = '-';
    safe[len + 3U] = '-';
    safe[len + 4U] = '\0';
    char *result = cli_path_join(sessions, safe);
    free(safe);
    free(sessions);
    return result;
}

static void cli_free_prompt(char *prompt, char *stdin_prompt) {
    if (prompt == stdin_prompt) {
        free(prompt);
        return;
    }
    free(prompt);
    free(stdin_prompt);
}

static int cli_ascii_alnum(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9');
}

static int cli_valid_session_id(const char *id) {
    if (id == NULL || id[0] == '\0') {
        return 0;
    }
    size_t len = strlen(id);
    if (!cli_ascii_alnum(id[0]) || !cli_ascii_alnum(id[len - 1U])) {
        return 0;
    }
    for (size_t i = 0U; i < len; ++i) {
        char c = id[i];
        if (!cli_ascii_alnum(c) && c != '-' && c != '_' && c != '.') {
            return 0;
        }
    }
    return 1;
}

#define CLI_HEADER_READ_SIZE 4096U
#define CLI_HEADER_SCAN_LIMIT (1024U * 1024U)

static char *cli_read_file(const char *path);

static pi_json *cli_parse_session_line(const char *line, size_t length) {
    int blank = 1;
    for (size_t i = 0U; i < length; ++i) {
        if (!isspace((unsigned char)line[i])) {
            blank = 0;
            break;
        }
    }
    if (blank) {
        return NULL;
    }
    char *error = NULL;
    pi_json *entry = pi_json_parse(line, length, &error);
    free(error);
    return entry;
}

static int cli_header_is_valid(const pi_json *entry) {
    if (entry == NULL || entry->type != PI_JSON_OBJECT) {
        return 0;
    }
    const char *type = NULL;
    size_t type_len = 0U;
    const char *id = NULL;
    size_t id_len = 0U;
    return pi_json_get_string(entry, "type", &type, &type_len) &&
           type_len == 7U && memcmp(type, "session", 7U) == 0 &&
           pi_json_get_string(entry, "id", &id, &id_len);
}

/* JSON.parse() produces JavaScript values, and Pi's header/load scanners skip
 * falsy values (null, false, zero, and the empty string) as well as malformed
 * lines. Arrays and objects remain authoritative parsed entries even though
 * they are not session headers. */
static int cli_json_is_falsy(const pi_json *entry) {
    if (entry == NULL) {
        return 1;
    }
    switch (entry->type) {
        case PI_JSON_NULL:
            return 1;
        case PI_JSON_BOOL:
            return !entry->u.boolean;
        case PI_JSON_INT:
            return entry->u.integer == 0;
        case PI_JSON_UINT:
            return entry->u.uinteger == 0;
        case PI_JSON_FLOAT:
            return entry->u.real == 0.0;
        case PI_JSON_STRING:
            return entry->u.string.len == 0U;
        default:
            return 0;
    }
}

/* Return nonzero when a physical line contains a truthy parsed JSON value.
 * The value is either retained as the header or released as a non-header. */
static int cli_header_candidate(const char *line, size_t length,
                                pi_json **header) {
    pi_json *entry = cli_parse_session_line(line, length);
    if (entry == NULL || cli_json_is_falsy(entry)) {
        pi_json_free(entry);
        return 0;
    }
    if (cli_header_is_valid(entry)) {
        *header = entry;
    } else {
        pi_json_free(entry);
    }
    return 1;
}

/* Read the first parsed entry without loading the transcript. Pi skips blank,
 * malformed, and falsy physical lines, stops at a parsed non-header entry, and
 * bounds discovery to 1 MiB. A final header without a newline is allowed when
 * it ends exactly at that limit. */
static pi_json *cli_read_session_header(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return NULL;
    }
    char *line = (char *)malloc(CLI_HEADER_SCAN_LIMIT + 1U);
    if (line == NULL) {
        fclose(fp);
        return NULL;
    }
    char buffer[CLI_HEADER_READ_SIZE];
    size_t scanned = 0U;
    size_t line_length = 0U;
    int finished = 0;
    pi_json *header = NULL;

    while (scanned < CLI_HEADER_SCAN_LIMIT && !finished) {
        size_t wanted = CLI_HEADER_SCAN_LIMIT - scanned;
        if (wanted > sizeof(buffer)) {
            wanted = sizeof(buffer);
        }
        size_t got = fread(buffer, 1U, wanted, fp);
        if (got == 0U) {
            break;
        }
        scanned += got;
        size_t pos = 0U;
        while (pos < got && !finished) {
            const char *newline = (const char *)memchr(buffer + pos, '\n', got - pos);
            size_t end = newline != NULL ? (size_t)(newline - buffer) : got;
            size_t part = end - pos;
            memcpy(line + line_length, buffer + pos, part);
            line_length += part;
            if (newline != NULL) {
                /* A truthy parsed non-header is authoritative, not a line to
                 * skip; blank, malformed, and falsy lines continue scanning. */
                finished = cli_header_candidate(line, line_length, &header);
                line_length = 0U;
                pos = end + 1U;
            } else {
                pos = got;
            }
        }
        if (got < wanted) {
            if (!finished && !ferror(fp) && line_length > 0U) {
                (void)cli_header_candidate(line, line_length, &header);
            }
            finished = 1;
        }
    }

    if (!finished && scanned == CLI_HEADER_SCAN_LIMIT) {
        char probe;
        (void)fread(&probe, 1U, 1U, fp);
        /* Any additional byte means the bounded scan was exceeded. */
    }
    if (!finished && feof(fp) && line_length > 0U) {
        (void)cli_header_candidate(line, line_length, &header);
    }
    free(line);
    fclose(fp);
    return header;
}

static int cli_header_matches(const pi_json *header, const char *wanted_id,
                              int exact_id, const char *cwd) {
    if (!cli_header_is_valid(header)) {
        return 0;
    }
    if (wanted_id != NULL) {
        const char *id = NULL;
        size_t id_len = 0U;
        size_t wanted_len = strlen(wanted_id);
        if (!pi_json_get_string(header, "id", &id, &id_len) ||
            wanted_len == 0U || id_len < wanted_len ||
            (exact_id && id_len != wanted_len) ||
            memcmp(id, wanted_id, wanted_len) != 0) {
            return 0;
        }
    }
    if (cwd != NULL) {
        const char *session_cwd = NULL;
        size_t session_cwd_len = 0U;
        if (!pi_json_get_string(header, "cwd", &session_cwd, &session_cwd_len) ||
            session_cwd_len == 0U) {
            return 0;
        }
        char *copy = (char *)malloc(session_cwd_len + 1U);
        if (copy == NULL) {
            return 0;
        }
        memcpy(copy, session_cwd, session_cwd_len);
        copy[session_cwd_len] = '\0';
        char *resolved = cli_path_absolute_at(copy, cwd);
        int matches = resolved != NULL && strcmp(resolved, cwd) == 0;
        free(resolved);
        free(copy);
        if (!matches) {
            return 0;
        }
    }
    return 1;
}

/* Check the session header without loading the transcript. A custom session
 * directory can contain sessions from several working directories. */
static int cli_session_header_matches(const char *path, const char *wanted_id,
                                     int exact_id, const char *cwd) {
    pi_json *header = cli_read_session_header(path);
    int matches = cli_header_matches(header, wanted_id, exact_id, cwd);
    pi_json_free(header);
    return matches;
}

static int cli_parse_digits(const char *text, size_t length, size_t *pos,
                            int count, int *value) {
    if (*pos > length || (size_t)count > length - *pos) {
        return 0;
    }
    int parsed = 0;
    for (int i = 0; i < count; ++i) {
        unsigned char c = (unsigned char)text[*pos + (size_t)i];
        if (c < '0' || c > '9') {
            return 0;
        }
        parsed = parsed * 10 + (c - '0');
    }
    *pos += (size_t)count;
    *value = parsed;
    return 1;
}

static long long cli_days_from_civil(int year, int month, int day) {
    year -= month <= 2;
    int era = (year >= 0 ? year : year - 399) / 400;
    unsigned year_of_era = (unsigned)(year - era * 400);
    unsigned month_prime = (unsigned)(month + (month > 2 ? -3 : 9));
    unsigned day_of_year = (153U * month_prime + 2U) / 5U + (unsigned)day - 1U;
    unsigned day_of_era = year_of_era * 365U + year_of_era / 4U -
                          year_of_era / 100U + day_of_year;
    return (long long)era * 146097LL + (long long)day_of_era - 719468LL;
}

/* Parse the ISO timestamps written by Pi (and the usual ISO timezone forms).
 * JavaScript Date keeps millisecond precision; extra fractional digits are
 * ignored after the first three. */
static int cli_parse_iso_time(const char *text, size_t length, double *output) {
    size_t pos = 0U;
    int year, month, day, hour, minute, second;
    if (!cli_parse_digits(text, length, &pos, 4, &year) || pos >= length ||
        text[pos++] != '-' ||
        !cli_parse_digits(text, length, &pos, 2, &month) || pos >= length ||
        text[pos++] != '-' ||
        !cli_parse_digits(text, length, &pos, 2, &day) || pos >= length ||
        (text[pos] != 'T' && text[pos] != 't' && text[pos] != ' ') ) {
        return 0;
    }
    ++pos;
    if (!cli_parse_digits(text, length, &pos, 2, &hour) || pos >= length ||
        text[pos++] != ':' ||
        !cli_parse_digits(text, length, &pos, 2, &minute) || pos >= length ||
        text[pos++] != ':' ||
        !cli_parse_digits(text, length, &pos, 2, &second)) {
        return 0;
    }
    if (month < 1 || month > 12 || day < 1 || hour < 0 || hour > 23 ||
        minute < 0 || minute > 59 || second < 0 || second > 59) {
        return 0;
    }
    static const int month_days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int max_day = month_days[month - 1];
    if (month == 2 && (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0))) {
        max_day = 29;
    }
    if (day > max_day) {
        return 0;
    }

    int fraction_ms = 0;
    int fraction_digits = 0;
    if (pos < length && text[pos] == '.') {
        ++pos;
        while (pos < length && text[pos] >= '0' && text[pos] <= '9') {
            if (fraction_digits < 3) {
                fraction_ms = fraction_ms * 10 + (text[pos] - '0');
            }
            ++fraction_digits;
            ++pos;
        }
        if (fraction_digits == 0) {
            return 0;
        }
        while (fraction_digits < 3) {
            fraction_ms *= 10;
            ++fraction_digits;
        }
    }

    int offset_seconds = 0;
    if (pos < length && (text[pos] == 'Z' || text[pos] == 'z')) {
        ++pos;
    } else if (pos < length && (text[pos] == '+' || text[pos] == '-')) {
        int sign = text[pos] == '-' ? -1 : 1;
        ++pos;
        int offset_hour, offset_minute;
        if (!cli_parse_digits(text, length, &pos, 2, &offset_hour)) {
            return 0;
        }
        if (pos < length && text[pos] == ':') {
            ++pos;
        }
        if (!cli_parse_digits(text, length, &pos, 2, &offset_minute) ||
            offset_hour > 23 || offset_minute > 59) {
            return 0;
        }
        offset_seconds = sign * (offset_hour * 3600 + offset_minute * 60);
    }
    if (pos != length) {
        return 0;
    }
    long long seconds = cli_days_from_civil(year, month, day) * 86400LL +
                        hour * 3600LL + minute * 60LL + second - offset_seconds;
    *output = (double)seconds * 1000.0 + (double)fraction_ms;
    return 1;
}

static int cli_json_number(const pi_json *object, const char *key, double *output) {
    pi_json *value = pi_json_object_get(object, key);
    if (value == NULL) {
        return 0;
    }
    if (value->type == PI_JSON_INT) {
        *output = (double)value->u.integer;
        return 1;
    }
    if (value->type == PI_JSON_UINT) {
        *output = (double)value->u.uinteger;
        return 1;
    }
    if (value->type == PI_JSON_FLOAT) {
        *output = value->u.real;
        return 1;
    }
    return 0;
}

static int cli_message_activity(const pi_json *entry, double *output) {
    pi_json *message = pi_json_object_get(entry, "message");
    if (message == NULL || message->type != PI_JSON_OBJECT ||
        !pi_json_has(message, "content")) {
        return 0;
    }
    const char *role = NULL;
    size_t role_len = 0U;
    if (!pi_json_get_string(message, "role", &role, &role_len) ||
        !((role_len == 4U && memcmp(role, "user", 4U) == 0) ||
          (role_len == 9U && memcmp(role, "assistant", 9U) == 0))) {
        return 0;
    }
    if (cli_json_number(message, "timestamp", output)) {
        return 1;
    }
    const char *timestamp = NULL;
    size_t timestamp_len = 0U;
    return pi_json_get_string(entry, "timestamp", &timestamp, &timestamp_len) &&
           cli_parse_iso_time(timestamp, timestamp_len, output);
}

static double cli_stat_mtime_ms(const struct stat *file_stat) {
#if defined(__linux__)
    return (double)file_stat->st_mtim.tv_sec * 1000.0 +
           (double)file_stat->st_mtim.tv_nsec / 1000000.0;
#elif defined(__APPLE__)
    return (double)file_stat->st_mtimespec.tv_sec * 1000.0 +
           (double)file_stat->st_mtimespec.tv_nsec / 1000000.0;
#else
    return (double)file_stat->st_mtime * 1000.0;
#endif
}

/* Full metadata listing is used only for prefix/global lookup. The modified
 * time is the latest user/assistant message activity, then the header time,
 * then the file mtime, matching Pi's session-list ordering. */
static int cli_session_info(const char *path, const struct stat *file_stat,
                            const char *wanted_id, int exact_id, const char *cwd,
                            double *modified) {
    char *content = cli_read_file(path);
    if (content == NULL) {
        return 0;
    }
    pi_json *header = NULL;
    double header_time = 0.0;
    int have_header_time = 0;
    double last_activity = 0.0;
    char *cursor = content;
    while (*cursor != '\0') {
        char *line_end = strchr(cursor, '\n');
        size_t line_length = line_end != NULL ? (size_t)(line_end - cursor) : strlen(cursor);
        pi_json *entry = cli_parse_session_line(cursor, line_length);
        if (entry == NULL || cli_json_is_falsy(entry)) {
            pi_json_free(entry);
        } else if (header == NULL) {
            if (cli_header_is_valid(entry)) {
                header = entry;
                entry = NULL; /* The header is retained until the end. */
                const char *timestamp = NULL;
                size_t timestamp_len = 0U;
                have_header_time = pi_json_get_string(header, "timestamp",
                                                      &timestamp, &timestamp_len) &&
                                   cli_parse_iso_time(timestamp, timestamp_len, &header_time);
            } else {
                pi_json_free(entry);
                break;
            }
        } else {
            const char *type = NULL;
            size_t type_len = 0U;
            double activity = 0.0;
            if (pi_json_get_string(entry, "type", &type, &type_len) &&
                type_len == 7U && memcmp(type, "message", 7U) == 0 &&
                cli_message_activity(entry, &activity) && activity > last_activity) {
                last_activity = activity;
            }
            pi_json_free(entry);
        }
        if (line_end == NULL) {
            break;
        }
        cursor = line_end + 1;
    }
    int matches = cli_header_matches(header, wanted_id, exact_id, cwd);
    if (matches) {
        *modified = last_activity > 0.0 ? last_activity :
                    (have_header_time ? header_time : cli_stat_mtime_ms(file_stat));
    }
    pi_json_free(header);
    free(content);
    return matches;
}

static int cli_compare_mtime(const struct stat *left, const struct stat *right) {
#if defined(__linux__)
    if (left->st_mtim.tv_sec != right->st_mtim.tv_sec) {
        return left->st_mtim.tv_sec > right->st_mtim.tv_sec ? 1 : -1;
    }
    if (left->st_mtim.tv_nsec != right->st_mtim.tv_nsec) {
        return left->st_mtim.tv_nsec > right->st_mtim.tv_nsec ? 1 : -1;
    }
#elif defined(__APPLE__)
    if (left->st_mtimespec.tv_sec != right->st_mtimespec.tv_sec) {
        return left->st_mtimespec.tv_sec > right->st_mtimespec.tv_sec ? 1 : -1;
    }
    if (left->st_mtimespec.tv_nsec != right->st_mtimespec.tv_nsec) {
        return left->st_mtimespec.tv_nsec > right->st_mtimespec.tv_nsec ? 1 : -1;
    }
#else
    if (left->st_mtime != right->st_mtime) {
        return left->st_mtime > right->st_mtime ? 1 : -1;
    }
#endif
    return 0;
}

typedef enum {
    CLI_FIND_FIRST,
    CLI_FIND_MTIME,
    CLI_FIND_ACTIVITY,
    CLI_FIND_ACTIVITY_GLOBAL
} cli_find_order_t;

/* Find a matching JSONL session. Exact local IDs use header-only discovery;
 * continuation uses file mtime, while prefix/global listing uses session
 * activity (with file mtime as the final fallback). */
static char *cli_find_session_in_dirs(char *const *directories,
                                      size_t directory_count, const char *wanted_id,
                                      const char *cwd, int exact_id,
                                      cli_find_order_t order) {
    char *best_path = NULL;
    struct stat best_stat = {0};
    double best_modified = 0.0;
    int have_best = 0;
    for (size_t d = 0U; d < directory_count; ++d) {
        DIR *dir = opendir(directories[d]);
        if (dir == NULL) {
            continue;
        }
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            const char *name = entry->d_name;
            size_t len = strlen(name);
            if (len < 6U || strcmp(name + len - 6U, ".jsonl") != 0) {
                continue;
            }
            char *candidate = cli_path_join(directories[d], name);
            struct stat candidate_stat;
            double candidate_modified = 0.0;
            int matches = 0;
            if (candidate != NULL && stat(candidate, &candidate_stat) == 0) {
                if (order == CLI_FIND_ACTIVITY || order == CLI_FIND_ACTIVITY_GLOBAL) {
                    matches = cli_session_info(candidate, &candidate_stat, wanted_id,
                                               exact_id, cwd, &candidate_modified);
                } else {
                    matches = cli_session_header_matches(candidate, wanted_id,
                                                       exact_id, cwd);
                }
            }
            if (!matches) {
                free(candidate);
                continue;
            }
            int replace = !have_best;
            const char *best_name = NULL;
            if (have_best) {
                best_name = strrchr(best_path, '/');
                best_name = best_name != NULL ? best_name + 1 : best_path;
                if (order != CLI_FIND_FIRST) {
                    if (order == CLI_FIND_MTIME) {
                        int comparison = cli_compare_mtime(&candidate_stat, &best_stat);
                        /* Array.prototype.sort is stable in Pi. Equal mtimes
                         * therefore retain readdir order, not filename order. */
                        replace = comparison > 0;
                    } else if (candidate_modified > best_modified) {
                        replace = 1;
                    } else if (candidate_modified == best_modified) {
                        /* listSessionsFromDir() pre-sorts filenames in
                         * descending order, and the final modified-time sort is
                         * stable. Thus equal activity times retain that filename
                         * order. listAll() instead pre-sorts by file mtime and
                         * then basename, which is the global tie-break below. */
                        if (order == CLI_FIND_ACTIVITY) {
                            replace = strcmp(name, best_name) > 0;
                        } else {
                            int comparison = cli_compare_mtime(&candidate_stat, &best_stat);
                            replace = comparison > 0 ||
                                      (comparison == 0 && strcmp(name, best_name) > 0);
                        }
                    }
                }
            }
            if (replace) {
                free(best_path);
                best_path = candidate;
                candidate = NULL;
                best_stat = candidate_stat;
                best_modified = candidate_modified;
                have_best = 1;
            }
            free(candidate);
        }
        closedir(dir);
    }
    if (best_path == NULL) {
        return NULL;
    }
    /* A restored session may change cwd before it is saved. Keep its path
     * anchored to the directory where the path was resolved. */
    char *absolute = cli_path_absolute(best_path);
    free(best_path);
    return absolute;
}

static char *cli_find_session(const char *directory, const char *wanted_id,
                              const char *cwd, int exact_id,
                              cli_find_order_t order) {
    char *directories[1] = {(char *)directory};
    return cli_find_session_in_dirs(directories, 1U, wanted_id, cwd, exact_id, order);
}

/* Pi's global default-storage lookup scans immediate project directories and
 * symlinks below <agent-dir>/sessions. Any supplied session directory, including
 * one equal to the default path, is searched directly without a global scan. */
static char **cli_global_session_dirs(const char *agent_dir,
                                      int custom_session_dir,
                                      const char *local_directory,
                                      size_t *directory_count) {
    *directory_count = 0U;
    char **directories = NULL;
    size_t capacity = 0U;
    if (custom_session_dir) {
        directories = (char **)malloc(sizeof(*directories));
        if (directories == NULL) {
            return NULL;
        }
        directories[0] = (char *)malloc(strlen(local_directory) + 1U);
        if (directories[0] == NULL) {
            free(directories);
            return NULL;
        }
        strcpy(directories[0], local_directory);
        *directory_count = 1U;
        return directories;
    }
    char *sessions = cli_path_join(agent_dir, "sessions");
    DIR *dir = sessions != NULL ? opendir(sessions) : NULL;
    free(sessions);
    if (dir == NULL) {
        return NULL;
    }
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        const char *name = entry->d_name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
            continue;
        }
        char *sessions_path = cli_path_join(agent_dir, "sessions");
        char *candidate = sessions_path != NULL ?
                          cli_path_join(sessions_path, name) : NULL;
        free(sessions_path);
        struct stat candidate_stat;
        if (candidate == NULL || stat(candidate, &candidate_stat) != 0 ||
            !S_ISDIR(candidate_stat.st_mode)) {
            free(candidate);
            continue;
        }
        if (*directory_count == capacity) {
            size_t new_capacity = capacity == 0U ? 8U : capacity * 2U;
            if (new_capacity < capacity ||
                new_capacity > SIZE_MAX / sizeof(*directories)) {
                free(candidate);
                closedir(dir);
                goto fail;
            }
            char **grown = (char **)realloc(directories,
                                             new_capacity * sizeof(*directories));
            if (grown == NULL) {
                free(candidate);
                closedir(dir);
                goto fail;
            }
            directories = grown;
            capacity = new_capacity;
        }
        directories[(*directory_count)++] = candidate;
    }
    closedir(dir);
    return directories;

fail:
    for (size_t i = 0U; i < *directory_count; ++i) {
        free(directories[i]);
    }
    free(directories);
    *directory_count = 0U;
    return NULL;
}

static int cli_session_arg_is_path(const char *value) {
    if (value == NULL) {
        return 0;
    }
    size_t value_len = strlen(value);
    return strchr(value, '/') != NULL || strchr(value, '\\') != NULL ||
           (value_len >= 6U && strcmp(value + value_len - 6U, ".jsonl") == 0);
}

static char *cli_resolve_session(const char *directory, const char *agent_dir,
                                 int custom_session_dir, int session_dir_supplied,
                                 const char *target_cwd, const char *value,
                                 const char *invocation_cwd, int *global_match) {
    if (global_match != NULL) {
        *global_match = 0;
    }
    if (value == NULL) {
        return NULL;
    }
    /* Pi treats every path-like argument as a path, including a bare .jsonl
     * filename. It does not fall back to looking in --session-dir. Resolve
     * relative paths against the startup cwd, before --cwd changes process cwd. */
    if (cli_session_arg_is_path(value)) {
        return cli_path_absolute_at(value, invocation_cwd);
    }
    const char *filter_cwd = custom_session_dir ? target_cwd : NULL;
    /* Pi tries local exact ID, local prefix, global exact ID, then global
     * prefix. In particular, a local prefix match beats a global exact match. */
    char *result = cli_find_session(directory, value, filter_cwd, 1,
                                    CLI_FIND_FIRST);
    if (result != NULL) {
        return result;
    }
    result = cli_find_session(directory, value, filter_cwd, 0,
                              CLI_FIND_ACTIVITY);
    if (result != NULL) {
        return result;
    }
    size_t directory_count = 0U;
    char **directories = cli_global_session_dirs(agent_dir, session_dir_supplied,
                                                 directory, &directory_count);
    if (directories != NULL) {
        result = cli_find_session_in_dirs(directories, directory_count,
                                          value, NULL, 1,
                                          CLI_FIND_ACTIVITY_GLOBAL);
        if (result == NULL) {
            result = cli_find_session_in_dirs(directories, directory_count,
                                              value, NULL, 0,
                                              CLI_FIND_ACTIVITY_GLOBAL);
        }
        if (global_match != NULL) {
            *global_match = result != NULL;
        }
        for (size_t i = 0U; i < directory_count; ++i) {
            free(directories[i]);
        }
        free(directories);
    }
    return result;
}

static char *cli_read_stream(FILE *fp) {
    size_t capacity = 4096U;
    size_t length = 0U;
    char *buffer = (char *)malloc(capacity + 1U);
    if (buffer == NULL) {
        return NULL;
    }
    for (;;) {
        if (length == capacity) {
            if (capacity > (SIZE_MAX - 1U) / 2U) {
                free(buffer);
                return NULL;
            }
            capacity *= 2U;
            char *grown = (char *)realloc(buffer, capacity + 1U);
            if (grown == NULL) {
                free(buffer);
                return NULL;
            }
            buffer = grown;
        }
        size_t got = fread(buffer + length, 1U, capacity - length, fp);
        length += got;
        if (got == 0U) {
            break;
        }
    }
    if (ferror(fp)) {
        free(buffer);
        return NULL;
    }
    buffer[length] = '\0';
    return buffer;
}

static char *cli_read_file(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return NULL;
    }
    char *content = cli_read_stream(fp);
    fclose(fp);
    return content;
}

typedef enum {
    CLI_SESSION_FILE_MISSING,
    CLI_SESSION_FILE_EMPTY,
    CLI_SESSION_FILE_VALID,
    CLI_SESSION_FILE_INVALID
} cli_session_file_state_t;

/* Match Pi's explicit-path validation: blank and malformed lines are skipped,
 * but the first parsed entry of a nonempty file must be a session header with
 * a string id. Empty files may be initialized; malformed nonempty files are
 * rejected without being migrated or rewritten. */
static cli_session_file_state_t cli_session_file_state(const char *path) {
    struct stat file_stat;
    if (stat(path, &file_stat) != 0) {
        return CLI_SESSION_FILE_MISSING;
    }
    if (file_stat.st_size == 0) {
        return CLI_SESSION_FILE_EMPTY;
    }
    char *content = cli_read_file(path);
    if (content == NULL) {
        return CLI_SESSION_FILE_INVALID;
    }
    int valid = 0;
    char *cursor = content;
    while (*cursor != '\0') {
        char *line_end = strchr(cursor, '\n');
        if (line_end != NULL) {
            *line_end = '\0';
        }
        char *start = cursor;
        while (*start != '\0' && isspace((unsigned char)*start)) {
            ++start;
        }
        if (*start != '\0') {
            char *parse_error = NULL;
            pi_json *entry = pi_json_parse(start, strlen(start), &parse_error);
            free(parse_error);
            if (entry != NULL && !cli_json_is_falsy(entry)) {
                const char *type = NULL;
                size_t type_len = 0U;
                const char *id = NULL;
                size_t id_len = 0U;
                valid = entry->type == PI_JSON_OBJECT &&
                        pi_json_get_string(entry, "type", &type, &type_len) &&
                        type_len == 7U && memcmp(type, "session", 7U) == 0 &&
                        pi_json_get_string(entry, "id", &id, &id_len);
                pi_json_free(entry);
                break;
            }
            pi_json_free(entry);
        }
        if (line_end == NULL) {
            break;
        }
        cursor = line_end + 1;
    }
    free(content);
    return valid ? CLI_SESSION_FILE_VALID : CLI_SESSION_FILE_INVALID;
}

/* Pi applies JavaScript's trim() to redirected stdin before combining it with
 * file content and the first positional message. Keep file and argument text
 * untouched. */
static void cli_trim_stdin(char *text) {
    if (text == NULL) {
        return;
    }
    char *start = text;
    while (*start != '\0' && isspace((unsigned char)*start)) {
        ++start;
    }
    size_t start_offset = (size_t)(start - text);
    size_t length = strlen(start);
    while (length > 0U && isspace((unsigned char)start[length - 1U])) {
        --length;
    }
    if (start_offset > 0U) {
        memmove(text, start, length);
    }
    text[length] = '\0';
}

static int cli_append_prompt_part(char **buffer, size_t *length,
                                  const char *part, int add_space) {
    size_t part_len = strlen(part);
    size_t separator = add_space ? 1U : 0U;
    if (*length > SIZE_MAX - separator - 1U ||
        part_len > SIZE_MAX - *length - separator - 1U) {
        return -1;
    }
    char *grown = (char *)realloc(*buffer, *length + part_len + separator + 1U);
    if (grown == NULL) {
        return -1;
    }
    *buffer = grown;
    if (add_space) {
        (*buffer)[(*length)++] = ' ';
    }
    memcpy(*buffer + *length, part, part_len);
    *length += part_len;
    (*buffer)[*length] = '\0';
    return 0;
}

/* Build the initial text after the selected session has switched cwd. Pi
 * processes file arguments before the first ordinary message and joins those
 * parts without inserting a newline. Later ordinary messages are separate
 * prompts, handled by the caller rather than joined into this string. */
static int cli_build_prompt(int argc, char *argv[], int start, char **output) {
    char *buffer = NULL;
    size_t length = 0U;
    *output = NULL;
    if (start >= argc) {
        return 0;
    }

    for (int i = start; i < argc; ++i) {
        const char *arg = argv[i];
        if (arg[0] != '@') {
            continue;
        }
        const char *extension = strrchr(arg + 1, '.');
        if (extension != NULL &&
            (strcmp(extension, ".png") == 0 || strcmp(extension, ".jpg") == 0 ||
             strcmp(extension, ".jpeg") == 0 || strcmp(extension, ".gif") == 0 ||
             strcmp(extension, ".webp") == 0)) {
            fprintf(stderr, "Image @file inputs are not implemented by this C core\n");
            free(buffer);
            return -1;
        }
        char *content = cli_read_file(arg + 1);
        if (content == NULL) {
            fprintf(stderr, "Cannot read @file: %s\n", arg + 1);
            free(buffer);
            return -1;
        }
        if (cli_append_prompt_part(&buffer, &length, content, 0) != 0) {
            free(content);
            free(buffer);
            fprintf(stderr, "Out of memory\n");
            return -1;
        }
        free(content);
    }

    int message_count = 0;
    for (int i = start; i < argc; ++i) {
        const char *arg = argv[i];
        if (arg[0] == '@') {
            continue;
        }
        if (message_count == 0 &&
            cli_append_prompt_part(&buffer, &length, arg, 0) != 0) {
            free(buffer);
            fprintf(stderr, "Out of memory\n");
            return -1;
        }
        ++message_count;
    }
    *output = buffer;
    return 0;
}

/* Run a positional prompt through a provider-backed agent. The caller owns
 * session, which may be restored from disk or created for this invocation. */
static int run_agent(const char *prompt, const pith_config_t *config,
                     const tool_selection_t *selection,
                     int print_json, pith_session_t *session,
                     const char *system_prompt,
                     const char *append_system_prompt, int print_result) {
    if (session == NULL) {
        fprintf(stderr, "Could not create session\n");
        return 1;
    }
    char provider_name[256];
    char model[256];
    if (pith_config_get(config, "provider", provider_name,
                        sizeof(provider_name)) != PITH_OK ||
        provider_name[0] == '\0') {
        fprintf(stderr, "No provider configured; use --provider NAME\n");
        return 1;
    }
    if (pith_config_get(config, "model", model, sizeof(model)) != PITH_OK ||
        model[0] == '\0') {
        fprintf(stderr, "No model configured; use --model NAME\n");
        return 1;
    }

    char api_key[1024];
    const char *key = NULL;
    if (pith_config_get(config, "api_key", api_key, sizeof(api_key)) == PITH_OK &&
        api_key[0] != '\0') {
        key = api_key;
    }
    const char *base_url = getenv("PITH_BASE_URL");
    pith_provider_t *provider =
        pith_provider_create(provider_name, model, key, base_url);
    if (provider == NULL) {
        fprintf(stderr,
                "Could not create provider '%s' (unknown providers need "
                "PITH_BASE_URL)\n",
                provider_name);
        return 1;
    }

    pith_agent_t *agent = pith_agent_new(session);
    if (agent == NULL) {
        fprintf(stderr, "Could not create agent\n");
        pith_provider_free(provider);
        return 1;
    }
    int ret = pith_agent_set_provider(agent, provider);
    pith_provider_free(provider); /* The agent keeps its own copy. */
    if (ret != PITH_OK) {
        fprintf(stderr, "Could not attach provider: %s\n",
                pith_error_message(ret));
        pith_agent_free(agent);
        return 1;
    }
    for (size_t i = 0U; i < BUILTIN_TOOL_COUNT; ++i) {
        pith_agent_set_tool_enabled(agent, (pith_tool_type_t)i,
                                    selection != NULL && selection->enabled[i]);
    }
    if (system_prompt != NULL) {
        pith_agent_set_system_prompt(agent, system_prompt);
    }
    if (append_system_prompt != NULL) {
        pith_agent_append_system_prompt(agent, append_system_prompt);
    }
    ret = pith_agent_restore(agent);
    if (ret != PITH_OK) {
        fprintf(stderr, "Could not restore session: %s\n", pith_error_message(ret));
        pith_agent_free(agent);
        return 1;
    }

    ret = pith_agent_run(agent, prompt);
    const char *session_path = pith_session_get_path(session);
    if (session_path != NULL) {
        int save_ret = pith_session_save(session, session_path);
        if (save_ret != PITH_OK && ret == PITH_OK) {
            ret = save_ret;
        }
    }
    if (ret != PITH_OK) {
        fprintf(stderr, "Agent run failed: %s\n", pith_error_message(ret));
        pith_agent_free(agent);
        return 1;
    }
    if (!print_result) {
        /* Pi runs all print-mode messages before printing the last assistant
         * response. Intermediate turns still update and persist the session. */
        pith_agent_free(agent);
        return 0;
    }

    /* Grow the output buffer until the full response fits. */
    size_t size = 65536U;
    char *response = NULL;
    for (;;) {
        response = (char *)malloc(size);
        if (response == NULL) {
            fprintf(stderr, "Out of memory\n");
            pith_agent_free(agent);
            return 1;
        }
        ret = pith_agent_get_response(agent, response, size, NULL);
        if (ret == PITH_OK) {
            break;
        }
        free(response);
        response = NULL;
        if (ret != PITH_ERR_NO_MEMORY || size > (SIZE_MAX / 2U)) {
            fprintf(stderr, "Could not get agent response: %s\n",
                    pith_error_message(ret));
            pith_agent_free(agent);
            return 1;
        }
        size *= 2U;
    }

    int result = run_print(response, print_json);
    free(response);
    pith_agent_free(agent);
    return result;
}

static int apply_config(pith_config_t *config, const char *key, const char *value) {
    if (value == NULL) {
        return 0;
    }
    int ret = pith_config_set(config, key, value);
    if (ret != PITH_OK) {
        fprintf(stderr, "Could not set configuration %s: %s\n",
                key, pith_error_message(ret));
        return -1;
    }
    return 0;
}

int cli_main(int argc, char *argv[]) {
    char *prompt = NULL;
    char *stdin_prompt = NULL;
    int print_json = 0;
    int print_only = 0;
    const char *model = NULL;
    const char *provider = NULL;
    const char *agent_dir = NULL;
    const char *cwd = NULL;
    const char *tools = NULL;
    const char *exclude_tools = NULL;
    const char *config_path = NULL;
    const char *name = NULL;
    const char *session_arg = NULL;
    const char *session_id = NULL;
    const char *fork_source = NULL;
    const char *session_dir_arg = NULL;
    const char *mode = NULL;
    const char *system_prompt = NULL;
    const char *append_system_prompt = NULL;
    const char *api_key = NULL;
    int no_tools = 0;
    int no_builtin_tools = 0;
    int debug_mode = 0;
    int continue_session = 0;
    int resume_session = 0;
    int no_session = 0;
    char invocation_cwd[4096];
    if (pith_get_cwd(invocation_cwd, sizeof(invocation_cwd)) != PITH_OK) {
        fprintf(stderr, "Could not determine current working directory\n");
        return 1;
    }

    /* Upstream also accepts the multi-character short aliases -nt, -nbt,
     * and -xt. Normalize them before getopt so they are not parsed as
     * clusters of ordinary short options. */
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--") == 0) {
            break;
        }
        if (strcmp(argv[i], "-nt") == 0) {
            argv[i] = (char *)"--no-tools";
        } else if (strcmp(argv[i], "-nbt") == 0) {
            argv[i] = (char *)"--no-builtin-tools";
        } else if (strcmp(argv[i], "-xt") == 0) {
            argv[i] = (char *)"--exclude-tools";
        }
    }

    int opt;
    while ((opt = getopt_long(argc, argv, "hVvp:m:P:a:c:n:t:e:jC:dF:r",
                               long_options, NULL)) != -1) {
        switch (opt) {
            case 'h':
                print_help();
                return 0;
            case 'v':
            case 'V':
                print_version();
                return 0;
            case 'p':
                print_only = 1;
                break;
            case 'm':
                model = optarg;
                break;
            case 'P':
                provider = optarg;
                break;
            case 'a':
                /* Pi uses -a for approval; --agent-dir is the path option. */
                break;
            case 'c':
                continue_session = 1;
                break;
            case 'r':
                resume_session = 1;
                break;
            case 'n':
                name = optarg;
                break;
            case 't':
                tools = optarg;
                break;
            case 'e':
                exclude_tools = optarg;
                break;
            case 'j':
                print_json = 1;
                break;
            case 'd':
                debug_mode = 1;
                break;
            case 'C':
            case 'F':
                config_path = optarg;
                break;
            case OPT_NO_TOOLS:
                no_tools = 1;
                break;
            case OPT_NO_BUILTIN_TOOLS:
                no_builtin_tools = 1;
                break;
            case OPT_AGENT_DIR:
                agent_dir = optarg;
                break;
            case OPT_CWD:
                cwd = optarg;
                break;
            case OPT_CONTINUE:
                continue_session = 1;
                break;
            case OPT_RESUME:
                resume_session = 1;
                break;
            case OPT_NAME:
                name = optarg;
                break;
            case OPT_SESSION:
                session_arg = optarg;
                break;
            case OPT_SESSION_ID:
                session_id = optarg;
                break;
            case OPT_FORK:
                fork_source = optarg;
                break;
            case OPT_SESSION_DIR:
                session_dir_arg = optarg;
                break;
            case OPT_NO_SESSION:
                no_session = 1;
                break;
            case OPT_MODE:
                mode = optarg;
                break;
            case OPT_SYSTEM_PROMPT:
                system_prompt = optarg;
                break;
            case OPT_APPEND_SYSTEM_PROMPT:
                append_system_prompt = optarg;
                break;
            case OPT_API_KEY:
                api_key = optarg;
                break;
            case OPT_NO_CONTEXT_FILES:
            case OPT_NO_MCP:
            case OPT_APPROVE:
            case OPT_NO_APPROVE:
            case OPT_OFFLINE:
                /* Accepted for command-line compatibility. The C core does
                 * not yet implement context-file/MCP/approval policies. */
                break;
            default:
                print_help();
                return 1;
        }
    }
    if (mode != NULL) {
        if (strcmp(mode, "text") == 0) {
            /* Text is Pi's default output mode; it does not imply --print. */
        } else if (strcmp(mode, "json") == 0) {
            print_json = 1;
        } else if (strcmp(mode, "rpc") == 0) {
            fprintf(stderr, "RPC mode is not implemented by this C core\n");
            return 1;
        } else {
            fprintf(stderr, "Invalid mode \"%s\". Valid values: text, json, rpc\n", mode);
            return 1;
        }
    }

    if (fork_source != NULL) {
        const char *conflicts[4];
        size_t conflict_count = 0U;
        if (session_arg != NULL) {
            conflicts[conflict_count++] = "--session";
        }
        if (continue_session) {
            conflicts[conflict_count++] = "--continue";
        }
        if (resume_session) {
            conflicts[conflict_count++] = "--resume";
        }
        if (no_session) {
            conflicts[conflict_count++] = "--no-session";
        }
        if (conflict_count != 0U) {
            char names[128] = "";
            for (size_t i = 0U; i < conflict_count; ++i) {
                if (i != 0U) {
                    strcat(names, ", ");
                }
                strcat(names, conflicts[i]);
            }
            fprintf(stderr, "Error: --fork cannot be combined with %s\n", names);
            return 1;
        }
    }

    if (session_id != NULL) {
        const char *conflicts[3];
        size_t conflict_count = 0U;
        if (session_arg != NULL) {
            conflicts[conflict_count++] = "--session";
        }
        if (continue_session) {
            conflicts[conflict_count++] = "--continue";
        }
        if (resume_session) {
            conflicts[conflict_count++] = "--resume";
        }
        if (conflict_count != 0U) {
            char names[96] = "";
            for (size_t i = 0U; i < conflict_count; ++i) {
                if (i != 0U) {
                    strcat(names, ", ");
                }
                strcat(names, conflicts[i]);
            }
            fprintf(stderr, "Error: --session-id cannot be combined with %s\n", names);
            return 1;
        }
        if (!cli_valid_session_id(session_id)) {
            fprintf(stderr,
                    "Error: Session id must be non-empty, contain only alphanumeric "
                    "characters, '-', '_', and '.', and start and end with an "
                    "alphanumeric character\n");
            return 1;
        }
    }

    if (provider != NULL && model == NULL) {
        fprintf(stderr,
                "Error: --provider requires --model (for example: --provider %s "
                "--model <pattern>)\n", provider);
        return 1;
    }
    if (name != NULL) {
        const char *name_start = name;
        while (*name_start != '\0' && isspace((unsigned char)*name_start)) {
            ++name_start;
        }
        if (*name_start == '\0') {
            fprintf(stderr, "Error: --name requires a non-empty value\n");
            return 1;
        }
    }

    pith_config_t *config = pith_config_load(config_path);
    if (config == NULL) {
        fprintf(stderr, "Could not load configuration\n");
        return 1;
    }
    int config_failed = apply_config(config, "model", model) != 0 ||
                        apply_config(config, "provider", provider) != 0 ||
                        apply_config(config, "agent_dir", agent_dir) != 0 ||
                        apply_config(config, "cwd", cwd) != 0 ||
                        apply_config(config, "api_key", api_key) != 0;
    if (config_failed) {
        pith_config_free(config);
        return 1;
    }

    /* Match the upstream built-in defaults: read, write, edit, and bash. */
    tool_selection_t selection;
    for (size_t i = 0; i < BUILTIN_TOOL_COUNT; ++i) {
        selection.enabled[i] = i < 4U;
    }
    if (selection_apply_config(&selection, config) != 0) {
        fprintf(stderr, "Invalid defaultTools configuration\n");
        pith_config_free(config);
        return 1;
    }
    if (selection_apply(&selection, tools, 1, 0) != 0 ||
        selection_apply(&selection, exclude_tools, 0, 1) != 0) {
        fprintf(stderr, "Invalid tool selection list\n");
        pith_config_free(config);
        return 1;
    }

    /* Configuration is a permission mask, not an implicit allowlist. CLI
     * selections can name additional tools, but cannot bypass disabled config
     * permissions. --no-tools is the final, strongest restriction. */
    if (!pith_config_get_bool(config, "tool_execution", true) || no_tools ||
        no_builtin_tools) {
        memset(selection.enabled, 0, sizeof(selection.enabled));
    } else {
        if (pith_config_get_bool(config, "read_only_mode", false)) {
            selection.enabled[1] = false;
            selection.enabled[2] = false;
        }
        selection.enabled[1] = selection.enabled[1] &&
            pith_config_get_bool(config, "allow_write", true);
        selection.enabled[2] = selection.enabled[2] &&
            pith_config_get_bool(config, "allow_edit", true);
        selection.enabled[3] = selection.enabled[3] &&
            pith_config_get_bool(config, "allow_bash", true);
        selection.enabled[4] = selection.enabled[4] &&
            pith_config_get_bool(config, "allow_grep", true);
        selection.enabled[5] = selection.enabled[5] &&
            pith_config_get_bool(config, "allow_find", true);
        selection.enabled[6] = selection.enabled[6] &&
            pith_config_get_bool(config, "allow_ls", true);
    }

    if (debug_mode || pith_config_get_bool(config, "debug_mode", false)) {
        pith_log_set_level(PITH_LOG_DEBUG);
    }
    char config_cwd[4096];
    const char *effective_cwd = cwd;
    if (effective_cwd == NULL &&
        pith_config_get(config, "cwd", config_cwd, sizeof(config_cwd)) == PITH_OK &&
        config_cwd[0] != '\0') {
        effective_cwd = config_cwd;
    }
    if (effective_cwd != NULL) {
        char *resolved_cwd = cli_path_absolute_at(effective_cwd, invocation_cwd);
        if (resolved_cwd == NULL || chdir(resolved_cwd) != 0) {
            fprintf(stderr, "Cannot change working directory to %s\n", effective_cwd);
            free(resolved_cwd);
            pith_config_free(config);
            return 1;
        }
        free(resolved_cwd);
    }

    if (optind < argc && strcmp(argv[optind], "tool") == 0) {
        int result = run_tool_command(argc, argv, optind, &selection, print_json);
        pith_config_free(config);
        return result;
    }

    /* Defer positional/@file processing until a restored session has selected
     * its working directory. Direct tool commands returned above, so they never
     * consume stdin or read prompt files. */
    if (optind >= argc && isatty(STDIN_FILENO)) {
        /* The interactive TUI is not part of this C core. */
        (void)print_only;
        pith_config_free(config);
        return 0;
    }

    char target_cwd[4096];
    if (pith_get_cwd(target_cwd, sizeof(target_cwd)) != PITH_OK) {
        fprintf(stderr, "Could not determine current working directory\n");
        free(prompt);
        pith_config_free(config);
        return 1;
    }

    char *owned_agent_dir = NULL;
    char config_agent_dir[4096];
    if (agent_dir != NULL) {
        owned_agent_dir = cli_path_absolute_at(agent_dir, invocation_cwd);
    } else if (pith_config_get(config, "agent_dir", config_agent_dir,
                               sizeof(config_agent_dir)) == PITH_OK &&
               config_agent_dir[0] != '\0') {
        owned_agent_dir = cli_path_absolute_at(config_agent_dir, invocation_cwd);
    } else {
        owned_agent_dir = cli_default_agent_dir(invocation_cwd);
    }
    if (owned_agent_dir == NULL) {
        fprintf(stderr, "Could not determine agent directory\n");
        free(prompt);
        pith_config_free(config);
        return 1;
    }

    char *owned_session_dir = NULL;
    int custom_session_dir = 0;
    int session_dir_supplied = 0;
    if (!no_session) {
        if (session_dir_arg != NULL) {
            custom_session_dir = 1;
            session_dir_supplied = 1;
            owned_session_dir = cli_path_absolute_at(session_dir_arg, invocation_cwd);
        } else {
            const char *env_session_dir = getenv("PI_CODING_AGENT_SESSION_DIR");
            char config_session_dir[4096];
            if (env_session_dir != NULL && env_session_dir[0] != '\0') {
                custom_session_dir = 1;
                session_dir_supplied = 1;
                owned_session_dir = cli_path_absolute_at(env_session_dir, invocation_cwd);
            } else if (pith_config_get(config, "session_dir", config_session_dir,
                                       sizeof(config_session_dir)) == PITH_OK &&
                       config_session_dir[0] != '\0') {
                custom_session_dir = 1;
                session_dir_supplied = 1;
                owned_session_dir = cli_path_absolute_at(config_session_dir, invocation_cwd);
            } else {
                owned_session_dir = cli_default_session_dir(owned_agent_dir, target_cwd);
            }
        }
        if (owned_session_dir == NULL) {
            fprintf(stderr, "Could not determine session directory\n");
            free(owned_agent_dir);
            free(owned_session_dir);
            free(prompt);
            pith_config_free(config);
            return 1;
        }
        /* Pi treats an explicitly selected directory equal to the cwd's default
         * as default storage, rather than as a custom multi-project directory. */
        if (custom_session_dir) {
            char *default_dir = cli_default_session_dir(owned_agent_dir, target_cwd);
            if (default_dir != NULL && strcmp(default_dir, owned_session_dir) == 0) {
                custom_session_dir = 0;
            }
            free(default_dir);
        }
        /* Default storage is created by Pi's discovery helpers (findById,
         * list, and continueRecent), but an ordinary new session and custom
         * storage remain lazy until the first session-file write. */
        int needs_default_dir = 0;
        if (!session_dir_supplied) {
            if (fork_source != NULL) {
                /* A path-like fork source does not perform session discovery.
                 * Pi creates the target default directory only after a valid
                 * source has been loaded and forkFrom() writes the new file.
                 * A bare ID, or an explicit target --session-id, does perform
                 * findById/list discovery and can create it even on failure. */
                needs_default_dir = session_id != NULL ||
                                    !cli_session_arg_is_path(fork_source);
            } else if (session_arg != NULL) {
                needs_default_dir = !cli_session_arg_is_path(session_arg);
            } else if (resume_session || continue_session || session_id != NULL) {
                needs_default_dir = 1;
            }
        }
        if (needs_default_dir && cli_make_dirs(owned_session_dir) != 0) {
            fprintf(stderr, "Could not create session directory\n");
            free(owned_agent_dir);
            free(owned_session_dir);
            free(prompt);
            pith_config_free(config);
            return 1;
        }
    }
    /* --no-session uses an in-memory manager and must not create a session
     * directory, even when --session-dir or a settings value names one. */

    pith_session_t *session = NULL;
    char *source_path = NULL;
    char *new_path = NULL;
    int created = 0;
    int restore_session_cwd = 0;
    int keep_explicit_path = 0;
    if (!no_session) {
        if (fork_source != NULL) {
            if (session_id != NULL) {
                char *existing_path = cli_find_session(
                    owned_session_dir, session_id,
                    custom_session_dir ? target_cwd : NULL, 1, CLI_FIND_FIRST);
                if (existing_path != NULL) {
                    fprintf(stderr, "Session already exists with id '%s'\n", session_id);
                    free(existing_path);
                    free(owned_agent_dir);
                    free(owned_session_dir);
                    free(prompt);
                    pith_config_free(config);
                    return 1;
                }
            }
            source_path = cli_resolve_session(
                owned_session_dir, owned_agent_dir, custom_session_dir,
                session_dir_supplied, target_cwd, fork_source, invocation_cwd, NULL);
            if (source_path == NULL) {
                fprintf(stderr, "No session found matching '%s'\n", fork_source);
                free(owned_agent_dir);
                free(owned_session_dir);
                free(prompt);
                pith_config_free(config);
                return 1;
            }
            pith_session_t *source = cli_session_file_state(source_path) ==
                                     CLI_SESSION_FILE_VALID ?
                                     pith_session_load(source_path) : NULL;
            if (source == NULL) {
                fprintf(stderr, "Could not load fork source: %s\n", fork_source);
                free(source_path);
                free(owned_agent_dir);
                free(owned_session_dir);
                free(prompt);
                pith_config_free(config);
                return 1;
            }
            session = pith_session_fork(source, session_id, name);
            pith_session_free(source);
            created = 1;
            if (session != NULL &&
                pith_session_set_cwd(session, target_cwd) != PITH_OK) {
                fprintf(stderr, "Could not set fork working directory\n");
                pith_session_free(session);
                session = NULL;
            }
        } else if (session_arg != NULL) {
            /* Pi gives an explicit --session priority over --continue and
             * --resume. Keep that ordering so a combined command cannot
             * silently select a different project's newest session. */
            int global_match = 0;
            source_path = cli_resolve_session(
                owned_session_dir, owned_agent_dir, custom_session_dir,
                session_dir_supplied, target_cwd, session_arg, invocation_cwd,
                &global_match);
            if (global_match) {
                fprintf(stderr,
                        "Session found in a different project; interactive fork confirmation is unavailable. Use --fork to copy it\n");
                free(source_path);
                free(owned_agent_dir);
                free(owned_session_dir);
                free(prompt);
                pith_config_free(config);
                return 1;
            }
            if (source_path == NULL) {
                fprintf(stderr, "No session found matching '%s'\n", session_arg);
                free(owned_agent_dir);
                free(owned_session_dir);
                free(prompt);
                pith_config_free(config);
                return 1;
            }
            cli_session_file_state_t file_state = cli_session_file_state(source_path);
            if (file_state == CLI_SESSION_FILE_VALID) {
                session = pith_session_load(source_path);
                if (session != NULL) {
                    restore_session_cwd = 1;
                }
            } else if (file_state == CLI_SESSION_FILE_MISSING ||
                       file_state == CLI_SESSION_FILE_EMPTY) {
                /* A nonexistent explicit path is preserved. Pi initializes an
                 * existing empty file immediately, but creates a missing file
                 * only when the new session is persisted. */
                session = pith_session_new(NULL, name);
                if (session != NULL &&
                    pith_session_set_path(session, source_path) == PITH_OK) {
                    created = 1;
                    keep_explicit_path = 1;
                    if (file_state == CLI_SESSION_FILE_EMPTY &&
                        pith_session_save(session, source_path) != PITH_OK) {
                        pith_session_free(session);
                        session = NULL;
                    }
                } else if (session != NULL) {
                    pith_session_free(session);
                    session = NULL;
                }
            }
            if (session == NULL) {
                if (file_state == CLI_SESSION_FILE_INVALID) {
                    fprintf(stderr, "Session file is not a valid session: %s\n",
                            source_path);
                } else {
                    fprintf(stderr, "Could not load or initialize session: %s\n",
                            session_arg);
                }
                free(source_path);
                free(owned_agent_dir);
                free(owned_session_dir);
                free(prompt);
                pith_config_free(config);
                return 1;
            }
        } else if (resume_session) {
            /* The interactive picker is unavailable, so retain the existing
             * newest-session fallback. Opening a resumed session uses its header cwd. */
            source_path = cli_find_session(owned_session_dir, NULL, NULL, 0,
                                           CLI_FIND_MTIME);
            if (source_path != NULL) {
                session = pith_session_load(source_path);
                restore_session_cwd = 1;
            } else {
                session = pith_session_new(NULL, name);
                created = 1;
            }
        } else if (continue_session) {
            /* A custom session directory can contain several projects. Pi filters
             * continueRecent by the target cwd; the default directory is already
             * cwd-specific and does not need another filter. */
            const char *filter_cwd = custom_session_dir ? target_cwd : NULL;
            source_path = cli_find_session(owned_session_dir, NULL, filter_cwd, 0,
                                           CLI_FIND_MTIME);
            if (source_path != NULL) {
                session = pith_session_load(source_path);
            } else {
                session = pith_session_new(NULL, name);
                created = 1;
            }
        } else if (session_id != NULL) {
            source_path = cli_find_session(
                owned_session_dir, session_id,
                custom_session_dir ? target_cwd : NULL, 1, CLI_FIND_FIRST);
            if (source_path != NULL) {
                session = pith_session_load(source_path);
                if (session != NULL) {
                    restore_session_cwd = 1;
                } else {
                    /* Discovery found an exact ID, but opening it failed. Pi
                     * reports the open error; it does not warn and create a
                     * second session with the same ID. */
                    fprintf(stderr, "Could not load session: %s\n", source_path);
                    free(source_path);
                    free(owned_agent_dir);
                    free(owned_session_dir);
                    free(prompt);
                    pith_config_free(config);
                    return 1;
                }
            }
            if (session == NULL) {
                fprintf(stderr,
                        "Warning: No project session found with id '%s'; creating a new session with that id.\n",
                        session_id);
                session = pith_session_new(session_id, name);
                created = 1;
            }
        } else {
            session = pith_session_new(NULL, name);
            created = 1;
        }
        if (session == NULL) {
            fprintf(stderr, "Could not create or load session\n");
            free(source_path);
            free(owned_agent_dir);
            free(owned_session_dir);
            free(prompt);
            pith_config_free(config);
            return 1;
        }
        if (name != NULL && !created && fork_source == NULL) {
            if (pith_session_set_title(session, name) != PITH_OK) {
                fprintf(stderr, "Could not set session name\n");
                pith_session_free(session);
                free(source_path);
                free(owned_agent_dir);
                free(owned_session_dir);
                free(prompt);
                pith_config_free(config);
                return 1;
            }
        }
        if (created && !keep_explicit_path) {
            const char *id = pith_session_get_id(session);
            char safe_id[256];
            size_t id_len = strlen(id);
            if (id_len >= sizeof(safe_id)) {
                id_len = sizeof(safe_id) - 1U;
            }
            for (size_t i = 0U; i < id_len; ++i) {
                unsigned char c = (unsigned char)id[i];
                safe_id[i] = (isalnum(c) || c == '_' || c == '-') ? (char)c : '_';
            }
            safe_id[id_len] = '\0';
            char filename[320];
            snprintf(filename, sizeof(filename), "%llu_%s.jsonl",
                     (unsigned long long)pith_get_timestamp_ms(), safe_id);
            new_path = cli_path_join(owned_session_dir, filename);
            if (new_path == NULL || pith_session_set_path(session, new_path) != PITH_OK) {
                fprintf(stderr, "Could not set session path\n");
                free(new_path);
                pith_session_free(session);
                free(source_path);
                free(owned_agent_dir);
                free(owned_session_dir);
                free(prompt);
                pith_config_free(config);
                return 1;
            }
        }
        if (fork_source != NULL) {
            /* forkFrom() writes the new header and complete history immediately,
             * before the agent runs. This also makes custom storage creation
             * happen at the first session-file write rather than at provider time. */
            int save_ret = pith_session_save(session, new_path);
            if (save_ret != PITH_OK) {
                fprintf(stderr, "Could not save fork session: %s\n",
                        pith_error_message(save_ret));
                pith_session_free(session);
                free(source_path);
                free(new_path);
                free(owned_agent_dir);
                free(owned_session_dir);
                free(prompt);
                pith_config_free(config);
                return 1;
            }
        }
    } else {
        session = pith_session_new(session_id, name);
        if (session == NULL) {
            fprintf(stderr, "Could not create in-memory session\n");
            free(owned_agent_dir);
            free(owned_session_dir);
            free(prompt);
            pith_config_free(config);
            return 1;
        }
    }

    int result = 1;
    /* SessionManager.open() runs in the session header's cwd. A fork is the
     * exception: its new session belongs to the target cwd captured above. */
    if (restore_session_cwd) {
        const char *session_cwd = pith_session_get_cwd(session);
        if (session_cwd != NULL && session_cwd[0] != '\0') {
            char *resolved_cwd = cli_path_absolute_at(session_cwd, target_cwd);
            if (resolved_cwd == NULL) {
                fprintf(stderr, "Cannot change working directory to %s\n", session_cwd);
                goto cleanup;
            }
            struct stat cwd_stat;
            if (stat(resolved_cwd, &cwd_stat) != 0) {
                const char *session_file = source_path != NULL ? source_path :
                                           pith_session_get_path(session);
                fprintf(stderr, "Stored session working directory does not exist: %s\n",
                        resolved_cwd);
                if (session_file != NULL && session_file[0] != '\0') {
                    fprintf(stderr, "Session file: %s\n", session_file);
                }
                fprintf(stderr, "Current working directory: %s\n", target_cwd);
                free(resolved_cwd);
                goto cleanup;
            }
            if (chdir(resolved_cwd) != 0) {
                fprintf(stderr, "Cannot change working directory to %s\n", resolved_cwd);
                free(resolved_cwd);
                goto cleanup;
            }
            free(resolved_cwd);
        }
    }

    if (optind < argc && cli_build_prompt(argc, argv, optind, &prompt) != 0) {
        goto cleanup;
    }

    /* Pi accepts a prompt from redirected stdin. Direct tool commands returned
     * above, so stdin is still untouched for those commands. */
    if (!isatty(STDIN_FILENO)) {
        stdin_prompt = cli_read_stream(stdin);
        cli_trim_stdin(stdin_prompt);
        if (stdin_prompt != NULL && stdin_prompt[0] != '\0') {
            if (prompt == NULL) {
                prompt = stdin_prompt;
            } else {
                size_t a = strlen(stdin_prompt);
                size_t b = strlen(prompt);
                if (a > SIZE_MAX - b - 1U) {
                    free(stdin_prompt);
                    stdin_prompt = NULL;
                    goto cleanup;
                }
                char *combined = (char *)malloc(a + b + 1U);
                if (combined == NULL) {
                    free(stdin_prompt);
                    stdin_prompt = NULL;
                    goto cleanup;
                }
                memcpy(combined, stdin_prompt, a);
                memcpy(combined + a, prompt, b + 1U);
                free(stdin_prompt);
                stdin_prompt = NULL;
                free(prompt);
                prompt = combined;
            }
        } else {
            free(stdin_prompt);
            stdin_prompt = NULL;
        }
    }

    int ordinary_messages = 0;
    for (int i = optind; i < argc; ++i) {
        if (argv[i][0] != '@') {
            ++ordinary_messages;
        }
    }
    int remaining_messages = ordinary_messages > 0 ? ordinary_messages - 1 : 0;

    result = 0;
    (void)print_only; /* The C core has no interactive TUI to select. */
    if (prompt != NULL) {
        result = run_agent(prompt, config, &selection, print_json, session,
                           system_prompt, append_system_prompt,
                           remaining_messages == 0);
        if (result != 0) {
            goto cleanup;
        }
    }

    /* Pi consumes the first ordinary argument as the initial message and runs
     * each later ordinary argument as another print-mode prompt. Only the final
     * assistant response is printed by Pi's text print mode. */
    if (remaining_messages > 0) {
        int message_index = 0;
        int remaining_index = 0;
        for (int i = optind; i < argc; ++i) {
            if (argv[i][0] == '@') {
                continue;
            }
            if (message_index++ == 0) {
                continue;
            }
            ++remaining_index;
            result = run_agent(argv[i], config, &selection, print_json,
                               session, system_prompt, append_system_prompt,
                               remaining_index == remaining_messages);
            if (result != 0) {
                goto cleanup;
            }
        }
    }

cleanup:
    cli_free_prompt(prompt, stdin_prompt);
    pith_session_free(session);
    free(source_path);
    free(new_path);
    free(owned_agent_dir);
    free(owned_session_dir);
    pith_config_free(config);
    return result;
}
