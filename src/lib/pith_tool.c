/**
 * @file pith_tool.c
 * @brief Built-in tool implementations
 *
 * Tool arguments are JSON objects, matching the pi tool contract. The read,
 * bash, grep, find and ls tools also accept their historical raw-string form.
 */

#define _POSIX_C_SOURCE 200809L

#include "pith/pith.h"
#include "pith/pith_tool.h"
#include "pith/pith_util.h"
#include "pith/base/json.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef PITH_PLATFORM_POSIX
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#endif

#define TOOL_READ_MAX_LINES 2000U
#define TOOL_OUTPUT_MAX_BYTES (50U * 1024U)
#define TOOL_PROCESS_MAX_BYTES (16U * 1024U * 1024U)
#define TOOL_DEFAULT_GREP_LIMIT 100LL
#define TOOL_DEFAULT_FIND_LIMIT 1000LL
#define TOOL_DEFAULT_LS_LIMIT 500LL
#define TOOL_GREP_MAX_LINE_LENGTH 500U

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} tool_buffer_t;

static void buffer_free(tool_buffer_t *buffer) {
    free(buffer->data);
    buffer->data = NULL;
    buffer->len = 0;
    buffer->cap = 0;
}

static int buffer_reserve(tool_buffer_t *buffer, size_t extra) {
    if (extra > SIZE_MAX - buffer->len - 1U) {
        return 0;
    }
    size_t needed = buffer->len + extra + 1U;
    if (needed <= buffer->cap) {
        return 1;
    }

    size_t capacity = buffer->cap != 0U ? buffer->cap : 256U;
    while (capacity < needed) {
        if (capacity > SIZE_MAX / 2U) {
            capacity = needed;
            break;
        }
        capacity *= 2U;
    }
    char *data = (char *)realloc(buffer->data, capacity);
    if (data == NULL) {
        return 0;
    }
    buffer->data = data;
    buffer->cap = capacity;
    return 1;
}

static int buffer_append(tool_buffer_t *buffer, const char *data, size_t len) {
    if (len == 0U) {
        return 1;
    }
    if (!buffer_reserve(buffer, len)) {
        return 0;
    }
    memcpy(buffer->data + buffer->len, data, len);
    buffer->len += len;
    buffer->data[buffer->len] = '\0';
    return 1;
}

static int buffer_append_string(tool_buffer_t *buffer, const char *text) {
    return buffer_append(buffer, text, strlen(text));
}

static char *buffer_finish(tool_buffer_t *buffer) {
    if (!buffer_reserve(buffer, 0U)) {
        return NULL;
    }
    if (buffer->data == NULL) {
        buffer->data = (char *)malloc(1U);
        if (buffer->data == NULL) {
            return NULL;
        }
        buffer->cap = 1U;
    }
    buffer->data[buffer->len] = '\0';
    return buffer->data;
}

static char *string_printf(const char *format, ...) {
    va_list args;
    va_list copy;
    va_start(args, format);
    va_copy(copy, args);
    int length = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    if (length < 0) {
        va_end(args);
        return NULL;
    }
    char *result = (char *)malloc((size_t)length + 1U);
    if (result != NULL) {
        (void)vsnprintf(result, (size_t)length + 1U, format, args);
    }
    va_end(args);
    return result;
}

static char *format_size_string(size_t bytes) {
    if (bytes < 1024U) {
        return string_printf("%zuB", bytes);
    }
    if (bytes < 1024U * 1024U) {
        return string_printf("%.1fKB", (double)bytes / 1024.0);
    }
    return string_printf("%.1fMB", (double)bytes / (1024.0 * 1024.0));
}

static pith_tool_result_t *tool_error(const char *message);

static int append_output_notice(tool_buffer_t *buffer, const char *notice) {
    return buffer_append_string(buffer, "\n\n") &&
           buffer_append_string(buffer, notice);
}

static int append_output_notice_pair(tool_buffer_t *buffer, const char *first,
                                     const char *second) {
    char *notice = NULL;
    if (first != NULL && second != NULL) {
        notice = string_printf("[%s. %s]", first, second);
    } else if (first != NULL || second != NULL) {
        notice = string_printf("[%s]", first != NULL ? first : second);
    }
    int ok = notice == NULL ? first == NULL && second == NULL
                            : append_output_notice(buffer, notice);
    free(notice);
    return ok;
}

static int truncate_output_bytes(tool_buffer_t *buffer, int *was_truncated) {
    if (buffer->len <= TOOL_OUTPUT_MAX_BYTES) {
        return 1;
    }
    *was_truncated = 1;
    /* Like truncateHead, retain complete lines only. A first line larger than
     * the cap produces an empty result rather than a partial line. */
    size_t read_position = 0U;
    size_t write_position = 0U;
    size_t lines = 0U;
    while (read_position < buffer->len) {
        const char *line = buffer->data + read_position;
        size_t available = buffer->len - read_position;
        const char *newline = (const char *)memchr(line, '\n', available);
        size_t line_len = newline != NULL ? (size_t)(newline - line) : available;
        size_t separator = lines > 0U ? 1U : 0U;
        if (line_len > TOOL_OUTPUT_MAX_BYTES - separator ||
            write_position > TOOL_OUTPUT_MAX_BYTES - line_len - separator) {
            break;
        }
        if (separator > 0U) {
            buffer->data[write_position++] = '\n';
        }
        if (line_len > 0U) {
            memmove(buffer->data + write_position, line, line_len);
            write_position += line_len;
        }
        ++lines;
        if (newline == NULL) {
            break;
        }
        read_position = (size_t)(newline - buffer->data) + 1U;
    }
    buffer->len = write_position;
    buffer->data[write_position] = '\0';
    return 1;
}

static size_t read_logical_lines(const tool_buffer_t *buffer);

static int bash_line_is_blank(const char *text, size_t len) {
    for (size_t i = 0U; i < len; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\v' && c != '\f') {
            return 0;
        }
    }
    return 1;
}

/* Bash displays the tail of its output. Keep at most 2000 complete lines
 * and 50 KiB, with the same partial-last-line edge case for a single
 * over-long line. The input is expected to be valid UTF-8. */
static int bash_tail_truncate(const tool_buffer_t *input, tool_buffer_t *output,
                              int *partial_line) {
    size_t total_lines = read_logical_lines(input);
    if (total_lines <= TOOL_READ_MAX_LINES && input->len <= TOOL_OUTPUT_MAX_BYTES) {
        return buffer_append(output, input->data, input->len);
    }

    size_t starts[TOOL_READ_MAX_LINES];
    size_t lengths[TOOL_READ_MAX_LINES];
    size_t ring_count = 0U;
    size_t ring_start = 0U;
    size_t position = 0U;
    while (position < input->len) {
        const char *line = input->data + position;
        size_t available = input->len - position;
        const char *newline = (const char *)memchr(line, '\n', available);
        size_t line_len = newline != NULL ? (size_t)(newline - line) : available;
        size_t index;
        if (ring_count < TOOL_READ_MAX_LINES) {
            index = ring_count;
            ++ring_count;
        } else {
            index = ring_start;
            ring_start = (ring_start + 1U) % TOOL_READ_MAX_LINES;
        }
        starts[index] = position;
        lengths[index] = line_len;
        if (newline == NULL) {
            break;
        }
        position = (size_t)(newline - input->data) + 1U;
        /* A final newline terminates the last logical line; it does not
         * create an additional empty line. */
        if (position == input->len) {
            break;
        }
    }

    size_t selected_count = 0U;
    size_t selected_bytes = 0U;
    size_t selected_start = ring_start;
    int selected_all_blank = 1;
    size_t partial_offset = 0U;
    size_t partial_len = 0U;
    *partial_line = 0;
    for (size_t offset = 0U; offset < ring_count; ++offset) {
        size_t index = (ring_start + ring_count - 1U - offset) % TOOL_READ_MAX_LINES;
        size_t separator = selected_count > 0U ? 1U : 0U;
        size_t line_len = lengths[index];
        if (line_len > TOOL_OUTPUT_MAX_BYTES - separator ||
            selected_bytes > TOOL_OUTPUT_MAX_BYTES - (line_len + separator)) {
            size_t remaining = 0U;
            if (selected_bytes <= TOOL_OUTPUT_MAX_BYTES - separator) {
                remaining = TOOL_OUTPUT_MAX_BYTES - selected_bytes - separator;
            }
            if (selected_count == 0U ||
                (!bash_line_is_blank(input->data + starts[index], line_len) &&
                 selected_all_blank && remaining > 0U)) {
                /* Keep the end of an over-long line when nothing or only
                 * blank lines follow it, rather than returning just blanks. */
                size_t tail = line_len - remaining;
                while (tail < line_len &&
                       (((unsigned char)input->data[starts[index] + tail] & 0xC0U) == 0x80U)) {
                    ++tail;
                }
                *partial_line = 1;
                partial_offset = starts[index] + tail;
                partial_len = line_len - tail;
            }
            break;
        }
        selected_bytes += line_len + separator;
        ++selected_count;
        selected_start = index;
        if (!bash_line_is_blank(input->data + starts[index], line_len)) {
            selected_all_blank = 0;
        }
    }

    if (*partial_line &&
        !buffer_append(output, input->data + partial_offset, partial_len)) {
        return 0;
    }
    for (size_t i = 0U; i < selected_count; ++i) {
        size_t index = (selected_start + i) % TOOL_READ_MAX_LINES;
        if (((i > 0U || *partial_line) && !buffer_append_string(output, "\n")) ||
            !buffer_append(output, input->data + starts[index], lengths[index])) {
            return 0;
        }
    }
    return 1;
}

static pith_tool_result_t *buffer_success_result(tool_buffer_t *buffer,
                                                 uint64_t duration_ms) {
    char *text = buffer_finish(buffer);
    if (text == NULL) {
        buffer_free(buffer);
        return tool_error("Out of memory");
    }
    pith_tool_result_t *result = pith_tool_result_create(
        PITH_TOOL_RESULT_SUCCESS, text, NULL, duration_ms);
    buffer_free(buffer);
    return result;
}

/* Complete the opaque tool handle declared in pith.h. */
struct pith_tool {
    char *name;
    char *description;
    pith_tool_callback_t callback;
    void *context;
};

pith_tool_result_t *pith_tool_result_create(
    pith_tool_result_status_t status,
    const char *output,
    const char *error,
    uint64_t duration_ms) {
    pith_tool_result_t *result = (pith_tool_result_t *)malloc(sizeof(*result));
    if (result == NULL) {
        return NULL;
    }
    result->status = status;
    result->output = output != NULL ? pith_util_strdup(output) : NULL;
    result->error = error != NULL ? pith_util_strdup(error) : NULL;
    result->duration_ms = duration_ms;
    if ((output != NULL && result->output == NULL) ||
        (error != NULL && result->error == NULL)) {
        free(result->output);
        free(result->error);
        free(result);
        return NULL;
    }
    return result;
}

void pith_tool_result_free(pith_tool_result_t *result) {
    if (result == NULL) {
        return;
    }
    free(result->output);
    free(result->error);
    free(result);
}

pith_tool_result_status_t pith_tool_result_get_status(const pith_tool_result_t *result) {
    return result != NULL ? result->status : PITH_TOOL_RESULT_ERROR;
}

const char *pith_tool_result_get_output(const pith_tool_result_t *result) {
    return result != NULL ? result->output : NULL;
}

const char *pith_tool_result_get_error(const pith_tool_result_t *result) {
    return result != NULL ? result->error : NULL;
}

uint64_t pith_tool_result_get_duration(const pith_tool_result_t *result) {
    return result != NULL ? result->duration_ms : 0U;
}

static pith_tool_result_t *tool_error(const char *message) {
    return pith_tool_result_create(PITH_TOOL_RESULT_ERROR, NULL, message, 0U);
}

static pith_tool_result_t *tool_errorf(const char *format, ...) {
    va_list args;
    va_list copy;
    va_start(args, format);
    va_copy(copy, args);
    int length = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    if (length < 0) {
        va_end(args);
        return tool_error("Tool execution failed");
    }
    char *message = (char *)malloc((size_t)length + 1U);
    if (message != NULL) {
        (void)vsnprintf(message, (size_t)length + 1U, format, args);
    }
    va_end(args);
    if (message == NULL) {
        return tool_error("Out of memory");
    }
    pith_tool_result_t *result = tool_error(message);
    free(message);
    return result;
}

static pi_json *parse_object_args(const char *args, pith_tool_result_t **error_result) {
    if (args == NULL) {
        *error_result = tool_error("Tool arguments are required");
        return NULL;
    }
    char *parse_error = NULL;
    pi_json *root = pi_json_parse(args, strlen(args), &parse_error);
    if (root == NULL) {
        *error_result = tool_errorf("Invalid JSON arguments: %s",
                                    parse_error != NULL ? parse_error : "parse error");
        free(parse_error);
        return NULL;
    }
    if (root->type != PI_JSON_OBJECT) {
        pi_json_free(root);
        *error_result = tool_error("Tool arguments must be a JSON object");
        return NULL;
    }
    return root;
}

/* Returns 1 on success, 0 for a missing/wrong-type field, and -1 for invalid data/OOM. */
static int json_string_copy(pi_json *root, const char *key, char **out) {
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
    *out = copy;
    return 1;
}

static int json_int_copy(pi_json *root, const char *key, long long *out, int *present) {
    pi_json *value = pi_json_object_get(root, key);
    if (value == NULL) {
        *present = 0;
        return 1;
    }
    if (!pi_json_get_int(root, key, out)) {
        return 0;
    }
    *present = 1;
    return 1;
}

/* Search/list limits use JavaScript's Math.floor semantics upstream. Accept
 * numeric JSON values, clamp instead of overflowing, and reject NaN/infinity. */
static int json_floor_copy(pi_json *root, const char *key, long long *out, int *present) {
    pi_json *value = pi_json_object_get(root, key);
    if (value == NULL) {
        *present = 0;
        return 1;
    }
    switch (value->type) {
        case PI_JSON_INT:
            *out = value->u.integer;
            break;
        case PI_JSON_UINT:
            *out = value->u.uinteger > (unsigned long long)LLONG_MAX
                         ? LLONG_MAX : (long long)value->u.uinteger;
            break;
        case PI_JSON_FLOAT: {
            double number = value->u.real;
            if (!isfinite(number)) {
                return -1;
            }
            if (number >= (double)LLONG_MAX) {
                *out = LLONG_MAX;
            } else if (number <= (double)LLONG_MIN) {
                *out = LLONG_MIN;
            } else {
                *out = (long long)floor(number);
            }
            break;
        }
        default:
            return 0;
    }
    *present = 1;
    return 1;
}

static int json_bool_copy(pi_json *root, const char *key, int *out, int *present) {
    pi_json *value = pi_json_object_get(root, key);
    if (value == NULL) {
        *present = 0;
        return 1;
    }
    if (!pi_json_get_bool(root, key, out)) {
        return 0;
    }
    *present = 1;
    return 1;
}

static int json_double_copy(pi_json *root, const char *key, double *out, int *present) {
    pi_json *value = pi_json_object_get(root, key);
    if (value == NULL) {
        *present = 0;
        return 1;
    }
    switch (value->type) {
        case PI_JSON_INT:
            *out = (double)value->u.integer;
            break;
        case PI_JSON_UINT:
            *out = (double)value->u.uinteger;
            break;
        case PI_JSON_FLOAT:
            if (!isfinite(value->u.real)) {
                return -1;
            }
            *out = value->u.real;
            break;
        default:
            return 0;
    }
    *present = 1;
    return 1;
}

static int legacy_args(const char *args) {
    if (args == NULL) {
        return 0;
    }
    while (*args == ' ' || *args == '\t' || *args == '\n' || *args == '\r') {
        args++;
    }
    return *args != '{';
}

static char *current_directory(void) {
    char buffer[4096];
    if (pith_get_cwd(buffer, sizeof(buffer)) != PITH_OK) {
        return NULL;
    }
    return pith_util_strdup(buffer);
}

static char *resolve_path(const char *path, const char *cwd) {
    if (path == NULL || *path == '\0') {
        return NULL;
    }
    if (pith_path_is_absolute(path)) {
        return pith_util_strdup(path);
    }
    char *base = cwd != NULL ? pith_util_strdup(cwd) : current_directory();
    if (base == NULL) {
        return NULL;
    }
    size_t base_len = strlen(base);
    size_t path_len = strlen(path);
    if (base_len > SIZE_MAX - path_len - 2U) {
        free(base);
        return NULL;
    }
    char *resolved = (char *)malloc(base_len + path_len + 2U);
    if (resolved != NULL) {
        (void)snprintf(resolved, base_len + path_len + 2U, "%s/%s", base, path);
    }
    free(base);
    return resolved;
}

static int read_file_bytes(const char *path, tool_buffer_t *output) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return -1;
    }
    char chunk[8192];
    int ok = 1;
    for (;;) {
        size_t count = fread(chunk, 1U, sizeof(chunk), file);
        if (count > 0U && !buffer_append(output, chunk, count)) {
            ok = 0;
            break;
        }
        if (count < sizeof(chunk)) {
            if (ferror(file)) {
                ok = 0;
            }
            break;
        }
    }
    if (fclose(file) != 0) {
        ok = 0;
    }
    return ok ? 0 : -1;
}

static int write_file_bytes(const char *path, const char *data, size_t len) {
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        return -1;
    }
    int ok = len == 0U || fwrite(data, 1U, len, file) == len;
    if (fclose(file) != 0) {
        ok = 0;
    }
    return ok ? 0 : -1;
}

#ifdef PITH_PLATFORM_POSIX
static int make_parent_dirs(const char *path) {
    char *copy = pith_util_strdup(path);
    if (copy == NULL) {
        errno = ENOMEM;
        return -1;
    }
    char *slash = strrchr(copy, '/');
    if (slash == NULL) {
        free(copy);
        return 0;
    }
    if (slash == copy) {
        free(copy);
        return 0;
    }
    *slash = '\0';
    for (char *p = copy + 1; *p != '\0'; ++p) {
        if (*p != '/') {
            continue;
        }
        *p = '\0';
        if (*copy != '\0' && mkdir(copy, 0755) != 0 && errno != EEXIST) {
            free(copy);
            return -1;
        }
        *p = '/';
    }
    if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
        free(copy);
        return -1;
    }
    free(copy);
    return 0;
}
#else
static int make_parent_dirs(const char *path) {
    (void)path;
    errno = ENOTSUP;
    return -1;
}
#endif

/* Decode file bytes like Node's UTF-8 decoder: valid sequences are preserved
 * and each maximal invalid subsequence becomes U+FFFD. */
static int utf8_replace_invalid(const char *input, size_t len, tool_buffer_t *output) {
    static const char replacement[] = "\xEF\xBF\xBD";
    size_t position = 0U;
    while (position < len) {
        const unsigned char *bytes = (const unsigned char *)input + position;
        unsigned char first = bytes[0];
        if (first < 0x80U) {
            if (!buffer_append(output, input + position, 1U)) {
                return 0;
            }
            ++position;
            continue;
        }
        size_t expected = 0U;
        if (first >= 0xC2U && first <= 0xDFU) {
            expected = 2U;
        } else if (first >= 0xE0U && first <= 0xEFU) {
            expected = 3U;
        } else if (first >= 0xF0U && first <= 0xF4U) {
            expected = 4U;
        }
        if (expected == 0U || position + 1U >= len ||
            (bytes[1] & 0xC0U) != 0x80U ||
            (first == 0xE0U && bytes[1] < 0xA0U) ||
            (first == 0xEDU && bytes[1] >= 0xA0U) ||
            (first == 0xF0U && bytes[1] < 0x90U) ||
            (first == 0xF4U && bytes[1] >= 0x90U)) {
            if (!buffer_append(output, replacement, 3U)) {
                return 0;
            }
            ++position;
            continue;
        }
        size_t valid = 2U;
        while (valid < expected && position + valid < len &&
               (bytes[valid] & 0xC0U) == 0x80U) {
            ++valid;
        }
        if (valid == expected) {
            if (!buffer_append(output, input + position, expected)) {
                return 0;
            }
            position += expected;
        } else {
            if (!buffer_append(output, replacement, 3U)) {
                return 0;
            }
            position += valid;
        }
    }
    return 1;
}

typedef struct {
    tool_buffer_t output;
    size_t lines;
    size_t first_line_bytes;
    int truncated_by_bytes;
    int first_line_exceeds;
} read_truncation_t;

static size_t read_logical_lines(const tool_buffer_t *buffer) {
    if (buffer->len == 0U) {
        return 0U;
    }
    size_t count = 1U;
    for (size_t i = 0U; i < buffer->len; ++i) {
        if (buffer->data[i] == '\n') {
            ++count;
        }
    }
    if (buffer->data[buffer->len - 1U] == '\n') {
        --count;
    }
    return count;
}

/* Apply the same head-truncation rules as the upstream tool: keep complete
 * lines, never return a partial line, and identify an over-long first line. */
static int truncate_read_buffer(const tool_buffer_t *input,
                                read_truncation_t *result) {
    memset(result, 0, sizeof(*result));
    size_t first_end = 0U;
    while (first_end < input->len && input->data[first_end] != '\n') {
        ++first_end;
    }
    result->first_line_bytes = first_end;
    if (result->first_line_bytes > TOOL_OUTPUT_MAX_BYTES) {
        result->first_line_exceeds = 1;
        return 1;
    }

    size_t position = 0U;
    size_t output_bytes = 0U;
    while (position < input->len) {
        const char *line = input->data + position;
        size_t available = input->len - position;
        const char *newline = (const char *)memchr(line, '\n', available);
        size_t line_len = newline != NULL ? (size_t)(newline - line) : available;
        size_t separator = result->lines > 0U ? 1U : 0U;
        if (result->lines >= TOOL_READ_MAX_LINES) {
            result->truncated_by_bytes = 0;
            break;
        }
        if (line_len > TOOL_OUTPUT_MAX_BYTES - separator ||
            output_bytes > TOOL_OUTPUT_MAX_BYTES - (line_len + separator)) {
            result->truncated_by_bytes = 1;
            break;
        }
        if ((result->lines > 0U && !buffer_append_string(&result->output, "\n")) ||
            !buffer_append(&result->output, line, line_len)) {
            buffer_free(&result->output);
            return 0;
        }
        ++result->lines;
        output_bytes += line_len + separator;
        if (newline == NULL) {
            break;
        }
        position = (size_t)(newline - input->data) + 1U;
    }
    return 1;
}

static pith_tool_result_t *tool_read_callback(pith_tool_context_t *ctx, const char *args) {
    (void)ctx;
    char *path_arg = NULL;
    pi_json *root = NULL;
    long long offset = 1LL;
    long long limit = -1LL;
    int present = 0;

    if (legacy_args(args)) {
        path_arg = pith_util_strdup(args);
        if (path_arg == NULL) {
            return tool_error("Out of memory");
        }
    } else {
        pith_tool_result_t *error = NULL;
        root = parse_object_args(args, &error);
        if (root == NULL) {
            return error;
        }
        if (json_string_copy(root, "path", &path_arg) != 1) {
            pi_json_free(root);
            return tool_error("read requires a string path");
        }
        if (json_int_copy(root, "offset", &offset, &present) != 1) {
            free(path_arg);
            pi_json_free(root);
            return tool_error("read offset must be an integer");
        }
        if (present && offset < 1LL) {
            free(path_arg);
            pi_json_free(root);
            return tool_error("read offset must be at least 1");
        }
        if (json_int_copy(root, "limit", &limit, &present) != 1) {
            free(path_arg);
            pi_json_free(root);
            return tool_error("read limit must be an integer");
        }
        if (present && limit < 0LL) {
            free(path_arg);
            pi_json_free(root);
            return tool_error("read limit cannot be negative");
        }
    }

    char *path = resolve_path(path_arg, NULL);
    free(path_arg);
    pi_json_free(root);
    if (path == NULL) {
        return tool_error("Invalid or too-long file path");
    }

    tool_buffer_t input = {NULL, 0U, 0U};
    if (read_file_bytes(path, &input) != 0) {
        int saved_errno = errno;
        buffer_free(&input);
        free(path);
        return tool_errorf("Cannot read file: %s", strerror(saved_errno));
    }
    if (buffer_finish(&input) == NULL) {
        buffer_free(&input);
        free(path);
        return tool_error("Out of memory");
    }
    if (memchr(input.data, '\0', input.len) != NULL) {
        buffer_free(&input);
        free(path);
        return tool_error("Binary files containing NUL bytes are not supported");
    }
    tool_buffer_t decoded = {NULL, 0U, 0U};
    if (!utf8_replace_invalid(input.data, input.len, &decoded)) {
        buffer_free(&input);
        buffer_free(&decoded);
        free(path);
        return tool_error("Out of memory");
    }
    buffer_free(&input);
    input = decoded;
    if (buffer_finish(&input) == NULL) {
        buffer_free(&input);
        free(path);
        return tool_error("Out of memory");
    }

    if ((unsigned long long)(offset - 1LL) > (unsigned long long)SIZE_MAX) {
        buffer_free(&input);
        free(path);
        return tool_error("read offset is too large");
    }
    size_t start = (size_t)(offset - 1LL);
    size_t end = SIZE_MAX;
    if (limit >= 0LL) {
        unsigned long long count = (unsigned long long)limit;
        end = count > (unsigned long long)(SIZE_MAX - start)
                  ? SIZE_MAX : start + (size_t)count;
    }
    tool_buffer_t selected = {NULL, 0U, 0U};
    size_t pos = 0U;
    size_t line = 0U;
    size_t total_lines = 0U;
    size_t selected_count = 0U;
    int ok = 1;
    for (;;) {
        size_t line_start = pos;
        const char *newline = (const char *)memchr(input.data + pos, '\n', input.len - pos);
        size_t line_end = newline != NULL ? (size_t)(newline - input.data) : input.len;
        total_lines++;
        if (line >= start && line < end) {
            if (selected_count > 0U && !buffer_append_string(&selected, "\n")) {
                ok = 0;
                break;
            }
            if (!buffer_append(&selected, input.data + line_start, line_end - line_start)) {
                ok = 0;
                break;
            }
            selected_count++;
        }
        if (newline == NULL) {
            break;
        }
        pos = line_end + 1U;
        line++;
    }
    buffer_free(&input);
    if (!ok) {
        buffer_free(&selected);
        free(path);
        return tool_error("Out of memory");
    }
    if (start >= total_lines) {
        buffer_free(&selected);
        free(path);
        return tool_errorf("Offset %lld is beyond end of file (%zu lines total)", offset, total_lines);
    }

    size_t selected_lines = read_logical_lines(&selected);
    if (selected_lines > TOOL_READ_MAX_LINES || selected.len > TOOL_OUTPUT_MAX_BYTES) {
        read_truncation_t truncation;
        if (!truncate_read_buffer(&selected, &truncation)) {
            buffer_free(&selected);
            free(path);
            return tool_error("Out of memory");
        }
        char *notice = NULL;
        if (truncation.first_line_exceeds) {
            char *size = format_size_string(truncation.first_line_bytes);
            if (size != NULL) {
                notice = string_printf(
                    "[Line %zu is %s, exceeds 50.0KB limit. Use bash: sed -n '%zu p' %s | head -c 51200]",
                    start + 1U, size, start + 1U, path);
            }
            free(size);
        } else {
            notice = string_printf(
                "[Showing lines %zu-%zu of %zu%s. Use offset=%zu to continue.]",
                start + 1U, start + truncation.lines, total_lines,
                truncation.truncated_by_bytes ? " (50.0KB limit)" : "",
                start + truncation.lines + 1U);
        }
        if (notice == NULL) {
            buffer_free(&truncation.output);
            buffer_free(&selected);
            free(path);
            return tool_error("Out of memory");
        }
        buffer_free(&selected);
        selected = truncation.output;
        int appended = append_output_notice(&selected, notice);
        free(notice);
        if (!appended) {
            buffer_free(&selected);
            free(path);
            return tool_error("Out of memory");
        }
    } else if (limit >= 0LL && selected_count < total_lines - start) {
        size_t remaining = total_lines - start - selected_count;
        char *notice = string_printf(
            "[%zu more lines in file. Use offset=%zu to continue.]",
            remaining, start + selected_count + 1U);
        if (notice == NULL || !append_output_notice(&selected, notice)) {
            free(notice);
            buffer_free(&selected);
            free(path);
            return tool_error("Out of memory");
        }
        free(notice);
    }

    char *content = buffer_finish(&selected);
    free(path);
    if (content == NULL) {
        buffer_free(&selected);
        return tool_error("Out of memory");
    }
    pith_tool_result_t *result = pith_tool_result_create(
        PITH_TOOL_RESULT_SUCCESS, content, NULL, 0U);
    buffer_free(&selected);
    return result;
}

static pith_tool_result_t *tool_write_callback(pith_tool_context_t *ctx, const char *args) {
    (void)ctx;
    pith_tool_result_t *error = NULL;
    pi_json *root = parse_object_args(args, &error);
    if (root == NULL) {
        return error;
    }
    char *path_arg = NULL;
    char *content = NULL;
    if (json_string_copy(root, "path", &path_arg) != 1 ||
        json_string_copy(root, "content", &content) != 1) {
        free(path_arg);
        free(content);
        pi_json_free(root);
        return tool_error("write requires string path and content fields");
    }
    pi_json_free(root);
    char *path = resolve_path(path_arg, NULL);
    if (path == NULL) {
        free(path_arg);
        free(content);
        return tool_error("Invalid or too-long file path");
    }
#ifdef PITH_PLATFORM_POSIX
    if (make_parent_dirs(path) != 0) {
        int saved_errno = errno;
        free(path_arg);
        free(content);
        free(path);
        return tool_errorf("Cannot create parent directories: %s", strerror(saved_errno));
    }
#endif
    if (write_file_bytes(path, content, strlen(content)) != 0) {
        int saved_errno = errno;
        free(path_arg);
        free(content);
        free(path);
        return tool_errorf("Cannot write file: %s", strerror(saved_errno));
    }
    char *message = string_printf("Successfully wrote to %s", path_arg);
    free(path_arg);
    free(content);
    free(path);
    if (message == NULL) {
        return tool_error("Out of memory");
    }
    pith_tool_result_t *result = pith_tool_result_create(
        PITH_TOOL_RESULT_SUCCESS, message, NULL, 0U);
    free(message);
    return result;
}

typedef struct {
    size_t start;
    size_t end;
    char *old_text;
    char *new_text;
    size_t old_len;
    size_t new_len;
} edit_item_t;

static void free_edit_items(edit_item_t *items, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        free(items[i].old_text);
        free(items[i].new_text);
    }
    free(items);
}

static int unique_occurrence(const char *text, size_t text_len,
                            const char *needle, size_t needle_len, size_t *start) {
    if (needle_len == 0U || needle_len > text_len) {
        return 0;
    }
    size_t count = 0U;
    for (size_t i = 0; i <= text_len - needle_len; ++i) {
        if (memcmp(text + i, needle, needle_len) == 0) {
            *start = i;
            count++;
            if (count > 1U) {
                return 2;
            }
        }
    }
    return count == 1U ? 1 : 0;
}

/* Normalize edit text in the same way as the tool contract: CRLF and lone
 * CR become LF. The returned buffer is owned by the caller. */
static char *normalize_edit_text(const char *text, size_t len, size_t *out_len) {
    tool_buffer_t normalized = {NULL, 0U, 0U};
    for (size_t i = 0U; i < len; ++i) {
        char byte = text[i];
        if (byte == '\r') {
            if (i + 1U < len && text[i + 1U] == '\n') {
                ++i;
            }
            byte = '\n';
        }
        if (!buffer_append(&normalized, &byte, 1U)) {
            buffer_free(&normalized);
            return NULL;
        }
    }
    char *result = buffer_finish(&normalized);
    if (result == NULL) {
        buffer_free(&normalized);
        return NULL;
    }
    *out_len = normalized.len;
    /* Ownership of result has moved to the caller. */
    normalized.data = NULL;
    return result;
}

/* Build an LF-normalized copy and a map from normalized byte boundaries to
 * original byte boundaries. This lets edits match CRLF files without changing
 * untouched line endings. A UTF-8 BOM is preserved outside the normalized text. */
static int normalize_file_content(const tool_buffer_t *input,
                                  tool_buffer_t *normalized,
                                  size_t **map_out) {
    size_t base = 0U;
    if (input->len >= 3U &&
        (unsigned char)input->data[0] == 0xEF &&
        (unsigned char)input->data[1] == 0xBB &&
        (unsigned char)input->data[2] == 0xBF) {
        base = 3U;
    }
    size_t remaining = input->len - base;
    if (remaining > SIZE_MAX / sizeof(**map_out) - 1U) {
        return 0;
    }
    size_t *map = (size_t *)malloc((remaining + 1U) * sizeof(*map));
    if (map == NULL) {
        return 0;
    }
    size_t original = base;
    map[0] = base;
    while (original < input->len) {
        char byte = input->data[original];
        if (byte == '\r') {
            if (original + 1U < input->len && input->data[original + 1U] == '\n') {
                original += 2U;
            } else {
                ++original;
            }
            byte = '\n';
        } else {
            ++original;
        }
        if (!buffer_append(normalized, &byte, 1U)) {
            free(map);
            return 0;
        }
        map[normalized->len] = original;
    }
    map[normalized->len] = input->len;
    *map_out = map;
    return 1;
}

static const char *edit_line_ending(const tool_buffer_t *input, size_t offset) {
    const char *data = input->data;
    size_t len = input->len;
    const char *line_feed = (const char *)memchr(data + offset, '\n', len - offset);
    if (line_feed != NULL) {
        return line_feed > data && line_feed[-1] == '\r' ? "\r\n" : "\n";
    }
    /* For an unterminated last line, use the preceding line's ending. */
    for (size_t i = offset; i > 0U; --i) {
        if (data[i - 1U] == '\n') {
            return i - 1U > 0U && data[i - 2U] == '\r' ? "\r\n" : "\n";
        }
    }
    return memchr(data, '\r', len) != NULL ? "\r" : "\n";
}

static int append_edit_replacement(tool_buffer_t *output, const char *text,
                                  size_t len, const char *ending) {
    if (strcmp(ending, "\n") == 0) {
        return buffer_append(output, text, len);
    }
    size_t ending_len = strlen(ending);
    for (size_t i = 0U; i < len; ++i) {
        if (text[i] == '\n') {
            if (!buffer_append(output, ending, ending_len)) {
                return 0;
            }
        } else if (!buffer_append(output, text + i, 1U)) {
            return 0;
        }
    }
    return 1;
}

static pith_tool_result_t *tool_edit_callback(pith_tool_context_t *ctx, const char *args) {
    (void)ctx;
    pith_tool_result_t *error = NULL;
    pi_json *root = parse_object_args(args, &error);
    if (root == NULL) {
        return error;
    }
    char *path_arg = NULL;
    if (json_string_copy(root, "path", &path_arg) != 1) {
        pi_json_free(root);
        return tool_error("edit requires a string path");
    }

    pi_json *parsed_edits = NULL;
    pi_json *edits = pi_json_object_get(root, "edits");
    const char *legacy_old = NULL;
    const char *legacy_new = NULL;
    size_t legacy_old_len = 0U;
    size_t legacy_new_len = 0U;
    int legacy_edit = pi_json_get_string(root, "oldText", &legacy_old, &legacy_old_len) &&
                      pi_json_get_string(root, "newText", &legacy_new, &legacy_new_len);

    /* Some model clients serialize edits as a JSON string. Accept an array or
     * one edit object, while retaining the older top-level oldText/newText form. */
    if (edits != NULL && edits->type == PI_JSON_STRING) {
        char *parse_error = NULL;
        parsed_edits = pi_json_parse(edits->u.string.ptr, edits->u.string.len, &parse_error);
        free(parse_error);
        if (parsed_edits == NULL) {
            if (legacy_edit) {
                edits = NULL;
            } else {
                free(path_arg);
                pi_json_free(root);
                return tool_error("edits string must contain a JSON array or object");
            }
        } else {
            edits = parsed_edits;
        }
    }

    size_t base_count = 0U;
    if (edits != NULL && edits->type != PI_JSON_NULL) {
        if (edits->type == PI_JSON_ARRAY) {
            base_count = edits->u.array.count;
        } else if (edits->type == PI_JSON_OBJECT) {
            base_count = 1U;
        } else if (legacy_edit) {
            edits = NULL;
        } else {
            free(path_arg);
            pi_json_free(root);
            pi_json_free(parsed_edits);
            return tool_error("edit requires a non-empty edits array");
        }
    }
    if (base_count == SIZE_MAX) {
        free(path_arg);
        pi_json_free(root);
        pi_json_free(parsed_edits);
        return tool_error("Too many edits");
    }
    size_t edit_count = base_count + (legacy_edit ? 1U : 0U);
    if (edit_count == 0U) {
        free(path_arg);
        pi_json_free(root);
        pi_json_free(parsed_edits);
        return tool_error("edit requires a non-empty edits array");
    }
    edit_item_t *items = (edit_item_t *)calloc(edit_count, sizeof(*items));
    if (items == NULL) {
        free(path_arg);
        pi_json_free(root);
        pi_json_free(parsed_edits);
        return tool_error("Out of memory");
    }

    size_t count = 0U;
    int ok = 1;
    for (size_t i = 0U; i < edit_count; ++i) {
        pi_json *edit = NULL;
        if (legacy_edit && i == base_count) {
            edit = root;
        } else if (edits->type == PI_JSON_ARRAY) {
            edit = edits->u.array.items[i];
        } else {
            edit = edits;
        }
        const char *old_text = NULL;
        const char *new_text = NULL;
        size_t old_len = 0U;
        size_t new_len = 0U;
        if (edit == NULL || edit->type != PI_JSON_OBJECT ||
            !pi_json_get_string(edit, "oldText", &old_text, &old_len) ||
            !pi_json_get_string(edit, "newText", &new_text, &new_len) ||
            old_len == 0U || memchr(old_text, '\0', old_len) != NULL ||
            memchr(new_text, '\0', new_len) != NULL) {
            ok = 0;
            break;
        }
        items[count].old_text = normalize_edit_text(old_text, old_len, &items[count].old_len);
        items[count].new_text = normalize_edit_text(new_text, new_len, &items[count].new_len);
        if (items[count].old_text == NULL || items[count].new_text == NULL) {
            free(items[count].old_text);
            free(items[count].new_text);
            items[count].old_text = NULL;
            items[count].new_text = NULL;
            ok = 0;
            break;
        }
        count++;
    }
    if (!ok) {
        free_edit_items(items, count);
        free(path_arg);
        pi_json_free(root);
        pi_json_free(parsed_edits);
        return tool_error("Each edit must contain non-empty oldText and string newText");
    }

    char *path = resolve_path(path_arg, NULL);
    free(path_arg);
    if (path == NULL) {
        free_edit_items(items, count);
        pi_json_free(root);
        pi_json_free(parsed_edits);
        return tool_error("Invalid or too-long file path");
    }
    tool_buffer_t input = {NULL, 0U, 0U};
    if (read_file_bytes(path, &input) != 0) {
        int saved_errno = errno;
        buffer_free(&input);
        free_edit_items(items, count);
        free(path);
        pi_json_free(root);
        pi_json_free(parsed_edits);
        return tool_errorf("Cannot read file: %s", strerror(saved_errno));
    }
    tool_buffer_t normalized = {NULL, 0U, 0U};
    size_t *map = NULL;
    if (!normalize_file_content(&input, &normalized, &map)) {
        buffer_free(&input);
        buffer_free(&normalized);
        free(map);
        free_edit_items(items, count);
        free(path);
        pi_json_free(root);
        pi_json_free(parsed_edits);
        return tool_error("Out of memory");
    }

    /* Match every edit against the normalized original, not an incrementally
     * edited file. Normalization also makes LF edit text work in CRLF files. */
    for (size_t i = 0U; i < count; ++i) {
        int found = unique_occurrence(normalized.data, normalized.len,
                                      items[i].old_text, items[i].old_len,
                                      &items[i].start);
        if (found != 1) {
            buffer_free(&input);
            buffer_free(&normalized);
            free(map);
            free_edit_items(items, count);
            free(path);
            pi_json_free(root);
            pi_json_free(parsed_edits);
            return tool_errorf(found == 2 ? "oldText must match exactly once" :
                                               "oldText was not found");
        }
        items[i].end = items[i].start + items[i].old_len;
        for (size_t j = 0U; j < i; ++j) {
            if (items[i].start < items[j].end && items[j].start < items[i].end) {
                buffer_free(&input);
                buffer_free(&normalized);
                free(map);
                free_edit_items(items, count);
                free(path);
                pi_json_free(root);
                pi_json_free(parsed_edits);
                return tool_error("Edit regions must not overlap");
            }
        }
    }

    for (size_t i = 1U; i < count; ++i) {
        edit_item_t item = items[i];
        size_t j = i;
        while (j > 0U && items[j - 1U].start > item.start) {
            items[j] = items[j - 1U];
            j--;
        }
        items[j] = item;
    }

    tool_buffer_t output = {NULL, 0U, 0U};
    size_t cursor = 0U;
    ok = 1;
    for (size_t i = 0U; i < count; ++i) {
        size_t original_start = map[items[i].start];
        size_t original_end = map[items[i].end];
        if (original_start < cursor || original_end < original_start ||
            !buffer_append(&output,
                           input.data != NULL ? input.data + cursor : "",
                           original_start - cursor) ||
            !append_edit_replacement(&output, items[i].new_text, items[i].new_len,
                                     edit_line_ending(&input, original_start))) {
            ok = 0;
            break;
        }
        cursor = original_end;
    }
    if (ok && !buffer_append(&output,
                             input.data != NULL ? input.data + cursor : "",
                             input.len - cursor)) {
        ok = 0;
    }
    if (!ok) {
        buffer_free(&input);
        buffer_free(&normalized);
        buffer_free(&output);
        free(map);
        free_edit_items(items, count);
        free(path);
        pi_json_free(root);
        pi_json_free(parsed_edits);
        return tool_error("Out of memory");
    }

    int write_result = write_file_bytes(path, output.data, output.len);
    int saved_errno = errno;
    buffer_free(&input);
    buffer_free(&normalized);
    buffer_free(&output);
    free(map);
    free_edit_items(items, count);
    pi_json_free(root);
    pi_json_free(parsed_edits);
    if (write_result != 0) {
        free(path);
        return tool_errorf("Cannot write file: %s", strerror(saved_errno));
    }
    char *message = string_printf("Successfully replaced %zu block(s) in %s", count, path);
    free(path);
    if (message == NULL) {
        return tool_error("Out of memory");
    }
    pith_tool_result_t *result = pith_tool_result_create(
        PITH_TOOL_RESULT_SUCCESS, message, NULL, 0U);
    free(message);
    return result;
}

/* POSIX process execution is shared by bash, grep and find. */
#ifdef PITH_PLATFORM_POSIX
typedef struct {
    tool_buffer_t output;
    int exit_code;
    int timed_out;
    int truncated;
    uint64_t duration_ms;
} process_result_t;

static uint64_t monotonic_ms(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) == 0) {
        return (uint64_t)now.tv_sec * 1000U + (uint64_t)now.tv_nsec / 1000000U;
    }
    return pith_get_timestamp_ms();
}

static int process_append(process_result_t *result, const char *data, size_t len) {
    size_t remaining = TOOL_PROCESS_MAX_BYTES - result->output.len;
    if (len > remaining) {
        result->truncated = 1;
        len = remaining;
    }
    if (len > 0U && !buffer_append(&result->output, data, len)) {
        return 0;
    }
    return 1;
}

static int run_argv(char *const argv[], const char *cwd, double timeout,
                    process_result_t *result) {
    int fds[2];
    if (pipe(fds) != 0) {
        return -1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return -1;
    }
    if (pid == 0) {
        (void)setpgid(0, 0);
        if (dup2(fds[1], STDOUT_FILENO) < 0 || dup2(fds[1], STDERR_FILENO) < 0) {
            _exit(127);
        }
        close(fds[0]);
        close(fds[1]);
        if (cwd != NULL && chdir(cwd) != 0) {
            (void)fprintf(stderr, "Cannot change working directory: %s\n", strerror(errno));
            _exit(127);
        }
        execvp(argv[0], argv);
        (void)fprintf(stderr, "Cannot execute %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }

    close(fds[1]);
    /* Also set the group in the parent so a timeout cannot race the child's
     * setpgid call and leave descendants behind. */
    (void)setpgid(pid, pid);
    int fd = fds[0];
    if (fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK) < 0) {
        close(fd);
        (void)kill(-pid, SIGKILL);
        (void)kill(pid, SIGKILL);
        (void)waitpid(pid, NULL, 0);
        return -1;
    }

    uint64_t started = monotonic_ms();
    uint64_t timeout_ms = 0U;
    if (timeout > 0.0) {
        /* Do not perform an out-of-range floating-to-integer conversion. */
        if (timeout >= (double)(UINT64_MAX / 1000U)) {
            timeout_ms = UINT64_MAX;
        } else {
            timeout_ms = (uint64_t)(timeout * 1000.0);
            if (timeout_ms == 0U) {
                timeout_ms = 1U;
            }
        }
    }
    int status = 0;
    int shell_exited = 0;
    int finished = 0;
    int failed = 0;
    while (!finished) {
        if (!shell_exited) {
            pid_t waited = waitpid(pid, &status, WNOHANG);
            if (waited == pid) {
                shell_exited = 1;
            } else if (waited < 0 && errno != EINTR) {
                failed = 1;
            }
        }
        /* A shell can exit while a background descendant still owns the
         * stdout/stderr pipes. Keep reading until EOF or the timeout instead
         * of returning early and leaving that descendant behind. */
        if (shell_exited && fd < 0) {
            finished = 1;
            break;
        }
        if (failed) {
            break;
        }
        if (timeout > 0.0 && monotonic_ms() - started >= timeout_ms) {
            result->timed_out = 1;
            (void)kill(-pid, SIGKILL);
            (void)kill(pid, SIGKILL);
            if (!shell_exited) {
                (void)waitpid(pid, &status, 0);
                shell_exited = 1;
            }
            finished = 1;
            break;
        }
        /* Always poll periodically so a child exit/EOF race cannot leave an
         * infinite poll with no event. The timeout check remains monotonic. */
        int wait_ms = 10;
        if (timeout > 0.0) {
            uint64_t elapsed = monotonic_ms() - started;
            if (elapsed >= timeout_ms) {
                wait_ms = 0;
            } else {
                uint64_t remaining = timeout_ms - elapsed;
                if (remaining < (uint64_t)wait_ms) {
                    wait_ms = (int)remaining;
                }
            }
        }
        int polled = 0;
        if (fd >= 0) {
            struct pollfd pfd;
            pfd.fd = fd;
            pfd.events = POLLIN;
            pfd.revents = 0;
            polled = poll(&pfd, 1, wait_ms);
        } else {
            polled = poll(NULL, 0, wait_ms);
        }
        if (polled < 0 && errno != EINTR) {
            failed = 1;
            break;
        }
        if (polled > 0 && fd >= 0) {
            for (;;) {
                char chunk[8192];
                ssize_t count = read(fd, chunk, sizeof(chunk));
                if (count > 0) {
                    if (!process_append(result, chunk, (size_t)count)) {
                        failed = 1;
                        break;
                    }
                } else if (count == 0) {
                    close(fd);
                    fd = -1;
                    break;
                } else if (errno == EINTR) {
                    continue;
                } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                } else {
                    failed = 1;
                    break;
                }
            }
        }
        if (failed) {
            break;
        }
    }
    if (!finished) {
        (void)kill(-pid, SIGKILL);
        (void)kill(pid, SIGKILL);
        if (!shell_exited) {
            (void)waitpid(pid, &status, 0);
            shell_exited = 1;
        }
    }
    if (fd >= 0) {
        for (;;) {
            char chunk[8192];
            ssize_t count = read(fd, chunk, sizeof(chunk));
            if (count > 0) {
                if (!process_append(result, chunk, (size_t)count)) {
                    failed = 1;
                    break;
                }
            } else if (count == 0 || errno != EINTR) {
                break;
            }
        }
        close(fd);
    }
    result->duration_ms = monotonic_ms() - started;
    if (WIFEXITED(status)) {
        result->exit_code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        result->exit_code = 128 + WTERMSIG(status);
    } else {
        result->exit_code = 1;
    }
    return failed ? -1 : 0;
}
#else
typedef struct {
    tool_buffer_t output;
    int exit_code;
    int timed_out;
    int truncated;
    uint64_t duration_ms;
} process_result_t;

static int run_argv(char *const argv[], const char *cwd, double timeout,
                    process_result_t *result) {
    (void)argv;
    (void)cwd;
    (void)timeout;
    (void)result;
    errno = ENOTSUP;
    return -1;
}
#endif

static pith_tool_result_t *process_tool_result(process_result_t *process,
                                               const char *timeout_message) {
    tool_buffer_t decoded = {NULL, 0U, 0U};
    if (!utf8_replace_invalid(process->output.data, process->output.len, &decoded)) {
        buffer_free(&process->output);
        buffer_free(&decoded);
        return tool_error("Out of memory");
    }
    buffer_free(&process->output);
    process->output = decoded;
    int truncate = process->truncated || process->output.len > TOOL_OUTPUT_MAX_BYTES ||
                   read_logical_lines(&process->output) > TOOL_READ_MAX_LINES;
    if (truncate) {
        tool_buffer_t tail = {NULL, 0U, 0U};
        int partial_line = 0;
        if (!bash_tail_truncate(&process->output, &tail, &partial_line) ||
            !append_output_notice(&tail, "[Output truncated]")) {
            buffer_free(&process->output);
            buffer_free(&tail);
            return tool_error("Out of memory");
        }
        buffer_free(&process->output);
        process->output = tail;
    }
    char *output = buffer_finish(&process->output);
    if (output == NULL) {
        buffer_free(&process->output);
        return tool_error("Out of memory");
    }
    pith_tool_result_t *result = NULL;
    if (process->timed_out) {
        result = pith_tool_result_create(PITH_TOOL_RESULT_TIMEOUT, output,
                                         timeout_message, process->duration_ms);
    } else if (process->exit_code != 0) {
        char *message = string_printf("Command exited with status %d", process->exit_code);
        result = pith_tool_result_create(PITH_TOOL_RESULT_ERROR, output,
                                         message != NULL ? message : "Command failed",
                                         process->duration_ms);
        free(message);
    } else {
        result = pith_tool_result_create(PITH_TOOL_RESULT_SUCCESS, output, NULL,
                                         process->duration_ms);
    }
    buffer_free(&process->output);
    return result;
}

#ifdef PITH_PLATFORM_POSIX
/* Match the upstream shell resolution order: /bin/bash, bash on PATH,
 * then sh. In particular, do not use the user's interactive $SHELL. */
static char *find_executable_on_path(const char *name) {
    const char *path = getenv("PATH");
    if (path == NULL) {
        path = "";
    }
    size_t name_len = strlen(name);
    const char *entry = path;
    for (;;) {
        const char *colon = strchr(entry, ':');
        size_t dir_len = colon != NULL ? (size_t)(colon - entry) : strlen(entry);
        if (dir_len <= SIZE_MAX - name_len - 3U) {
            char *candidate = (char *)malloc(dir_len + name_len + 3U);
            if (candidate == NULL) {
                return NULL;
            }
            if (dir_len == 0U) {
                candidate[0] = '.';
                candidate[1] = '/';
                memcpy(candidate + 2U, name, name_len + 1U);
            } else {
                memcpy(candidate, entry, dir_len);
                candidate[dir_len] = '/';
                memcpy(candidate + dir_len + 1U, name, name_len + 1U);
            }
            if (access(candidate, X_OK) == 0) {
                return candidate;
            }
            free(candidate);
        }
        if (colon == NULL) {
            break;
        }
        entry = colon + 1;
    }
    return NULL;
}
#endif

static pith_tool_result_t *tool_bash_callback(pith_tool_context_t *ctx, const char *args) {
    (void)ctx;
    char *command = NULL;
    double timeout = 0.0;
    int present = 0;
    pi_json *root = NULL;
    if (legacy_args(args)) {
        command = pith_util_strdup(args);
        if (command == NULL) {
            return tool_error("Out of memory");
        }
    } else {
        pith_tool_result_t *error = NULL;
        root = parse_object_args(args, &error);
        if (root == NULL) {
            return error;
        }
        if (json_string_copy(root, "command", &command) != 1 ||
            json_double_copy(root, "timeout", &timeout, &present) != 1) {
            free(command);
            pi_json_free(root);
            return tool_error("bash requires a string command and numeric timeout");
        }
        if (present && (!isfinite(timeout) || timeout <= 0.0 || timeout > 2147483.647)) {
            free(command);
            pi_json_free(root);
            return tool_error("bash timeout must be finite, positive, and at most 2147483.647 seconds");
        }
    }
    if (command == NULL || *command == '\0') {
        free(command);
        pi_json_free(root);
        return tool_error("bash command cannot be empty");
    }
    char *shell = NULL;
#ifdef PITH_PLATFORM_POSIX
    if (access("/bin/bash", X_OK) == 0) {
        shell = pith_util_strdup("/bin/bash");
    } else {
        shell = find_executable_on_path("bash");
    }
    if (shell == NULL) {
        shell = pith_util_strdup("sh");
    }
#else
    shell = pith_util_strdup("sh");
#endif
    if (shell == NULL) {
        free(command);
        pi_json_free(root);
        return tool_error("Out of memory");
    }
    char *argv[4];
    argv[0] = shell;
    argv[1] = (char *)"-c";
    argv[2] = command;
    argv[3] = NULL;
    process_result_t process = {{NULL, 0U, 0U}, 0, 0, 0, 0U};
    int run_result = run_argv(argv, NULL, timeout, &process);
    free(shell);
    free(command);
    pi_json_free(root);
    if (run_result != 0) {
        int saved_errno = errno;
        buffer_free(&process.output);
        return tool_errorf("Cannot execute command: %s", strerror(saved_errno));
    }
    return process_tool_result(&process, "Command timed out");
}

#ifdef PITH_PLATFORM_POSIX
typedef struct {
    tool_buffer_t output;
    const char *search_path;
    int is_directory;
    long long limit;
    long long context;
    size_t match_count;
    int limit_hit;
    int match_limit_reached;
    int lines_truncated;
    int byte_truncated;
    char *last_file;
    size_t last_file_len;
    long long trailing_end;
} grep_render_state_t;

/* Return the UTF-16 code-unit count of one UTF-8 character. Invalid bytes are
 * treated as one unit; JSON serialization will replace them when required. */
static size_t grep_utf8_char(const char *text, size_t len, size_t *char_len) {
    const unsigned char *s = (const unsigned char *)text;
    unsigned char c = s[0];
    unsigned long codepoint = 0U;
    *char_len = 1U;
    if (c < 0x80U) {
        codepoint = c;
    } else if (c >= 0xC2U && c <= 0xDFU && len >= 2U &&
               (s[1] & 0xC0U) == 0x80U) {
        *char_len = 2U;
        codepoint = ((unsigned long)(c & 0x1FU) << 6) | (unsigned long)(s[1] & 0x3FU);
    } else if (c >= 0xE0U && c <= 0xEFU && len >= 3U &&
               (s[1] & 0xC0U) == 0x80U && (s[2] & 0xC0U) == 0x80U &&
               !(c == 0xE0U && s[1] < 0xA0U) && !(c == 0xEDU && s[1] >= 0xA0U)) {
        *char_len = 3U;
        codepoint = ((unsigned long)(c & 0x0FU) << 12) |
                    ((unsigned long)(s[1] & 0x3FU) << 6) |
                    (unsigned long)(s[2] & 0x3FU);
    } else if (c >= 0xF0U && c <= 0xF4U && len >= 4U &&
               (s[1] & 0xC0U) == 0x80U && (s[2] & 0xC0U) == 0x80U &&
               (s[3] & 0xC0U) == 0x80U &&
               !(c == 0xF0U && s[1] < 0x90U) && !(c == 0xF4U && s[1] >= 0x90U)) {
        *char_len = 4U;
        codepoint = ((unsigned long)(c & 0x07U) << 18) |
                    ((unsigned long)(s[1] & 0x3FU) << 12) |
                    ((unsigned long)(s[2] & 0x3FU) << 6) |
                    (unsigned long)(s[3] & 0x3FU);
    }
    return codepoint > 0xFFFFU ? 2U : 1U;
}

static size_t grep_utf16_units(const char *text, size_t len) {
    size_t position = 0U;
    size_t units = 0U;
    while (position < len) {
        size_t char_len = 1U;
        size_t char_units = grep_utf8_char(text + position, len - position, &char_len);
        if (units > SIZE_MAX - char_units) {
            return SIZE_MAX;
        }
        units += char_units;
        position += char_len;
    }
    return units;
}

static size_t grep_utf16_prefix(const char *text, size_t len, size_t max_units) {
    size_t position = 0U;
    size_t units = 0U;
    while (position < len) {
        size_t char_len = 1U;
        size_t char_units = grep_utf8_char(text + position, len - position, &char_len);
        if (char_units > max_units - units) {
            break;
        }
        units += char_units;
        position += char_len;
    }
    return position;
}

static int grep_base64_digit(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static int grep_decode_base64(const char *text, size_t len, tool_buffer_t *output) {
    unsigned int value = 0U;
    unsigned int bits = 0U;
    int padding = 0;
    for (size_t i = 0U; i < len; ++i) {
        char c = text[i];
        if (c == '=') {
            padding = 1;
            continue;
        }
        if (padding) {
            return 0;
        }
        int digit = grep_base64_digit(c);
        if (digit < 0) {
            return 0;
        }
        value = (value << 6) | (unsigned int)digit;
        bits += 6U;
        if (bits >= 8U) {
            bits -= 8U;
            unsigned char byte = (unsigned char)((value >> bits) & 0xFFU);
            if (!buffer_append(output, (const char *)&byte, 1U)) {
                return 0;
            }
            if (bits == 0U) {
                value = 0U;
            } else {
                value &= (1U << bits) - 1U;
            }
        }
    }
    return 1;
}

static char *grep_decode_rg_text(pi_json *object, size_t *out_len) {
    const char *text = NULL;
    const char *bytes = NULL;
    size_t text_len = 0U;
    size_t bytes_len = 0U;
    tool_buffer_t raw = {NULL, 0U, 0U};
    tool_buffer_t decoded = {NULL, 0U, 0U};
    int have_text = pi_json_get_string(object, "text", &text, &text_len);
    int have_bytes = pi_json_get_string(object, "bytes", &bytes, &bytes_len);
    if (have_text) {
        if (!utf8_replace_invalid(text, text_len, &decoded)) {
            buffer_free(&decoded);
            return NULL;
        }
    } else if (have_bytes) {
        if (!grep_decode_base64(bytes, bytes_len, &raw) ||
            !utf8_replace_invalid(raw.data != NULL ? raw.data : "", raw.len, &decoded)) {
            buffer_free(&raw);
            buffer_free(&decoded);
            return NULL;
        }
    } else {
        /* ripgrep uses an empty string for an absent text/bytes field. */
        decoded.data = (char *)malloc(1U);
        if (decoded.data == NULL) {
            return NULL;
        }
        decoded.data[0] = '\0';
        decoded.cap = 1U;
    }
    buffer_free(&raw);
    if (buffer_finish(&decoded) == NULL) {
        buffer_free(&decoded);
        return NULL;
    }
    *out_len = decoded.len;
    return decoded.data;
}

static void grep_path_parts(const char *path, size_t path_len,
                            const char *search_path, int is_directory,
                            const char **out, size_t *out_len) {
    *out = path;
    *out_len = path_len;
    if (!is_directory) {
        for (size_t i = 0U; i < path_len; ++i) {
            if (path[i] == '/' || path[i] == '\\') {
                *out = path + i + 1U;
                *out_len = path_len - i - 1U;
            }
        }
        return;
    }
    if (path_len >= 2U && path[0] == '.' && path[1] == '/') {
        *out = path + 2U;
        *out_len = path_len - 2U;
    } else {
        size_t search_len = strlen(search_path);
        if (path_len >= search_len && strncmp(path, search_path, search_len) == 0 &&
            (search_path[search_len - 1U] == '/' ||
             (path_len > search_len && path[search_len] == '/'))) {
            size_t prefix = search_len;
            if (path_len > search_len && path[search_len] == '/') {
                ++prefix;
            }
            *out = path + prefix;
            *out_len = path_len - prefix;
        }
    }
    if (*out_len >= 2U && (*out)[0] == '.' && (*out)[1] == '.') {
        for (size_t i = 0U; i < *out_len; ++i) {
            if ((*out)[i] == '/' || (*out)[i] == '\\') {
                *out += i + 1U;
                *out_len -= i + 1U;
            }
        }
    }
}

static int grep_push_line(grep_render_state_t *state, const char *path,
                          size_t path_len, long long line_number, int is_match,
                          const char *text, size_t text_len) {
    if (text_len > 0U && text[text_len - 1U] == '\n') {
        --text_len;
    }
    if (text_len > 0U && text[text_len - 1U] == '\r') {
        --text_len;
    }
    const char *relative_path = NULL;
    size_t relative_len = 0U;
    grep_path_parts(path, path_len, state->search_path, state->is_directory,
                    &relative_path, &relative_len);

    tool_buffer_t formatted = {NULL, 0U, 0U};
    char number[64];
    int number_len = snprintf(number, sizeof(number), "%lld", line_number);
    int ok = number_len >= 0 && (size_t)number_len < sizeof(number) &&
             buffer_append(&formatted, relative_path, relative_len) &&
             buffer_append_string(&formatted, is_match ? ":" : "-") &&
             buffer_append(&formatted, number, (size_t)number_len) &&
             buffer_append_string(&formatted, is_match ? ": " : "- ");
    size_t units = grep_utf16_units(text, text_len);
    int truncated = units > (size_t)TOOL_GREP_MAX_LINE_LENGTH;
    size_t prefix = truncated ?
        grep_utf16_prefix(text, text_len, (size_t)TOOL_GREP_MAX_LINE_LENGTH) : text_len;
    if (ok && (!buffer_append(&formatted, text, prefix) ||
               (truncated && !buffer_append_string(&formatted, "... [truncated]")))) {
        ok = 0;
    }
    if (truncated) {
        state->lines_truncated = 1;
    }

    char *last_file = (char *)malloc(path_len + 1U);
    if (last_file == NULL) {
        ok = 0;
    } else {
        memcpy(last_file, path, path_len);
        last_file[path_len] = '\0';
        free(state->last_file);
        state->last_file = last_file;
        state->last_file_len = path_len;
    }
    size_t separator = state->output.len > 0U ? 1U : 0U;
    if (ok && !state->byte_truncated) {
        if (formatted.len > TOOL_OUTPUT_MAX_BYTES - separator ||
            state->output.len > TOOL_OUTPUT_MAX_BYTES - separator - formatted.len) {
            state->byte_truncated = 1;
        } else if ((separator > 0U && !buffer_append_string(&state->output, "\n")) ||
                   !buffer_append(&state->output, formatted.data, formatted.len)) {
            ok = 0;
        }
    }
    buffer_free(&formatted);
    return ok;
}

static int grep_process_event(grep_render_state_t *state, pi_json *event, int *stop) {
    const char *type = NULL;
    size_t type_len = 0U;
    if (!pi_json_get_string(event, "type", &type, &type_len)) {
        return 1;
    }
    int is_match = type_len == 5U && memcmp(type, "match", 5U) == 0;
    int is_context = type_len == 7U && memcmp(type, "context", 7U) == 0;
    if (!is_match && !is_context) {
        return 1;
    }
    pi_json *data = pi_json_object_get(event, "data");
    pi_json *path_object = data != NULL ? pi_json_object_get(data, "path") : NULL;
    pi_json *lines_object = data != NULL ? pi_json_object_get(data, "lines") : NULL;
    long long line_number = 0LL;
    if (path_object == NULL || lines_object == NULL ||
        !pi_json_get_int(data, "line_number", &line_number) || line_number < 0LL) {
        return 1;
    }
    size_t path_len = 0U;
    size_t text_len = 0U;
    char *path = grep_decode_rg_text(path_object, &path_len);
    char *text = grep_decode_rg_text(lines_object, &text_len);
    if (path == NULL || text == NULL || path_len == 0U) {
        free(path);
        free(text);
        return 1;
    }
    int ok = 1;
    int in_window = state->limit_hit && state->last_file != NULL &&
                    state->last_file_len == path_len &&
                    memcmp(state->last_file, path, path_len) == 0 &&
                    line_number <= state->trailing_end;
    if (!state->limit_hit || in_window) {
        int show_as_match = is_match && !state->limit_hit;
        if (!grep_push_line(state, path, path_len, line_number, show_as_match,
                            text, text_len)) {
            ok = 0;
        }
    }
    if (ok && is_match) {
        if (!state->limit_hit) {
            ++state->match_count;
            if ((unsigned long long)state->match_count >= (unsigned long long)state->limit) {
                state->limit_hit = 1;
                state->trailing_end = state->context > LLONG_MAX - line_number
                                    ? LLONG_MAX : line_number + state->context;
            }
        } else {
            state->match_limit_reached = 1;
            if (!(in_window && line_number < state->trailing_end)) {
                *stop = 1;
            }
        }
    }
    free(path);
    free(text);
    return ok;
}
#endif

static pith_tool_result_t *tool_grep_callback(pith_tool_context_t *ctx, const char *args) {
    (void)ctx;
    char *pattern = NULL;
    char *path_arg = NULL;
    char *glob = NULL;
    int ignore_case = 0;
    int literal = 0;
    int present = 0;
    long long context = 0LL;
    long long limit = TOOL_DEFAULT_GREP_LIMIT;
    pi_json *root = NULL;

    if (legacy_args(args)) {
        pattern = pith_util_strdup(args);
        if (pattern == NULL) {
            return tool_error("Out of memory");
        }
    } else {
        pith_tool_result_t *error = NULL;
        root = parse_object_args(args, &error);
        if (root == NULL) {
            return error;
        }
        if (json_string_copy(root, "pattern", &pattern) != 1 ||
            (json_string_copy(root, "path", &path_arg) != 1 && pi_json_has(root, "path")) ||
            (json_string_copy(root, "glob", &glob) != 1 && pi_json_has(root, "glob")) ||
            json_bool_copy(root, "ignoreCase", &ignore_case, &present) != 1 ||
            json_bool_copy(root, "literal", &literal, &present) != 1 ||
            json_floor_copy(root, "context", &context, &present) != 1 ||
            json_floor_copy(root, "limit", &limit, &present) != 1) {
            free(pattern);
            free(path_arg);
            free(glob);
            pi_json_free(root);
            return tool_error("Invalid grep arguments");
        }
        if (context < 0LL) {
            context = 0LL;
        } else if (context > 9007199254740991LL) {
            /* Upstream clamps context to Number.MAX_SAFE_INTEGER before
             * passing it to ripgrep, avoiding exponent notation and overflow. */
            context = 9007199254740991LL;
        }
        if (limit < 1LL) {
            limit = 1LL;
        }
    }
    if (pattern == NULL || *pattern == '\0') {
        free(pattern);
        free(path_arg);
        free(glob);
        pi_json_free(root);
        return tool_error("grep pattern cannot be empty");
    }
    if (path_arg == NULL) {
        path_arg = pith_util_strdup(".");
    }
    char *search_path = resolve_path(path_arg, NULL);
    free(path_arg);
    pi_json_free(root);
    if (search_path == NULL || !pith_file_exists(search_path)) {
        free(search_path);
        free(pattern);
        free(glob);
        return tool_error("Search path not found");
    }

#ifndef PITH_PLATFORM_POSIX
    free(search_path);
    free(pattern);
    free(glob);
    return tool_error("grep requires ripgrep on POSIX systems");
#else
    int is_directory = pith_util_is_dir(search_path);
    char context_text[64];
    (void)snprintf(context_text, sizeof(context_text), "%lld", context);
    char *argv[32];
    size_t n = 0U;
    argv[n++] = (char *)"rg";
    argv[n++] = (char *)"--no-config";
    argv[n++] = (char *)"--json";
    argv[n++] = (char *)"--line-number";
    argv[n++] = (char *)"--color=never";
    argv[n++] = (char *)"--hidden";
    if (ignore_case) {
        argv[n++] = (char *)"--ignore-case";
    }
    if (literal) {
        argv[n++] = (char *)"--fixed-strings";
    }
    if (glob != NULL) {
        /* rg's glob root is its cwd; remove a leading ./ as upstream does. */
        char *glob_body = glob;
        if (glob_body[0] == '!') {
            ++glob_body;
        }
        while (glob_body[0] == '.' && glob_body[1] == '/') {
            memmove(glob_body, glob_body + 2, strlen(glob_body + 2) + 1U);
        }
        argv[n++] = (char *)"--glob";
        argv[n++] = glob;
    }
    if (context > 0LL) {
        argv[n++] = (char *)"--context";
        argv[n++] = context_text;
    }
    argv[n++] = (char *)"--";
    argv[n++] = pattern;
    argv[n++] = is_directory ? (char *)"." : search_path;
    argv[n] = NULL;
    process_result_t process = {{NULL, 0U, 0U}, 0, 0, 0, 0U};
    int run_result = run_argv(argv, is_directory ? search_path : NULL, 0.0, &process);
    free(pattern);
    free(glob);
    if (run_result != 0) {
        int saved_errno = errno;
        buffer_free(&process.output);
        free(search_path);
        return tool_errorf("Cannot execute ripgrep: %s", strerror(saved_errno));
    }
    if (process.exit_code != 0 && process.exit_code != 1) {
        buffer_free(&process.output);
        free(search_path);
        return tool_errorf("ripgrep failed with status %d", process.exit_code);
    }

    grep_render_state_t state;
    memset(&state, 0, sizeof(state));
    state.search_path = search_path;
    state.is_directory = is_directory;
    state.limit = limit;
    state.context = context;
    size_t position = 0U;
    int stop = 0;
    int ok = 1;
    while (position < process.output.len && !stop) {
        const char *line = process.output.data + position;
        size_t available = process.output.len - position;
        const char *newline = (const char *)memchr(line, '\n', available);
        size_t line_len = newline != NULL ? (size_t)(newline - line) : available;
        if (line_len > 0U) {
            char *parse_error = NULL;
            pi_json *event = pi_json_parse(line, line_len, &parse_error);
            free(parse_error);
            if (event != NULL) {
                if (!grep_process_event(&state, event, &stop)) {
                    ok = 0;
                    pi_json_free(event);
                    break;
                }
                pi_json_free(event);
            }
        }
        if (newline == NULL) {
            break;
        }
        position = (size_t)(newline - process.output.data) + 1U;
    }
    if (!ok) {
        buffer_free(&process.output);
        buffer_free(&state.output);
        free(state.last_file);
        free(search_path);
        return tool_error("Out of memory");
    }
    if (state.match_count == 0U) {
        buffer_free(&process.output);
        buffer_free(&state.output);
        free(state.last_file);
        free(search_path);
        return pith_tool_result_create(PITH_TOOL_RESULT_SUCCESS, "No matches found", NULL,
                                       process.duration_ms);
    }

    tool_buffer_t notices = {NULL, 0U, 0U};
    size_t notice_count = 0U;
    if (state.match_limit_reached) {
        long long next_limit = state.limit > LLONG_MAX / 2LL ? LLONG_MAX : state.limit * 2LL;
        char *notice = string_printf(
            "%lld matches limit reached. Use limit=%lld for more, or refine pattern",
            state.limit, next_limit);
        if (notice == NULL ||
            (notice_count > 0U && !buffer_append_string(&notices, ". ")) ||
            !buffer_append_string(&notices, notice)) {
            ok = 0;
        } else {
            ++notice_count;
        }
        free(notice);
    }
    if (ok && (state.byte_truncated || process.truncated)) {
        if ((notice_count > 0U && !buffer_append_string(&notices, ". ")) ||
            !buffer_append_string(&notices, "50.0KB limit reached")) {
            ok = 0;
        } else {
            ++notice_count;
        }
    }
    if (ok && state.lines_truncated) {
        if ((notice_count > 0U && !buffer_append_string(&notices, ". ")) ||
            !buffer_append_string(&notices,
                "Some lines truncated to 500 chars. Use read tool to see full lines")) {
            ok = 0;
        } else {
            ++notice_count;
        }
    }
    if (ok && notice_count > 0U) {
        if (buffer_finish(&notices) == NULL ||
            !append_output_notice(&state.output, notices.data)) {
            ok = 0;
        }
    }
    buffer_free(&notices);
    buffer_free(&process.output);
    free(state.last_file);
    free(search_path);
    if (!ok) {
        buffer_free(&state.output);
        return tool_error("Out of memory");
    }
    return buffer_success_result(&state.output, process.duration_ms);
#endif
}

static int find_pattern_is_lowercase(const char *pattern) {
    for (const unsigned char *p = (const unsigned char *)pattern; *p != '\0'; ++p) {
        if (isupper(*p)) {
            return 0;
        }
    }
    return 1;
}

static char *find_escape_glob_root(const char *root) {
    size_t len = strlen(root);
    while (len > 1U && root[len - 1U] == '/') {
        --len;
    }
    /* Avoid a doubled separator when the search root is /. */
    if (len == 1U && root[0] == '/') {
        len = 0U;
    }
    if (len > (SIZE_MAX - 1U) / 2U) {
        return NULL;
    }
    char *escaped = (char *)malloc(len * 2U + 1U);
    if (escaped == NULL) {
        return NULL;
    }
    size_t out = 0U;
    for (size_t i = 0U; i < len; ++i) {
        char c = root[i];
        if (c == '\\' || c == '*' || c == '?' || c == '[' || c == ']' ||
            c == '{' || c == '}') {
            escaped[out++] = '\\';
        }
        escaped[out++] = c;
    }
    escaped[out] = '\0';
    return escaped;
}

/* fd's default git-aware behavior differs outside a repository. Match the
 * upstream command-line construction by checking .git in each ancestor. */
static int find_inside_git_repo(const char *search_path) {
    char *current = pith_util_strdup(search_path);
    if (current == NULL) {
        return -1;
    }
    int result = 0;
    for (;;) {
        char *marker = string_printf("%s/.git", current);
        if (marker == NULL) {
            result = -1;
            break;
        }
        int exists = pith_file_exists(marker);
        free(marker);
        if (exists) {
            result = 1;
            break;
        }
        char *slash = strrchr(current, '/');
        if (slash == NULL) {
            break;
        }
        if (slash == current) {
            if (current[1] == '\0') {
                break;
            }
            current[1] = '\0';
        } else {
            *slash = '\0';
        }
    }
    free(current);
    return result;
}

static pith_tool_result_t *tool_find_callback(pith_tool_context_t *ctx, const char *args) {
    (void)ctx;
    char *pattern = NULL;
    char *path_arg = NULL;
    long long limit = TOOL_DEFAULT_FIND_LIMIT;
    int present = 0;
    pi_json *root = NULL;
    if (legacy_args(args)) {
        pattern = pith_util_strdup(args);
        if (pattern == NULL) {
            return tool_error("Out of memory");
        }
    } else {
        pith_tool_result_t *error = NULL;
        root = parse_object_args(args, &error);
        if (root == NULL) {
            return error;
        }
        if (json_string_copy(root, "pattern", &pattern) != 1 ||
            (json_string_copy(root, "path", &path_arg) != 1 && pi_json_has(root, "path")) ||
            json_floor_copy(root, "limit", &limit, &present) != 1) {
            free(pattern);
            free(path_arg);
            pi_json_free(root);
            return tool_error("Invalid find arguments");
        }
        if (limit < 1LL) {
            limit = 1LL;
        }
    }
    if (pattern == NULL || *pattern == '\0') {
        free(pattern);
        free(path_arg);
        pi_json_free(root);
        return tool_error("find pattern cannot be empty");
    }
    if (path_arg == NULL) {
        path_arg = pith_util_strdup(".");
    }
    char *search_path = resolve_path(path_arg, NULL);
    free(path_arg);
    pi_json_free(root);
    if (search_path == NULL || !pith_util_is_dir(search_path)) {
        free(search_path);
        free(pattern);
        return tool_error("Search directory not found");
    }
#ifndef PITH_PLATFORM_POSIX
    free(search_path);
    free(pattern);
    return tool_error("find requires fd on POSIX systems");
#else
    char max_results[64];
    if (limit == LLONG_MAX) {
        (void)snprintf(max_results, sizeof(max_results), "%lld", limit);
    } else {
        (void)snprintf(max_results, sizeof(max_results), "%lld", limit + 1LL);
    }
    const char *effective_pattern = pattern;
    while (effective_pattern[0] == '.' && effective_pattern[1] == '/') {
        effective_pattern += 2;
    }
    int path_pattern = strchr(effective_pattern, '/') != NULL;
    int relative_path_pattern = path_pattern && !pith_path_is_absolute(effective_pattern);
    int inside_git_repo = find_inside_git_repo(search_path);
    if (inside_git_repo < 0) {
        free(search_path);
        free(pattern);
        return tool_error("Out of memory");
    }
    char *full_pattern = NULL;
    if (relative_path_pattern) {
        char *escaped_root = find_escape_glob_root(search_path);
        if (escaped_root == NULL) {
            free(search_path);
            free(pattern);
            return tool_error("Out of memory");
        }
        full_pattern = string_printf("%s/%s", escaped_root, effective_pattern);
        free(escaped_root);
        if (full_pattern == NULL) {
            free(search_path);
            free(pattern);
            return tool_error("Out of memory");
        }
    }
    char *argv[24];
    size_t n = 0U;
    argv[n++] = (char *)"fd";
    argv[n++] = (char *)"--color=never";
    argv[n++] = (char *)"--hidden";
    if (!inside_git_repo) {
        argv[n++] = (char *)"--no-require-git";
    }
    argv[n++] = (char *)"--glob";
    argv[n++] = (char *)"--max-results";
    argv[n++] = max_results;
    if (path_pattern) {
        argv[n++] = (char *)"--full-path";
    }
    if (relative_path_pattern && find_pattern_is_lowercase(effective_pattern)) {
        argv[n++] = (char *)"--ignore-case";
    }
    argv[n++] = (char *)"--";
    argv[n++] = full_pattern != NULL ? full_pattern : (char *)effective_pattern;
    argv[n++] = search_path;
    argv[n] = NULL;
    process_result_t process = {{NULL, 0U, 0U}, 0, 0, 0, 0U};
    int run_result = run_argv(argv, NULL, 0.0, &process);
    free(full_pattern);
    free(pattern);
    if (run_result != 0) {
        int saved_errno = errno;
        buffer_free(&process.output);
        free(search_path);
        return tool_errorf("Cannot execute fd: %s", strerror(saved_errno));
    }
    if (process.exit_code != 0) {
        buffer_free(&process.output);
        free(search_path);
        return tool_errorf("fd failed with status %d", process.exit_code);
    }
    char *output = buffer_finish(&process.output);
    if (output == NULL) {
        buffer_free(&process.output);
        free(search_path);
        return tool_error("Out of memory");
    }
    if (*output == '\0') {
        buffer_free(&process.output);
        free(search_path);
        return pith_tool_result_create(PITH_TOOL_RESULT_SUCCESS,
                                       "No files found matching pattern", NULL,
                                       process.duration_ms);
    }

    /* fd receives an absolute search directory, but the tool contract presents
     * paths relative to that directory. Also retain a visible result-limit and
     * byte-cap notice instead of silently dropping entries. */
    tool_buffer_t relative = {NULL, 0U, 0U};
    size_t position = 0U;
    size_t result_count = 0U;
    size_t search_len = strlen(search_path);
    int limit_reached = 0;
    int ok = 1;
    while (position < process.output.len) {
        const char *line = process.output.data + position;
        size_t available = process.output.len - position;
        const char *newline = (const char *)memchr(line, '\n', available);
        size_t line_len = newline != NULL ? (size_t)(newline - line) : available;
        const char *relative_line = line;
        size_t relative_len = line_len;
        int prefix_match = line_len >= search_len &&
                           strncmp(line, search_path, search_len) == 0 &&
                           (search_path[search_len - 1U] == '/' ||
                            (line_len > search_len && line[search_len] == '/'));
        if (prefix_match) {
            size_t prefix = search_len;
            if (line_len > search_len && line[search_len] == '/') {
                ++prefix;
            }
            relative_line = line + prefix;
            relative_len = line_len - prefix;
            if (relative_len == 0U) {
                relative_line = (const char *)".";
                relative_len = 1U;
            }
        } else if (line_len >= 2U && line[0] == '.' && line[1] == '/') {
            relative_line = line + 2U;
            relative_len = line_len - 2U;
        }
        if ((unsigned long long)result_count >= (unsigned long long)limit) {
            limit_reached = 1;
        } else {
            if (result_count > 0U && !buffer_append_string(&relative, "\n")) {
                ok = 0;
                break;
            }
            if (!buffer_append(&relative, relative_line, relative_len)) {
                ok = 0;
                break;
            }
        }
        ++result_count;
        if (newline == NULL) {
            break;
        }
        position = (size_t)(newline - process.output.data) + 1U;
    }
    int byte_truncated = process.truncated;
    if (ok) {
        truncate_output_bytes(&relative, &byte_truncated);
    }
    char *limit_notice = NULL;
    if (ok && limit_reached) {
        long long next_limit = limit > LLONG_MAX / 2LL ? LLONG_MAX : limit * 2LL;
        limit_notice = string_printf(
            "%lld results limit reached. Use limit=%lld for more, or refine pattern",
            limit, next_limit);
        if (limit_notice == NULL) {
            ok = 0;
        }
    }
    if (ok && (limit_notice != NULL || byte_truncated)) {
        const char *byte_notice = byte_truncated ? "50.0KB limit reached" : NULL;
        if (!append_output_notice_pair(&relative, limit_notice, byte_notice)) {
            ok = 0;
        }
    }
    free(limit_notice);
    buffer_free(&process.output);
    free(search_path);
    if (!ok) {
        buffer_free(&relative);
        return tool_error("Out of memory");
    }
    return buffer_success_result(&relative, process.duration_ms);
#endif
}

#ifdef PITH_PLATFORM_POSIX
typedef struct {
    char **items;
    size_t count;
    size_t cap;
} string_list_t;

static void free_string_list(string_list_t *list) {
    for (size_t i = 0; i < list->count; ++i) {
        free(list->items[i]);
    }
    free(list->items);
}

static int string_list_push(string_list_t *list, const char *value) {
    if (list->count == list->cap) {
        size_t capacity = list->cap == 0U ? 16U : list->cap * 2U;
        if (capacity < list->cap || capacity > SIZE_MAX / sizeof(*list->items)) {
            return 0;
        }
        char **items = (char **)realloc(list->items, capacity * sizeof(*items));
        if (items == NULL) {
            return 0;
        }
        list->items = items;
        list->cap = capacity;
    }
    list->items[list->count] = pith_util_strdup(value);
    if (list->items[list->count] == NULL) {
        return 0;
    }
    list->count++;
    return 1;
}

static int compare_strings(const void *left, const void *right) {
    const char *a = *(const char *const *)left;
    const char *b = *(const char *const *)right;
    int result = pith_util_strcasecmp(a, b);
    return result != 0 ? result : strcmp(a, b);
}
#endif

static pith_tool_result_t *tool_ls_callback(pith_tool_context_t *ctx, const char *args) {
    (void)ctx;
    char *path_arg = NULL;
    long long limit = TOOL_DEFAULT_LS_LIMIT;
    int present = 0;
    pi_json *root = NULL;
    if (legacy_args(args)) {
        path_arg = pith_util_strdup(args);
        if (path_arg == NULL) {
            return tool_error("Out of memory");
        }
    } else {
        pith_tool_result_t *error = NULL;
        root = parse_object_args(args, &error);
        if (root == NULL) {
            return error;
        }
        if ((json_string_copy(root, "path", &path_arg) != 1 && pi_json_has(root, "path")) ||
            json_floor_copy(root, "limit", &limit, &present) != 1) {
            free(path_arg);
            pi_json_free(root);
            return tool_error("Invalid ls arguments");
        }
        if (limit < 1LL) {
            limit = 1LL;
        }
    }
    if (path_arg == NULL) {
        path_arg = pith_util_strdup(".");
    }
    char *path = resolve_path(path_arg, NULL);
    free(path_arg);
    pi_json_free(root);
    if (path == NULL || !pith_util_is_dir(path)) {
        free(path);
        return tool_error("Directory not found");
    }
#ifndef PITH_PLATFORM_POSIX
    free(path);
    return tool_error("ls requires POSIX directory APIs");
#else
    DIR *directory = opendir(path);
    if (directory == NULL) {
        int saved_errno = errno;
        free(path);
        return tool_errorf("Cannot read directory: %s", strerror(saved_errno));
    }
    string_list_t list = {NULL, 0U, 0U};
    int ok = 1;
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (!string_list_push(&list, entry->d_name)) {
            ok = 0;
            break;
        }
    }
    (void)closedir(directory);
    if (!ok) {
        free_string_list(&list);
        free(path);
        return tool_error("Out of memory");
    }
    qsort(list.items, list.count, sizeof(*list.items), compare_strings);
    tool_buffer_t output = {NULL, 0U, 0U};
    size_t shown = 0U;
    int more_entries = 0;
    for (size_t i = 0; i < list.count; ++i) {
        if ((unsigned long long)shown >= (unsigned long long)limit) {
            more_entries = 1;
            break;
        }
        size_t path_len = strlen(path);
        size_t name_len = strlen(list.items[i]);
        if (path_len > SIZE_MAX - name_len - 2U) {
            ok = 0;
            break;
        }
        char *full_path = (char *)malloc(path_len + name_len + 2U);
        if (full_path == NULL) {
            ok = 0;
            break;
        }
        (void)snprintf(full_path, path_len + name_len + 2U, "%s/%s", path, list.items[i]);
        int exists = pith_file_exists(full_path);
        int is_dir = pith_util_is_dir(full_path);
        free(full_path);
        if (!exists) {
            continue;
        }
        if (shown > 0U && !buffer_append_string(&output, "\n")) {
            ok = 0;
            break;
        }
        if (!buffer_append_string(&output, list.items[i]) ||
            (is_dir && !buffer_append_string(&output, "/"))) {
            ok = 0;
            break;
        }
        shown++;
    }
    int byte_truncated = 0;
    if (ok) {
        truncate_output_bytes(&output, &byte_truncated);
    }
    char *limit_notice = NULL;
    if (ok && more_entries) {
        long long next_limit = limit > LLONG_MAX / 2LL ? LLONG_MAX : limit * 2LL;
        limit_notice = string_printf(
            "%lld entries limit reached. Use limit=%lld for more", limit, next_limit);
        if (limit_notice == NULL) {
            ok = 0;
        }
    }
    if (ok && (limit_notice != NULL || byte_truncated)) {
        const char *byte_notice = byte_truncated ? "50.0KB limit reached" : NULL;
        if (!append_output_notice_pair(&output, limit_notice, byte_notice)) {
            ok = 0;
        }
    }
    free(limit_notice);
    free_string_list(&list);
    free(path);
    if (!ok) {
        buffer_free(&output);
        return tool_error("Out of memory");
    }
    if (shown == 0U) {
        buffer_free(&output);
        return pith_tool_result_create(PITH_TOOL_RESULT_SUCCESS, "(empty directory)", NULL, 0U);
    }
    return buffer_success_result(&output, 0U);
#endif
}

static const pith_tool_info_t s_builtin_tools[] = {
    {PITH_TOOL_READ, "read", "Read file content",
     "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"},\"offset\":{\"type\":\"integer\"},\"limit\":{\"type\":\"integer\"}},\"required\":[\"path\"]}",
     tool_read_callback, true},
    {PITH_TOOL_WRITE, "write", "Write file content",
     "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"},\"content\":{\"type\":\"string\"}},\"required\":[\"path\",\"content\"]}",
     tool_write_callback, true},
    {PITH_TOOL_EDIT, "edit", "Edit file content using exact replacements",
     "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"},\"edits\":{\"type\":\"array\"}},\"required\":[\"path\",\"edits\"]}",
     tool_edit_callback, true},
    {PITH_TOOL_BASH, "bash", "Execute a shell command",
     "{\"type\":\"object\",\"properties\":{\"command\":{\"type\":\"string\"},\"timeout\":{\"type\":\"number\"}},\"required\":[\"command\"]}",
     tool_bash_callback, true},
    {PITH_TOOL_GREP, "grep", "Search file contents with ripgrep",
     "{\"type\":\"object\",\"properties\":{\"pattern\":{\"type\":\"string\"},\"path\":{\"type\":\"string\"},\"glob\":{\"type\":\"string\"},\"ignoreCase\":{\"type\":\"boolean\"},\"literal\":{\"type\":\"boolean\"},\"context\":{\"type\":\"integer\"},\"limit\":{\"type\":\"integer\"}},\"required\":[\"pattern\"]}",
     tool_grep_callback, true},
    {PITH_TOOL_FIND, "find", "Find files by glob pattern with fd",
     "{\"type\":\"object\",\"properties\":{\"pattern\":{\"type\":\"string\"},\"path\":{\"type\":\"string\"},\"limit\":{\"type\":\"integer\"}},\"required\":[\"pattern\"]}",
     tool_find_callback, true},
    {PITH_TOOL_LS, "ls", "List directory contents",
     "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"},\"limit\":{\"type\":\"integer\"}}}",
     tool_ls_callback, true}
};

const pith_tool_info_t *pith_tool_get_builtin_tools(void) {
    return s_builtin_tools;
}

pith_tool_t *pith_tool_create(const pith_tool_info_t *info) {
    if (info == NULL || info->name == NULL) {
        return NULL;
    }
    pith_tool_t *tool = (pith_tool_t *)malloc(sizeof(*tool));
    if (tool == NULL) {
        return NULL;
    }
    tool->name = pith_util_strdup(info->name);
    tool->description = info->description != NULL ? pith_util_strdup(info->description) : NULL;
    tool->callback = info->callback;
    tool->context = NULL;
    if (tool->name == NULL || (info->description != NULL && tool->description == NULL)) {
        free(tool->name);
        free(tool->description);
        free(tool);
        return NULL;
    }
    return tool;
}

void pith_tool_free(pith_tool_t *tool) {
    if (tool == NULL) {
        return;
    }
    free(tool->name);
    free(tool->description);
    free(tool);
}

pith_tool_result_t *pith_tool_execute(pith_tool_t *tool, const char *args) {
    if (tool == NULL || tool->callback == NULL) {
        return tool_error("Invalid tool");
    }
    pith_tool_context_t context = {NULL};
    return tool->callback(&context, args);
}

pith_tool_result_t *pith_tool_execute_by_name(const char *name, const char *args) {
    if (name != NULL) {
        for (size_t i = 0; i < sizeof(s_builtin_tools) / sizeof(s_builtin_tools[0]); ++i) {
            if (pith_util_strcmp(s_builtin_tools[i].name, name) == 0) {
                pith_tool_context_t context = {NULL};
                return s_builtin_tools[i].callback(&context, args);
            }
        }
    }
    return tool_error("Tool not found");
}
