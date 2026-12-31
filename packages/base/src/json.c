#include "pi/base/json.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *xmalloc(size_t size) {
    void *ptr = malloc(size == 0 ? 1 : size);
    if (ptr == NULL) {
        abort();
    }
    return ptr;
}

static void *xrealloc(void *ptr, size_t size) {
    void *result = realloc(ptr, size == 0 ? 1 : size);
    if (result == NULL) {
        abort();
    }
    return result;
}

static char *xstrdup(const char *text) {
    size_t len = strlen(text) + 1;
    char *copy = xmalloc(len);
    memcpy(copy, text, len);
    return copy;
}

static pi_json *alloc_value(pi_json_type type) {
    pi_json *value = xmalloc(sizeof(*value));
    memset(value, 0, sizeof(*value));
    value->type = type;
    return value;
}

pi_json *pi_json_new_null(void) {
    return alloc_value(PI_JSON_NULL);
}

pi_json *pi_json_new_bool(int boolean) {
    pi_json *value = alloc_value(PI_JSON_BOOL);
    value->u.boolean = boolean ? 1 : 0;
    return value;
}

pi_json *pi_json_new_int(long long integer) {
    pi_json *value = alloc_value(PI_JSON_INT);
    value->u.integer = integer;
    return value;
}

pi_json *pi_json_new_uint(unsigned long long uinteger) {
    pi_json *value = alloc_value(PI_JSON_UINT);
    value->u.uinteger = uinteger;
    return value;
}

pi_json *pi_json_new_float(double real) {
    pi_json *value = alloc_value(PI_JSON_FLOAT);
    value->u.real = real;
    return value;
}

pi_json *pi_json_new_string(const char *text, size_t len) {
    if (text == NULL && len != 0) {
        return NULL;
    }

    pi_json *value = alloc_value(PI_JSON_STRING);
    value->u.string.ptr = xmalloc(len + 1);
    if (len != 0) {
        memcpy(value->u.string.ptr, text, len);
    }
    value->u.string.ptr[len] = '\0';
    value->u.string.len = len;
    return value;
}

pi_json *pi_json_new_array(void) {
    return alloc_value(PI_JSON_ARRAY);
}

pi_json *pi_json_new_object(void) {
    return alloc_value(PI_JSON_OBJECT);
}

pi_json_type pi_json_get_type(const pi_json *value) {
    return value != NULL ? value->type : PI_JSON_NULL;
}

static int object_set_n(pi_json *object, const char *key, size_t key_len,
                        pi_json *value) {
    if (object == NULL || object->type != PI_JSON_OBJECT ||
        key == NULL || value == NULL) {
        return 0;
    }

    for (size_t i = 0; i < object->u.object.count; ++i) {
        pi_json_pair *pair = &object->u.object.pairs[i];
        if (pair->key_len == key_len &&
            memcmp(pair->key, key, key_len) == 0) {
            if (pair->value != value) {
                pi_json_free(pair->value);
                pair->value = value;
            }
            return 1;
        }
    }

    if (object->u.object.count == object->u.object.cap) {
        size_t new_cap = object->u.object.cap == 0 ? 8 : object->u.object.cap * 2;
        object->u.object.pairs = xrealloc(object->u.object.pairs,
                                         new_cap * sizeof(*object->u.object.pairs));
        object->u.object.cap = new_cap;
    }

    pi_json_pair *pair = &object->u.object.pairs[object->u.object.count++];
    pair->key = xmalloc(key_len + 1);
    if (key_len != 0) {
        memcpy(pair->key, key, key_len);
    }
    pair->key[key_len] = '\0';
    pair->key_len = key_len;
    pair->value = value;
    return 1;
}

int pi_json_object_set(pi_json *object, const char *key, pi_json *value) {
    if (key == NULL) {
        return 0;
    }
    return object_set_n(object, key, strlen(key), value);
}

pi_json *pi_json_object_get(const pi_json *object, const char *key) {
    if (object == NULL || object->type != PI_JSON_OBJECT || key == NULL) {
        return NULL;
    }

    size_t key_len = strlen(key);
    for (size_t i = 0; i < object->u.object.count; ++i) {
        const pi_json_pair *pair = &object->u.object.pairs[i];
        if (pair->key_len == key_len && memcmp(pair->key, key, key_len) == 0) {
            return pair->value;
        }
    }
    return NULL;
}

int pi_json_array_push(pi_json *array, pi_json *value) {
    if (array == NULL || array->type != PI_JSON_ARRAY || value == NULL) {
        return 0;
    }

    if (array->u.array.count == array->u.array.cap) {
        size_t new_cap = array->u.array.cap == 0 ? 8 : array->u.array.cap * 2;
        array->u.array.items = xrealloc(array->u.array.items,
                                       new_cap * sizeof(*array->u.array.items));
        array->u.array.cap = new_cap;
    }
    array->u.array.items[array->u.array.count++] = value;
    return 1;
}

pi_json *pi_json_copy(const pi_json *value) {
    if (value == NULL) {
        return NULL;
    }

    pi_json *copy = alloc_value(value->type);
    switch (value->type) {
        case PI_JSON_NULL:
            break;
        case PI_JSON_BOOL:
            copy->u.boolean = value->u.boolean;
            break;
        case PI_JSON_INT:
            copy->u.integer = value->u.integer;
            break;
        case PI_JSON_UINT:
            copy->u.uinteger = value->u.uinteger;
            break;
        case PI_JSON_FLOAT:
            copy->u.real = value->u.real;
            break;
        case PI_JSON_STRING:
            copy->u.string.len = value->u.string.len;
            copy->u.string.ptr = xmalloc(value->u.string.len + 1);
            if (value->u.string.len != 0) {
                memcpy(copy->u.string.ptr, value->u.string.ptr, value->u.string.len);
            }
            copy->u.string.ptr[value->u.string.len] = '\0';
            break;
        case PI_JSON_ARRAY:
            copy->u.array.count = value->u.array.count;
            copy->u.array.cap = value->u.array.count;
            if (value->u.array.count != 0) {
                copy->u.array.items = xmalloc(value->u.array.count * sizeof(pi_json *));
                for (size_t i = 0; i < value->u.array.count; ++i) {
                    copy->u.array.items[i] = pi_json_copy(value->u.array.items[i]);
                }
            }
            break;
        case PI_JSON_OBJECT:
            copy->u.object.count = value->u.object.count;
            copy->u.object.cap = value->u.object.count;
            if (value->u.object.count != 0) {
                copy->u.object.pairs = xmalloc(value->u.object.count * sizeof(pi_json_pair));
                for (size_t i = 0; i < value->u.object.count; ++i) {
                    const pi_json_pair *source = &value->u.object.pairs[i];
                    pi_json_pair *destination = &copy->u.object.pairs[i];
                    destination->key_len = source->key_len;
                    destination->key = xmalloc(source->key_len + 1);
                    if (source->key_len != 0) {
                        memcpy(destination->key, source->key, source->key_len);
                    }
                    destination->key[source->key_len] = '\0';
                    destination->value = pi_json_copy(source->value);
                }
            }
            break;
        default:
            free(copy);
            return NULL;
    }
    return copy;
}

void pi_json_free(pi_json *value) {
    if (value == NULL) {
        return;
    }

    switch (value->type) {
        case PI_JSON_STRING:
            free(value->u.string.ptr);
            break;
        case PI_JSON_ARRAY:
            for (size_t i = 0; i < value->u.array.count; ++i) {
                pi_json_free(value->u.array.items[i]);
            }
            free(value->u.array.items);
            break;
        case PI_JSON_OBJECT:
            for (size_t i = 0; i < value->u.object.count; ++i) {
                free(value->u.object.pairs[i].key);
                pi_json_free(value->u.object.pairs[i].value);
            }
            free(value->u.object.pairs);
            break;
        default:
            break;
    }
    free(value);
}

int pi_json_get_string(const pi_json *object, const char *key,
                       const char **out, size_t *len) {
    pi_json *value = pi_json_object_get(object, key);
    if (value == NULL || value->type != PI_JSON_STRING) {
        return 0;
    }
    if (out != NULL) {
        *out = value->u.string.ptr;
    }
    if (len != NULL) {
        *len = value->u.string.len;
    }
    return 1;
}

int pi_json_get_int(const pi_json *object, const char *key, long long *out) {
    pi_json *value = pi_json_object_get(object, key);
    if (value == NULL) {
        return 0;
    }
    if (value->type == PI_JSON_INT) {
        if (out != NULL) {
            *out = value->u.integer;
        }
        return 1;
    }
    if (value->type == PI_JSON_UINT && value->u.uinteger <= 9223372036854775807ULL) {
        if (out != NULL) {
            *out = (long long)value->u.uinteger;
        }
        return 1;
    }
    return 0;
}

int pi_json_get_bool(const pi_json *object, const char *key, int *out) {
    pi_json *value = pi_json_object_get(object, key);
    if (value == NULL || value->type != PI_JSON_BOOL) {
        return 0;
    }
    if (out != NULL) {
        *out = value->u.boolean;
    }
    return 1;
}

int pi_json_has(const pi_json *object, const char *key) {
    return pi_json_object_get(object, key) != NULL;
}

const char *pi_json_value_string(const pi_json *object, const char *key,
                                 const char *default_value) {
    pi_json *value = pi_json_object_get(object, key);
    return value != NULL && value->type == PI_JSON_STRING
               ? value->u.string.ptr
               : default_value;
}

long long pi_json_value_int(const pi_json *object, const char *key,
                            long long default_value) {
    long long value = 0;
    return pi_json_get_int(object, key, &value) ? value : default_value;
}

/* ------------------------------ parsing ------------------------------ */

typedef struct {
    const char *cur;
    const char *end;
    const char *error;
    unsigned depth;
} Parser;

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} Buffer;

static void buffer_reserve(Buffer *buffer, size_t extra) {
    if (extra > (size_t)-1 - buffer->len - 1) {
        abort();
    }
    size_t needed = buffer->len + extra + 1;
    if (needed <= buffer->cap) {
        return;
    }

    size_t new_cap = buffer->cap == 0 ? 32 : buffer->cap;
    while (new_cap < needed) {
        if (new_cap > (size_t)-1 / 2) {
            new_cap = needed;
            break;
        }
        new_cap *= 2;
    }
    buffer->data = xrealloc(buffer->data, new_cap);
    buffer->cap = new_cap;
}

static void buffer_append_byte(Buffer *buffer, char byte) {
    buffer_reserve(buffer, 1);
    buffer->data[buffer->len++] = byte;
}

static void buffer_append_bytes(Buffer *buffer, const char *bytes, size_t len) {
    buffer_reserve(buffer, len);
    if (len != 0) {
        memcpy(buffer->data + buffer->len, bytes, len);
    }
    buffer->len += len;
}

static void buffer_append_cstr(Buffer *buffer, const char *text) {
    buffer_append_bytes(buffer, text, strlen(text));
}

static void buffer_append_codepoint(Buffer *buffer, unsigned codepoint) {
    char encoded[4];
    size_t len = 0;

    if (codepoint < 0x80) {
        encoded[len++] = (char)codepoint;
    } else if (codepoint < 0x800) {
        encoded[len++] = (char)(0xC0 | (codepoint >> 6));
        encoded[len++] = (char)(0x80 | (codepoint & 0x3F));
    } else if (codepoint < 0x10000) {
        encoded[len++] = (char)(0xE0 | (codepoint >> 12));
        encoded[len++] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
        encoded[len++] = (char)(0x80 | (codepoint & 0x3F));
    } else {
        encoded[len++] = (char)(0xF0 | (codepoint >> 18));
        encoded[len++] = (char)(0x80 | ((codepoint >> 12) & 0x3F));
        encoded[len++] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
        encoded[len++] = (char)(0x80 | (codepoint & 0x3F));
    }
    buffer_append_bytes(buffer, encoded, len);
}

static void skip_whitespace(Parser *parser) {
    while (parser->cur < parser->end) {
        char c = *parser->cur;
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
            break;
        }
        ++parser->cur;
    }
}

static int fail_parse(Parser *parser, const char *message) {
    if (parser->error == NULL) {
        parser->error = message;
    }
    return 0;
}

static int parse_value(Parser *parser, pi_json **out);

static int hex_value(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static int parse_hex4(const char *text, unsigned *codepoint) {
    *codepoint = 0;
    for (int i = 0; i < 4; ++i) {
        int digit = hex_value(text[i]);
        if (digit < 0) {
            return 0;
        }
        *codepoint = (*codepoint << 4) | (unsigned)digit;
    }
    return 1;
}

static int parse_string(Parser *parser, pi_json **out) {
    if (parser->cur >= parser->end || *parser->cur != '"') {
        return fail_parse(parser, "expected string");
    }
    ++parser->cur;

    Buffer buffer = {NULL, 0, 0};
    while (parser->cur < parser->end) {
        unsigned char c = (unsigned char)*parser->cur++;
        if (c == '"') {
            buffer_reserve(&buffer, 0);
            buffer.data[buffer.len] = '\0';
            pi_json *value = alloc_value(PI_JSON_STRING);
            value->u.string.ptr = buffer.data;
            value->u.string.len = buffer.len;
            *out = value;
            return 1;
        }

        if (c == '\\') {
            if (parser->cur >= parser->end) {
                free(buffer.data);
                return fail_parse(parser, "unterminated escape");
            }
            char escape = *parser->cur++;
            switch (escape) {
                case '"': buffer_append_byte(&buffer, '"'); break;
                case '\\': buffer_append_byte(&buffer, '\\'); break;
                case '/': buffer_append_byte(&buffer, '/'); break;
                case 'b': buffer_append_byte(&buffer, '\b'); break;
                case 'f': buffer_append_byte(&buffer, '\f'); break;
                case 'n': buffer_append_byte(&buffer, '\n'); break;
                case 'r': buffer_append_byte(&buffer, '\r'); break;
                case 't': buffer_append_byte(&buffer, '\t'); break;
                case 'u': {
                    if ((size_t)(parser->end - parser->cur) < 4) {
                        free(buffer.data);
                        return fail_parse(parser, "incomplete Unicode escape");
                    }
                    unsigned codepoint = 0;
                    if (!parse_hex4(parser->cur, &codepoint)) {
                        free(buffer.data);
                        return fail_parse(parser, "invalid Unicode escape");
                    }
                    parser->cur += 4;

                    if (codepoint >= 0xD800 && codepoint <= 0xDBFF) {
                        if ((size_t)(parser->end - parser->cur) < 6 ||
                            parser->cur[0] != '\\' || parser->cur[1] != 'u') {
                            free(buffer.data);
                            return fail_parse(parser, "missing low surrogate");
                        }
                        unsigned low = 0;
                        if (!parse_hex4(parser->cur + 2, &low) ||
                            low < 0xDC00 || low > 0xDFFF) {
                            free(buffer.data);
                            return fail_parse(parser, "invalid low surrogate");
                        }
                        parser->cur += 6;
                        codepoint = 0x10000 + ((codepoint - 0xD800) << 10) +
                                    (low - 0xDC00);
                    } else if (codepoint >= 0xDC00 && codepoint <= 0xDFFF) {
                        free(buffer.data);
                        return fail_parse(parser, "unexpected low surrogate");
                    }
                    buffer_append_codepoint(&buffer, codepoint);
                    break;
                }
                default:
                    free(buffer.data);
                    return fail_parse(parser, "invalid escape");
            }
        } else {
            if (c < 0x20) {
                free(buffer.data);
                return fail_parse(parser, "unescaped control character");
            }
            buffer_append_byte(&buffer, (char)c);
        }
    }

    free(buffer.data);
    return fail_parse(parser, "unterminated string");
}

static int parse_number(Parser *parser, pi_json **out) {
    const char *start = parser->cur;
    const char *cur = start;
    int is_float = 0;

    if (cur < parser->end && *cur == '-') {
        ++cur;
    }
    if (cur >= parser->end) {
        return fail_parse(parser, "invalid number");
    }

    if (*cur == '0') {
        ++cur;
    } else if (*cur >= '1' && *cur <= '9') {
        do {
            ++cur;
        } while (cur < parser->end && *cur >= '0' && *cur <= '9');
    } else {
        return fail_parse(parser, "invalid number");
    }

    if (cur < parser->end && *cur == '.') {
        is_float = 1;
        ++cur;
        if (cur >= parser->end || *cur < '0' || *cur > '9') {
            return fail_parse(parser, "invalid fraction");
        }
        do {
            ++cur;
        } while (cur < parser->end && *cur >= '0' && *cur <= '9');
    }

    if (cur < parser->end && (*cur == 'e' || *cur == 'E')) {
        is_float = 1;
        ++cur;
        if (cur < parser->end && (*cur == '+' || *cur == '-')) {
            ++cur;
        }
        if (cur >= parser->end || *cur < '0' || *cur > '9') {
            return fail_parse(parser, "invalid exponent");
        }
        do {
            ++cur;
        } while (cur < parser->end && *cur >= '0' && *cur <= '9');
    }

    size_t len = (size_t)(cur - start);
    char *text = xmalloc(len + 1);
    memcpy(text, start, len);
    text[len] = '\0';

    pi_json *value = NULL;
    char *endptr = NULL;
    errno = 0;
    if (is_float) {
        double number = strtod(text, &endptr);
        if (errno == ERANGE || endptr != text + len || !isfinite(number)) {
            free(text);
            return fail_parse(parser, "number out of range");
        }
        value = pi_json_new_float(number);
    } else if (*start == '-') {
        long long number = strtoll(text, &endptr, 10);
        if (errno == ERANGE || endptr != text + len) {
            free(text);
            return fail_parse(parser, "integer out of range");
        }
        value = pi_json_new_int(number);
    } else {
        unsigned long long number = strtoull(text, &endptr, 10);
        if (errno == ERANGE || endptr != text + len) {
            free(text);
            return fail_parse(parser, "integer out of range");
        }
        value = pi_json_new_uint(number);
    }
    free(text);

    parser->cur = cur;
    *out = value;
    return 1;
}

static int parse_array(Parser *parser, pi_json **out) {
    ++parser->cur; /* '[' */
    pi_json *array = pi_json_new_array();
    skip_whitespace(parser);
    if (parser->cur < parser->end && *parser->cur == ']') {
        ++parser->cur;
        *out = array;
        return 1;
    }

    for (;;) {
        pi_json *item = NULL;
        if (!parse_value(parser, &item)) {
            pi_json_free(array);
            return 0;
        }
        if (!pi_json_array_push(array, item)) {
            pi_json_free(item);
            pi_json_free(array);
            return fail_parse(parser, "cannot append array item");
        }

        skip_whitespace(parser);
        if (parser->cur >= parser->end) {
            pi_json_free(array);
            return fail_parse(parser, "unterminated array");
        }
        if (*parser->cur == ']') {
            ++parser->cur;
            *out = array;
            return 1;
        }
        if (*parser->cur != ',') {
            pi_json_free(array);
            return fail_parse(parser, "expected comma in array");
        }
        ++parser->cur;
    }
}

static int parse_object(Parser *parser, pi_json **out) {
    ++parser->cur; /* '{' */
    pi_json *object = pi_json_new_object();
    skip_whitespace(parser);
    if (parser->cur < parser->end && *parser->cur == '}') {
        ++parser->cur;
        *out = object;
        return 1;
    }

    for (;;) {
        skip_whitespace(parser);
        pi_json *key = NULL;
        if (!parse_string(parser, &key)) {
            pi_json_free(object);
            return 0;
        }

        skip_whitespace(parser);
        if (parser->cur >= parser->end || *parser->cur != ':') {
            pi_json_free(key);
            pi_json_free(object);
            return fail_parse(parser, "expected colon");
        }
        ++parser->cur;

        pi_json *value = NULL;
        if (!parse_value(parser, &value)) {
            pi_json_free(key);
            pi_json_free(object);
            return 0;
        }
        if (!object_set_n(object, key->u.string.ptr, key->u.string.len, value)) {
            pi_json_free(key);
            pi_json_free(value);
            pi_json_free(object);
            return fail_parse(parser, "cannot append object member");
        }
        pi_json_free(key);

        skip_whitespace(parser);
        if (parser->cur >= parser->end) {
            pi_json_free(object);
            return fail_parse(parser, "unterminated object");
        }
        if (*parser->cur == '}') {
            ++parser->cur;
            *out = object;
            return 1;
        }
        if (*parser->cur != ',') {
            pi_json_free(object);
            return fail_parse(parser, "expected comma in object");
        }
        ++parser->cur;
    }
}

static int parse_value(Parser *parser, pi_json **out) {
    skip_whitespace(parser);
    if (parser->cur >= parser->end) {
        return fail_parse(parser, "unexpected end of input");
    }

    char c = *parser->cur;
    if (c == '{' || c == '[') {
        if (parser->depth >= 256) {
            return fail_parse(parser, "nesting too deep");
        }
        ++parser->depth;
        int result = c == '{' ? parse_object(parser, out) : parse_array(parser, out);
        --parser->depth;
        return result;
    }
    if (c == '"') {
        return parse_string(parser, out);
    }
    if (c == 't' && (size_t)(parser->end - parser->cur) >= 4 &&
        memcmp(parser->cur, "true", 4) == 0) {
        parser->cur += 4;
        *out = pi_json_new_bool(1);
        return 1;
    }
    if (c == 'f' && (size_t)(parser->end - parser->cur) >= 5 &&
        memcmp(parser->cur, "false", 5) == 0) {
        parser->cur += 5;
        *out = pi_json_new_bool(0);
        return 1;
    }
    if (c == 'n' && (size_t)(parser->end - parser->cur) >= 4 &&
        memcmp(parser->cur, "null", 4) == 0) {
        parser->cur += 4;
        *out = pi_json_new_null();
        return 1;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        return parse_number(parser, out);
    }
    return fail_parse(parser, "unexpected token");
}

pi_json *pi_json_parse(const char *text, size_t len, char **error) {
    if (error != NULL) {
        *error = NULL;
    }
    if (text == NULL) {
        if (error != NULL) {
            *error = xstrdup("input is null");
        }
        return NULL;
    }

    Parser parser = {text, text + len, NULL, 0};
    pi_json *value = NULL;
    if (!parse_value(&parser, &value)) {
        if (error != NULL) {
            *error = xstrdup(parser.error != NULL ? parser.error : "parse error");
        }
        return NULL;
    }

    skip_whitespace(&parser);
    if (parser.cur != parser.end) {
        pi_json_free(value);
        if (error != NULL) {
            *error = xstrdup("trailing data");
        }
        return NULL;
    }
    return value;
}

/* ---------------------------- serialization ---------------------------- */

static size_t valid_utf8_sequence(const unsigned char *text, size_t available) {
    unsigned char first = text[0];
    size_t len = 0;
    unsigned codepoint = 0;
    unsigned minimum = 0;

    if (first >= 0xC2 && first <= 0xDF) {
        len = 2;
        codepoint = first & 0x1F;
        minimum = 0x80;
    } else if (first >= 0xE0 && first <= 0xEF) {
        len = 3;
        codepoint = first & 0x0F;
        minimum = 0x800;
    } else if (first >= 0xF0 && first <= 0xF4) {
        len = 4;
        codepoint = first & 0x07;
        minimum = 0x10000;
    } else {
        return 0;
    }

    if (available < len) {
        return 0;
    }
    for (size_t i = 1; i < len; ++i) {
        if ((text[i] & 0xC0) != 0x80) {
            return 0;
        }
        codepoint = (codepoint << 6) | (text[i] & 0x3F);
    }
    if (codepoint < minimum || codepoint > 0x10FFFF ||
        (codepoint >= 0xD800 && codepoint <= 0xDFFF)) {
        return 0;
    }
    return len;
}

static void dump_string(Buffer *buffer, const char *text, size_t len) {
    static const char hex[] = "0123456789abcdef";
    static const unsigned char replacement[] = {0xEF, 0xBF, 0xBD};
    const unsigned char *bytes = (const unsigned char *)text;

    buffer_append_byte(buffer, '"');
    for (size_t i = 0; i < len;) {
        unsigned char c = bytes[i];
        if (c == '"' || c == '\\') {
            buffer_append_byte(buffer, '\\');
            buffer_append_byte(buffer, (char)c);
            ++i;
        } else if (c == '\n') {
            buffer_append_cstr(buffer, "\\n");
            ++i;
        } else if (c == '\t') {
            buffer_append_cstr(buffer, "\\t");
            ++i;
        } else if (c == '\r') {
            buffer_append_cstr(buffer, "\\r");
            ++i;
        } else if (c < 0x20) {
            char escaped[6] = {'\\', 'u', '0', '0', hex[(c >> 4) & 0xF], hex[c & 0xF]};
            buffer_append_bytes(buffer, escaped, sizeof(escaped));
            ++i;
        } else if (c < 0x80) {
            buffer_append_byte(buffer, (char)c);
            ++i;
        } else {
            size_t sequence_len = valid_utf8_sequence(bytes + i, len - i);
            if (sequence_len != 0) {
                buffer_append_bytes(buffer, (const char *)(bytes + i), sequence_len);
                i += sequence_len;
            } else {
                buffer_append_bytes(buffer, (const char *)replacement, sizeof(replacement));
                ++i;
            }
        }
    }
    buffer_append_byte(buffer, '"');
}

static void dump_number(Buffer *buffer, const pi_json *value) {
    char number[64];
    int len = 0;

    switch (value->type) {
        case PI_JSON_INT:
            len = snprintf(number, sizeof(number), "%lld", value->u.integer);
            break;
        case PI_JSON_UINT:
            len = snprintf(number, sizeof(number), "%llu", value->u.uinteger);
            break;
        case PI_JSON_FLOAT:
            if (!isfinite(value->u.real)) {
                buffer_append_cstr(buffer, "null");
                return;
            }
            len = snprintf(number, sizeof(number), "%.17g", value->u.real);
            break;
        default:
            buffer_append_cstr(buffer, "null");
            return;
    }
    if (len > 0) {
        buffer_append_bytes(buffer, number, (size_t)len);
    }
}

static void append_indent(Buffer *buffer, int indent, int depth) {
    for (int i = 0; i < indent * depth; ++i) {
        buffer_append_byte(buffer, ' ');
    }
}

static void dump_value(Buffer *buffer, const pi_json *value, int indent, int depth) {
    if (value == NULL) {
        buffer_append_cstr(buffer, "null");
        return;
    }

    int pretty = indent >= 0;
    switch (value->type) {
        case PI_JSON_NULL:
            buffer_append_cstr(buffer, "null");
            return;
        case PI_JSON_BOOL:
            buffer_append_cstr(buffer, value->u.boolean ? "true" : "false");
            return;
        case PI_JSON_STRING:
            dump_string(buffer, value->u.string.ptr, value->u.string.len);
            return;
        case PI_JSON_INT:
        case PI_JSON_UINT:
        case PI_JSON_FLOAT:
            dump_number(buffer, value);
            return;
        case PI_JSON_ARRAY: {
            size_t count = value->u.array.count;
            buffer_append_byte(buffer, '[');
            if (pretty && count != 0) {
                buffer_append_byte(buffer, '\n');
            }
            for (size_t i = 0; i < count; ++i) {
                if (pretty) {
                    append_indent(buffer, indent, depth + 1);
                }
                dump_value(buffer, value->u.array.items[i], indent, depth + 1);
                if (i + 1 < count) {
                    buffer_append_byte(buffer, ',');
                }
                if (pretty) {
                    buffer_append_byte(buffer, '\n');
                }
            }
            if (pretty && count != 0) {
                append_indent(buffer, indent, depth);
            }
            buffer_append_byte(buffer, ']');
            return;
        }
        case PI_JSON_OBJECT: {
            size_t count = value->u.object.count;
            buffer_append_byte(buffer, '{');
            if (pretty && count != 0) {
                buffer_append_byte(buffer, '\n');
            }
            for (size_t i = 0; i < count; ++i) {
                const pi_json_pair *pair = &value->u.object.pairs[i];
                if (pretty) {
                    append_indent(buffer, indent, depth + 1);
                }
                dump_string(buffer, pair->key, pair->key_len);
                buffer_append_byte(buffer, ':');
                if (pretty) {
                    buffer_append_byte(buffer, ' ');
                }
                dump_value(buffer, pair->value, indent, depth + 1);
                if (i + 1 < count) {
                    buffer_append_byte(buffer, ',');
                }
                if (pretty) {
                    buffer_append_byte(buffer, '\n');
                }
            }
            if (pretty && count != 0) {
                append_indent(buffer, indent, depth);
            }
            buffer_append_byte(buffer, '}');
            return;
        }
        default:
            buffer_append_cstr(buffer, "null");
            return;
    }
}

char *pi_json_dump(const pi_json *value, int indent, char **error) {
    if (error != NULL) {
        *error = NULL;
    }

    Buffer buffer = {NULL, 0, 0};
    dump_value(&buffer, value, indent, 0);
    buffer_reserve(&buffer, 0);
    buffer.data[buffer.len] = '\0';
    return buffer.data;
}


pi_json *pi_json_new_cstr(const char *text) {
    if (text == NULL) {
        return pi_json_new_null();
    }
    return pi_json_new_string(text, strlen(text));
}

int pi_json_object_set_cstr(pi_json *object, const char *key, const char *value) {
    pi_json *v = value != NULL ? pi_json_new_cstr(value) : pi_json_new_null();
    if (v == NULL) return 0;
    if (!pi_json_object_set(object, key, v)) {
        pi_json_free(v);
        return 0;
    }
    return 1;
}

int pi_json_object_set_int(pi_json *object, const char *key, long long value) {
    pi_json *v = pi_json_new_int(value);
    if (v == NULL) return 0;
    if (!pi_json_object_set(object, key, v)) {
        pi_json_free(v);
        return 0;
    }
    return 1;
}

int pi_json_object_set_bool(pi_json *object, const char *key, int value) {
    pi_json *v = pi_json_new_bool(value);
    if (v == NULL) return 0;
    if (!pi_json_object_set(object, key, v)) {
        pi_json_free(v);
        return 0;
    }
    return 1;
}

int pi_json_object_set_double(pi_json *object, const char *key, double value) {
    pi_json *v = pi_json_new_float(value);
    if (v == NULL) return 0;
    if (!pi_json_object_set(object, key, v)) {
        pi_json_free(v);
        return 0;
    }
    return 1;
}

int pi_json_object_remove(pi_json *object, const char *key) {
    if (object == NULL || object->type != PI_JSON_OBJECT || key == NULL) {
        return 0;
    }
    size_t key_len = strlen(key);
    for (size_t i = 0; i < object->u.object.count; ++i) {
        pi_json_pair *pair = &object->u.object.pairs[i];
        if (pair->key_len == key_len && memcmp(pair->key, key, key_len) == 0) {
            free(pair->key);
            pi_json_free(pair->value);
            for (size_t j = i + 1; j < object->u.object.count; ++j) {
                object->u.object.pairs[j - 1] = object->u.object.pairs[j];
            }
            object->u.object.count--;
            return 1;
        }
    }
    return 0;
}

size_t pi_json_object_count(const pi_json *object) {
    return object != NULL && object->type == PI_JSON_OBJECT ? object->u.object.count : 0U;
}

const pi_json_pair *pi_json_object_pair(const pi_json *object, size_t index) {
    if (object == NULL || object->type != PI_JSON_OBJECT || index >= object->u.object.count) {
        return NULL;
    }
    return &object->u.object.pairs[index];
}

int pi_json_array_push_cstr(pi_json *array, const char *value) {
    pi_json *v = value != NULL ? pi_json_new_cstr(value) : pi_json_new_null();
    if (v == NULL) return 0;
    if (!pi_json_array_push(array, v)) {
        pi_json_free(v);
        return 0;
    }
    return 1;
}

pi_json *pi_json_array_get(const pi_json *array, size_t index) {
    if (array == NULL || array->type != PI_JSON_ARRAY || index >= array->u.array.count) {
        return NULL;
    }
    return array->u.array.items[index];
}

size_t pi_json_array_count(const pi_json *array) {
    return array != NULL && array->type == PI_JSON_ARRAY ? array->u.array.count : 0U;
}

static int json_values_equal(const pi_json *a, const pi_json *b) {
    pi_json_type ta = pi_json_get_type(a);
    pi_json_type tb = pi_json_get_type(b);
    if (ta != tb) return 0;
    switch (ta) {
        case PI_JSON_NULL:
            return 1;
        case PI_JSON_BOOL:
            return (a->u.boolean != 0) == (b->u.boolean != 0);
        case PI_JSON_INT:
            return a->u.integer == b->u.integer;
        case PI_JSON_UINT:
            return a->u.uinteger == b->u.uinteger;
        case PI_JSON_FLOAT:
            return a->u.real == b->u.real;
        case PI_JSON_STRING:
            return a->u.string.len == b->u.string.len &&
                   memcmp(a->u.string.ptr, b->u.string.ptr, a->u.string.len) == 0;
        case PI_JSON_ARRAY:
            if (a->u.array.count != b->u.array.count) return 0;
            for (size_t i = 0; i < a->u.array.count; ++i) {
                if (!json_values_equal(a->u.array.items[i], b->u.array.items[i])) return 0;
            }
            return 1;
        case PI_JSON_OBJECT:
            if (a->u.object.count != b->u.object.count) return 0;
            for (size_t i = 0; i < a->u.object.count; ++i) {
                const pi_json_pair *pair = &a->u.object.pairs[i];
                pi_json *other = pi_json_object_get(b, pair->key);
                if (other == NULL || !json_values_equal(pair->value, other)) return 0;
            }
            return 1;
    }
    return 0;
}

int pi_json_equal(const pi_json *left, const pi_json *right) {
    if (left == right) return 1;
    return json_values_equal(left, right);
}

int pi_json_value_bool(const pi_json *object, const char *key, int def) {
    int out = 0;
    if (pi_json_get_bool(object, key, &out)) return out != 0;
    return def != 0;
}
