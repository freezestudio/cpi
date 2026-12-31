#include "base/json.h"
#include "base/pi_util.h"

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

    CHECK(pi_glob_match("gpt-*", "gpt-4o", 0), "glob star");
    CHECK(pi_glob_match("gpt-?o", "gpt-4o", 0), "glob question");
    CHECK(!pi_glob_match("gpt-?o", "gpt-4o-mini", 0), "glob question anchored");
    CHECK(pi_glob_match("model-[ab]?", "model-a1", 0), "glob class");
    CHECK(!pi_glob_match("model-[ab]?", "model-c1", 0), "glob class reject");
    CHECK(pi_glob_match("model-[!0-9]", "model-a", 0), "glob negated class");
    CHECK(!pi_glob_match("model-[!0-9]", "model-4", 0), "glob negated class reject");
    CHECK(pi_glob_match("openai/{gpt-4o,gpt-4o-mini}", "openai/gpt-4o-mini", 0), "glob brace list");
    CHECK(!pi_glob_match("openai/{gpt-4o,gpt-4o-mini}", "openai/gpt-5", 0), "glob brace list reject");
    CHECK(pi_glob_match("{a,{b,c}}-x", "c-x", 0), "glob nested brace");
    CHECK(pi_glob_match("model-{1..3}", "model-2", 0), "glob numeric range");
    CHECK(pi_glob_match("model-{03..01}", "model-02", 0), "glob padded descending range");
    CHECK(pi_glob_match("model-{a..c}", "model-b", 0), "glob alpha range");
    CHECK(pi_glob_match("a\\*b", "a*b", 0), "glob escaped star literal");
    CHECK(!pi_glob_match("a\\*b", "axb", 0), "glob escaped star reject");
    CHECK(pi_glob_match("{literal}", "{literal}", 0), "glob singleton braces literal");
    CHECK(pi_glob_match("a[b", "a[b", 0), "glob unmatched class literal");
    CHECK(pi_glob_match("GPT-*", "gpt-4o", PI_GLOB_CASE_INSENSITIVE), "glob nocase");
    CHECK(pi_glob_match("src/*.c", "src/a.c", PI_GLOB_PATHNAME), "glob pathname star");
    CHECK(!pi_glob_match("src/*.c", "src/sub/a.c", PI_GLOB_PATHNAME), "glob pathname star no slash");
    CHECK(pi_glob_match("src/**/*.c", "src/sub/a.c", PI_GLOB_PATHNAME), "glob pathname double star");
    CHECK(pi_glob_match("**/*.ts", "a.ts", PI_GLOB_PATHNAME), "glob pathname zero directories");
    CHECK(pi_glob_match("src/{a,b}/**/*.c", "src/b/nested/x.c", PI_GLOB_PATHNAME), "glob pathname braces");
    CHECK(pi_glob_match("src/**", "src/a/b", PI_GLOB_PATHNAME), "glob pathname trailing double star");
    CHECK(!pi_glob_match("a[/]b", "a/b", PI_GLOB_PATHNAME), "glob pathname class slash");
    CHECK(pi_glob_match("@(gpt-4o|gpt-4.1)", "gpt-4.1", 0), "glob extglob exactly one");
    CHECK(!pi_glob_match("@(gpt-4o|gpt-4.1)", "gpt-4o-mini", 0), "glob extglob exactly one reject");
    CHECK(pi_glob_match("gpt-?(4o|4.1)", "gpt-", 0), "glob extglob optional zero");
    CHECK(pi_glob_match("gpt-?(4o|4.1)", "gpt-4o", 0), "glob extglob optional one");
    CHECK(!pi_glob_match("gpt-?(4o|4.1)", "gpt-4o4o", 0), "glob extglob optional reject");
    CHECK(pi_glob_match("gpt-+(4o|mini)", "gpt-4ominimini", 0), "glob extglob one or more");
    CHECK(!pi_glob_match("gpt-+(4o|mini)", "gpt-", 0), "glob extglob plus requires one");
    CHECK(pi_glob_match("gpt-*(4o|mini)", "gpt-", 0), "glob extglob zero or more");
    CHECK(pi_glob_match("gpt-*(4o|mini)", "gpt-4ominimini", 0), "glob extglob zero or more repeat");
    CHECK(pi_glob_match("!(gpt-4o|gpt-4.1)", "claude", 0), "glob extglob negation match");
    CHECK(!pi_glob_match("!(gpt-4o|gpt-4.1)", "gpt-4o", 0), "glob extglob negation reject");
    CHECK(pi_glob_match("src/!(*.md|*.txt)", "src/a.c", PI_GLOB_PATHNAME), "glob extglob negation pathname");
    CHECK(!pi_glob_match("src/!(*.md|*.txt)", "src/a.md", PI_GLOB_PATHNAME), "glob extglob negation pathname reject");
    CHECK(!pi_glob_match("src/!(*.md)", "src/sub/a.c", PI_GLOB_PATHNAME), "glob extglob negation stays in segment");
    CHECK(pi_glob_match("@(a|@(b|c))", "c", 0), "glob nested extglob");
    CHECK(pi_glob_match("@(a|@(b|c))d", "cd", 0), "glob nested extglob suffix");
    CHECK(pi_glob_match("*.@(js|ts)", "main.ts", 0), "glob extglob extension");
    CHECK(pi_glob_match("@(GPT-4o|gpt-4.1)", "gpt-4o", PI_GLOB_CASE_INSENSITIVE), "glob extglob nocase");
    CHECK(pi_glob_has_magic("@(a|b)") && pi_glob_has_magic("+(a)") && pi_glob_has_magic("!(a)"),
          "glob extglob magic detection");
    CHECK(pi_glob_match("!*.md", "note.txt", 0), "glob leading negation matches");
    CHECK(!pi_glob_match("!*.md", "note.md", 0), "glob leading negation rejects");
    CHECK(pi_glob_match("!!*.md", "note.md", 0), "glob double negation matches");
    CHECK(!pi_glob_match("!!*.md", "note.txt", 0), "glob double negation rejects");
    CHECK(pi_glob_match("!openai/gpt-4o", "anthropic/claude", 0), "glob negated exact pattern");
    CHECK(!pi_glob_match("!openai/gpt-4o", "openai/gpt-4o", 0), "glob negated exact pattern reject");
    CHECK(pi_glob_match("\\!literal", "!literal", 0), "glob escaped bang literal");
    CHECK(pi_glob_has_magic("!*.md") && !pi_glob_has_magic("\\!literal"), "glob negation magic detection");
    CHECK(pi_glob_has_magic("{a,b}") && pi_glob_has_magic("[ab]") && !pi_glob_has_magic("literal"), "glob magic detection");
    pi_strlist_t patterns;
    pi_strlist_init(&patterns);
    pi_glob_split_patterns(" openai/{gpt-4o,mini}, anthropic/gpt-[a,b],foo\\,bar ", &patterns);
    CHECK(patterns.count == 3 &&
          strcmp(patterns.items[0], "openai/{gpt-4o,mini}") == 0 &&
          strcmp(patterns.items[1], "anthropic/gpt-[a,b]") == 0 &&
          strcmp(patterns.items[2], "foo\\,bar") == 0, "glob pattern list split");
    pi_strlist_free(&patterns);
    printf("json tests passed\n");
    return 0;
}
