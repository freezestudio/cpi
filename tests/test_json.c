#include "pi/base/json.h"
#include "pi/base/pi_util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); return 1; } } while (0)

int main(void) {
    const char *src = " {\"z\":1,\"a\":[true,false,null,\"x\\n\\u263a\"],\"n\":-3.5e2} ";
    char *error = NULL;
    pi_json *v = pi_json_parse(src, strlen(src), &error);
    CHECK(v != NULL && error == NULL, "parse");
    char *out = pi_json_dump(v, -1, NULL);
    CHECK(out != NULL && strncmp(out, "{\"z\":1,\"a\":", 9) == 0 && strstr(out, "\"n\":-350") != NULL, "compact dump preserves order");
    free(out);
    pi_json *copy = pi_json_copy(v);
    CHECK(pi_json_equal(v, copy), "copy equal");
    CHECK(pi_json_object_set_cstr(v, "z", "changed"), "replace key");
    CHECK(!pi_json_equal(v, copy), "replace changes equality");
    pi_json *pairs = pi_json_new_object();
    pi_json_object_set_int(pairs, "a", 1);
    pi_json_object_set_int(pairs, "b", 2);
    pi_json_object_set_int(pairs, "c", 3);
    CHECK(pi_json_object_remove(pairs, "b"), "remove key");
    CHECK(pi_json_object_count(pairs) == 2 && strcmp(pi_json_object_pair(pairs, 1)->key, "c") == 0, "order after remove");
    pi_json_free(pairs);
    pi_json_free(copy);
    pi_json_free(v);
    CHECK(pi_json_parse("{", 1, &error) == NULL && error != NULL, "parse error");
    free(error);
    error = NULL;
    CHECK(pi_json_parse("[1,2,3]", 7, &error) != NULL, "array parse");
    const char *escaped_text = "\"line\\nquote\\\"\"";
    pi_json *nl = pi_json_parse(escaped_text, strlen(escaped_text), &error);
    CHECK(nl != NULL && nl->type == PI_JSON_STRING && strcmp(nl->u.string.ptr, "line\nquote\"") == 0, "string escapes");
    pi_json_free(nl);
    pi_json *doc = pi_json_new_object();
    pi_json_object_set_bool(doc, "ok", 1);
    CHECK(pi_json_value_bool(doc, "ok", 0) == 1, "bool helper");
    pi_json_free(doc);
    char *b64 = pi_base64_encode((const unsigned char *)"hello", 5);
    CHECK(strcmp(b64, "aGVsbG8=") == 0, "base64 encode");
    size_t dlen = 0;
    unsigned char *dec = pi_base64_decode(b64, &dlen);
    CHECK(dec != NULL && dlen == 5 && memcmp(dec, "hello", 5) == 0, "base64 decode");
    free(b64);
    free(dec);
    char uuid[37];
    pi_uuid_v7(uuid);
    CHECK(strlen(uuid) == 36 && uuid[14] == '7', "uuid v7");
    char iso[64];
    pi_format_iso_time(0, iso, sizeof(iso));
    CHECK(strcmp(iso, "1970-01-01T00:00:00.000Z") == 0, "iso time");
    printf("json tests passed\n");
    return 0;
}
