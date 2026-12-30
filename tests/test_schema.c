#include "pi/schema/pi_schema.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); return 1; } } while (0)

static pi_json *parse(const char *s) { char *e = NULL; pi_json *v = pi_json_parse(s, strlen(s), &e); free(e); return v; }

static int valid(const char *schema_text, const char *value_text) {
    pi_json *s = parse(schema_text);
    pi_json *v = parse(value_text);
    pi_schema_errors_t errs;
    int ok = pi_schema_validate(s, v, &errs);
    pi_schema_errors_free(&errs);
    pi_json_free(s);
    pi_json_free(v);
    return ok;
}

int main(void) {
    const char *person = "{\"$schema\":\"https://json-schema.org/draft/2020-12/schema\",\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\",\"minLength\":1},\"age\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":150},\"email\":{\"type\":\"string\",\"format\":\"email\"},\"tags\":{\"type\":\"array\",\"items\":{\"type\":\"string\"},\"uniqueItems\":true}},\"required\":[\"name\",\"age\"],\"additionalProperties\":false}";
    CHECK(valid(person, "{\"name\":\"Ada\",\"age\":36,\"email\":\"a@b.co\",\"tags\":[\"x\"]}"), "valid person");
    CHECK(!valid(person, "{\"age\":36}"), "missing required");
    CHECK(!valid(person, "{\"name\":\"Ada\",\"age\":-1}"), "minimum");
    CHECK(!valid(person, "{\"name\":\"Ada\",\"age\":1,\"extra\":1}"), "additionalProperties");
    CHECK(!valid(person, "{\"name\":\"Ada\",\"age\":1,\"email\":\"bad\"}"), "email format");
    CHECK(!valid(person, "{\"name\":\"Ada\",\"age\":1,\"tags\":[\"a\",\"a\"]}"), "uniqueItems");
    CHECK(valid("{\"oneOf\":[{\"type\":\"string\"},{\"type\":\"number\"}]}", "\"ok\""), "oneOf string");
    CHECK(!valid("{\"oneOf\":[{\"type\":\"number\"},{\"type\":\"integer\"}]}", "1"), "oneOf multiple");
    CHECK(valid("{\"anyOf\":[{\"type\":\"string\"},{\"type\":\"null\"}]}", "null"), "anyOf");
    CHECK(valid("{\"$defs\":{\"pos\":{\"type\":\"integer\",\"exclusiveMinimum\":0}},\"$ref\":\"#/$defs/pos\"}", "2"), "ref");
    CHECK(!valid("{\"type\":\"string\",\"pattern\":\"^[a-z]+$\"}", "\"ABC\""), "pattern");
    CHECK(valid("{\"if\":{\"properties\":{\"kind\":{\"const\":\"a\"}}},\"then\":{\"required\":[\"x\"]},\"else\":{\"required\":[\"y\"]}}", "{\"kind\":\"b\",\"y\":1}"), "if/else");
    CHECK(!valid("{\"contains\":{\"type\":\"number\"},\"minContains\":2}", "[1,\"a\"]"), "contains");
    pi_json *s = parse("{\"type\":\"object\",\"required\":[\"x\"]}");
    pi_json *v = parse("{}");
    pi_schema_errors_t errs;
    CHECK(pi_schema_validate(s, v, &errs) == 0 && errs.count == 1, "error count");
    pi_json *json = pi_schema_errors_to_json(&errs);
    CHECK(json != NULL && pi_json_array_count(json) == 1, "errors json");
    pi_schema_errors_free(&errs);
    pi_json_free(json);
    pi_json_free(s);
    pi_json_free(v);
    printf("schema tests passed\n");
    return 0;
}
