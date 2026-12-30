/* Regression tests for the ordered pi_json implementation. */
#include "pith/base/json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition, message)             \
    do {                                      \
        if (!(condition)) {                   \
            fprintf(stderr, "FAIL: %s\n", message); \
            return 1;                         \
        }                                    \
    } while (0)

static int test_compact_dump_and_order(void) {
    const char *source = " { \"z\" : 1, \"a\" : 2, \"b\" : [true, false, null] } ";
    char *error = NULL;
    pi_json *value = pi_json_parse(source, strlen(source), &error);
    CHECK(value != NULL && error == NULL, "parse compact object");

    char *output = pi_json_dump(value, -1, NULL);
    CHECK(output != NULL, "dump compact object");
    CHECK(strcmp(output, "{\"z\":1,\"a\":2,\"b\":[true,false,null]}") == 0,
          "compact dump preserves key order");

    free(output);
    pi_json_free(value);
    return 0;
}

static int test_indented_dump(void) {
    pi_json *object = pi_json_new_object();
    pi_json *array = pi_json_new_array();
    CHECK(pi_json_array_push(array, pi_json_new_int(1)) != 0, "push first item");
    CHECK(pi_json_array_push(array, pi_json_new_int(2)) != 0, "push second item");
    CHECK(pi_json_object_set(object, "arr", array) != 0, "set array");

    char *output = pi_json_dump(object, 4, NULL);
    const char *expected = "{\n    \"arr\": [\n        1,\n        2\n    ]\n}";
    CHECK(output != NULL && strcmp(output, expected) == 0, "indented nested dump");

    free(output);
    pi_json_free(object);
    return 0;
}

static int test_empty_containers(void) {
    pi_json *object = pi_json_new_object();
    pi_json *array = pi_json_new_array();
    pi_json *object_copy = pi_json_copy(object);
    pi_json *array_copy = pi_json_copy(array);
    CHECK(object_copy != NULL && array_copy != NULL, "copy empty containers");

    char *object_output = pi_json_dump(object, 4, NULL);
    char *array_output = pi_json_dump(array, 4, NULL);
    CHECK(object_output != NULL && strcmp(object_output, "{}") == 0, "empty object");
    CHECK(array_output != NULL && strcmp(array_output, "[]") == 0, "empty array");

    free(object_output);
    free(array_output);
    pi_json_free(object_copy);
    pi_json_free(array_copy);
    pi_json_free(object);
    pi_json_free(array);
    return 0;
}

static int test_null_dump(void) {
    char *output = pi_json_dump(NULL, -1, NULL);
    CHECK(output != NULL && strcmp(output, "null") == 0, "NULL dumps as null");
    free(output);
    return 0;
}

static int test_string_escapes(void) {
    const char *text = "\"a\\n\\t\\u0008\\u001fq\\\"z\"";
    char *error = NULL;
    pi_json *value = pi_json_parse(text, strlen(text), &error);
    CHECK(value != NULL && error == NULL, "parse string escapes");

    const unsigned char expected[] = {'a', '\n', '\t', 0x08, 0x1F, 'q', '"', 'z'};
    CHECK(value->u.string.len == sizeof(expected), "decoded string length");
    CHECK(memcmp(value->u.string.ptr, expected, sizeof(expected)) == 0,
          "decoded string bytes");

    char *output = pi_json_dump(value, -1, NULL);
    CHECK(output != NULL && strcmp(output, "\"a\\n\\t\\u0008\\u001fq\\\"z\"") == 0,
          "re-encoded string escapes");

    free(output);
    pi_json_free(value);
    return 0;
}

static int test_invalid_utf8(void) {
    const unsigned char raw[] = {'a', 0xC3, 0x28, 'b'};
    pi_json *value = pi_json_new_string((const char *)raw, sizeof(raw));
    CHECK(value != NULL, "create invalid UTF-8 string");

    char *output = pi_json_dump(value, -1, NULL);
    const unsigned char expected[] = {
        '"', 'a', 0xEF, 0xBF, 0xBD, '(', 'b', '"'
    };
    CHECK(output != NULL, "dump invalid UTF-8 string");
    CHECK(memcmp(output, expected, sizeof(expected)) == 0 && output[sizeof(expected)] == '\0',
          "invalid byte becomes U+FFFD while ASCII is preserved");

    free(output);
    pi_json_free(value);
    return 0;
}

static int test_valid_utf8(void) {
    const unsigned char raw[] = {0xC3, 0xA4};
    pi_json *value = pi_json_new_string((const char *)raw, sizeof(raw));
    CHECK(value != NULL, "create valid UTF-8 string");

    char *output = pi_json_dump(value, -1, NULL);
    const unsigned char expected[] = {'"', 0xC3, 0xA4, '"'};
    CHECK(output != NULL && memcmp(output, expected, sizeof(expected)) == 0,
          "valid UTF-8 is preserved");

    free(output);
    pi_json_free(value);
    return 0;
}

static int test_surrogate_pair(void) {
    const char *text = "\"\\uD800\\uDC00\"";
    char *error = NULL;
    pi_json *value = pi_json_parse(text, strlen(text), &error);
    CHECK(value != NULL && error == NULL, "parse surrogate pair");

    char *output = pi_json_dump(value, -1, NULL);
    const unsigned char expected[] = {'"', 0xF0, 0x90, 0x80, 0x80, '"'};
    CHECK(output != NULL && memcmp(output, expected, sizeof(expected)) == 0,
          "surrogate pair becomes four-byte UTF-8");

    free(output);
    pi_json_free(value);
    return 0;
}

static int test_numbers(void) {
    const char *cases[] = {"-5", "18446744073709551615", "1.5", "1.0", "1e30", "-1.5"};
    const char *expected[] = {"-5", "18446744073709551615", "1.5", "1", "1e+30", "-1.5"};

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        char *error = NULL;
        pi_json *value = pi_json_parse(cases[i], strlen(cases[i]), &error);
        CHECK(value != NULL && error == NULL, "parse number");
        char *output = pi_json_dump(value, -1, NULL);
        CHECK(output != NULL && strcmp(output, expected[i]) == 0, "number formatting");
        free(output);
        pi_json_free(value);
    }
    return 0;
}

static int test_non_finite_float(void) {
    pi_json *nan = pi_json_new_float(NAN);
    pi_json *infinity = pi_json_new_float(INFINITY);
    char *nan_output = pi_json_dump(nan, -1, NULL);
    char *infinity_output = pi_json_dump(infinity, -1, NULL);
    CHECK(nan_output != NULL && strcmp(nan_output, "null") == 0, "NaN dumps as null");
    CHECK(infinity_output != NULL && strcmp(infinity_output, "null") == 0,
          "infinity dumps as null");

    free(nan_output);
    free(infinity_output);
    pi_json_free(nan);
    pi_json_free(infinity);
    return 0;
}

static int test_accessors(void) {
    pi_json *object = pi_json_new_object();
    CHECK(pi_json_object_set(object, "n", pi_json_new_int(5)) != 0, "set integer");
    CHECK(pi_json_object_set(object, "s", pi_json_new_string("hi", 2)) != 0, "set string");
    CHECK(pi_json_object_set(object, "b", pi_json_new_bool(1)) != 0, "set boolean");

    long long integer = 0;
    int boolean = 0;
    const char *string = NULL;
    size_t string_len = 0;
    CHECK(pi_json_get_int(object, "n", &integer) && integer == 5, "get integer");
    CHECK(pi_json_get_string(object, "s", &string, &string_len) &&
          string_len == 2 && memcmp(string, "hi", 2) == 0, "get string");
    CHECK(pi_json_get_bool(object, "b", &boolean) && boolean == 1, "get boolean");
    CHECK(pi_json_has(object, "b"), "has existing key");
    CHECK(!pi_json_has(object, "missing"), "missing key");
    CHECK(strcmp(pi_json_value_string(object, "s", "default"), "hi") == 0,
          "string value");
    CHECK(strcmp(pi_json_value_string(object, "missing", "default"), "default") == 0,
          "string default");
    CHECK(pi_json_value_int(object, "n", 99) == 5, "integer value");
    CHECK(pi_json_value_int(object, "missing", 99) == 99, "integer default");

    pi_json_free(object);
    return 0;
}

static int test_deep_copy(void) {
    pi_json *object = pi_json_new_object();
    CHECK(pi_json_object_set(object, "a", pi_json_new_int(1)) != 0, "set original");
    pi_json *copy = pi_json_copy(object);
    CHECK(copy != NULL, "deep copy");
    CHECK(pi_json_object_set(object, "b", pi_json_new_int(2)) != 0, "update original");

    char *copy_output = pi_json_dump(copy, -1, NULL);
    char *object_output = pi_json_dump(object, -1, NULL);
    CHECK(copy_output != NULL && strcmp(copy_output, "{\"a\":1}") == 0,
          "copy is independent");
    CHECK(object_output != NULL && strcmp(object_output, "{\"a\":1,\"b\":2}") == 0,
          "original remains independent");

    free(copy_output);
    free(object_output);
    pi_json_free(copy);
    pi_json_free(object);
    return 0;
}

static int test_duplicate_key_replacement(void) {
    const char *source = "{\"a\":1,\"b\":2,\"a\":3}";
    char *error = NULL;
    pi_json *value = pi_json_parse(source, strlen(source), &error);
    CHECK(value != NULL && error == NULL, "parse duplicate key");

    char *output = pi_json_dump(value, -1, NULL);
    CHECK(output != NULL && strcmp(output, "{\"a\":3,\"b\":2}") == 0,
          "replace value without changing key position");

    free(output);
    pi_json_free(value);
    return 0;
}

static int test_parse_errors(void) {
    const char *invalid[] = {
        "xyz", "{\"a\":1} trailing", "[1,]", "{\"a\":}", "01", "1.",
        "\"\\x\"", "\"\\uD800\"", "[1 2]", "{\"a\" 1}"
    };

    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        char *error = NULL;
        pi_json *value = pi_json_parse(invalid[i], strlen(invalid[i]), &error);
        CHECK(value == NULL && error != NULL, "malformed input returns an error");
        free(error);
    }
    return 0;
}

int main(void) {
    int failures = 0;
    failures += test_compact_dump_and_order();
    failures += test_indented_dump();
    failures += test_empty_containers();
    failures += test_null_dump();
    failures += test_string_escapes();
    failures += test_invalid_utf8();
    failures += test_valid_utf8();
    failures += test_surrogate_pair();
    failures += test_numbers();
    failures += test_non_finite_float();
    failures += test_accessors();
    failures += test_deep_copy();
    failures += test_duplicate_key_replacement();
    failures += test_parse_errors();

    if (failures == 0) {
        puts("ALL PASS");
    } else {
        fprintf(stderr, "%d test group(s) failed\n", failures);
    }
    return failures == 0 ? 0 : 1;
}
