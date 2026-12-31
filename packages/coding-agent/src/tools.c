#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "coding_agent.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fnmatch.h>
#include <math.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define TOOL_MAX_LINES 2000
#define TOOL_MAX_BYTES (50 * 1024)
#define GREP_MAX_LINE 500

#define SCHEMA_READ \
    "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\",\"description\":\"Path to the file to read (relative or absolute)\"}," \
    "\"offset\":{\"type\":\"number\",\"description\":\"Line number to start reading from (1-indexed)\"}," \
    "\"limit\":{\"type\":\"number\",\"description\":\"Maximum number of lines to read\"}},\"required\":[\"path\"]}"
#define SCHEMA_WRITE \
    "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\",\"description\":\"Path to the file to write (relative or absolute)\"}," \
    "\"content\":{\"type\":\"string\",\"description\":\"Content to write to the file\"}},\"required\":[\"path\",\"content\"]}"
#define SCHEMA_EDIT \
    "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\",\"description\":\"Path to the file to edit (relative or absolute)\"}," \
    "\"edits\":{\"type\":\"array\",\"description\":\"One or more targeted replacements. Each edit is matched against the original file, not incrementally. Do not include overlapping or nested edits. If two changes touch the same block or nearby lines, merge them into one edit instead.\"," \
    "\"items\":{\"type\":\"object\",\"properties\":{\"oldText\":{\"type\":\"string\",\"description\":\"Exact text for one targeted replacement. It must be unique in the original file and must not overlap with any other edits[].oldText in the same call.\"},\"newText\":{\"type\":\"string\",\"description\":\"Replacement text for this targeted edit.\"}},\"required\":[\"oldText\",\"newText\"]}}}," \
    "\"required\":[\"path\",\"edits\"]}"
#define SCHEMA_BASH \
    "{\"type\":\"object\",\"properties\":{\"command\":{\"type\":\"string\",\"description\":\"Shell command to execute\"}," \
    "\"timeout\":{\"type\":\"number\",\"description\":\"Timeout in seconds (optional, no default timeout)\"}},\"required\":[\"command\"]}"
#define SCHEMA_GREP \
    "{\"type\":\"object\",\"properties\":{\"pattern\":{\"type\":\"string\",\"description\":\"Search pattern (regex or literal string)\"}," \
    "\"path\":{\"type\":\"string\",\"description\":\"Directory or file to search (default: current directory)\"}," \
    "\"glob\":{\"type\":\"string\",\"description\":\"Filter files by glob pattern relative to path, e.g. 'src/**/*.ts'. Without '/', e.g. '*.ts', it matches file names at any depth\"}," \
    "\"ignoreCase\":{\"type\":\"boolean\",\"description\":\"Case-insensitive search (default: false)\"}," \
    "\"literal\":{\"type\":\"boolean\",\"description\":\"Treat pattern as literal string instead of regex (default: false)\"}," \
    "\"context\":{\"type\":\"number\",\"description\":\"Number of lines to show before and after each match (default: 0)\"}," \
    "\"limit\":{\"type\":\"number\",\"description\":\"Maximum number of matches to return (default: 100)\"}},\"required\":[\"pattern\"]}"
#define SCHEMA_FIND \
    "{\"type\":\"object\",\"properties\":{\"pattern\":{\"type\":\"string\",\"description\":\"Glob pattern relative to the search directory, e.g. 'src/**/*.ts'. Without '/', e.g. '*.ts', it matches file names at any depth\"}," \
    "\"path\":{\"type\":\"string\",\"description\":\"Directory to search in (default: current directory)\"}," \
    "\"limit\":{\"type\":\"number\",\"description\":\"Maximum number of results (default: 1000)\"}},\"required\":[\"pattern\"]}"
#define SCHEMA_LS \
    "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\",\"description\":\"Directory to list (default: current directory)\"}," \
    "\"limit\":{\"type\":\"number\",\"description\":\"Maximum number of entries to return (default: 500)\"}}}"
#define SCHEMA_CODEMODE \
    "{\"type\":\"object\",\"properties\":{\"code\":{\"type\":\"string\",\"description\":\"Raw JavaScript source.\"}},\"required\":[\"code\"]}"
#define SCHEMA_TOOL_SEARCH \
    "{\"type\":\"object\",\"properties\":{\"query\":{\"type\":\"string\",\"description\":\"Search query for deferred tools.\"}," \
    "\"limit\":{\"type\":\"number\",\"description\":\"Maximum number of tools to return. Defaults to 8.\"}},\"required\":[\"query\"]}"
#define SCHEMA_POWERSHELL \
    "{\"type\":\"object\",\"properties\":{\"command\":{\"type\":\"string\",\"description\":\"Shell command to execute\"}," \
    "\"timeout\":{\"type\":\"number\",\"description\":\"Timeout in seconds (optional, no default timeout)\"}},\"required\":[\"command\"]}"

void pi_ca_tool_result_init(pi_ca_tool_result_t *result) {
    memset(result, 0, sizeof(*result));
    result->content = pi_json_new_array();
}

void pi_ca_tool_result_free(pi_ca_tool_result_t *result) {
    if (result == NULL) return;
    pi_json_free(result->content);
    pi_json_free(result->details);
    memset(result, 0, sizeof(*result));
}

void pi_ca_tool_result_set_text(pi_ca_tool_result_t *result, const char *text, bool is_error) {
    pi_json_free(result->content);
    result->content = pi_json_new_array();
    pi_json *block = pi_json_new_object();
    pi_json_object_set_cstr(block, "type", "text");
    pi_json_object_set_cstr(block, "text", text != NULL ? text : "");
    pi_json_array_push(result->content, block);
    result->is_error = is_error;
}

static char *resolve_path(const pi_ca_tool_context_t *ctx, const char *path) {
    const char *cwd = ctx != NULL && ctx->cwd != NULL ? ctx->cwd : NULL;
    return pi_path_absolute_at(path != NULL ? path : ".", cwd);
}

static const char *arg_string(const pi_json *args, const char *key, const char *def) {
    const char *value = pi_json_value_string(args, key, NULL);
    return value != NULL ? value : def;
}

static long long arg_int(const pi_json *args, const char *key, long long def) {
    pi_json *v = pi_json_object_get(args, key);
    if (v == NULL) return def;
    if (v->type == PI_JSON_INT) return v->u.integer;
    if (v->type == PI_JSON_UINT) return (long long)v->u.uinteger;
    if (v->type == PI_JSON_FLOAT && isfinite(v->u.real)) return (long long)floor(v->u.real);
    if (v->type == PI_JSON_STRING) return strtoll(v->u.string.ptr, NULL, 10);
    return def;
}

static double arg_double(const pi_json *args, const char *key, double def) {
    pi_json *v = pi_json_object_get(args, key);
    if (v == NULL) return def;
    if (v->type == PI_JSON_FLOAT) return v->u.real;
    if (v->type == PI_JSON_INT) return (double)v->u.integer;
    if (v->type == PI_JSON_UINT) return (double)v->u.uinteger;
    if (v->type == PI_JSON_STRING) return strtod(v->u.string.ptr, NULL);
    return def;
}

static bool arg_bool(const pi_json *args, const char *key, bool def) {
    int value = 0;
    if (pi_json_get_bool(args, key, &value)) return value != 0;
    return def;
}

static void format_size(long long bytes, char *out, size_t out_size) {
    if (bytes < 1024) snprintf(out, out_size, "%lldB", bytes);
    else if (bytes < 1024 * 1024) snprintf(out, out_size, "%.1fKB", (double)bytes / 1024.0);
    else snprintf(out, out_size, "%.1fMB", (double)bytes / (1024.0 * 1024.0));
}

/* ---- read ---- */

typedef struct line_view {
    const char *ptr;
    size_t len;
} line_view_t;

static line_view_t *split_lines(const char *text, size_t len, size_t *count) {
    size_t cap = 16;
    line_view_t *lines = pi_malloc(cap * sizeof(line_view_t));
    size_t n = 0;
    size_t start = 0;
    for (size_t i = 0; i <= len; ++i) {
        if (i == len || text[i] == '\n') {
            if (n == cap) { cap *= 2; lines = pi_realloc(lines, cap * sizeof(line_view_t)); }
            lines[n].ptr = text + start;
            lines[n].len = i - start;
            n++;
            start = i + 1;
            if (i == len) break;
        }
    }
    if (len == 0) {
        lines[0].ptr = text;
        lines[0].len = 0;
        n = 1;
    }
    *count = n;
    return lines;
}

static int tool_read(const pi_json *args, pi_ca_tool_context_t *ctx,
                     pi_ca_tool_result_t *result, char **error) {
    const char *path_arg = pi_json_value_string(args, "path", NULL);
    if (path_arg == NULL) { *error = pi_strdup("read requires a string path"); return -1; }
    long long offset = arg_int(args, "offset", 1);
    long long limit = arg_int(args, "limit", -1);
    bool has_limit = pi_json_has(args, "limit");
    if (offset < 1) { *error = pi_strdup("read offset must be at least 1"); return -1; }
    if (has_limit && limit < 0) { *error = pi_strdup("read limit cannot be negative"); return -1; }
    char *path = resolve_path(ctx, path_arg);
    struct stat st;
    if (stat(path, &st) != 0) {
        *error = pi_asprintf("Cannot read file: %s", strerror(errno));
        free(path);
        return -1;
    }
    if (S_ISDIR(st.st_mode)) {
        *error = pi_asprintf("Cannot read file: %s is a directory", path_arg);
        free(path);
        return -1;
    }
    const char *mime = pi_mime_type(path);
    if (pi_str_startswith(mime, "image/")) {
        size_t len = 0;
        char *bytes = pi_read_file(path, &len);
        if (bytes == NULL) {
            *error = pi_asprintf("Cannot read file: %s", path_arg);
            free(path);
            return -1;
        }
        char *encoded = pi_base64_encode((const unsigned char *)bytes, len);
        free(bytes);
        pi_json_free(result->content);
        result->content = pi_json_new_array();
        pi_json *image = pi_json_new_object();
        pi_json_object_set_cstr(image, "type", "image");
        pi_json_object_set_cstr(image, "data", encoded);
        pi_json_object_set_cstr(image, "mimeType", mime);
        pi_json_array_push(result->content, image);
        pi_json *text_block = pi_json_new_object();
        pi_json_object_set_cstr(text_block, "type", "text");
        pi_json_object_set_cstr(text_block, "text", "[Image file read]");
        pi_json_array_push(result->content, text_block);
        free(encoded);
        free(path);
        return 0;
    }
    size_t len = 0;
    char *content = pi_read_file(path, &len);
    if (content == NULL) {
        *error = pi_asprintf("Cannot read file: %s", strerror(errno));
        free(path);
        return -1;
    }
    if (memchr(content, '\0', len) != NULL) {
        free(content);
        *error = pi_strdup("Binary files containing NUL bytes are not supported");
        free(path);
        return -1;
    }
    size_t line_count = 0;
    line_view_t *lines = split_lines(content, len, &line_count);
    size_t start = (size_t)(offset - 1);
    if (start >= line_count) {
        *error = pi_asprintf("Offset %lld is beyond end of file (%zu lines total)", offset, line_count);
        free(lines);
        free(content);
        free(path);
        return -1;
    }
    size_t end = has_limit ? start + (size_t)limit : line_count;
    if (end > line_count) end = line_count;
    pi_buf_t selected;
    pi_buf_init(&selected);
    for (size_t i = start; i < end; ++i) {
        if (i > start) pi_buf_append_char(&selected, '\n');
        pi_buf_append_n(&selected, lines[i].ptr, lines[i].len);
    }
    size_t selected_lines = end - start;
    bool truncated = false;
    if (selected_lines > TOOL_MAX_LINES || selected.len > TOOL_MAX_BYTES) {
        pi_buf_t head;
        pi_buf_init(&head);
        size_t used = 0;
        size_t kept_lines = 0;
        bool first_exceeds = false;
        for (size_t i = 0; i < selected_lines; ++i) {
            line_view_t line = lines[start + i];
            if (i == 0 && line.len > TOOL_MAX_BYTES) {
                first_exceeds = true;
                break;
            }
            size_t separator = i > 0 ? 1 : 0;
            if (kept_lines >= TOOL_MAX_LINES || used + line.len + separator > TOOL_MAX_BYTES) break;
            if (i > 0) pi_buf_append_char(&head, '\n');
            pi_buf_append_n(&head, line.ptr, line.len);
            used += line.len + separator;
            kept_lines++;
        }
        pi_buf_free(&selected);
        selected = head;
        truncated = true;
        char *notice = NULL;
        if (first_exceeds) {
            char size_str[32];
            format_size((long long)lines[start].len, size_str, sizeof(size_str));
            notice = pi_asprintf("[Line %zu is %s, exceeds 50.0KB limit. Use bash: sed -n '%zu p' %s | head -c 51200]",
                                 start + 1, size_str, start + 1, path);
        } else {
            notice = pi_asprintf("[Showing lines %zu-%zu of %zu%s. Use offset=%zu to continue.]",
                                 start + 1, start + kept_lines, line_count,
                                 used + 1 > TOOL_MAX_BYTES ? " (50.0KB limit)" : "", start + kept_lines + 1);
        }
        if (selected.len > 0) pi_buf_append(&selected, "\n\n");
        pi_buf_append(&selected, notice);
        free(notice);
    } else if (has_limit && end < line_count) {
        size_t remaining = line_count - end;
        if (selected.len > 0) pi_buf_append(&selected, "\n\n");
        pi_buf_appendf(&selected, "[%zu more lines in file. Use offset=%zu to continue.]", remaining, end + 1);
    }
    pi_ca_tool_result_set_text(result, pi_buf_cstr(&selected), false);
    if (truncated && result->details == NULL) {
        result->details = pi_json_new_object();
        pi_json_object_set_bool(result->details, "truncated", 1);
    }
    pi_buf_free(&selected);
    free(lines);
    free(content);
    free(path);
    return 0;
}

/* ---- write ---- */

static int tool_write(const pi_json *args, pi_ca_tool_context_t *ctx,
                      pi_ca_tool_result_t *result, char **error) {
    const char *path_arg = pi_json_value_string(args, "path", NULL);
    const char *content = pi_json_value_string(args, "content", NULL);
    if (path_arg == NULL || content == NULL) {
        *error = pi_strdup("write requires string path and content");
        return -1;
    }
    char *path = resolve_path(ctx, path_arg);
    char *dir = pi_path_dirname(path);
    pi_mkdir_p(dir);
    free(dir);
    if (pi_path_is_dir(path)) {
        *error = pi_asprintf("Path is a directory: %s", path_arg);
        free(path);
        return -1;
    }
    size_t len = 0;
    pi_json *value = pi_json_object_get(args, "content");
    if (value != NULL && value->type == PI_JSON_STRING) len = value->u.string.len;
    if (pi_write_file(path, content, len) != 0) {
        *error = pi_asprintf("Cannot write file: %s", path_arg);
        free(path);
        return -1;
    }
    char *message = pi_asprintf("Successfully wrote to %s", path_arg);
    pi_ca_tool_result_set_text(result, message, false);
    free(message);
    free(path);
    return 0;
}

/* ---- edit ---- */

typedef struct edit_op {
    char *old_text;
    size_t old_len;
    char *new_text;
    size_t new_len;
    size_t position;
} edit_op_t;

static int tool_edit(const pi_json *args, pi_ca_tool_context_t *ctx,
                     pi_ca_tool_result_t *result, char **error) {
    const char *path_arg = pi_json_value_string(args, "path", NULL);
    if (path_arg == NULL) { *error = pi_strdup("edit requires a string path"); return -1; }
    pi_json *mutable_args = (pi_json *)args;
    pi_json *edits = pi_json_object_get(mutable_args, "edits");
    if (edits != NULL && edits->type == PI_JSON_STRING) {
        char *perr = NULL;
        pi_json *parsed = pi_json_parse(edits->u.string.ptr, edits->u.string.len, &perr);
        free(perr);
        if (parsed != NULL) {
            pi_json_object_set(mutable_args, "edits", parsed);
            edits = parsed;
        }
    }
    if (edits != NULL && edits->type == PI_JSON_OBJECT) {
        pi_json *array = pi_json_new_array();
        pi_json_array_push(array, pi_json_copy(edits));
        pi_json_object_set(mutable_args, "edits", array);
        edits = pi_json_object_get(mutable_args, "edits");
    }
    const char *legacy_old = pi_json_value_string(args, "oldText", NULL);
    const char *legacy_new = pi_json_value_string(args, "newText", NULL);
    if (legacy_old != NULL && legacy_new != NULL) {
        if (edits == NULL || edits->type != PI_JSON_ARRAY) {
            edits = pi_json_new_array();
            pi_json_object_set(mutable_args, "edits", edits);
        }
        pi_json *entry = pi_json_new_object();
        pi_json_object_set_cstr(entry, "oldText", legacy_old);
        pi_json_object_set_cstr(entry, "newText", legacy_new);
        pi_json_array_push(edits, entry);
    }
    if (edits == NULL || edits->type != PI_JSON_ARRAY || edits->u.array.count == 0) {
        *error = pi_strdup("Edit tool input is invalid. edits must contain at least one replacement.");
        return -1;
    }
    char *path = resolve_path(ctx, path_arg);
    size_t len = 0;
    char *content = pi_read_file(path, &len);
    if (content == NULL) {
        *error = pi_asprintf("Cannot read file: %s", strerror(errno));
        free(path);
        return -1;
    }
    edit_op_t *ops = pi_malloc(edits->u.array.count * sizeof(edit_op_t));
    memset(ops, 0, sizeof(edit_op_t) * edits->u.array.count);
    size_t op_count = 0;
    bool failed = false;
    for (size_t i = 0; i < edits->u.array.count && !failed; ++i) {
        pi_json *entry = edits->u.array.items[i];
        const char *old_value = pi_json_value_string(entry, "oldText", NULL);
        const char *new_value = pi_json_value_string(entry, "newText", NULL);
        pi_json *old_json = pi_json_object_get(entry, "oldText");
        pi_json *new_json = pi_json_object_get(entry, "newText");
        if (old_value == NULL || new_value == NULL) {
            *error = pi_strdup("Each edit requires string oldText and newText");
            failed = true;
            break;
        }
        size_t old_len = old_json->u.string.len;
        size_t new_len = new_json->u.string.len;
        if (old_len == 0) {
            *error = pi_strdup("oldText cannot be empty");
            failed = true;
            break;
        }
        /* find occurrences in original content, must be exactly one */
        size_t found = (size_t)-1;
        int count = 0;
        for (size_t pos = 0; pos + old_len <= len; ++pos) {
            if (memcmp(content + pos, old_value, old_len) == 0) {
                found = pos;
                count++;
                pos += old_len - 1;
            }
        }
        if (count == 0) {
            *error = pi_asprintf("Could not find oldText in %s", path_arg);
            failed = true;
            break;
        }
        if (count > 1) {
            *error = pi_asprintf("Found multiple occurrences of oldText in %s; make it unique", path_arg);
            failed = true;
            break;
        }
        ops[op_count].old_text = pi_strndup(old_value, old_len);
        ops[op_count].old_len = old_len;
        ops[op_count].new_text = pi_strndup(new_value, new_len);
        ops[op_count].new_len = new_len;
        ops[op_count].position = found;
        op_count++;
    }
    if (!failed) {
        for (size_t i = 0; i < op_count && !failed; ++i) {
            for (size_t j = i + 1; j < op_count; ++j) {
                size_t a_start = ops[i].position;
                size_t a_end = a_start + ops[i].old_len;
                size_t b_start = ops[j].position;
                size_t b_end = b_start + ops[j].old_len;
                if (a_start < b_end && b_start < a_end) {
                    *error = pi_strdup("Edits overlap; merge nearby changes into one edit");
                    failed = true;
                    break;
                }
            }
        }
    }
    if (!failed) {
        for (size_t i = 0; i < op_count; ++i) {
            for (size_t j = i + 1; j < op_count; ++j) {
                if (ops[j].position < ops[i].position) {
                    edit_op_t tmp = ops[i];
                    ops[i] = ops[j];
                    ops[j] = tmp;
                }
            }
        }
        pi_buf_t out;
        pi_buf_init(&out);
        size_t cursor = 0;
        for (size_t i = 0; i < op_count; ++i) {
            pi_buf_append_n(&out, content + cursor, ops[i].position - cursor);
            pi_buf_append_n(&out, ops[i].new_text, ops[i].new_len);
            cursor = ops[i].position + ops[i].old_len;
        }
        pi_buf_append_n(&out, content + cursor, len - cursor);
        if (pi_write_file(path, out.data, out.len) != 0) {
            *error = pi_asprintf("Cannot write file: %s", path_arg);
            failed = true;
        } else {
            char *message = pi_asprintf("Successfully replaced %zu block(s) in %s.", op_count, path_arg);
            pi_ca_tool_result_set_text(result, message, false);
            free(message);
        }
        pi_buf_free(&out);
    }
    for (size_t i = 0; i < op_count; ++i) {
        free(ops[i].old_text);
        free(ops[i].new_text);
    }
    free(ops);
    free(content);
    free(path);
    return failed ? -1 : 0;
}

/* ---- bash ---- */

static char *truncate_tail(const char *text, size_t len, char **full_path, bool *truncated) {
    *truncated = false;
    *full_path = NULL;
    if (text == NULL) return pi_strdup("");
    size_t line_count = 0;
    for (size_t i = 0; i < len; ++i) if (text[i] == '\n') line_count++;
    if (line_count < TOOL_MAX_LINES && len <= TOOL_MAX_BYTES) {
        return pi_strndup(text, len);
    }
    *truncated = true;
    /* keep last 2000 lines or last 50KB */
    size_t keep_start = 0;
    if (line_count >= TOOL_MAX_LINES) {
        size_t lines_to_drop = line_count - TOOL_MAX_LINES + 1;
        size_t seen = 0;
        for (size_t i = 0; i < len; ++i) {
            if (text[i] == '\n') {
                seen++;
                if (seen == lines_to_drop) { keep_start = i + 1; break; }
            }
        }
    }
    if (len - keep_start > TOOL_MAX_BYTES) {
        keep_start = len - TOOL_MAX_BYTES;
        while (keep_start < len && (((unsigned char)text[keep_start] & 0xC0) == 0x80)) keep_start++;
    }
    char *temp = pi_make_temp_file("pi-bash-");
    if (temp != NULL) {
        if (pi_write_file(temp, text, len) == 0) *full_path = pi_strdup(temp);
        free(temp);
    }
    pi_buf_t out;
    pi_buf_init(&out);
    pi_buf_append_n(&out, text + keep_start, len - keep_start);
    if (out.len > 0 && out.data[out.len - 1] != '\n') pi_buf_append_char(&out, '\n');
    pi_buf_append(&out, "\n[Output truncated]");
    char *result = pi_buf_steal(&out);
    return result;
}

static int run_shell_tool(const char *command, const char *shell_name, const char *cwd,
                          double timeout, pi_ca_tool_result_t *result, char **error) {
    (void)shell_name;
    if (command == NULL || command[0] == '\0') {
        *error = pi_strdup("bash command cannot be empty");
        return -1;
    }
    const char *shell = "/bin/bash";
    if (access(shell, X_OK) != 0) shell = "bash";
    const char *argv[] = {shell, "-c", command, NULL};
    uint64_t timeout_ms = timeout > 0 ? (uint64_t)(timeout * 1000.0) : 0;
    uint64_t start = pi_monotonic_ms();
    pi_exec_result_t exec;
    pi_exec_result_init(&exec);
    int rc = pi_exec_run(argv, cwd, NULL, 0, timeout_ms, &exec);
    uint64_t wall = pi_monotonic_ms() - start;
    pi_buf_t combined;
    pi_buf_init(&combined);
    if (exec.output != NULL) pi_buf_append_n(&combined, exec.output, exec.output_len);
    if (exec.error != NULL) pi_buf_append_n(&combined, exec.error, exec.error_len);
    char *full_path = NULL;
    bool truncated = false;
    char *text = truncate_tail(combined.data != NULL ? combined.data : "", combined.len, &full_path, &truncated);
    pi_buf_free(&combined);
    bool timed_out = rc == -2 || exec.timed_out;
    if (timed_out) {
        pi_buf_t message;
        pi_buf_init(&message);
        if (text != NULL && text[0] != '\0') { pi_buf_append(&message, text); pi_buf_append(&message, "\n\n"); }
        pi_buf_appendf(&message, "Command timed out after %.3g seconds", timeout);
        char *final = pi_buf_steal(&message);
        pi_ca_tool_result_set_text(result, final, true);
        *error = pi_asprintf("Command timed out after %.3g seconds", timeout);
        free(final);
    } else {
        pi_buf_t message;
        pi_buf_init(&message);
        pi_buf_append(&message, text);
        if (exec.exit_code != 0) {
            if (message.len > 0) pi_buf_append(&message, "\n\n");
            pi_buf_appendf(&message, "Command exited with code %d", exec.exit_code);
        }
        if (message.len == 0) pi_buf_append(&message, "(no output)");
        pi_ca_tool_result_set_text(result, pi_buf_cstr(&message), exec.exit_code != 0);
        pi_buf_free(&message);
    }
    pi_json_free(result->details);
    result->details = pi_json_new_object();
    pi_json *structured = pi_json_new_object();
    pi_json_object_set_cstr(structured, "output", text != NULL ? text : "");
    pi_json_object_set_bool(structured, "truncated", truncated);
    if (full_path != NULL) pi_json_object_set_cstr(structured, "full_output_path", full_path);
    pi_json_object_set_int(structured, "exit_code", timed_out ? -1 : exec.exit_code);
    pi_json_object_set_double(structured, "wall_time_seconds", (double)wall / 1000.0);
    pi_json_object_set(result->details, "structuredContent", structured);
    free(full_path);
    free(text);
    pi_exec_result_free(&exec);
    (void)timed_out;
    return 0;
}

static int tool_bash(const pi_json *args, pi_ca_tool_context_t *ctx,
                     pi_ca_tool_result_t *result, char **error) {
    const char *command = pi_json_value_string(args, "command", NULL);
    if (command == NULL) { *error = pi_strdup("bash requires a string command"); return -1; }
    double timeout = arg_double(args, "timeout", 0.0);
    if (pi_json_has(args, "timeout") && (timeout <= 0.0 || !isfinite(timeout))) {
        *error = pi_strdup("bash timeout must be finite and positive");
        return -1;
    }
    const char *cwd = ctx != NULL && ctx->cwd != NULL ? ctx->cwd : ".";
    return run_shell_tool(command, "bash", cwd, timeout, result, error);
}

static int tool_powershell(const pi_json *args, pi_ca_tool_context_t *ctx,
                           pi_ca_tool_result_t *result, char **error) {
    const char *command = pi_json_value_string(args, "command", NULL);
    if (command == NULL) { *error = pi_strdup("powershell requires a string command"); return -1; }
    const char *argv[] = {"pwsh", "-NoProfile", "-Command", command, NULL};
    pi_exec_result_t exec;
    pi_exec_result_init(&exec);
    int rc = pi_exec_run(argv, ctx != NULL && ctx->cwd != NULL ? ctx->cwd : ".", NULL, 0,
                         (uint64_t)(arg_double(args, "timeout", 0.0) * 1000.0), &exec);
    if (rc != 0 && exec.exit_code == 127) {
        pi_exec_result_free(&exec);
        *error = pi_strdup("PowerShell is only available on Windows or when pwsh is installed");
        return -1;
    }
    pi_buf_t out;
    pi_buf_init(&out);
    if (exec.output != NULL) pi_buf_append_n(&out, exec.output, exec.output_len);
    if (exec.error != NULL) pi_buf_append_n(&out, exec.error, exec.error_len);
    pi_ca_tool_result_set_text(result, pi_buf_cstr(&out), exec.exit_code != 0);
    pi_buf_free(&out);
    pi_exec_result_free(&exec);
    return 0;
}

/* ---- glob & file traversal ---- */

static bool match_component(const char *pattern, const char *text) {
    const char *p = pattern;
    const char *t = text;
    const char *star_p = NULL;
    const char *star_t = NULL;
    while (*t != '\0') {
        if (*p == '?' || *p == *t) {
            p++;
            t++;
        } else if (*p == '*') {
            star_p = p++;
            star_t = t;
        } else if (star_p != NULL) {
            p = star_p + 1;
            t = ++star_t;
        } else {
            return false;
        }
    }
    while (*p == '*') p++;
    return *p == '\0';
}

static bool glob_segments(const char *pattern, const char *path) {
    if (*pattern == '\0') return *path == '\0';
    if (strncmp(pattern, "**", 2) == 0) {
        const char *rest = pattern + 2;
        if (*rest == '/') rest++;
        if (glob_segments(rest, path)) return true;
        for (const char *p = path; *p != '\0'; ++p) {
            if (*p == '/' && glob_segments(rest, p + 1)) return true;
        }
        return false;
    }
    const char *p_end = strchr(pattern, '/');
    const char *t_end = strchr(path, '/');
    if (p_end == NULL) {
        if (t_end != NULL) return false;
        return match_component(pattern, path);
    }
    if (t_end == NULL) return false;
    size_t plen = (size_t)(p_end - pattern);
    size_t tlen = (size_t)(t_end - path);
    char *pcomp = pi_strndup(pattern, plen);
    char *tcomp = pi_strndup(path, tlen);
    bool match = match_component(pcomp, tcomp);
    free(pcomp);
    free(tcomp);
    if (!match) return false;
    return glob_segments(p_end + 1, t_end + 1);
}

static bool glob_match_path(const char *pattern, const char *relpath) {
    if (pattern == NULL || pattern[0] == '\0') return true;
    while (pi_str_startswith(pattern, "./")) pattern += 2;
    if (strchr(pattern, '/') == NULL) {
        const char *base = strrchr(relpath, '/');
        base = base != NULL ? base + 1 : relpath;
        return match_component(pattern, base);
    }
    return glob_segments(pattern, relpath);
}

typedef struct ignore_rules {
    pi_strlist_t patterns;
    pi_strlist_t negated;
} ignore_rules_t;

static void load_ignore_file(const char *root, const char *filename, ignore_rules_t *rules) {
    char *path = pi_path_join(root, filename);
    char *text = pi_read_file(path, NULL);
    free(path);
    if (text == NULL) return;
    char *cursor = text;
    while (*cursor != '\0') {
        char *end = strchr(cursor, '\n');
        if (end != NULL) *end = '\0';
        char *line = pi_str_trim(cursor);
        if (line[0] != '\0' && line[0] != '#') {
            if (line[0] == '!') pi_strlist_push(&rules->negated, line + 1);
            else {
                if (line[0] == '/') line++;
                pi_strlist_push(&rules->patterns, line);
            }
        }
        if (end == NULL) break;
        cursor = end + 1;
    }
    free(text);
}

static ignore_rules_t load_ignores(const char *root) {
    ignore_rules_t rules;
    pi_strlist_init(&rules.patterns);
    pi_strlist_init(&rules.negated);
    load_ignore_file(root, ".gitignore", &rules);
    load_ignore_file(root, ".ignore", &rules);
    load_ignore_file(root, ".fdignore", &rules);
    return rules;
}

static bool path_ignored(const ignore_rules_t *rules, const char *relpath) {
    bool ignored = false;
    for (size_t i = 0; i < rules->patterns.count; ++i) {
        const char *pattern = rules->patterns.items[i];
        char *cloned = pi_strdup(pattern);
        bool dir_only = cloned[0] != '\0' && cloned[strlen(cloned) - 1] == '/';
        if (dir_only) cloned[strlen(cloned) - 1] = '\0';
        bool match = glob_match_path(cloned, relpath);
        if (!match && dir_only) {
            const char *prefix = relpath;
            if (pi_str_startswith(prefix, cloned) && prefix[strlen(cloned)] == '/') match = true;
        }
        if (!match && strchr(pattern, '/') == NULL) {
            const char *slash = strchr(relpath, '/');
            while (slash != NULL) {
                char *prefix = pi_strndup(relpath, (size_t)(slash - relpath));
                if (glob_match_path(cloned, prefix)) { match = true; }
                free(prefix);
                slash = strchr(slash + 1, '/');
            }
        }
        if (match) ignored = true;
        free(cloned);
    }
    for (size_t i = 0; i < rules->negated.count; ++i) {
        if (glob_match_path(rules->negated.items[i], relpath)) ignored = false;
    }
    return ignored;
}

static void walk_root(const char *root, const char *relative, const ignore_rules_t *rules,
                      bool include_dirs, pi_strlist_t *out, int limit) {
    if (limit > 0 && (int)out->count >= limit) return;
    char *full = relative[0] != '\0' ? pi_path_join(root, relative) : pi_strdup(root);
    DIR *dp = opendir(full);
    if (dp == NULL) { free(full); return; }
    pi_strlist_t names;
    pi_strlist_init(&names);
    struct dirent *entry;
    while ((entry = readdir(dp)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        if (strcmp(entry->d_name, ".git") == 0) continue;
        pi_strlist_push(&names, entry->d_name);
    }
    closedir(dp);
    pi_strlist_sort(&names);
    for (size_t i = 0; i < names.count; ++i) {
        if (limit > 0 && (int)out->count >= limit) break;
        char *child_rel = relative[0] != '\0' ? pi_path_join(relative, names.items[i]) : pi_strdup(names.items[i]);
        if (rules != NULL && path_ignored(rules, child_rel)) { free(child_rel); continue; }
        char *child_full = pi_path_join(full, names.items[i]);
        struct stat st;
        if (lstat(child_full, &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                if (include_dirs) pi_strlist_push(out, child_rel);
                walk_root(root, child_rel, rules, include_dirs, out, limit);
            } else if (S_ISREG(st.st_mode) || S_ISLNK(st.st_mode)) {
                pi_strlist_push(out, child_rel);
            }
        }
        free(child_full);
        free(child_rel);
    }
    pi_strlist_free(&names);
    free(full);
}

void pi_ca_collect_files(const char *root, pi_strlist_t *out, int limit) {
    if (root == NULL || root[0] == '\0' || out == NULL) return;
    ignore_rules_t rules = load_ignores(root);
    walk_root(root, "", &rules, true, out, limit);
    pi_strlist_free(&rules.patterns);
    pi_strlist_free(&rules.negated);
}

/* ---- grep ---- */

static bool search_file_grep(const char *path, const char *display, const char *regex_text,
                             bool literal, bool ignore_case, long long context,
                             long long limit, size_t *match_count, bool *limit_hit,
                             pi_buf_t *out) {
    size_t len = 0;
    char *content = pi_read_file(path, &len);
    if (content == NULL) return true;
    if (memchr(content, '\0', len) != NULL) { free(content); return true; }
    size_t line_count = 0;
    line_view_t *lines = split_lines(content, len, &line_count);
    bool *is_match = pi_malloc(line_count * sizeof(bool));
    memset(is_match, 0, line_count * sizeof(bool));
    regex_t regex;
    bool regex_ok = false;
    if (!literal) {
        int flags = REG_EXTENDED | REG_NOSUB | (ignore_case ? REG_ICASE : 0);
        regex_ok = regcomp(&regex, regex_text, flags) == 0;
    }
    for (size_t i = 0; i < line_count; ++i) {
        char *line = pi_strndup(lines[i].ptr, lines[i].len);
        bool matched = false;
        if (literal) {
            if (ignore_case) {
                char *l = pi_str_lower(line);
                char *p = pi_str_lower(regex_text);
                matched = strstr(l, p) != NULL;
                free(l);
                free(p);
            } else {
                matched = strstr(line, regex_text) != NULL;
            }
        } else if (regex_ok) {
            matched = regexec(&regex, line, 0, NULL, 0) == 0;
        }
        free(line);
        is_match[i] = matched;
    }
    bool *show = pi_malloc(line_count * sizeof(bool));
    memset(show, 0, line_count * sizeof(bool));
    for (size_t i = 0; i < line_count; ++i) {
        if (is_match[i]) {
            size_t start = i > (size_t)context ? i - (size_t)context : 0;
            size_t end = i + (size_t)context + 1;
            if (end > line_count) end = line_count;
            for (size_t j = start; j < end; ++j) show[j] = true;
        }
    }
    for (size_t i = 0; i < line_count; ++i) {
        if (!show[i]) continue;
        if (is_match[i]) {
            if (*limit_hit) break;
            if (limit > 0 && (long long)*match_count >= limit) {
                *limit_hit = true;
                break;
            }
            (*match_count)++;
            char *line_text = pi_strndup(lines[i].ptr, lines[i].len);
            char *trimmed = pi_utf8_truncate(line_text, GREP_MAX_LINE, "...");
            free(line_text);
            pi_buf_appendf(out, "%s:%zu: %s\n", display, i + 1, trimmed != NULL ? trimmed : "");
            free(trimmed);
        } else if (context > 0) {
            char *line_text = pi_strndup(lines[i].ptr, lines[i].len);
            char *trimmed = pi_utf8_truncate(line_text, GREP_MAX_LINE, "...");
            free(line_text);
            pi_buf_appendf(out, "%s-%zu- %s\n", display, i + 1, trimmed != NULL ? trimmed : "");
            free(trimmed);
        }
    }
    if (regex_ok) regfree(&regex);
    free(show);
    free(is_match);
    free(lines);
    free(content);
    return !*limit_hit;
}

static int tool_grep(const pi_json *args, pi_ca_tool_context_t *ctx,
                     pi_ca_tool_result_t *result, char **error) {
    const char *pattern = pi_json_value_string(args, "pattern", NULL);
    if (pattern == NULL) { *error = pi_strdup("grep requires a pattern"); return -1; }
    const char *search_path = arg_string(args, "path", ".");
    const char *glob = pi_json_value_string(args, "glob", NULL);
    bool ignore_case = arg_bool(args, "ignoreCase", false);
    bool literal = arg_bool(args, "literal", false);
    long long context = arg_int(args, "context", 0);
    long long limit = arg_int(args, "limit", 100);
    if (limit < 0) limit = 100;
    if (context < 0) context = 0;
    char *root = resolve_path(ctx, search_path);
    struct stat st;
    if (stat(root, &st) != 0) {
        *error = pi_asprintf("Path not found: %s", search_path);
        free(root);
        return -1;
    }
    if (!literal) {
        regex_t test;
        if (regcomp(&test, pattern, REG_EXTENDED | (ignore_case ? REG_ICASE : 0)) != 0) {
            *error = pi_asprintf("Invalid regular expression: %s", pattern);
            free(root);
            return -1;
        }
        regfree(&test);
    }
    pi_buf_t out;
    pi_buf_init(&out);
    size_t matches = 0;
    bool limit_hit = false;
    if (S_ISREG(st.st_mode)) {
        search_file_grep(root, search_path, pattern, literal, ignore_case, context, limit, &matches, &limit_hit, &out);
    } else if (S_ISDIR(st.st_mode)) {
        ignore_rules_t rules = load_ignores(root);
        pi_strlist_t files;
        pi_strlist_init(&files);
        walk_root(root, "", &rules, false, &files, 0);
        for (size_t i = 0; i < files.count && !limit_hit; ++i) {
            const char *rel = files.items[i];
            if (glob != NULL && !glob_match_path(glob, rel)) continue;
            char *full = pi_path_join(root, rel);
            search_file_grep(full, rel, pattern, literal, ignore_case, context, limit, &matches, &limit_hit, &out);
            free(full);
        }
        pi_strlist_free(&files);
        pi_strlist_free(&rules.patterns);
        pi_strlist_free(&rules.negated);
    } else {
        *error = pi_asprintf("Path is not a file or directory: %s", search_path);
        free(root);
        pi_buf_free(&out);
        return -1;
    }
    if (matches == 0 && !limit_hit) {
        pi_ca_tool_result_set_text(result, "No matches found", false);
    } else {
        if (limit_hit) pi_buf_appendf(&out, "\n[%lld matches limit reached]", limit);
        if (out.len > TOOL_MAX_BYTES) {
            out.len = TOOL_MAX_BYTES;
            out.data[out.len] = '\0';
            pi_buf_appendf(&out, "\n\n[Output truncated at 50.0KB]");
        }
        pi_ca_tool_result_set_text(result, pi_buf_cstr(&out), false);
    }
    pi_buf_free(&out);
    free(root);
    return 0;
}

/* ---- find ---- */

static int tool_find(const pi_json *args, pi_ca_tool_context_t *ctx,
                     pi_ca_tool_result_t *result, char **error) {
    const char *pattern = pi_json_value_string(args, "pattern", NULL);
    if (pattern == NULL) { *error = pi_strdup("find requires a pattern"); return -1; }
    const char *search_path = arg_string(args, "path", ".");
    long long limit = arg_int(args, "limit", 1000);
    if (limit <= 0) limit = 1000;
    char *root = resolve_path(ctx, search_path);
    if (!pi_path_is_dir(root)) {
        *error = pi_asprintf(pi_path_exists(root) ? "Not a directory: %s" : "Path not found: %s", search_path);
        free(root);
        return -1;
    }
    ignore_rules_t rules = load_ignores(root);
    pi_strlist_t all;
    pi_strlist_init(&all);
    walk_root(root, "", &rules, false, &all, 0);
    pi_buf_t out;
    pi_buf_init(&out);
    size_t count = 0;
    bool limit_hit = false;
    for (size_t i = 0; i < all.count; ++i) {
        const char *rel = all.items[i];
        if (!glob_match_path(pattern, rel)) continue;
        if ((long long)count >= limit) { limit_hit = true; break; }
        if (count > 0) pi_buf_append_char(&out, '\n');
        pi_buf_append(&out, rel);
        count++;
    }
    if (count == 0) {
        pi_ca_tool_result_set_text(result, "No files found matching pattern", false);
    } else {
        if (limit_hit) pi_buf_appendf(&out, "\n\n[%lld results limit reached]", limit);
        if (out.len > TOOL_MAX_BYTES) {
            out.len = TOOL_MAX_BYTES;
            out.data[out.len] = '\0';
            pi_buf_appendf(&out, "\n\n[Output truncated at 50.0KB]");
        }
        pi_ca_tool_result_set_text(result, pi_buf_cstr(&out), false);
    }
    pi_buf_free(&out);
    pi_strlist_free(&all);
    pi_strlist_free(&rules.patterns);
    pi_strlist_free(&rules.negated);
    free(root);
    return 0;
}

/* ---- ls ---- */

static int cmp_case_insensitive(const void *a, const void *b) {
    const char *const *left = a;
    const char *const *right = b;
    int rc = strcasecmp(*left, *right);
    if (rc != 0) return rc;
    return strcmp(*left, *right);
}

static int tool_ls(const pi_json *args, pi_ca_tool_context_t *ctx,
                   pi_ca_tool_result_t *result, char **error) {
    const char *search_path = arg_string(args, "path", ".");
    long long limit = arg_int(args, "limit", 500);
    if (limit <= 0) limit = 1;
    char *root = resolve_path(ctx, search_path);
    if (!pi_path_exists(root)) {
        *error = pi_asprintf("Path not found: %s", search_path);
        free(root);
        return -1;
    }
    if (!pi_path_is_dir(root)) {
        *error = pi_asprintf("Not a directory: %s", search_path);
        free(root);
        return -1;
    }
    DIR *dp = opendir(root);
    if (dp == NULL) {
        *error = pi_asprintf("Cannot read directory: %s", search_path);
        free(root);
        return -1;
    }
    pi_strlist_t entries;
    pi_strlist_init(&entries);
    struct dirent *entry;
    while ((entry = readdir(dp)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        pi_strlist_push(&entries, entry->d_name);
    }
    closedir(dp);
    if (entries.count > 1) qsort(entries.items, entries.count, sizeof(char *), cmp_case_insensitive);
    pi_buf_t out;
    pi_buf_init(&out);
    if (entries.count == 0) pi_buf_append(&out, "(empty directory)");
    size_t shown = 0;
    for (size_t i = 0; i < entries.count; ++i) {
        if ((long long)shown >= limit) break;
        if (shown > 0) pi_buf_append_char(&out, '\n');
        char *child = pi_path_join(root, entries.items[i]);
        struct stat st;
        bool is_dir = lstat(child, &st) == 0 && S_ISDIR(st.st_mode);
        free(child);
        pi_buf_append(&out, entries.items[i]);
        if (is_dir) pi_buf_append_char(&out, '/');
        shown++;
    }
    if ((long long)shown < (long long)entries.count) pi_buf_appendf(&out, "\n\n[%lld entries limit reached]", limit);
    if (out.len > TOOL_MAX_BYTES) {
        out.len = TOOL_MAX_BYTES;
        out.data[out.len] = '\0';
        pi_buf_appendf(&out, "\n\n[Output truncated at 50.0KB]");
    }
    pi_ca_tool_result_set_text(result, pi_buf_cstr(&out), false);
    pi_buf_free(&out);
    pi_strlist_free(&entries);
    free(root);
    return 0;
}

/* ---- codemode / tool_search ---- */

static void codemode_convert_result(const char *name, pi_json *content, pi_json *details,
                                    bool is_err, pi_json **out_result, char **error) {
    pi_json *structured = details != NULL ? pi_json_object_get(details, "structuredContent") : NULL;
    if (structured != NULL) {
        *out_result = pi_json_copy(structured);
    } else if (content != NULL && content->type == PI_JSON_ARRAY) {
        pi_buf_t text;
        pi_buf_init(&text);
        const pi_json *image = NULL;
        for (size_t i = 0; i < content->u.array.count; ++i) {
            pi_json *block = content->u.array.items[i];
            const char *type = pi_json_value_string(block, "type", "");
            if (strcmp(type, "text") == 0) {
                if (text.len > 0) pi_buf_append_char(&text, '\n');
                pi_buf_append(&text, pi_json_value_string(block, "text", ""));
            } else if (strcmp(type, "image") == 0) image = block;
        }
        if (image != NULL) {
            pi_json *result_obj = pi_json_new_object();
            pi_json_object_set_cstr(result_obj, "type", "image");
            pi_json_object_set_cstr(result_obj, "data", pi_json_value_string(image, "data", ""));
            pi_json_object_set_cstr(result_obj, "mimeType", pi_json_value_string(image, "mimeType", "image/png"));
            pi_json_object_set_cstr(result_obj, "note", pi_buf_cstr(&text));
            *out_result = result_obj;
        } else {
            *out_result = pi_json_new_cstr(pi_buf_cstr(&text));
        }
        pi_buf_free(&text);
    } else {
        *out_result = pi_json_new_cstr("");
    }
    bool bash_structured = strcmp(name, "bash") == 0 && structured != NULL;
    if (is_err && !bash_structured) {
        *error = pi_strdup("Tool call failed");
        pi_json_free(*out_result);
        *out_result = NULL;
    }
}

static int codemode_tool_cb(const char *name, const pi_json *args, pi_json **out_result,
                            char **error, void *user_data) {
    pi_ca_tool_context_t *ctx = user_data;
    if (strcmp(name, "codemode") == 0) {
        *error = pi_strdup("Scripts cannot call codemode");
        return -1;
    }
    if (pi_ca_tools_find(name) == NULL && ctx != NULL && ctx->call_tool != NULL) {
        pi_json *content = NULL;
        pi_json *details = NULL;
        bool is_err = false;
        int rc = ctx->call_tool(name, args, &content, &details, &is_err, ctx->tool_user_data);
        if (rc != 0) {
            pi_json_free(content);
            pi_json_free(details);
            *error = pi_strdup("Tool call failed");
            return -1;
        }
        codemode_convert_result(name, content, details, is_err, out_result, error);
        pi_json_free(content);
        pi_json_free(details);
        return *error != NULL ? -1 : 0;
    }
    pi_ca_tool_result_t nested;
    pi_ca_tool_result_init(&nested);
    char *nested_error = NULL;
    int rc = pi_ca_tools_execute(name, args, ctx, &nested, &nested_error);
    if (rc != 0 || nested_error != NULL) {
        *error = pi_strdup(nested_error != NULL ? nested_error : "Tool call failed");
        free(nested_error);
        pi_ca_tool_result_free(&nested);
        return -1;
    }
    codemode_convert_result(name, nested.content, nested.details, nested.is_error, out_result, error);
    pi_ca_tool_result_free(&nested);
    return *error != NULL ? -1 : 0;
}
static int tool_codemode(const pi_json *args, pi_ca_tool_context_t *ctx,
                         pi_ca_tool_result_t *result, char **error) {
    const char *code = pi_json_value_string(args, "code", NULL);
    if (code == NULL) {
        pi_json *c = pi_json_object_get(args, "script");
        if (c != NULL && c->type == PI_JSON_STRING) code = c->u.string.ptr;
    }
    if (code == NULL) { *error = pi_strdup("codemode requires a string code"); return -1; }
    bool borrowed_tools = ctx != NULL && ctx->all_tools != NULL;
    pi_json *tools = borrowed_tools ? (pi_json *)ctx->all_tools : pi_ca_tools_definitions(NULL, NULL);
    pi_codemode_context_t context;
    memset(&context, 0, sizeof(context));
    context.call_tool = codemode_tool_cb;
    context.user_data = ctx;
    context.tools = tools;
    context.store = ctx != NULL ? ctx->codemode_store : NULL;
    bool owned_store = context.store == NULL;
    if (context.store == NULL) context.store = pi_json_new_object();
    pi_codemode_result_t code_result;
    char *code_error = NULL;
    int rc = pi_codemode_run(code, &context, &code_result, &code_error);
    pi_ca_tool_result_set_text(result, code_result.text != NULL ? code_result.text : "", rc != 0);
    if (!borrowed_tools) pi_json_free(tools);
    if (owned_store) pi_json_free(context.store);
    pi_json_free(code_result.details);
    free(code_result.text);
    if (rc != 0) {
        *error = pi_strdup(code_error != NULL ? code_error : "Script failed");
        free(code_error);
        return -1;
    }
    free(code_error);
    return 0;
}

static int tool_tool_search(const pi_json *args, pi_ca_tool_context_t *ctx,
                            pi_ca_tool_result_t *result, char **error) {
    (void)ctx;
    const char *query = pi_json_value_string(args, "query", NULL);
    if (query == NULL) { *error = pi_strdup("tool_search requires a query"); return -1; }
    long long limit = arg_int(args, "limit", 8);
    if (limit <= 0) limit = 8;
    size_t count = 0;
    const pi_ca_tool_def_t *tools = pi_ca_tools_all(&count);
    pi_buf_t out;
    pi_buf_init(&out);
    size_t found = 0;
    for (size_t i = 0; i < count && (long long)found < limit; ++i) {
        char *hay = pi_asprintf("%s %s", tools[i].name, tools[i].description);
        char *lower_hay = pi_str_lower(hay);
        char *lower_q = pi_str_lower(query);
        free(hay);
        bool match = strstr(lower_hay, lower_q) != NULL;
        if (!match) {
            FuzzyMatch fuzzy = pi_fuzzy_match(lower_q, lower_hay);
            match = fuzzy.matches;
        }
        free(lower_hay);
        free(lower_q);
        if (!match) continue;
        if (found > 0) pi_buf_append_char(&out, '\n');
        pi_buf_appendf(&out, "- %s: %s", tools[i].name, tools[i].description);
        found++;
    }
    if (found == 0) pi_buf_append(&out, "No matching tools");
    pi_ca_tool_result_set_text(result, pi_buf_cstr(&out), false);
    pi_buf_free(&out);
    return 0;
}

static const pi_ca_tool_def_t TOOLS[] = {
    {"read",
     "Read the contents of a file. Supports text files and images (jpg, png, gif, webp, bmp). Images are sent as attachments. For text files, output is truncated to 2000 lines or 50KB (whichever is hit first). Use offset/limit for large files. When you need the full file, continue with offset until complete.",
     "Read file contents", "Use read to examine files instead of cat or sed.", SCHEMA_READ, tool_read, false, true},
    {"bash",
     "Execute a bash command in the current working directory. Returns stdout and stderr. Output is truncated to last 2000 lines or 50KB (whichever is hit first). If truncated, full output is saved to a temp file. Optionally provide a timeout in seconds.",
     "Execute bash commands (ls, grep, find, etc.)", "You can inspect PI_* environment variables for current model and session details.", SCHEMA_BASH, tool_bash, false, true},
    {"edit",
     "Edit a single file using exact text replacement. Every edits[].oldText must match a unique, non-overlapping region of the original file. If two changes affect the same block or nearby lines, merge them into one edit instead of emitting overlapping edits. Do not include large unchanged regions just to connect distant changes.",
     "Make precise file edits with exact text replacement, including multiple disjoint edits in one call",
     "Use edit for targeted changes. Batch changes to one file in a single call.\nEach edits[].oldText must exactly and uniquely match the original file. Keep matches short and non-overlapping; merge nearby changes without including large unchanged regions.",
     SCHEMA_EDIT, tool_edit, false, true},
    {"write",
     "Write content to a file. Creates the file if it doesn't exist, overwrites if it does. Automatically creates parent directories.",
     "Create or overwrite files", "Use write only for new files or complete rewrites.", SCHEMA_WRITE, tool_write, false, true},
    {"grep",
     "Search file contents for a pattern. Returns matching lines with file paths and line numbers. Respects .gitignore. Output is truncated to 100 matches or 50KB (whichever is hit first). Long lines are truncated to 500 chars.",
     "Search file contents for patterns (respects .gitignore)", "", SCHEMA_GREP, tool_grep, false, false},
    {"find",
     "Search for files by glob pattern. Returns matching file paths relative to the search directory. Respects .gitignore. Output is truncated to 1000 results or 50KB (whichever is hit first).",
     "Find files by glob pattern (respects .gitignore)", "", SCHEMA_FIND, tool_find, false, false},
    {"ls",
     "List directory contents. Returns entries sorted alphabetically, with '/' suffix for directories. Includes dotfiles. Output is truncated to 500 entries or 50KB (whichever is hit first).",
     "List directory contents", "", SCHEMA_LS, tool_ls, false, false},
    {"powershell",
     "Execute a PowerShell command in the current working directory. Returns stdout and stderr. Output is truncated to last 2000 lines or 50KB (whichever is hit first). If truncated, full output is saved to a temp file. Optionally provide a timeout in seconds.",
     "Execute PowerShell commands", "You can inspect PI_* environment variables for current model and session details.", SCHEMA_POWERSHELL, tool_powershell, false, true},
    {"codemode", "Run JavaScript in a sandbox: the input is the raw body of an async function (not JSON, no code fence). Tools are `await tools.<name>(args)`; only what you `return` or `text()` comes back, so filter, join and count inside the script.",
     "Run JavaScript that calls other tools", "Use codemode to batch independent tool calls (Promise.allSettled), chain them, or filter large output, instead of many separate calls.", SCHEMA_CODEMODE, tool_codemode, true, false},
    {"tool_search", "# Tool discovery\n\nSearches over deferred tool metadata with BM25 and exposes matching tools for the next model call.\n\nSome of the tools, such as tools of MCP servers, may not have been provided to you upfront, and you should use this tool (`tool_search`) to search for the required tools. For MCP tool discovery, always use `tool_search`.",
     "Search for tools that are not loaded yet and load the matches", "", SCHEMA_TOOL_SEARCH, tool_tool_search, true, false}
};

const pi_ca_tool_def_t *pi_ca_tools_all(size_t *count) {
    if (count != NULL) *count = sizeof(TOOLS) / sizeof(TOOLS[0]);
    return TOOLS;
}

const pi_ca_tool_def_t *pi_ca_tools_find(const char *name) {
    if (name == NULL) return NULL;
    size_t count = 0;
    const pi_ca_tool_def_t *tools = pi_ca_tools_all(&count);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(tools[i].name, name) == 0) return &tools[i];
    }
    return NULL;
}

int pi_ca_tools_execute(const char *name, const pi_json *args, pi_ca_tool_context_t *context,
                        pi_ca_tool_result_t *result, char **error) {
    pi_ca_tool_result_init(result);
    if (error != NULL) *error = NULL;
    const pi_ca_tool_def_t *tool = pi_ca_tools_find(name);
    if (tool == NULL) {
        if (error != NULL) *error = pi_asprintf("Tool not found: %s", name);
        return -1;
    }
    pi_json *empty = NULL;
    if (args == NULL) {
        empty = pi_json_new_object();
        args = empty;
    }
    char *tool_error = NULL;
    int rc = tool->run(args, context, result, &tool_error);
    pi_json_free(empty);
    if (tool_error != NULL) {
        if (result->content == NULL || result->content->u.array.count == 0) {
            pi_ca_tool_result_set_text(result, tool_error, true);
        } else {
            result->is_error = true;
        }
        if (error != NULL) *error = tool_error;
        else free(tool_error);
        return -1;
    }
    return rc;
}

/* ---- selection ---- */

void pi_ca_tool_selection_default(pi_ca_tool_selection_t *selection) {
    memset(selection, 0, sizeof(*selection));
    selection->read = true;
    selection->write = true;
    selection->edit = true;
    selection->bash = true;
}

int pi_ca_tool_selection_disable_all(pi_ca_tool_selection_t *selection) {
    memset(selection, 0, sizeof(*selection));
    return 0;
}

int pi_ca_tool_selection_disable_builtin(pi_ca_tool_selection_t *selection) {
    selection->read = false;
    selection->write = false;
    selection->edit = false;
    selection->bash = false;
    selection->powershell = false;
    selection->grep = false;
    selection->find = false;
    selection->ls = false;
    return 0;
}

static bool *selection_field(pi_ca_tool_selection_t *selection, const char *name) {
    if (strcmp(name, "read") == 0) return &selection->read;
    if (strcmp(name, "write") == 0) return &selection->write;
    if (strcmp(name, "edit") == 0) return &selection->edit;
    if (strcmp(name, "bash") == 0) return &selection->bash;
    if (strcmp(name, "powershell") == 0) return &selection->powershell;
    if (strcmp(name, "grep") == 0) return &selection->grep;
    if (strcmp(name, "find") == 0) return &selection->find;
    if (strcmp(name, "ls") == 0) return &selection->ls;
    if (strcmp(name, "codemode") == 0) return &selection->codemode;
    if (strcmp(name, "tool_search") == 0) return &selection->tool_search;
    return NULL;
}

bool pi_ca_tool_selection_enabled(const pi_ca_tool_selection_t *selection, const char *name) {
    pi_ca_tool_selection_t copy = *selection;
    bool *field = selection_field(&copy, name);
    return field != NULL && *field;
}

static bool tool_pattern_match(const char *pattern, const char *name) {
    return match_component(pattern, name);
}

int pi_ca_tool_selection_apply(pi_ca_tool_selection_t *selection, const char *list, bool replace, char **error) {
    if (list == NULL) return 0;
    pi_strlist_t tokens = pi_str_split(list, ",");
    bool has_plain = false;
    for (size_t i = 0; i < tokens.count; ++i) {
        char *token = pi_str_trim(tokens.items[i]);
        if (token[0] != '+' && token[0] != '-') has_plain = true;
    }
    bool has_signed = false;
    for (size_t i = 0; i < tokens.count; ++i) {
        char *token = pi_str_trim(tokens.items[i]);
        if (token[0] == '+' || token[0] == '-') has_signed = true;
    }
    if (has_plain && has_signed) {
        if (error != NULL) *error = pi_strdup("Invalid tool selection list: cannot mix plain names with +name/-name entries");
        pi_strlist_free(&tokens);
        return -1;
    }
    if (tokens.count == 0 && replace) {
        memset(selection, 0, sizeof(*selection));
        pi_strlist_free(&tokens);
        return 0;
    }
    if (has_plain && replace) memset(selection, 0, sizeof(*selection));
    for (size_t i = 0; i < tokens.count; ++i) {
        char *token = pi_str_trim(tokens.items[i]);
        if (token[0] == '\0') continue;
        bool add = true;
        char *name = token;
        if (token[0] == '+') { name = token + 1; }
        else if (token[0] == '-') { add = false; name = token + 1; }
        if (has_signed) {
            bool *field = selection_field(selection, name);
            if (field != NULL) *field = add;
            continue;
        }
        size_t count = 0;
        const pi_ca_tool_def_t *tools = pi_ca_tools_all(&count);
        for (size_t t = 0; t < count; ++t) {
            if (tool_pattern_match(name, tools[t].name)) {
                bool *field = selection_field(selection, tools[t].name);
                if (field != NULL) *field = true;
            }
        }
    }
    pi_strlist_free(&tokens);
    return 0;
}

int pi_ca_tool_selection_exclude(pi_ca_tool_selection_t *selection, const char *list) {
    if (list == NULL) return 0;
    pi_strlist_t tokens = pi_str_split(list, ",");
    size_t count = 0;
    const pi_ca_tool_def_t *tools = pi_ca_tools_all(&count);
    for (size_t i = 0; i < tokens.count; ++i) {
        char *token = pi_str_trim(tokens.items[i]);
        if (token[0] == '\0') continue;
        for (size_t t = 0; t < count; ++t) {
            if (tool_pattern_match(token, tools[t].name)) {
                bool *field = selection_field(selection, tools[t].name);
                if (field != NULL) *field = false;
            }
        }
    }
    pi_strlist_free(&tokens);
    return 0;
}

pi_json *pi_ca_tools_definitions(const pi_ca_tool_selection_t *selection, size_t *out_count) {
    pi_json *definitions = pi_json_new_array();
    size_t count = 0;
    const pi_ca_tool_def_t *tools = pi_ca_tools_all(&count);
    for (size_t i = 0; i < count; ++i) {
        if (selection != NULL && !pi_ca_tool_selection_enabled(selection, tools[i].name)) continue;
        pi_json *entry = pi_json_new_object();
        pi_json_object_set_cstr(entry, "name", tools[i].name);
        pi_json_object_set_cstr(entry, "description", tools[i].description);
        char *perr = NULL;
        pi_json *params = pi_json_parse(tools[i].parameters_json, strlen(tools[i].parameters_json), &perr);
        free(perr);
        pi_json_object_set(entry, "parameters", params != NULL ? params : pi_json_new_object());
        if (tools[i].constrained_sampling) {
            pi_json *sampling = pi_json_new_object();
            pi_json_object_set_cstr(sampling, "type", "json_schema");
            pi_json_object_set_cstr(sampling, "strict", "prefer");
            pi_json_object_set(entry, "constrainedSampling", sampling);
        }
        pi_json_array_push(definitions, entry);
    }
    if (out_count != NULL) *out_count = definitions->u.array.count;
    return definitions;
}
