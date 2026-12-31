#include "codemode/pi_codemode.h"
#include "base/pi_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); return 1; } } while (0)

static int echo_tool(const char *name, const pi_json *args, pi_json **result, char **error, void *user) {
    (void)user;
    if (strcmp(name, "fail") == 0) { *error = pi_strdup("nope"); return -1; }
    const char *text = pi_json_value_string(args, "text", name);
    *result = pi_json_new_cstr(text);
    return 0;
}

int main(void) {
    pi_json *tools = pi_json_new_array();
    pi_json *tool = pi_json_new_object();
    pi_json_object_set_cstr(tool, "name", "echo");
    pi_json_object_set_cstr(tool, "description", "Echo");
    pi_json_array_push(tools, tool);
    pi_json *store = pi_json_new_object();
    pi_codemode_context_t ctx = {echo_tool, NULL, tools, store};
    pi_codemode_result_t result;
    char *error = NULL;
    int rc = pi_codemode_run("const a = await tools.echo({text: 'hello'}); console.log('ran'); text(a + '!'); store('k', 42); return 7;", &ctx, &result, &error);
    CHECK(rc == 0 && result.text != NULL, "run ok");
    CHECK(strstr(result.text, "hello!") != NULL && strstr(result.text, "7") != NULL && strstr(result.text, "ran") != NULL, "output");
    CHECK(pi_json_value_int(store, "k", 0) == 42, "store");

    pi_codemode_result_free(&result);
    rc = pi_codemode_run("const r = await Promise.allSettled([tools.echo({text:'ok'}), tools.fail({})]); return r[0].status + ':' + r[1].status;", &ctx, &result, &error);
    CHECK(rc == 0 && strstr(result.text, "fulfilled:rejected") != NULL, "allSettled");
    pi_codemode_result_free(&result);
    rc = pi_codemode_run("return [1,2,3].map(x => x * 2).join(',') + '|' + [1,2,3,4].filter(x => x % 2 == 0).length + '|' + [1,2,3].reduce((a, b) => a + b, 0);", &ctx, &result, &error);
    CHECK(rc == 0 && strstr(result.text, "2,4,6|2|6") != NULL, "arrow and array methods");
    pi_codemode_result_free(&result);
    rc = pi_codemode_run("const loaded = load('k'); return loaded + 1;", &ctx, &result, &error);
    CHECK(rc == 0 && strstr(result.text, "43") != NULL, "load");
    pi_codemode_result_free(&result);
    rc = pi_codemode_run(
        "const a = {b: {c: 5}, arr: [10, 20]}; "
        "return [a?.b?.c, a?.missing?.x ?? 'fallback', a?.arr?.[1], a?.arr?.length].join('|');",
        &ctx, &result, &error);
    CHECK(rc == 0 && strstr(result.text, "5|fallback|20|2") != NULL, "optional chaining");
    pi_codemode_result_free(&result);
    rc = pi_codemode_run(
        "let calls = 0; function inc() { calls++; return 1; } "
        "const fn = null; const obj = null; "
        "const r = fn?.(inc()) ?? 'skipped'; obj?.method(inc()); "
        "return r + ':' + calls;",
        &ctx, &result, &error);
    CHECK(rc == 0 && strstr(result.text, "skipped:0") != NULL, "optional call short circuit");
    pi_codemode_result_free(&result);
    rc = pi_codemode_run(
        "const name = 'pi'; const count = 2; const base = {a: 1, b: 2}; "
        "const obj = {...base, b: 3, name, count}; return JSON.stringify(obj);",
        &ctx, &result, &error);
    CHECK(rc == 0 && strstr(result.text, "{\"a\":1,\"b\":3,\"name\":\"pi\",\"count\":2}") != NULL, "object shorthand and spread");
    pi_codemode_result_free(&result);
    rc = pi_codemode_run(
        "const a = [1, 2]; const b = [...a, 3, ...[4, 5]]; "
        "return b.join(',') + '|' + [...'ab'].join('-');",
        &ctx, &result, &error);
    CHECK(rc == 0 && strstr(result.text, "1,2,3,4,5|a-b") != NULL, "array spread");
    pi_codemode_result_free(&result);
    rc = pi_codemode_run(
        "function sum(first, ...rest) { return first + ':' + rest.length + ':' + rest.join('-'); } "
        "return sum(1, 2, 3, 4);",
        &ctx, &result, &error);
    CHECK(rc == 0 && strstr(result.text, "1:3:2-3-4") != NULL, "rest parameters");
    pi_codemode_result_free(&result);
    rc = pi_codemode_run(
        "function add(...xs) { return xs.reduce((a, b) => a + b, 0); } const vals = [1, 2, 3]; "
        "const echoed = await tools.echo(...[{text: 'spread'}]); "
        "return add(...vals) + ':' + add(...[4, 5], 6) + ':' + echoed + ':' + "
        "[1, 2].map((...xs) => xs[0] * 2).join(',');",
        &ctx, &result, &error);
    CHECK(rc == 0 && strstr(result.text, "6:15:spread:2,4") != NULL, "call spread and arrow rest");
    pi_codemode_result_free(&result);
    rc = pi_codemode_run("let x = 10; x %= 3; return x;", &ctx, &result, &error);
    CHECK(rc == 0 && strstr(result.text, "1") != NULL, "modulo assignment");
    pi_codemode_result_free(&result);
    rc = pi_codemode_run("throw new Error('boom')", &ctx, &result, &error);
    CHECK(rc != 0 && result.is_error && strstr(result.text, "boom") != NULL, "error");
    pi_codemode_result_free(&result);
    free(error);
    char *ident = pi_codemode_to_identifier("mcp__demo__do-it");
    CHECK(strcmp(ident, "mcp__demo__do_it") == 0, "identifier");
    free(ident);
    char *decl = pi_codemode_render_declarations(tools);
    CHECK(decl != NULL && strstr(decl, "echo") != NULL, "declarations");
    free(decl);
    pi_json_free(store);
    pi_json_free(tools);
    printf("codemode tests passed\n");
    return 0;
}
