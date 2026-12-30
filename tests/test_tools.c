#include "coding_agent.h"
#include "pi/base/pi_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); return 1; } } while (0)

static int run_tool(const char *name, const char *json, const char *cwd, char **out, bool *is_error) {
    char *error = NULL;
    pi_json *args = pi_json_parse(json, strlen(json), &error);
    if (args == NULL) { free(error); return -1; }
    pi_ca_tool_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.cwd = cwd;
    pi_ca_tool_result_t result;
    char *tool_error = NULL;
    int rc = pi_ca_tools_execute(name, args, &ctx, &result, &tool_error);
    pi_json_free(args);
    (void)rc;
    pi_buf_t buf;
    pi_buf_init(&buf);
    if (result.content != NULL) {
        for (size_t i = 0; i < result.content->u.array.count; ++i) {
            pi_json *block = result.content->u.array.items[i];
            if (strcmp(pi_json_value_string(block, "type", ""), "text") == 0) pi_buf_append(&buf, pi_json_value_string(block, "text", ""));
        }
    }
    if (buf.len == 0 && tool_error != NULL) pi_buf_append(&buf, tool_error);
    *out = pi_buf_steal(&buf);
    if (is_error) *is_error = result.is_error || tool_error != NULL;
    free(tool_error);
    pi_ca_tool_result_free(&result);
    return 0;
}

int main(void) {
    char temp[] = "/tmp/opencode/pi-tools-XXXXXX";
    if (mkdtemp(temp) == NULL) { perror("mkdtemp"); return 1; }
    char *out = NULL;
    bool is_error = false;
    CHECK(run_tool("write", "{\"path\":\"nested/file.txt\",\"content\":\"alpha\\nbeta\\nalpha\\n\"}", temp, &out, &is_error) == 0 && !is_error, "write");
    free(out);
    CHECK(run_tool("read", "{\"path\":\"nested/file.txt\"}", temp, &out, &is_error) == 0 && strcmp(out, "alpha\nbeta\nalpha\n") == 0, "read");
    free(out);
    CHECK(run_tool("read", "{\"path\":\"nested/file.txt\",\"offset\":2,\"limit\":1}", temp, &out, &is_error) == 0 && strstr(out, "beta") != NULL && strstr(out, "offset=3") != NULL, "read range");
    free(out);
    CHECK(run_tool("edit", "{\"path\":\"nested/file.txt\",\"edits\":[{\"oldText\":\"beta\",\"newText\":\"delta\"}]}", temp, &out, &is_error) == 0 && !is_error, "edit");
    free(out);
    CHECK(run_tool("edit", "{\"path\":\"nested/file.txt\",\"edits\":[{\"oldText\":\"alpha\",\"newText\":\"x\"}]}", temp, &out, &is_error) == 0 && is_error, "ambiguous edit");
    free(out);
    CHECK(run_tool("write", "{\"path\":\"crlf.txt\",\"content\":\"one\\r\\ntwo\\r\\nthree\\r\\n\"}", temp, &out, &is_error) == 0, "write crlf");
    free(out);
    CHECK(run_tool("edit", "{\"path\":\"crlf.txt\",\"edits\":\"[{\\\"oldText\\\":\\\"two\\\",\\\"newText\\\":\\\"TWO\\\"}]\"}", temp, &out, &is_error) == 0, "edit serialized");
    free(out);
    CHECK(run_tool("edit", "{\"path\":\"crlf.txt\",\"edits\":{\"oldText\":\"three\",\"newText\":\"THREE\"},\"oldText\":\"one\",\"newText\":\"ONE\"}", temp, &out, &is_error) == 0, "edit single+legacy");
    free(out);
    CHECK(run_tool("read", "{\"path\":\"crlf.txt\"}", temp, &out, &is_error) == 0 && strcmp(out, "ONE\r\nTWO\r\nTHREE\r\n") == 0, "crlf preserved");
    free(out);
    CHECK(run_tool("bash", "{\"command\":\"printf 'out\\n'; printf 'err\\n' >&2\"}", temp, &out, &is_error) == 0 && strstr(out, "out") && strstr(out, "err"), "bash");
    free(out);
    CHECK(run_tool("bash", "{\"command\":\"exit 7\"}", temp, &out, &is_error) == 0 && is_error && strstr(out, "exited with code 7"), "bash exit");
    free(out);
    CHECK(run_tool("write", "{\"path\":\"many.txt\",\"content\":\"a\\nb\\nc\\n\"}", temp, &out, &is_error) == 0, "write many");
    free(out);
    CHECK(run_tool("read", "{\"path\":\"many.txt\",\"limit\":1}", temp, &out, &is_error) == 0 && strstr(out, "3 more lines") != NULL, "read remaining");
    free(out);
    CHECK(run_tool("write", "{\"path\":\"grep-a.txt\",\"content\":\"needle\\nneedle\\n\"}", temp, &out, &is_error) == 0, "write grep");
    free(out);
    CHECK(run_tool("grep", "{\"pattern\":\"needle\",\"path\":\".\",\"limit\":1}", temp, &out, &is_error) == 0 && strstr(out, ":1: needle") && strstr(out, "1 matches limit reached"), "grep limit");
    free(out);
    CHECK(run_tool("grep", "{\"pattern\":\"not-present\",\"path\":\"grep-a.txt\"}", temp, &out, &is_error) == 0 && strcmp(out, "No matches found") == 0, "grep none");
    free(out);
    CHECK(run_tool("write", "{\"path\":\"sub/other.txt\",\"content\":\"other\"}", temp, &out, &is_error) == 0, "write sub");
    free(out);
    CHECK(run_tool("find", "{\"pattern\":\"./sub/*.txt\",\"path\":\".\"}", temp, &out, &is_error) == 0 && strstr(out, "sub/other.txt") && strstr(out, "grep-a.txt") == NULL, "find anchor");
    free(out);
    CHECK(run_tool("ls", "{\"path\":\".\",\"limit\":1}", temp, &out, &is_error) == 0 && strstr(out, "1 entries limit reached"), "ls limit");
    free(out);
    CHECK(run_tool("codemode", "{\"code\":\"const a = await tools.bash({command:'printf code-ok'}); return a.output\"}", temp, &out, &is_error) == 0 && strstr(out, "code-ok"), "codemode nested");
    free(out);
    pi_ca_tool_selection_t sel;
    pi_ca_tool_selection_default(&sel);
    char *err = NULL;
    CHECK(pi_ca_tool_selection_apply(&sel, "read,+grep", true, &err) != 0 && err != NULL && strstr(err, "Invalid tool selection list"), "mixed selection");
    free(err);
    CHECK(pi_ca_tool_selection_apply(&sel, "+grep", true, NULL) == 0 && sel.grep && sel.read, "signed selection keeps defaults");
    CHECK(pi_ca_tool_selection_apply(&sel, "", true, NULL) == 0 && !sel.read && !sel.bash, "empty selection");
    pi_ca_tool_selection_exclude(&sel, "read");
    pi_ca_tool_selection_default(&sel);
    pi_ca_tool_selection_exclude(&sel, "b*");
    CHECK(!sel.bash && sel.read, "exclude pattern");
    pi_remove_tree(temp);
    printf("tool tests passed\n");
    return 0;
}
