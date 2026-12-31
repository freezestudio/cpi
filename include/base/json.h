#ifndef PI_BASE_JSON_H
#define PI_BASE_JSON_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PI_JSON_NULL = 0,
    PI_JSON_BOOL,
    PI_JSON_INT,
    PI_JSON_UINT,
    PI_JSON_FLOAT,
    PI_JSON_STRING,
    PI_JSON_ARRAY,
    PI_JSON_OBJECT
} pi_json_type;

typedef struct pi_json_pair {
    char *key;
    size_t key_len;
    struct pi_json *value;
} pi_json_pair;

typedef struct pi_json {
    pi_json_type type;
    union {
        int boolean;
        long long integer;
        unsigned long long uinteger;
        double real;
        struct {
            char *ptr;
            size_t len;
        } string;
        struct {
            struct pi_json **items;
            size_t count;
            size_t cap;
        } array;
        struct {
            pi_json_pair *pairs;
            size_t count;
            size_t cap;
        } object;
    } u;
} pi_json;

pi_json *pi_json_parse(const char *text, size_t len, char **error);
char *pi_json_dump(const pi_json *value, int indent, char **error);
pi_json *pi_json_new_null(void);
pi_json *pi_json_new_bool(int boolean);
pi_json *pi_json_new_int(long long integer);
pi_json *pi_json_new_uint(unsigned long long uinteger);
pi_json *pi_json_new_float(double real);
pi_json *pi_json_new_string(const char *text, size_t len);
pi_json *pi_json_new_cstr(const char *text);
pi_json *pi_json_new_array(void);
pi_json *pi_json_new_object(void);

int pi_json_object_set(pi_json *object, const char *key, pi_json *value);
int pi_json_object_set_cstr(pi_json *object, const char *key, const char *value);
int pi_json_object_set_int(pi_json *object, const char *key, long long value);
int pi_json_object_set_bool(pi_json *object, const char *key, int value);
int pi_json_object_set_double(pi_json *object, const char *key, double value);
pi_json *pi_json_object_get(const pi_json *object, const char *key);
int pi_json_object_remove(pi_json *object, const char *key);
size_t pi_json_object_count(const pi_json *object);
const pi_json_pair *pi_json_object_pair(const pi_json *object, size_t index);

int pi_json_array_push(pi_json *array, pi_json *value);
int pi_json_array_push_cstr(pi_json *array, const char *value);
pi_json *pi_json_array_get(const pi_json *array, size_t index);
size_t pi_json_array_count(const pi_json *array);

pi_json *pi_json_copy(const pi_json *value);
void pi_json_free(pi_json *value);
pi_json_type pi_json_get_type(const pi_json *value);
int pi_json_equal(const pi_json *left, const pi_json *right);

int pi_json_get_string(const pi_json *object, const char *key, const char **out, size_t *len);
int pi_json_get_int(const pi_json *object, const char *key, long long *out);
int pi_json_get_bool(const pi_json *object, const char *key, int *out);
int pi_json_has(const pi_json *object, const char *key);
const char *pi_json_value_string(const pi_json *object, const char *key, const char *def);
long long pi_json_value_int(const pi_json *object, const char *key, long long def);
int pi_json_value_bool(const pi_json *object, const char *key, int def);

#ifdef __cplusplus
}
#endif

#endif
