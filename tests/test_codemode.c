#include "pi/codemode/pi_codemode.h"
#include "pi/base/pi_util.h"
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
