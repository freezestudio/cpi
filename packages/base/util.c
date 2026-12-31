#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "base/pi_util.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#ifdef _WIN32
#include <bcrypt.h>
#endif

void *pi_malloc(size_t size) {
    void *ptr = malloc(size == 0 ? 1 : size);
    if (ptr == NULL) abort();
    return ptr;
}

void *pi_realloc(void *ptr, size_t size) {
    void *result = realloc(ptr, size == 0 ? 1 : size);
    if (result == NULL) abort();
    return result;
}

char *pi_strdup(const char *text) {
    if (text == NULL) return NULL;
    return pi_strndup(text, strlen(text));
}

char *pi_strndup(const char *text, size_t len) {
    char *copy = pi_malloc(len + 1);
    if (len != 0) memcpy(copy, text, len);
    copy[len] = '\0';
    return copy;
}

char *pi_asprintf(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    va_list copy;
    va_copy(copy, args);
    int needed = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (needed < 0) {
        va_end(args);
        return pi_strdup("");
    }
    char *out = pi_malloc((size_t)needed + 1);
    vsnprintf(out, (size_t)needed + 1, fmt, args);
    va_end(args);
    return out;
}

void pi_buf_init(pi_buf_t *buf) {
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
}

void pi_buf_free(pi_buf_t *buf) {
    free(buf->data);
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
}

void pi_buf_reset(pi_buf_t *buf) {
    buf->len = 0;
    if (buf->data != NULL) buf->data[0] = '\0';
}

static void buf_ensure(pi_buf_t *buf, size_t needed) {
    if (needed + 1 <= buf->cap) return;
    size_t cap = buf->cap == 0 ? 64 : buf->cap;
    while (cap < needed + 1) {
        if (cap > SIZE_MAX / 2) {
            cap = needed + 1;
            break;
        }
        cap *= 2;
    }
    buf->data = pi_realloc(buf->data, cap);
    buf->cap = cap;
}

int pi_buf_append_n(pi_buf_t *buf, const char *text, size_t len) {
    if (len == 0) {
        buf_ensure(buf, buf->len);
        buf->data[buf->len] = '\0';
        return 1;
    }
    if (text == NULL) return 0;
    buf_ensure(buf, buf->len + len);
    memcpy(buf->data + buf->len, text, len);
    buf->len += len;
    buf->data[buf->len] = '\0';
    return 1;
}

int pi_buf_append(pi_buf_t *buf, const char *text) {
    if (text == NULL) return 1;
    return pi_buf_append_n(buf, text, strlen(text));
}

int pi_buf_append_char(pi_buf_t *buf, char ch) {
    return pi_buf_append_n(buf, &ch, 1);
}

int pi_buf_appendf(pi_buf_t *buf, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    va_list copy;
    va_copy(copy, args);
    int needed = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (needed < 0) {
        va_end(args);
        return 0;
    }
    buf_ensure(buf, buf->len + (size_t)needed);
    vsnprintf(buf->data + buf->len, buf->cap - buf->len, fmt, args);
    va_end(args);
    buf->len += (size_t)needed;
    return 1;
}

char *pi_buf_steal(pi_buf_t *buf) {
    if (buf->data == NULL) return pi_strdup("");
    char *data = buf->data;
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
    return data;
}

const char *pi_buf_cstr(const pi_buf_t *buf) {
    return buf->data != NULL ? buf->data : "";
}

char *pi_str_trim(char *text) {
    if (text == NULL) return NULL;
    while (*text != '\0' && isspace((unsigned char)*text)) text++;
    size_t len = strlen(text);
    while (len > 0 && isspace((unsigned char)text[len - 1])) text[--len] = '\0';
    return text;
}

char *pi_str_trim_dup(const char *text) {
    if (text == NULL) return NULL;
    char *copy = pi_strdup(text);
    char *trimmed = pi_str_trim(copy);
    char *out = pi_strdup(trimmed);
    free(copy);
    return out;
}

bool pi_str_startswith(const char *text, const char *prefix) {
    if (text == NULL || prefix == NULL) return false;
    size_t plen = strlen(prefix);
    return strncmp(text, prefix, plen) == 0;
}

bool pi_str_endswith(const char *text, const char *suffix) {
    if (text == NULL || suffix == NULL) return false;
    size_t len = strlen(text);
    size_t slen = strlen(suffix);
    return slen <= len && memcmp(text + len - slen, suffix, slen) == 0;
}

bool pi_str_contains(const char *text, const char *needle) {
    if (text == NULL || needle == NULL) return false;
    return strstr(text, needle) != NULL;
}

bool pi_str_iequals(const char *a, const char *b) {
    if (a == NULL || b == NULL) return a == b;
    while (*a != '\0' && *b != '\0') {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

char *pi_str_lower(const char *text) {
    if (text == NULL) return NULL;
    size_t len = strlen(text);
    char *out = pi_malloc(len + 1);
    for (size_t i = 0; i < len; ++i) {
        out[i] = (char)tolower((unsigned char)text[i]);
    }
    out[len] = '\0';
    return out;
}

char *pi_str_replace_all(const char *text, const char *needle, const char *replacement) {
    if (text == NULL) return NULL;
    if (needle == NULL || needle[0] == '\0') return pi_strdup(text);
    if (replacement == NULL) replacement = "";
    size_t nlen = strlen(needle);
    pi_buf_t buf;
    pi_buf_init(&buf);
    const char *cursor = text;
    const char *hit = strstr(cursor, needle);
    while (hit != NULL) {
        pi_buf_append_n(&buf, cursor, (size_t)(hit - cursor));
        pi_buf_append(&buf, replacement);
        cursor = hit + nlen;
        hit = strstr(cursor, needle);
    }
    pi_buf_append(&buf, cursor);
    return pi_buf_steal(&buf);
}

bool pi_glob_has_magic(const char *pattern) {
    if (pattern == NULL) return false;
    for (const char *p = pattern; *p != '\0'; ++p) {
        if (*p == '\\' && p[1] != '\0') {
            p++;
            continue;
        }
        if (*p == '*' || *p == '?' || *p == '[' || *p == '{') return true;
        if (*p == '!') return true;
        if ((*p == '@' || *p == '+') && p[1] == '(') return true;
    }
    return false;
}

static bool glob_char_eq(char a, char b, bool nocase) {
    if (a == b) return true;
    if (!nocase) return false;
    return tolower((unsigned char)a) == tolower((unsigned char)b);
}

/* Returns -1 when p is not a valid character class, 0 for no match, 1 for match. */
static int glob_class_match(const char *p, char c, bool nocase, bool pathname, size_t *consumed) {
    const char *q = p + 1;
    bool negate = false;
    if (*q == '!' || *q == '^') {
        negate = true;
        q++;
    }
    bool matched = false;
    bool has_content = false;
    if (*q == ']') {
        has_content = true;
        if (glob_char_eq(']', c, nocase)) matched = true;
        q++;
    }
    while (*q != '\0' && *q != ']') {
        char start;
        if (*q == '\\' && q[1] != '\0') {
            q++;
            start = *q;
        } else {
            start = *q;
        }
        q++;
        char end = start;
        if (*q == '-' && q[1] != '\0' && q[1] != ']') {
            q++;
            if (*q == '\\' && q[1] != '\0') q++;
            end = *q;
            q++;
        }
        unsigned char lo = (unsigned char)start;
        unsigned char hi = (unsigned char)end;
        unsigned char ch = (unsigned char)c;
        if (nocase) {
            lo = (unsigned char)tolower(lo);
            hi = (unsigned char)tolower(hi);
            ch = (unsigned char)tolower(ch);
        }
        if ((lo <= hi && ch >= lo && ch <= hi) || (lo > hi && ch >= hi && ch <= lo)) matched = true;
        has_content = true;
    }
    if (*q != ']' || !has_content) return -1;
    *consumed = (size_t)(q - p + 1);
    if (pathname && c == '/') return 0;
    return negate ? !matched : matched;
}

typedef struct glob_expand_context {
    int budget;
    int depth;
    int steps;
    unsigned flags;
} glob_expand_context_t;

static bool glob_match_here(const char *p, const char *t, glob_expand_context_t *ctx);

static const char *glob_extglob_end(const char *open_paren) {
    int depth = 1;
    bool in_class = false;
    const char *q = open_paren + 1;
    while (*q != '\0') {
        if (*q == '\\' && q[1] != '\0') { q += 2; continue; }
        if (in_class) {
            if (*q == ']') in_class = false;
            q++;
            continue;
        }
        if (*q == '[') { in_class = true; q++; continue; }
        if (*q == '(') depth++;
        else if (*q == ')') {
            depth--;
            if (depth == 0) return q + 1;
        }
        q++;
    }
    return NULL;
}

static void glob_extglob_split(const char *start, const char *end, pi_strlist_t *out) {
    size_t depth = 0;
    bool in_class = false;
    const char *seg = start;
    for (const char *q = start; q < end; ++q) {
        if (*q == '\\' && q + 1 < end) { q++; continue; }
        if (in_class) { if (*q == ']') in_class = false; continue; }
        if (*q == '[') { in_class = true; continue; }
        if (*q == '(') { depth++; continue; }
        if (*q == ')') { if (depth > 0) depth--; continue; }
        if (*q == '|' && depth == 0) {
            pi_strlist_push_owned(out, pi_strndup(seg, (size_t)(q - seg)));
            seg = q + 1;
        }
    }
    pi_strlist_push_owned(out, pi_strndup(seg, (size_t)(end - seg)));
}

static bool glob_is_extglob(const char *p) {
    return (*p == '@' || *p == '?' || *p == '+' || *p == '*' || *p == '!') && p[1] == '(';
}

static bool glob_match_here(const char *p, const char *t, glob_expand_context_t *ctx) {
    if (ctx->steps-- <= 0) return false;
    bool nocase = (ctx->flags & PI_GLOB_CASE_INSENSITIVE) != 0;
    bool pathname = (ctx->flags & PI_GLOB_PATHNAME) != 0;
    while (*p != '\0') {
        if (*p == '\\') {
            if (p[1] == '\0') return *t == '\\';
            p++;
            if (*t == '\0' || !glob_char_eq(*p, *t, nocase)) return false;
            p++;
            t++;
            continue;
        }
        if (glob_is_extglob(p)) {
            const char *end = glob_extglob_end(p + 1);
            if (end != NULL) {
                pi_strlist_t alts;
                pi_strlist_init(&alts);
                glob_extglob_split(p + 2, end - 1, &alts);
                char *group = pi_strndup(p, (size_t)(end - p));
                char op = *p;
                const char *rest = end;
                bool matched = false;
                if (op == '!') {
                    size_t limit = strlen(t);
                    if (pathname) {
                        const char *slash = strchr(t, '/');
                        if (slash != NULL) limit = (size_t)(slash - t);
                    }
                    for (size_t k = 0; k <= limit && !matched; ++k) {
                        char *prefix = pi_strndup(t, k);
                        bool excluded = false;
                        for (size_t i = 0; i < alts.count; ++i) {
                            if (glob_match_here(alts.items[i], prefix, ctx)) { excluded = true; break; }
                        }
                        free(prefix);
                        if (!excluded && glob_match_here(rest, t + k, ctx)) matched = true;
                    }
                } else {
                    if (op == '*' || op == '?') {
                        matched = glob_match_here(rest, t, ctx);
                    }
                    for (size_t i = 0; i < alts.count && !matched; ++i) {
                        const char *alt = alts.items[i];
                        char *combined = pi_asprintf("%s%s", alt, rest);
                        if (glob_match_here(combined, t, ctx)) matched = true;
                        free(combined);
                        if (matched) break;
                        if (op == '+' || op == '*') {
                            if (!glob_match_here(alt, "", ctx)) {
                                char *repeat = pi_asprintf("%s%s%s", alt, group, rest);
                                if (glob_match_here(repeat, t, ctx)) matched = true;
                                free(repeat);
                            }
                        }
                    }
                }
                free(group);
                pi_strlist_free(&alts);
                return matched;
            }
        }
        if (*p == '*') {
            if (pathname && p[1] == '*') {
                while (p[1] == '*') p++;
                p++;
                if (*p == '/') {
                    if (glob_match_here(p + 1, t, ctx)) return true;
                    for (const char *s = t; *s != '\0'; ++s) {
                        if (*s == '/' && glob_match_here(p + 1, s + 1, ctx)) return true;
                    }
                    return false;
                }
                if (glob_match_here(p, t, ctx)) return true;
                for (const char *s = t; *s != '\0'; ++s) {
                    if (glob_match_here(p, s + 1, ctx)) return true;
                }
                return false;
            }
            p++;
            if (!pathname) {
                for (;;) {
                    if (glob_match_here(p, t, ctx)) return true;
                    if (*t == '\0') break;
                    t++;
                }
                return false;
            }
            if (glob_match_here(p, t, ctx)) return true;
            while (*t != '\0' && *t != '/') {
                t++;
                if (glob_match_here(p, t, ctx)) return true;
            }
            return false;
        }
        if (*p == '?') {
            if (*t == '\0' || (pathname && *t == '/')) return false;
            p++;
            t++;
            continue;
        }
        if (*p == '[') {
            if (*t == '\0') return false;
            size_t consumed = 0;
            int matched = glob_class_match(p, *t, nocase, pathname, &consumed);
            if (matched >= 0) {
                if (!matched) return false;
                p += consumed;
                t++;
                continue;
            }
        }
        if (*t == '\0' || !glob_char_eq(*p, *t, nocase)) return false;
        p++;
        t++;
    }
    return *t == '\0';
}

typedef struct glob_range {
    int kind; /* 1 = numeric, 2 = single-character */
    long start;
    long end;
    long step;
    int width;
} glob_range_t;

static bool glob_parse_number(const char *s, size_t len, long *value, int *width) {
    if (len == 0) return false;
    size_t i = 0;
    bool negate = false;
    if (s[i] == '-' || s[i] == '+') {
        negate = s[i] == '-';
        i++;
        if (i >= len) return false;
    }
    size_t digit_start = i;
    if (i >= len) return false;
    unsigned long long acc = 0;
    for (; i < len; ++i) {
        if (!isdigit((unsigned char)s[i])) return false;
        acc = acc * 10u + (unsigned long long)(s[i] - '0');
        if (acc > 2147483647ULL) return false;
    }
    long signed_value = negate ? -(long)acc : (long)acc;
    if (value != NULL) *value = signed_value;
    if (width != NULL) {
        bool leading_zero = s[digit_start] == '0' && (len - digit_start) > 1;
        *width = (!negate && leading_zero) ? (int)(len - digit_start) : 0;
    }
    return true;
}

static bool glob_parse_range(const char *s, size_t len, glob_range_t *out) {
    for (size_t i = 0; i < len; ++i) {
        if (s[i] == '{' || s[i] == '}' || s[i] == '\\') return false;
    }
    size_t starts[4];
    size_t lengths[4];
    int segments = 0;
    size_t cur = 0;
    for (size_t i = 0; i < len;) {
        if (i + 1 < len && s[i] == '.' && s[i + 1] == '.') {
            if (segments >= 2) return false;
            starts[segments] = cur;
            lengths[segments] = i - cur;
            segments++;
            cur = i + 2;
            i += 2;
        } else {
            i++;
        }
    }
    starts[segments] = cur;
    lengths[segments] = len - cur;
    segments++;
    if (segments < 2 || segments > 3) return false;
    if (lengths[0] == 0 || lengths[1] == 0) return false;
    if (segments == 3 && lengths[2] == 0) return false;

    const char *first = s + starts[0];
    const char *second = s + starts[1];
    long start = 0, end = 0, step = 1;
    int width1 = 0, width2 = 0;
    bool numeric = glob_parse_number(first, lengths[0], &start, &width1) &&
                   glob_parse_number(second, lengths[1], &end, &width2);
    if (numeric) {
        if (segments == 3) {
            long parsed_step = 0;
            if (!glob_parse_number(s + starts[2], lengths[2], &parsed_step, NULL) || parsed_step == 0) return false;
            step = parsed_step < 0 ? -parsed_step : parsed_step;
        }
        int width = width1 > width2 ? width1 : width2;
        out->kind = 1;
        out->start = start;
        out->end = end;
        out->step = step;
        out->width = width;
        return true;
    }
    if (lengths[0] != 1 || lengths[1] != 1) return false;
    if (!isalpha((unsigned char)first[0]) || !isalpha((unsigned char)second[0])) return false;
    if (segments == 3) {
        long parsed_step = 0;
        if (!glob_parse_number(s + starts[2], lengths[2], &parsed_step, NULL) || parsed_step == 0) return false;
        step = parsed_step < 0 ? -parsed_step : parsed_step;
    }
    out->kind = 2;
    out->start = (unsigned char)first[0];
    out->end = (unsigned char)second[0];
    out->step = step;
    out->width = 0;
    return true;
}

static bool glob_find_brace(const char *pattern, size_t len, size_t *open_out, size_t *close_out) {
    for (size_t i = 0; i < len; ++i) {
        if (pattern[i] == '\\' && i + 1 < len) {
            i++;
            continue;
        }
        if (pattern[i] != '{') continue;
        int depth = 1;
        bool has_comma = false;
        size_t j = i + 1;
        for (; j < len; ++j) {
            if (pattern[j] == '\\' && j + 1 < len) {
                j++;
                continue;
            }
            if (pattern[j] == '{') depth++;
            else if (pattern[j] == '}') {
                depth--;
                if (depth == 0) break;
            } else if (pattern[j] == ',' && depth == 1) {
                has_comma = true;
            }
        }
        if (j >= len || depth != 0) continue;
        if (has_comma) {
            *open_out = i;
            *close_out = j;
            return true;
        }
        glob_range_t range;
        if (glob_parse_range(pattern + i + 1, j - i - 1, &range)) {
            *open_out = i;
            *close_out = j;
            return true;
        }
    }
    return false;
}

static char *glob_replace_brace(const char *pattern, size_t open, size_t close,
                                const char *replacement, size_t replacement_len) {
    size_t plen = strlen(pattern);
    size_t suffix = plen - close - 1;
    size_t total = open + replacement_len + suffix;
    char *out = pi_malloc(total + 1);
    memcpy(out, pattern, open);
    memcpy(out + open, replacement, replacement_len);
    memcpy(out + open + replacement_len, pattern + close + 1, suffix);
    out[total] = '\0';
    return out;
}

static bool glob_match_expanded(const char *pattern, const char *text, glob_expand_context_t *ctx);

static bool glob_match_expanded_body(const char *pattern, const char *text, glob_expand_context_t *ctx) {
    size_t len = strlen(pattern);
    size_t open = 0, close = 0;
    if (!glob_find_brace(pattern, len, &open, &close)) {
        return glob_match_here(pattern, text, ctx);
    }
    const char *content = pattern + open + 1;
    size_t clen = close - open - 1;
    glob_range_t range;
    if (glob_parse_range(content, clen, &range)) {
        bool ascending = range.start <= range.end;
        long delta = (ascending ? range.step : -range.step);
        for (long value = range.start;; value += delta) {
            if (ctx->budget-- <= 0) return false;
            char *replacement = NULL;
            if (range.kind == 1) {
                replacement = range.width > 0 ? pi_asprintf("%0*ld", range.width, value) : pi_asprintf("%ld", value);
            } else {
                char ch = (char)value;
                replacement = pi_strndup(&ch, 1);
            }
            char *next = glob_replace_brace(pattern, open, close, replacement, strlen(replacement));
            free(replacement);
            bool matched = glob_match_expanded(next, text, ctx);
            free(next);
            if (matched) return true;
            if ((ascending && value >= range.end) || (!ascending && value <= range.end)) break;
        }
        return false;
    }
    int depth = 0;
    size_t seg_start = 0;
    for (size_t i = 0; i <= clen; ++i) {
        bool split = i == clen;
        if (!split) {
            char c = content[i];
            if (c == '\\' && i + 1 < clen) {
                i++;
                continue;
            }
            if (c == '{') depth++;
            else if (c == '}') {
                if (depth > 0) depth--;
            } else if (c == ',' && depth == 0) {
                split = true;
            }
        }
        if (!split) continue;
        if (ctx->budget-- <= 0) return false;
        char *next = glob_replace_brace(pattern, open, close, content + seg_start, i - seg_start);
        bool matched = glob_match_expanded(next, text, ctx);
        free(next);
        if (matched) return true;
        seg_start = i + 1;
    }
    return false;
}

static bool glob_match_expanded(const char *pattern, const char *text, glob_expand_context_t *ctx) {
    if (ctx->depth >= 32 || ctx->budget <= 0) return false;
    ctx->depth++;
    bool matched = glob_match_expanded_body(pattern, text, ctx);
    ctx->depth--;
    return matched;
}

bool pi_glob_match(const char *pattern, const char *text, unsigned flags) {
    if (pattern == NULL || text == NULL) return false;
    bool negate = false;
    while (pattern[0] == '!' && pattern[1] != '(') {
        negate = !negate;
        pattern++;
    }
    glob_expand_context_t ctx;
    ctx.budget = 2048;
    ctx.depth = 0;
    ctx.steps = 200000;
    ctx.flags = flags;
    bool matched = glob_match_expanded(pattern, text, &ctx);
    return negate ? !matched : matched;
}

void pi_glob_split_patterns(const char *text, pi_strlist_t *out) {
    if (text == NULL || out == NULL) return;
    int brace_depth = 0;
    bool in_class = false;
    const char *start = text;
    for (const char *p = text;; ++p) {
        char c = *p;
        if (c == '\\' && p[1] != '\0') {
            p++;
            continue;
        }
        if (in_class) {
            if (c == ']') in_class = false;
        } else if (c == '[') {
            in_class = true;
        } else if (c == '{') {
            brace_depth++;
        } else if (c == '}' && brace_depth > 0) {
            brace_depth--;
        }
        if (c == '\0' || (c == ',' && brace_depth == 0 && !in_class)) {
            size_t len = (size_t)(p - start);
            if (len > 0) {
                char *piece = pi_strndup(start, len);
                char *trimmed = pi_str_trim(piece);
                if (trimmed[0] != '\0') pi_strlist_push(out, trimmed);
                free(piece);
            }
            if (c == '\0') break;
            start = p + 1;
        }
    }
}

void pi_strlist_init(pi_strlist_t *list) {
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

void pi_strlist_free(pi_strlist_t *list) {
    for (size_t i = 0; i < list->count; ++i) free(list->items[i]);
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

int pi_strlist_push_owned(pi_strlist_t *list, char *item) {
    if (list->count == list->cap) {
        size_t cap = list->cap == 0 ? 8 : list->cap * 2;
        list->items = pi_realloc(list->items, cap * sizeof(char *));
        list->cap = cap;
    }
    list->items[list->count++] = item;
    return 1;
}

int pi_strlist_push(pi_strlist_t *list, const char *item) {
    return pi_strlist_push_owned(list, pi_strdup(item != NULL ? item : ""));
}

int pi_strlist_contains(const pi_strlist_t *list, const char *item) {
    for (size_t i = 0; i < list->count; ++i) {
        if (strcmp(list->items[i], item) == 0) return 1;
    }
    return 0;
}

char *pi_strlist_join(const pi_strlist_t *list, const char *sep) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    if (sep == NULL) sep = "";
    for (size_t i = 0; i < list->count; ++i) {
        if (i > 0) pi_buf_append(&buf, sep);
        pi_buf_append(&buf, list->items[i]);
    }
    return pi_buf_steal(&buf);
}

pi_strlist_t pi_str_split(const char *text, const char *delimiters) {
    pi_strlist_t list;
    pi_strlist_init(&list);
    if (text == NULL || delimiters == NULL) return list;
    const char *start = text;
    for (const char *p = text;; ++p) {
        if (*p == '\0' || strchr(delimiters, *p) != NULL) {
            if (p > start) {
                char *part = pi_strndup(start, (size_t)(p - start));
                pi_strlist_push_owned(&list, part);
            }
            if (*p == '\0') break;
            start = p + 1;
        }
    }
    return list;
}

static int cmp_str_ptr(const void *a, const void *b) {
    const char *const *left = a;
    const char *const *right = b;
    return strcmp(*left, *right);
}

void pi_strlist_sort(pi_strlist_t *list) {
    if (list->count > 1) qsort(list->items, list->count, sizeof(char *), cmp_str_ptr);
}

char *pi_home_dir(void) {
#ifdef _WIN32
    const char *home = getenv("HOME");
    if (home != NULL && home[0] != '\0') return pi_strdup(home);
    const char *profile = getenv("USERPROFILE");
    if (profile != NULL && profile[0] != '\0') return pi_strdup(profile);
    const char *drive = getenv("HOMEDRIVE");
    const char *path = getenv("HOMEPATH");
    if (drive != NULL && path != NULL) return pi_asprintf("%s%s", drive, path);
    return pi_strdup(".");
#else
    const char *home = getenv("HOME");
    if (home != NULL && home[0] != '\0') return pi_strdup(home);
    const char *user = getenv("USER");
    if (user != NULL) return pi_asprintf("/home/%s", user);
    return pi_strdup("/tmp");
#endif
}

static void pi_path_slashes(char *text) {
#ifdef _WIN32
    for (; text != NULL && *text != '\0'; ++text) {
        if (*text == '\\') *text = '/';
    }
#else
    (void)text;
#endif
}

char *pi_temp_dir(void) {
    const char *tmp = getenv("TMPDIR");
    if (tmp != NULL && tmp[0] != '\0') return pi_strdup(tmp);
#ifdef _WIN32
    const char *temp = getenv("TEMP");
    if (temp != NULL && temp[0] != '\0') {
        char *slashed = pi_strdup(temp);
        pi_path_slashes(slashed);
        return slashed;
    }
    const char *tmp2 = getenv("TMP");
    if (tmp2 != NULL && tmp2[0] != '\0') {
        char *slashed = pi_strdup(tmp2);
        pi_path_slashes(slashed);
        return slashed;
    }
    return pi_strdup(".");
#else
    return pi_strdup("/tmp");
#endif
}

char *pi_cwd(void) {
    char buffer[4096];
    if (getcwd(buffer, sizeof(buffer)) == NULL) return pi_strdup(".");
    pi_path_slashes(buffer);
    return pi_strdup(buffer);
}

char *pi_path_expand_home(const char *path) {
    if (path == NULL) return NULL;
    if (path[0] == '~' && (path[1] == '\0' || path[1] == '/')) {
        char *home = pi_home_dir();
        char *out = pi_asprintf("%s%s", home, path + 1);
        free(home);
        return out;
    }
    return pi_strdup(path);
}

bool pi_path_is_absolute(const char *path) {
    if (path == NULL) return false;
#ifdef _WIN32
    if (path[0] == '/' || path[0] == '\\') return true;
    if (isalpha((unsigned char)path[0]) && path[1] == ':' &&
        (path[2] == '/' || path[2] == '\\')) return true;
    return false;
#else
    return path[0] == '/';
#endif
}

char *pi_path_join(const char *left, const char *right) {
    if (left == NULL || left[0] == '\0') return pi_strdup(right != NULL ? right : "");
    if (right == NULL || right[0] == '\0') return pi_strdup(left);
    if (pi_path_is_absolute(right)) return pi_strdup(right);
    size_t llen = strlen(left);
#ifdef _WIN32
    bool slash = left[llen - 1] == '/' || left[llen - 1] == '\\';
#else
    bool slash = left[llen - 1] == '/';
#endif
    return pi_asprintf("%s%s%s", left, slash ? "" : "/", right);
}

static char *path_dirname_slashed(const char *path) {
    size_t len = strlen(path);
    while (len > 1 && path[len - 1] == '/') len--;
    size_t end = len;
    while (end > 0 && path[end - 1] != '/') end--;
    if (end == 0) return pi_strdup(".");
    while (end > 1 && path[end - 1] == '/') end--;
    return pi_strndup(path, end == 0 ? 1 : end);
}

static char *path_basename_slashed(const char *path) {
    size_t len = strlen(path);
    while (len > 1 && path[len - 1] == '/') len--;
    size_t start = len;
    while (start > 0 && path[start - 1] != '/') start--;
    return pi_strndup(path + start, len - start);
}

char *pi_path_dirname(const char *path) {
    if (path == NULL || path[0] == '\0') return pi_strdup(".");
#ifdef _WIN32
    char *copy = pi_strdup(path);
    pi_path_slashes(copy);
    char *result = path_dirname_slashed(copy);
    free(copy);
    return result;
#else
    return path_dirname_slashed(path);
#endif
}

char *pi_path_basename(const char *path) {
    if (path == NULL || path[0] == '\0') return pi_strdup("");
#ifdef _WIN32
    char *copy = pi_strdup(path);
    pi_path_slashes(copy);
    char *result = path_basename_slashed(copy);
    free(copy);
    return result;
#else
    return path_basename_slashed(path);
#endif
}

char *pi_path_normalize(const char *path) {
    if (path == NULL) return NULL;
#ifdef _WIN32
    char *copy = pi_strdup(path);
    pi_path_slashes(copy);
    char drive[3] = {0, 0, 0};
    const char *p = copy;
    if (isalpha((unsigned char)p[0]) && p[1] == ':') {
        drive[0] = p[0];
        drive[1] = ':';
        p += 2;
    }
    bool absolute = p[0] == '/';
    pi_strlist_t parts;
    pi_strlist_init(&parts);
    while (*p != '\0') {
        while (*p == '/') p++;
        if (*p == '\0') break;
        const char *start = p;
        while (*p != '\0' && *p != '/') p++;
        size_t len = (size_t)(p - start);
        if (len == 1 && start[0] == '.') continue;
        if (len == 2 && start[0] == '.' && start[1] == '.') {
            if (parts.count > 0 && strcmp(parts.items[parts.count - 1], "..") != 0) {
                free(parts.items[--parts.count]);
            } else if (!absolute && drive[0] == '\0') {
                pi_strlist_push(&parts, "..");
            }
            continue;
        }
        char *part = pi_strndup(start, len);
        pi_strlist_push_owned(&parts, part);
    }
    pi_buf_t buf;
    pi_buf_init(&buf);
    if (drive[0] != '\0') {
        pi_buf_append_n(&buf, drive, 2);
        pi_buf_append_char(&buf, '/');
    } else if (absolute) {
        pi_buf_append_char(&buf, '/');
    }
    for (size_t i = 0; i < parts.count; ++i) {
        if (i > 0) pi_buf_append_char(&buf, '/');
        pi_buf_append(&buf, parts.items[i]);
    }
    if (buf.len == 0) pi_buf_append_char(&buf, '.');
    pi_strlist_free(&parts);
    free(copy);
    return pi_buf_steal(&buf);
#else
    bool absolute = path[0] == '/';
    pi_strlist_t parts;
    pi_strlist_init(&parts);
    const char *p = path;
    while (*p != '\0') {
        while (*p == '/') p++;
        if (*p == '\0') break;
        const char *start = p;
        while (*p != '\0' && *p != '/') p++;
        size_t len = (size_t)(p - start);
        if (len == 1 && start[0] == '.') continue;
        if (len == 2 && start[0] == '.' && start[1] == '.') {
            if (parts.count > 0 && strcmp(parts.items[parts.count - 1], "..") != 0) {
                free(parts.items[--parts.count]);
            } else if (!absolute) {
                pi_strlist_push(&parts, "..");
            }
            continue;
        }
        char *part = pi_strndup(start, len);
        pi_strlist_push_owned(&parts, part);
    }
    pi_buf_t buf;
    pi_buf_init(&buf);
    if (absolute) pi_buf_append_char(&buf, '/');
    for (size_t i = 0; i < parts.count; ++i) {
        if (i > 0) pi_buf_append_char(&buf, '/');
        pi_buf_append(&buf, parts.items[i]);
    }
    if (buf.len == 0) pi_buf_append_char(&buf, '.');
    pi_strlist_free(&parts);
    return pi_buf_steal(&buf);
#endif
}

char *pi_path_absolute_at(const char *path, const char *base) {
    if (path == NULL) return NULL;
    char *expanded = pi_path_expand_home(path);
    char *combined = NULL;
    if (pi_path_is_absolute(expanded)) {
        combined = pi_strdup(expanded);
    } else {
        char *cwd = base != NULL ? pi_strdup(base) : pi_cwd();
        combined = pi_path_join(cwd, expanded);
        free(cwd);
    }
    free(expanded);
    char *normalized = pi_path_normalize(combined);
    free(combined);
    return normalized;
}

char *pi_path_absolute(const char *path) {
    return pi_path_absolute_at(path, NULL);
}

bool pi_path_exists(const char *path) {
    struct stat st;
    return path != NULL && stat(path, &st) == 0;
}

bool pi_path_is_dir(const char *path) {
    struct stat st;
    return path != NULL && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

bool pi_path_is_file(const char *path) {
    struct stat st;
    return path != NULL && stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

int pi_mkdir_p(const char *path) {
    if (path == NULL || path[0] == '\0') return -1;
    char *copy = pi_strdup(path);
    size_t len = strlen(copy);
    while (len > 1 && copy[len - 1] == '/') copy[--len] = '\0';
    for (char *p = copy + 1; *p != '\0'; ++p) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
                free(copy);
                return -1;
            }
            *p = '/';
        }
    }
    if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
        free(copy);
        return -1;
    }
    free(copy);
    return 0;
}

int pi_remove_tree(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return 0;
    if (S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode)) {
        DIR *dir = opendir(path);
        if (dir == NULL) return -1;
        struct dirent *entry;
        int result = 0;
        while ((entry = readdir(dir)) != NULL) {
            if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
            char *child = pi_path_join(path, entry->d_name);
            if (pi_remove_tree(child) != 0) result = -1;
            free(child);
        }
        closedir(dir);
        if (rmdir(path) != 0) return -1;
        return result;
    }
    return unlink(path) == 0 ? 0 : -1;
}

char *pi_read_file(const char *path, size_t *out_len) {
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) return NULL;
    pi_buf_t buf;
    pi_buf_init(&buf);
    char chunk[8192];
    for (;;) {
        size_t n = fread(chunk, 1, sizeof(chunk), fp);
        if (n > 0) pi_buf_append_n(&buf, chunk, n);
        if (n < sizeof(chunk)) {
            if (ferror(fp)) {
                fclose(fp);
                pi_buf_free(&buf);
                return NULL;
            }
            break;
        }
    }
    fclose(fp);
    if (out_len != NULL) *out_len = buf.len;
    if (buf.data == NULL) return pi_strdup("");
    return pi_buf_steal(&buf);
}

int pi_write_file(const char *path, const char *data, size_t len) {
    char *dir = pi_path_dirname(path);
    pi_mkdir_p(dir);
    free(dir);
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) return -1;
    if (len > 0 && fwrite(data, 1, len, fp) != len) {
        fclose(fp);
        return -1;
    }
    return fclose(fp) == 0 ? 0 : -1;
}

int pi_append_file(const char *path, const char *data, size_t len) {
    char *dir = pi_path_dirname(path);
    pi_mkdir_p(dir);
    free(dir);
    FILE *fp = fopen(path, "ab");
    if (fp == NULL) return -1;
    if (len > 0 && fwrite(data, 1, len, fp) != len) {
        fclose(fp);
        return -1;
    }
    return fclose(fp) == 0 ? 0 : -1;
}

int pi_write_json_file(const char *path, const pi_json *value) {
    char *error = NULL;
    char *text = pi_json_dump(value, 2, &error);
    free(error);
    if (text == NULL) return -1;
    size_t len = strlen(text);
    pi_buf_t buf;
    pi_buf_init(&buf);
    pi_buf_append_n(&buf, text, len);
    pi_buf_append_char(&buf, '\n');
    int result = pi_write_file(path, buf.data, buf.len);
    pi_buf_free(&buf);
    free(text);
    return result;
}

pi_json *pi_read_json_file(const char *path, char **error) {
    if (error != NULL) *error = NULL;
    size_t len = 0;
    char *text = pi_read_file(path, &len);
    if (text == NULL) {
        if (error != NULL) *error = pi_asprintf("Cannot read %s", path);
        return NULL;
    }
    pi_json *value = pi_json_parse(text, len, error);
    free(text);
    return value;
}

char *pi_make_temp_file(const char *prefix) {
    char *tmp = pi_temp_dir();
    char *base = pi_asprintf("%s/%sXXXXXX", tmp, prefix != NULL ? prefix : "pi-");
    free(tmp);
    int fd = mkstemp(base);
    if (fd < 0) {
        free(base);
        return NULL;
    }
    close(fd);
    return base;
}

uint64_t pi_now_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000ULL + (uint64_t)(tv.tv_usec / 1000);
}

uint64_t pi_monotonic_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

void pi_sleep_ms(uint64_t ms) {
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000ULL);
    ts.tv_nsec = (long)((ms % 1000ULL) * 1000000ULL);
    nanosleep(&ts, NULL);
}

void pi_format_iso_time(uint64_t epoch_ms, char *out, size_t out_size) {
    time_t seconds = (time_t)(epoch_ms / 1000ULL);
    unsigned millis = (unsigned)(epoch_ms % 1000ULL);
    struct tm tm;
    gmtime_r(&seconds, &tm);
    snprintf(out, out_size, "%04d-%02d-%02dT%02d:%02d:%02d.%03uZ",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec, millis);
}

void pi_format_iso_now(char *out, size_t out_size) {
    pi_format_iso_time(pi_now_ms(), out, out_size);
}

void pi_random_hex(char *out, size_t bytes) {
    static const char *hex = "0123456789abcdef";
    unsigned char buffer[64];
    if (bytes > sizeof(buffer)) bytes = sizeof(buffer);
    size_t got = 0;
#ifdef _WIN32
    if (BCryptGenRandom(NULL, buffer, (ULONG)bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0) {
        got = bytes;
    }
#else
    FILE *fp = fopen("/dev/urandom", "rb");
    if (fp != NULL) {
        got = fread(buffer, 1, bytes, fp);
        fclose(fp);
    }
#endif
    if (got < bytes) {
        /* Last-resort fallback: mix time, pid and the address of a stack value
         * so consecutive calls do not repeat within the same millisecond. */
        uint64_t seed = pi_now_ms() ^ ((uint64_t)getpid() << 16) ^ (uint64_t)(uintptr_t)&seed;
        for (size_t i = got; i < bytes; ++i) {
            seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
            buffer[i] = (unsigned char)(seed >> 33);
        }
    }
    for (size_t i = 0; i < bytes; ++i) {
        out[i * 2] = hex[buffer[i] >> 4];
        out[i * 2 + 1] = hex[buffer[i] & 0x0F];
    }
    out[bytes * 2] = '\0';
}

void pi_uuid_v7(char out[37]) {
    unsigned char bytes[16];
    char hex[33];
    pi_random_hex(hex, 16);
    for (size_t i = 0; i < 16; ++i) {
        unsigned value = 0;
        sscanf(hex + i * 2, "%2x", &value);
        bytes[i] = (unsigned char)value;
    }
    uint64_t ms = pi_now_ms();
    for (int i = 0; i < 6; ++i) {
        bytes[i] = (unsigned char)((ms >> (40 - i * 8)) & 0xFF);
    }
    bytes[6] = (unsigned char)((bytes[6] & 0x0F) | 0x70);
    bytes[8] = (unsigned char)((bytes[8] & 0x3F) | 0x80);
    snprintf(out, 37,
             "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5],
             bytes[6], bytes[7], bytes[8], bytes[9], bytes[10], bytes[11],
             bytes[12], bytes[13], bytes[14], bytes[15]);
}

char *pi_shell_quote(const char *text) {
    if (text == NULL) return pi_strdup("''");
    pi_buf_t buf;
    pi_buf_init(&buf);
    pi_buf_append_char(&buf, '\'');
    for (const char *p = text; *p != '\0'; ++p) {
        if (*p == '\'') pi_buf_append(&buf, "'\\''");
        else pi_buf_append_char(&buf, *p);
    }
    pi_buf_append_char(&buf, '\'');
    return pi_buf_steal(&buf);
}

size_t pi_token_estimate(const char *text, size_t len) {
    (void)text;
    return (len + 3) / 4;
}

size_t pi_utf8_width(const char *text, size_t len) {
    size_t width = 0;
    size_t i = 0;
    while (i < len) {
        unsigned char c = (unsigned char)text[i];
        size_t seq = 1;
        if ((c & 0x80) == 0) seq = 1;
        else if ((c & 0xE0) == 0xC0) seq = 2;
        else if ((c & 0xF0) == 0xE0) seq = 3;
        else if ((c & 0xF8) == 0xF0) seq = 4;
        else { i++; width++; continue; }
        if (i + seq > len) seq = len - i;
        unsigned cp = 0;
        if (seq == 1) cp = c;
        else if (seq == 2) cp = ((unsigned)(c & 0x1F) << 6) | ((unsigned char)text[i + 1] & 0x3F);
        else if (seq == 3) cp = ((unsigned)(c & 0x0F) << 12) | (((unsigned char)text[i + 1] & 0x3F) << 6) | ((unsigned char)text[i + 2] & 0x3F);
        else cp = ((unsigned)(c & 0x07) << 18) | (((unsigned char)text[i + 1] & 0x3F) << 12) | (((unsigned char)text[i + 2] & 0x3F) << 6) | ((unsigned char)text[i + 3] & 0x3F);
        if (cp == 0) width++;
        else if (cp < 32 || (cp >= 0x7F && cp < 0xA0)) width += 0;
        else if ((cp >= 0x1100 && cp <= 0x115F) ||
                 (cp >= 0x2E80 && cp <= 0xA4CF) ||
                 (cp >= 0xAC00 && cp <= 0xD7A3) ||
                 (cp >= 0xF900 && cp <= 0xFAFF) ||
                 (cp >= 0xFE30 && cp <= 0xFE4F) ||
                 (cp >= 0xFF00 && cp <= 0xFF60) ||
                 (cp >= 0xFFE0 && cp <= 0xFFE6) ||
                 (cp >= 0x1F300 && cp <= 0x1FAFF) ||
                 (cp >= 0x20000 && cp <= 0x3FFFD)) width += 2;
        else width += 1;
        i += seq;
    }
    return width;
}

char *pi_utf8_truncate(const char *text, size_t max_width, const char *ellipsis) {
    if (text == NULL) return pi_strdup("");
    if (ellipsis == NULL) ellipsis = "...";
    size_t total = pi_utf8_width(text, strlen(text));
    if (total <= max_width) return pi_strdup(text);
    size_t elen = pi_utf8_width(ellipsis, strlen(ellipsis));
    if (max_width <= elen) return pi_strdup("");
    size_t target = max_width - elen;
    size_t width = 0;
    size_t i = 0;
    size_t len = strlen(text);
    while (i < len) {
        unsigned char c = (unsigned char)text[i];
        size_t seq = 1;
        if ((c & 0x80) == 0) seq = 1;
        else if ((c & 0xE0) == 0xC0) seq = 2;
        else if ((c & 0xF0) == 0xE0) seq = 3;
        else if ((c & 0xF8) == 0xF0) seq = 4;
        if (i + seq > len) seq = len - i;
        size_t w = pi_utf8_width(text + i, seq);
        if (width + w > target) break;
        width += w;
        i += seq;
    }
    pi_buf_t buf;
    pi_buf_init(&buf);
    pi_buf_append_n(&buf, text, i);
    pi_buf_append(&buf, ellipsis);
    return pi_buf_steal(&buf);
}

bool pi_parse_bool_setting(const char *text, bool *out) {
    if (text == NULL) return false;
    if (strcmp(text, "true") == 0 || strcmp(text, "1") == 0 || strcmp(text, "yes") == 0 || strcmp(text, "on") == 0) {
        if (out != NULL) *out = true;
        return true;
    }
    if (strcmp(text, "false") == 0 || strcmp(text, "0") == 0 || strcmp(text, "no") == 0 || strcmp(text, "off") == 0) {
        if (out != NULL) *out = false;
        return true;
    }
    return false;
}

const char *pi_mime_type(const char *path) {
    const char *dot = path != NULL ? strrchr(path, '.') : NULL;
    if (dot == NULL) return "application/octet-stream";
    if (pi_str_iequals(dot, ".png")) return "image/png";
    if (pi_str_iequals(dot, ".jpg") || pi_str_iequals(dot, ".jpeg")) return "image/jpeg";
    if (pi_str_iequals(dot, ".gif")) return "image/gif";
    if (pi_str_iequals(dot, ".webp")) return "image/webp";
    if (pi_str_iequals(dot, ".svg")) return "image/svg+xml";
    if (pi_str_iequals(dot, ".pdf")) return "application/pdf";
    if (pi_str_iequals(dot, ".json") || pi_str_iequals(dot, ".jsonl")) return "application/json";
    if (pi_str_iequals(dot, ".md")) return "text/markdown";
    if (pi_str_iequals(dot, ".txt")) return "text/plain";
    if (pi_str_iequals(dot, ".html")) return "text/html";
    if (pi_str_iequals(dot, ".css")) return "text/css";
    if (pi_str_iequals(dot, ".js") || pi_str_iequals(dot, ".mjs")) return "text/javascript";
    if (pi_str_iequals(dot, ".ts")) return "text/typescript";
    return "application/octet-stream";
}

static const char b64_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

char *pi_base64_encode(const unsigned char *data, size_t len) {
    size_t out_len = ((len + 2) / 3) * 4;
    char *out = pi_malloc(out_len + 1);
    size_t o = 0;
    for (size_t i = 0; i < len; i += 3) {
        unsigned a = data[i];
        unsigned b = i + 1 < len ? data[i + 1] : 0;
        unsigned c = i + 2 < len ? data[i + 2] : 0;
        unsigned triple = (a << 16) | (b << 8) | c;
        out[o++] = b64_chars[(triple >> 18) & 0x3F];
        out[o++] = b64_chars[(triple >> 12) & 0x3F];
        out[o++] = i + 1 < len ? b64_chars[(triple >> 6) & 0x3F] : '=';
        out[o++] = i + 2 < len ? b64_chars[triple & 0x3F] : '=';
    }
    out[o] = '\0';
    return out;
}

static int b64_value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

unsigned char *pi_base64_decode(const char *text, size_t *out_len) {
    if (text == NULL) return NULL;
    size_t len = strlen(text);
    unsigned char *out = pi_malloc((len / 4 + 1) * 3 + 1);
    size_t o = 0;
    int vals[4];
    size_t vcount = 0;
    for (size_t i = 0; i < len; ++i) {
        char c = text[i];
        if (isspace((unsigned char)c)) continue;
        if (c == '=') {
            vals[vcount++] = -2;
        } else {
            int v = b64_value(c);
            if (v < 0) continue;
            vals[vcount++] = v;
        }
        if (vcount == 4) {
            if (vals[0] < 0 || vals[1] < 0) break;
            out[o++] = (unsigned char)((vals[0] << 2) | (vals[1] >> 4));
            if (vals[2] >= 0) {
                out[o++] = (unsigned char)(((vals[1] & 0x0F) << 4) | (vals[2] >> 2));
                if (vals[3] >= 0) {
                    out[o++] = (unsigned char)(((vals[2] & 0x03) << 6) | vals[3]);
                }
            }
            vcount = 0;
        }
    }
    out[o] = '\0';
    if (out_len != NULL) *out_len = o;
    return out;
}

int pi_json_get_double(const pi_json *object, const char *key, double *out) {
    pi_json *value = pi_json_object_get(object, key);
    if (value == NULL) return 0;
    if (value->type == PI_JSON_FLOAT) {
        if (out != NULL) *out = value->u.real;
        return 1;
    }
    if (value->type == PI_JSON_INT) {
        if (out != NULL) *out = (double)value->u.integer;
        return 1;
    }
    if (value->type == PI_JSON_UINT) {
        if (out != NULL) *out = (double)value->u.uinteger;
        return 1;
    }
    return 0;
}

double pi_json_value_double(const pi_json *object, const char *key, double def) {
    double out = def;
    if (!pi_json_get_double(object, key, &out)) return def;
    return out;
}

pi_json *pi_json_object_ensure(pi_json *object, const char *key) {
    pi_json *existing = pi_json_object_get(object, key);
    if (existing != NULL) return existing;
    pi_json *created = pi_json_new_object();
    if (!pi_json_object_set(object, key, created)) {
        pi_json_free(created);
        return NULL;
    }
    return created;
}
