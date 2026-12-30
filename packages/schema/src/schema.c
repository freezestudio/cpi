#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pi/schema/pi_schema.h"
#include "pi/base/pi_util.h"

#include <ctype.h>
#include <math.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void pi_schema_errors_init(pi_schema_errors_t *errors) {
    errors->items = NULL;
    errors->count = 0;
    errors->cap = 0;
}

void pi_schema_errors_free(pi_schema_errors_t *errors) {
    for (size_t i = 0; i < errors->count; ++i) {
        free(errors->items[i].path);
        free(errors->items[i].keyword);
        free(errors->items[i].message);
    }
    free(errors->items);
    errors->items = NULL;
    errors->count = 0;
    errors->cap = 0;
}

void pi_schema_errors_add(pi_schema_errors_t *errors, const char *path,
                          const char *keyword, const char *message) {
    if (errors == NULL) return;
    if (errors->count == errors->cap) {
        size_t cap = errors->cap == 0 ? 8 : errors->cap * 2;
        errors->items = pi_realloc(errors->items, cap * sizeof(pi_schema_error_t));
        errors->cap = cap;
    }
    pi_schema_error_t *item = &errors->items[errors->count++];
    item->path = pi_strdup(path != NULL ? path : "");
    item->keyword = pi_strdup(keyword != NULL ? keyword : "");
    item->message = pi_strdup(message != NULL ? message : "");
}

pi_json *pi_schema_errors_to_json(const pi_schema_errors_t *errors) {
    pi_json *array = pi_json_new_array();
    if (array == NULL) return NULL;
    for (size_t i = 0; i < errors->count; ++i) {
        pi_json *item = pi_json_new_object();
        pi_json_object_set_cstr(item, "path", errors->items[i].path);
        pi_json_object_set_cstr(item, "keyword", errors->items[i].keyword);
        pi_json_object_set_cstr(item, "message", errors->items[i].message);
        pi_json_array_push(array, item);
    }
    return array;
}

static bool is_number(const pi_json *value) {
    return value != NULL && (value->type == PI_JSON_INT || value->type == PI_JSON_UINT || value->type == PI_JSON_FLOAT);
}

static double number_value(const pi_json *value) {
    if (value->type == PI_JSON_INT) return (double)value->u.integer;
    if (value->type == PI_JSON_UINT) return (double)value->u.uinteger;
    if (value->type == PI_JSON_FLOAT) return value->u.real;
    return 0.0;
}

static bool is_integer_value(const pi_json *value) {
    if (value == NULL) return false;
    if (value->type == PI_JSON_INT || value->type == PI_JSON_UINT) return true;
    if (value->type == PI_JSON_FLOAT) {
        double v = value->u.real;
        return isfinite(v) && floor(v) == v;
    }
    return false;
}

static size_t utf8_codepoints(const char *text, size_t len) {
    size_t count = 0;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)text[i];
        if ((c & 0xC0) != 0x80) count++;
    }
    return count;
}

static char *pointer_escape(const char *text) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    for (const char *p = text; *p != '\0'; ++p) {
        if (*p == '~') pi_buf_append(&buf, "~0");
        else if (*p == '/') pi_buf_append(&buf, "~1");
        else pi_buf_append_char(&buf, *p);
    }
    return pi_buf_steal(&buf);
}

static char *path_child(const char *path, const char *key) {
    char *escaped = pointer_escape(key);
    char *out = pi_asprintf("%s/%s", path, escaped);
    free(escaped);
    return out;
}

static char *path_index(const char *path, size_t index) {
    return pi_asprintf("%s/%zu", path, index);
}

static char *decode_pointer_token(const char *text, size_t len) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    for (size_t i = 0; i < len; ++i) {
        if (text[i] == '~' && i + 1 < len) {
            if (text[i + 1] == '1') { pi_buf_append_char(&buf, '/'); i++; continue; }
            if (text[i + 1] == '0') { pi_buf_append_char(&buf, '~'); i++; continue; }
        }
        pi_buf_append_char(&buf, text[i]);
    }
    return pi_buf_steal(&buf);
}

static const pi_json *resolve_ref(const pi_json *root, const char *ref) {
    if (root == NULL || ref == NULL) return NULL;
    if (strcmp(ref, "#") == 0) return root;
    if (ref[0] != '#') return NULL;
    const char *p = ref + 1;
    const pi_json *current = root;
    while (*p != '\0') {
        if (*p != '/') return NULL;
        p++;
        const char *start = p;
        while (*p != '\0' && *p != '/') p++;
        char *token = decode_pointer_token(start, (size_t)(p - start));
        bool ok = true;
        if (current->type == PI_JSON_OBJECT) {
            current = pi_json_object_get(current, token);
            if (current == NULL) ok = false;
        } else if (current->type == PI_JSON_ARRAY) {
            char *end = NULL;
            unsigned long idx = strtoul(token, &end, 10);
            if (end == token || *end != '\0' || idx >= current->u.array.count) ok = false;
            else current = current->u.array.items[idx];
        } else {
            ok = false;
        }
        free(token);
        if (!ok) return NULL;
    }
    return current;
}

static void add_error(pi_schema_errors_t *errors, const char *path, const char *keyword, const char *message) {
    if (errors != NULL) pi_schema_errors_add(errors, path, keyword, message);
}

static bool check_type(const char *type, const pi_json *value) {
    if (strcmp(type, "null") == 0) return value == NULL || value->type == PI_JSON_NULL;
    if (strcmp(type, "boolean") == 0) return value != NULL && value->type == PI_JSON_BOOL;
    if (strcmp(type, "object") == 0) return value != NULL && value->type == PI_JSON_OBJECT;
    if (strcmp(type, "array") == 0) return value != NULL && value->type == PI_JSON_ARRAY;
    if (strcmp(type, "string") == 0) return value != NULL && value->type == PI_JSON_STRING;
    if (strcmp(type, "number") == 0) return is_number(value);
    if (strcmp(type, "integer") == 0) return is_integer_value(value);
    if (strcmp(type, "bytes") == 0) return value != NULL && value->type == PI_JSON_STRING;
    if (strcmp(type, "bigint") == 0) return is_integer_value(value);
    return true;
}

static bool valid_date(const char *text, size_t len) {
    if (len != 10 || text[4] != '-' || text[7] != '-') return false;
    for (size_t i = 0; i < len; ++i) {
        if (i == 4 || i == 7) continue;
        if (!isdigit((unsigned char)text[i])) return false;
    }
    int year = (text[0] - '0') * 1000 + (text[1] - '0') * 100 + (text[2] - '0') * 10 + (text[3] - '0');
    int month = (text[5] - '0') * 10 + (text[6] - '0');
    int day = (text[8] - '0') * 10 + (text[9] - '0');
    if (month < 1 || month > 12 || day < 1) return false;
    static const int mdays[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    int max = mdays[month - 1];
    if (month == 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)) max = 29;
    return day <= max;
}

static bool valid_time(const char *text, size_t len) {
    if (len < 8 || text[2] != ':' || text[5] != ':') return false;
    for (size_t i = 0; i < 8; ++i) {
        if (i == 2 || i == 5) continue;
        if (!isdigit((unsigned char)text[i])) return false;
    }
    int hour = (text[0] - '0') * 10 + (text[1] - '0');
    int minute = (text[3] - '0') * 10 + (text[4] - '0');
    int second = (text[6] - '0') * 10 + (text[7] - '0');
    if (hour > 23 || minute > 59 || second > 60) return false;
    size_t i = 8;
    if (i < len && text[i] == '.') {
        i++;
        if (i >= len || !isdigit((unsigned char)text[i])) return false;
        while (i < len && isdigit((unsigned char)text[i])) i++;
    }
    if (i == len) return true;
    if (text[i] == 'Z' || text[i] == 'z') return i + 1 == len;
    if (text[i] == '+' || text[i] == '-') {
        if (i + 6 != len || text[i + 3] != ':') return false;
        for (size_t j = i + 1; j < len; ++j) {
            if (j == i + 3) continue;
            if (!isdigit((unsigned char)text[j])) return false;
        }
        return true;
    }
    return false;
}

static bool valid_ipv4(const char *text, size_t len) {
    int parts = 0;
    size_t i = 0;
    while (i < len) {
        int value = 0;
        int digits = 0;
        while (i < len && isdigit((unsigned char)text[i])) {
            value = value * 10 + (text[i] - '0');
            if (++digits > 3) return false;
            i++;
        }
        if (digits == 0 || value > 255) return false;
        parts++;
        if (i < len) {
            if (text[i] != '.') return false;
            i++;
            if (i == len) return false;
        }
    }
    return parts == 4;
}

static bool valid_hostname(const char *text, size_t len) {
    if (len == 0 || len > 253) return false;
    size_t label = 0;
    for (size_t i = 0; i < len; ++i) {
        char c = text[i];
        if (c == '.') {
            if (label == 0 || label > 63 || text[i - 1] == '-') return false;
            label = 0;
        } else if (isalnum((unsigned char)c) || c == '-') {
            if (label == 0 && c == '-') return false;
            label++;
        } else {
            return false;
        }
    }
    return label > 0 && label <= 63 && text[len - 1] != '-';
}

static bool check_format(const char *format, const char *text, size_t len) {
    if (strcmp(format, "email") == 0) {
        const char *at = memchr(text, '@', len);
        if (at == NULL || at == text || at == text + len - 1) return false;
        const char *dot = memchr(at + 1, '.', (size_t)(text + len - at - 1));
        return dot != NULL && dot != at + 1 && dot != text + len - 1;
    }
    if (strcmp(format, "uri") == 0 || strcmp(format, "uri-reference") == 0 || strcmp(format, "iri") == 0) {
        if (strcmp(format, "uri-reference") == 0) return true;
        return memchr(text, ':', len) != NULL;
    }
    if (strcmp(format, "date") == 0) return valid_date(text, len);
    if (strcmp(format, "time") == 0) return valid_time(text, len);
    if (strcmp(format, "date-time") == 0) {
        const char *t = memchr(text, 'T', len);
        if (t == NULL) t = memchr(text, 't', len);
        if (t == NULL) return false;
        return valid_date(text, (size_t)(t - text)) && valid_time(t + 1, (size_t)(text + len - t - 1));
    }
    if (strcmp(format, "uuid") == 0) {
        if (len != 36) return false;
        for (size_t i = 0; i < len; ++i) {
            if (i == 8 || i == 13 || i == 18 || i == 23) {
                if (text[i] != '-') return false;
            } else if (!isxdigit((unsigned char)text[i])) return false;
        }
        return true;
    }
    if (strcmp(format, "ipv4") == 0) return valid_ipv4(text, len);
    if (strcmp(format, "ipv6") == 0) {
        size_t colons = 0;
        for (size_t i = 0; i < len; ++i) {
            if (text[i] == ':') colons++;
            else if (!isxdigit((unsigned char)text[i]) && text[i] != '.') return false;
        }
        return colons >= 2;
    }
    if (strcmp(format, "hostname") == 0 || strcmp(format, "idn-hostname") == 0) return valid_hostname(text, len);
    if (strcmp(format, "regex") == 0) {
        regex_t re;
        char *pattern = pi_strndup(text, len);
        int rc = regcomp(&re, pattern, REG_EXTENDED | REG_NOSUB);
        free(pattern);
        if (rc != 0) return false;
        regfree(&re);
        return true;
    }
    return true;
}

static bool pattern_matches(const char *pattern, const char *text) {
    regex_t re;
    if (regcomp(&re, pattern, REG_EXTENDED | REG_NOSUB) != 0) return true;
    int rc = regexec(&re, text, 0, NULL, 0);
    regfree(&re);
    return rc == 0;
}

static void validate_node(const pi_json *schema, const pi_json *value, const pi_json *root,
                          const char *path, pi_schema_errors_t *errors, int depth);

static bool branch_valid(const pi_json *schema, const pi_json *value, const pi_json *root, int depth) {
    pi_schema_errors_t temp;
    pi_schema_errors_init(&temp);
    validate_node(schema, value, root, "", &temp, depth + 1);
    bool ok = temp.count == 0;
    pi_schema_errors_free(&temp);
    return ok;
}

static void validate_object(const pi_json *schema, const pi_json *value, const pi_json *root,
                            const char *path, pi_schema_errors_t *errors, int depth) {
    pi_json *required = pi_json_object_get(schema, "required");
    if (required != NULL && required->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < required->u.array.count; ++i) {
            pi_json *name = required->u.array.items[i];
            if (name->type != PI_JSON_STRING) continue;
            if (!pi_json_has(value, name->u.string.ptr)) {
                char *child = path_child(path, name->u.string.ptr);
                add_error(errors, child, "required", "missing");
                free(child);
            }
        }
    }
    pi_json *min_props = pi_json_object_get(schema, "minProperties");
    pi_json *max_props = pi_json_object_get(schema, "maxProperties");
    if (min_props != NULL && is_number(min_props) && (double)value->u.object.count < number_value(min_props)) {
        add_error(errors, path, "minProperties", "too few properties");
    }
    if (max_props != NULL && is_number(max_props) && (double)value->u.object.count > number_value(max_props)) {
        add_error(errors, path, "maxProperties", "too many properties");
    }
    pi_json *property_names = pi_json_object_get(schema, "propertyNames");
    if (property_names != NULL) {
        for (size_t i = 0; i < value->u.object.count; ++i) {
            const pi_json_pair *pair = &value->u.object.pairs[i];
            pi_json key_value;
            memset(&key_value, 0, sizeof(key_value));
            key_value.type = PI_JSON_STRING;
            key_value.u.string.ptr = pair->key;
            key_value.u.string.len = pair->key_len;
            char *child = path_child(path, pair->key);
            validate_node(property_names, &key_value, root, child, errors, depth + 1);
            free(child);
        }
    }
    pi_json *properties = pi_json_object_get(schema, "properties");
    pi_json *pattern_properties = pi_json_object_get(schema, "patternProperties");
    pi_json *additional = pi_json_object_get(schema, "additionalProperties");
    for (size_t i = 0; i < value->u.object.count; ++i) {
        const pi_json_pair *pair = &value->u.object.pairs[i];
        bool matched = false;
        if (properties != NULL && properties->type == PI_JSON_OBJECT) {
            pi_json *sub = pi_json_object_get(properties, pair->key);
            if (sub != NULL) {
                matched = true;
                char *child = path_child(path, pair->key);
                validate_node(sub, pair->value, root, child, errors, depth + 1);
                free(child);
            }
        }
        if (pattern_properties != NULL && pattern_properties->type == PI_JSON_OBJECT) {
            for (size_t j = 0; j < pattern_properties->u.object.count; ++j) {
                const pi_json_pair *pattern = &pattern_properties->u.object.pairs[j];
                if (pattern_matches(pattern->key, pair->key)) {
                    matched = true;
                    char *child = path_child(path, pair->key);
                    validate_node(pattern->value, pair->value, root, child, errors, depth + 1);
                    free(child);
                }
            }
        }
        if (!matched && additional != NULL) {
            if (additional->type == PI_JSON_BOOL && !additional->u.boolean) {
                char *child = path_child(path, pair->key);
                add_error(errors, child, "additionalProperties", "unknown field");
                free(child);
            } else if (additional->type != PI_JSON_BOOL) {
                char *child = path_child(path, pair->key);
                validate_node(additional, pair->value, root, child, errors, depth + 1);
                free(child);
            }
        }
    }
    pi_json *deps = pi_json_object_get(schema, "dependentRequired");
    if (deps != NULL && deps->type == PI_JSON_OBJECT) {
        for (size_t i = 0; i < deps->u.object.count; ++i) {
            const pi_json_pair *pair = &deps->u.object.pairs[i];
            if (!pi_json_has(value, pair->key)) continue;
            if (pair->value->type == PI_JSON_ARRAY) {
                for (size_t j = 0; j < pair->value->u.array.count; ++j) {
                    pi_json *need = pair->value->u.array.items[j];
                    if (need->type != PI_JSON_STRING) continue;
                    if (!pi_json_has(value, need->u.string.ptr)) {
                        char *child = path_child(path, need->u.string.ptr);
                        add_error(errors, child, "dependentRequired", "missing dependency");
                        free(child);
                    }
                }
            }
        }
    }
    pi_json *dependent = pi_json_object_get(schema, "dependentSchemas");
    if (dependent != NULL && dependent->type == PI_JSON_OBJECT) {
        for (size_t i = 0; i < dependent->u.object.count; ++i) {
            const pi_json_pair *pair = &dependent->u.object.pairs[i];
            if (pi_json_has(value, pair->key)) validate_node(pair->value, value, root, path, errors, depth + 1);
        }
    }
}

static void validate_array(const pi_json *schema, const pi_json *value, const pi_json *root,
                           const char *path, pi_schema_errors_t *errors, int depth) {
    pi_json *prefix = pi_json_object_get(schema, "prefixItems");
    pi_json *items = pi_json_object_get(schema, "items");
    size_t count = value->u.array.count;
    if (prefix != NULL && prefix->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < prefix->u.array.count && i < count; ++i) {
            char *child = path_index(path, i);
            validate_node(prefix->u.array.items[i], value->u.array.items[i], root, child, errors, depth + 1);
            free(child);
        }
        if (items != NULL) {
            if (items->type == PI_JSON_BOOL && !items->u.boolean) {
                if (count > prefix->u.array.count) add_error(errors, path, "items", "additional items not allowed");
            } else if (items->type != PI_JSON_BOOL) {
                for (size_t i = prefix->u.array.count; i < count; ++i) {
                    char *child = path_index(path, i);
                    validate_node(items, value->u.array.items[i], root, child, errors, depth + 1);
                    free(child);
                }
            }
        }
    } else if (items != NULL) {
        if (items->type == PI_JSON_ARRAY) {
            for (size_t i = 0; i < items->u.array.count && i < count; ++i) {
                char *child = path_index(path, i);
                validate_node(items->u.array.items[i], value->u.array.items[i], root, child, errors, depth + 1);
                free(child);
            }
            pi_json *additional = pi_json_object_get(schema, "additionalItems");
            if (additional != NULL && count > items->u.array.count) {
                if (additional->type == PI_JSON_BOOL && !additional->u.boolean) {
                    add_error(errors, path, "additionalItems", "additional items not allowed");
                } else if (additional->type != PI_JSON_BOOL) {
                    for (size_t i = items->u.array.count; i < count; ++i) {
                        char *child = path_index(path, i);
                        validate_node(additional, value->u.array.items[i], root, child, errors, depth + 1);
                        free(child);
                    }
                }
            }
        } else if (items->type == PI_JSON_BOOL) {
            if (!items->u.boolean && count > 0) add_error(errors, path, "items", "items not allowed");
        } else {
            for (size_t i = 0; i < count; ++i) {
                char *child = path_index(path, i);
                validate_node(items, value->u.array.items[i], root, child, errors, depth + 1);
                free(child);
            }
        }
    }
    pi_json *min_items = pi_json_object_get(schema, "minItems");
    pi_json *max_items = pi_json_object_get(schema, "maxItems");
    if (min_items != NULL && is_number(min_items) && (double)count < number_value(min_items)) {
        add_error(errors, path, "minItems", "too few items");
    }
    if (max_items != NULL && is_number(max_items) && (double)count > number_value(max_items)) {
        add_error(errors, path, "maxItems", "too many items");
    }
    pi_json *unique = pi_json_object_get(schema, "uniqueItems");
    if (unique != NULL && unique->type == PI_JSON_BOOL && unique->u.boolean) {
        for (size_t i = 0; i < count; ++i) {
            for (size_t j = i + 1; j < count; ++j) {
                if (pi_json_equal(value->u.array.items[i], value->u.array.items[j])) {
                    char *child = path_index(path, j);
                    add_error(errors, child, "uniqueItems", "duplicate item");
                    free(child);
                    i = count;
                    break;
                }
            }
        }
    }
    pi_json *contains = pi_json_object_get(schema, "contains");
    if (contains != NULL) {
        size_t matches = 0;
        for (size_t i = 0; i < count; ++i) {
            if (branch_valid(contains, value->u.array.items[i], root, depth)) matches++;
        }
        pi_json *min_contains = pi_json_object_get(schema, "minContains");
        pi_json *max_contains = pi_json_object_get(schema, "maxContains");
        double min_c = min_contains != NULL && is_number(min_contains) ? number_value(min_contains) : 1.0;
        if ((double)matches < min_c) add_error(errors, path, "contains", "no matching item");
        if (max_contains != NULL && is_number(max_contains) && (double)matches > number_value(max_contains)) {
            add_error(errors, path, "maxContains", "too many matching items");
        }
    }
}

static void validate_string(const pi_json *schema, const pi_json *value,
                            const char *path, pi_schema_errors_t *errors) {
    const char *text = value->u.string.ptr;
    size_t len = value->u.string.len;
    size_t chars = utf8_codepoints(text, len);
    pi_json *min_len = pi_json_object_get(schema, "minLength");
    pi_json *max_len = pi_json_object_get(schema, "maxLength");
    if (min_len != NULL && is_number(min_len) && (double)chars < number_value(min_len)) {
        add_error(errors, path, "minLength", "string too short");
    }
    if (max_len != NULL && is_number(max_len) && (double)chars > number_value(max_len)) {
        add_error(errors, path, "maxLength", "string too long");
    }
    pi_json *pattern = pi_json_object_get(schema, "pattern");
    if (pattern != NULL && pattern->type == PI_JSON_STRING) {
        char *pat = pi_strndup(pattern->u.string.ptr, pattern->u.string.len);
        char *str = pi_strndup(text, len);
        bool ok = pattern_matches(pat, str);
        free(pat);
        free(str);
        if (!ok) add_error(errors, path, "pattern", "pattern mismatch");
    }
    pi_json *format = pi_json_object_get(schema, "format");
    if (format != NULL && format->type == PI_JSON_STRING) {
        char *fmt = pi_strndup(format->u.string.ptr, format->u.string.len);
        if (!check_format(fmt, text, len)) {
            char *message = pi_asprintf("invalid %s", fmt);
            add_error(errors, path, "format", message);
            free(message);
        }
        free(fmt);
    }
}

static void validate_number(const pi_json *schema, const pi_json *value,
                            const char *path, pi_schema_errors_t *errors) {
    double v = number_value(value);
    pi_json *minimum = pi_json_object_get(schema, "minimum");
    pi_json *maximum = pi_json_object_get(schema, "maximum");
    pi_json *excl_min = pi_json_object_get(schema, "exclusiveMinimum");
    pi_json *excl_max = pi_json_object_get(schema, "exclusiveMaximum");
    pi_json *multiple = pi_json_object_get(schema, "multipleOf");
    if (minimum != NULL && is_number(minimum) && v < number_value(minimum)) {
        add_error(errors, path, "minimum", "below minimum");
    }
    if (maximum != NULL && is_number(maximum) && v > number_value(maximum)) {
        add_error(errors, path, "maximum", "above maximum");
    }
    if (excl_min != NULL && is_number(excl_min) && v <= number_value(excl_min)) {
        add_error(errors, path, "exclusiveMinimum", "not above exclusive minimum");
    }
    if (excl_max != NULL && is_number(excl_max) && v >= number_value(excl_max)) {
        add_error(errors, path, "exclusiveMaximum", "not below exclusive maximum");
    }
    if (multiple != NULL && is_number(multiple)) {
        double m = number_value(multiple);
        if (m > 0.0) {
            double q = v / m;
            if (fabs(q - floor(q + 0.5)) > 1e-9) add_error(errors, path, "multipleOf", "not a multiple");
        }
    }
}

static void validate_node(const pi_json *schema, const pi_json *value, const pi_json *root,
                          const char *path, pi_schema_errors_t *errors, int depth) {
    if (depth > 256) {
        add_error(errors, path, "recursion", "schema recursion limit exceeded");
        return;
    }
    if (schema == NULL) return;
    if (schema->type == PI_JSON_BOOL) {
        if (!schema->u.boolean) add_error(errors, path, "false", "value not allowed");
        return;
    }
    if (schema->type != PI_JSON_OBJECT) return;

    pi_json *ref = pi_json_object_get(schema, "$ref");
    if (ref != NULL && ref->type == PI_JSON_STRING) {
        const pi_json *target = resolve_ref(root, ref->u.string.ptr);
        if (target == NULL) add_error(errors, path, "$ref", "unresolved reference");
        else validate_node(target, value, root, path, errors, depth + 1);
        bool only_ref = schema->u.object.count == 1;
        if (only_ref) return;
    }

    pi_json *type = pi_json_object_get(schema, "type");
    if (type != NULL) {
        bool ok = true;
        if (type->type == PI_JSON_STRING) {
            char *t = pi_strndup(type->u.string.ptr, type->u.string.len);
            ok = check_type(t, value);
            if (!ok) {
                char *msg = pi_asprintf("expected %s", t);
                add_error(errors, path, "type", msg);
                free(msg);
            }
            free(t);
        } else if (type->type == PI_JSON_ARRAY) {
            ok = false;
            pi_buf_t expected;
            pi_buf_init(&expected);
            for (size_t i = 0; i < type->u.array.count; ++i) {
                pi_json *entry = type->u.array.items[i];
                if (entry->type != PI_JSON_STRING) continue;
                char *t = pi_strndup(entry->u.string.ptr, entry->u.string.len);
                if (i > 0) pi_buf_append(&expected, "|");
                pi_buf_append(&expected, t);
                if (check_type(t, value)) ok = true;
                free(t);
            }
            if (!ok) {
                char *msg = pi_asprintf("expected %s", pi_buf_cstr(&expected));
                add_error(errors, path, "type", msg);
                free(msg);
            }
            pi_buf_free(&expected);
        }
    }

    pi_json *const_value = pi_json_object_get(schema, "const");
    if (const_value != NULL && !pi_json_equal(const_value, value)) {
        add_error(errors, path, "const", "does not match const");
    }
    pi_json *enum_value = pi_json_object_get(schema, "enum");
    if (enum_value != NULL && enum_value->type == PI_JSON_ARRAY) {
        bool found = false;
        for (size_t i = 0; i < enum_value->u.array.count; ++i) {
            if (pi_json_equal(enum_value->u.array.items[i], value)) { found = true; break; }
        }
        if (!found) add_error(errors, path, "enum", "not one of the allowed values");
    }

    if (value != NULL && value->type == PI_JSON_OBJECT) validate_object(schema, value, root, path, errors, depth);
    if (value != NULL && value->type == PI_JSON_ARRAY) validate_array(schema, value, root, path, errors, depth);
    if (value != NULL && value->type == PI_JSON_STRING) validate_string(schema, value, path, errors);
    if (is_number(value)) validate_number(schema, value, path, errors);

    pi_json *all_of = pi_json_object_get(schema, "allOf");
    if (all_of != NULL && all_of->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < all_of->u.array.count; ++i) {
            validate_node(all_of->u.array.items[i], value, root, path, errors, depth + 1);
        }
    }
    pi_json *any_of = pi_json_object_get(schema, "anyOf");
    if (any_of != NULL && any_of->type == PI_JSON_ARRAY) {
        bool found = false;
        for (size_t i = 0; i < any_of->u.array.count; ++i) {
            if (branch_valid(any_of->u.array.items[i], value, root, depth)) { found = true; break; }
        }
        if (!found) add_error(errors, path, "anyOf", "does not match any schema");
    }
    pi_json *one_of = pi_json_object_get(schema, "oneOf");
    if (one_of != NULL && one_of->type == PI_JSON_ARRAY) {
        size_t matches = 0;
        for (size_t i = 0; i < one_of->u.array.count; ++i) {
            if (branch_valid(one_of->u.array.items[i], value, root, depth)) matches++;
        }
        if (matches != 1) add_error(errors, path, "oneOf", "must match exactly one schema");
    }
    pi_json *not_schema = pi_json_object_get(schema, "not");
    if (not_schema != NULL && branch_valid(not_schema, value, root, depth)) {
        add_error(errors, path, "not", "matches forbidden schema");
    }
    pi_json *if_schema = pi_json_object_get(schema, "if");
    if (if_schema != NULL) {
        bool cond = branch_valid(if_schema, value, root, depth);
        pi_json *then_schema = pi_json_object_get(schema, "then");
        pi_json *else_schema = pi_json_object_get(schema, "else");
        if (cond && then_schema != NULL) validate_node(then_schema, value, root, path, errors, depth + 1);
        if (!cond && else_schema != NULL) validate_node(else_schema, value, root, path, errors, depth + 1);
    }
}

int pi_schema_validate(const pi_json *schema, const pi_json *value,
                       pi_schema_errors_t *errors) {
    if (errors != NULL) pi_schema_errors_init(errors);
    validate_node(schema, value, schema, "", errors, 0);
    return errors == NULL ? 0 : errors->count == 0;
}
