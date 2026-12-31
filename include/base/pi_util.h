#ifndef PI_BASE_UTIL_H
#define PI_BASE_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "base/json.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pi_buf {
    char *data;
    size_t len;
    size_t cap;
} pi_buf_t;

void pi_buf_init(pi_buf_t *buf);
void pi_buf_free(pi_buf_t *buf);
void pi_buf_reset(pi_buf_t *buf);
int pi_buf_append(pi_buf_t *buf, const char *text);
int pi_buf_append_n(pi_buf_t *buf, const char *text, size_t len);
int pi_buf_append_char(pi_buf_t *buf, char ch);
int pi_buf_appendf(pi_buf_t *buf, const char *fmt, ...);
char *pi_buf_steal(pi_buf_t *buf);
const char *pi_buf_cstr(const pi_buf_t *buf);

void *pi_malloc(size_t size);
void *pi_realloc(void *ptr, size_t size);
char *pi_strdup(const char *text);
char *pi_strndup(const char *text, size_t len);
char *pi_asprintf(const char *fmt, ...);

char *pi_str_trim(char *text);
char *pi_str_trim_dup(const char *text);
bool pi_str_startswith(const char *text, const char *prefix);
bool pi_str_endswith(const char *text, const char *suffix);
bool pi_str_contains(const char *text, const char *needle);
bool pi_str_iequals(const char *a, const char *b);
char *pi_str_lower(const char *text);
char *pi_str_replace_all(const char *text, const char *needle, const char *replacement);

typedef enum pi_glob_flags {
    PI_GLOB_CASE_INSENSITIVE = 1u << 0,
    PI_GLOB_PATHNAME = 1u << 1
} pi_glob_flags_t;

bool pi_glob_has_magic(const char *pattern);
bool pi_glob_match(const char *pattern, const char *text, unsigned flags);

typedef struct pi_strlist {
    char **items;
    size_t count;
    size_t cap;
} pi_strlist_t;

void pi_strlist_init(pi_strlist_t *list);
void pi_strlist_free(pi_strlist_t *list);
int pi_strlist_push(pi_strlist_t *list, const char *item);
int pi_strlist_push_owned(pi_strlist_t *list, char *item);
int pi_strlist_contains(const pi_strlist_t *list, const char *item);
char *pi_strlist_join(const pi_strlist_t *list, const char *sep);
pi_strlist_t pi_str_split(const char *text, const char *delimiters);
void pi_strlist_sort(pi_strlist_t *list);
void pi_glob_split_patterns(const char *text, pi_strlist_t *out);

char *pi_home_dir(void);
char *pi_temp_dir(void);
char *pi_cwd(void);
char *pi_path_expand_home(const char *path);
char *pi_path_join(const char *left, const char *right);
char *pi_path_dirname(const char *path);
char *pi_path_basename(const char *path);
char *pi_path_normalize(const char *path);
char *pi_path_absolute(const char *path);
char *pi_path_absolute_at(const char *path, const char *base);
bool pi_path_is_absolute(const char *path);
bool pi_path_exists(const char *path);
bool pi_path_is_dir(const char *path);
bool pi_path_is_file(const char *path);
int pi_mkdir_p(const char *path);
int pi_remove_tree(const char *path);

char *pi_read_file(const char *path, size_t *out_len);
int pi_write_file(const char *path, const char *data, size_t len);
int pi_append_file(const char *path, const char *data, size_t len);
int pi_write_json_file(const char *path, const pi_json *value);
pi_json *pi_read_json_file(const char *path, char **error);
char *pi_make_temp_file(const char *prefix);

uint64_t pi_now_ms(void);
uint64_t pi_monotonic_ms(void);
void pi_sleep_ms(uint64_t ms);
void pi_format_iso_time(uint64_t epoch_ms, char *out, size_t out_size);
void pi_format_iso_now(char *out, size_t out_size);
void pi_uuid_v7(char out[37]);
void pi_random_hex(char *out, size_t bytes);
char *pi_shell_quote(const char *text);
size_t pi_token_estimate(const char *text, size_t len);
size_t pi_utf8_width(const char *text, size_t len);
char *pi_utf8_truncate(const char *text, size_t max_width, const char *ellipsis);
bool pi_parse_bool_setting(const char *text, bool *out);
const char *pi_mime_type(const char *path);
char *pi_base64_encode(const unsigned char *data, size_t len);
unsigned char *pi_base64_decode(const char *text, size_t *out_len);
int pi_json_get_double(const pi_json *object, const char *key, double *out);
double pi_json_value_double(const pi_json *object, const char *key, double def);
pi_json *pi_json_object_ensure(pi_json *object, const char *key);

#ifdef __cplusplus
}
#endif

#endif
