/**
 * @file test_tool.c
 * @brief Tests for real built-in tool execution
 */

#define _POSIX_C_SOURCE 200809L

#include "pith/pith.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures = 0;

static void check(int condition, const char *message) {
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        failures++;
    }
}

static int result_has_status(pith_tool_result_t *result,
                             pith_tool_result_status_t status) {
    return result != NULL && pith_tool_result_get_status(result) == status;
}

static int output_contains(pith_tool_result_t *result, const char *text) {
    const char *output = pith_tool_result_get_output(result);
    return output != NULL && strstr(output, text) != NULL;
}

static void free_result(pith_tool_result_t *result) {
    pith_tool_result_free(result);
}

static void test_result_api(void) {
    pith_tool_result_t *result = pith_tool_result_create(
        PITH_TOOL_RESULT_SUCCESS, "Success output", NULL, 100U);
    check(result != NULL, "create tool result");
    if (result != NULL) {
        check(pith_tool_result_get_status(result) == PITH_TOOL_RESULT_SUCCESS,
              "result status");
        check(strcmp(pith_tool_result_get_output(result), "Success output") == 0,
              "result output");
        check(pith_tool_result_get_duration(result) == 100U, "result duration");
        free_result(result);
    }

    result = pith_tool_result_create(PITH_TOOL_RESULT_ERROR, NULL, "Error message", 50U);
    check(result != NULL, "create error result");
    if (result != NULL) {
        check(strcmp(pith_tool_result_get_error(result), "Error message") == 0,
              "error result message");
        free_result(result);
    }
}

static void test_builtin_metadata(void) {
    const pith_tool_info_t *tools = pith_tool_get_builtin_tools();
    check(tools != NULL, "built-in tool array");
    if (tools == NULL) {
        return;
    }
    const char *names[] = {"read", "write", "edit", "bash", "grep", "find", "ls"};
    for (size_t i = 0; i < 7U; ++i) {
        check(strcmp(tools[i].name, names[i]) == 0, "built-in tool name");
        check(tools[i].is_builtin, "built-in tool flag");
        check(tools[i].parameters != NULL && tools[i].parameters[0] == '{',
              "built-in tool JSON schema");
    }
}

static void test_file_tools(const char *temp_dir) {
    char original[4096];
    check(getcwd(original, sizeof(original)) != NULL, "save working directory");
    check(chdir(temp_dir) == 0, "enter temporary directory");

    pith_tool_result_t *result = pith_tool_execute_by_name(
        "write", "{\"path\":\"nested/file.txt\",\"content\":\"alpha\\nbeta\\nalpha\\n\"}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "write creates parent directories");
    free_result(result);

    result = pith_tool_execute_by_name("read", "{\"path\":\"nested/file.txt\"}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "read written file");
    check(output_contains(result, "alpha\nbeta\nalpha\n"), "read preserves content");
    free_result(result);

    result = pith_tool_execute_by_name(
        "read", "{\"path\":\"nested/file.txt\",\"offset\":2,\"limit\":1}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "read line range");
    check(output_contains(result, "beta"), "read offset and limit");
    free_result(result);

    result = pith_tool_execute_by_name(
        "edit", "{\"path\":\"nested/file.txt\",\"edits\":[{\"oldText\":\"beta\",\"newText\":\"delta\"}]}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "edit exact replacement");
    free_result(result);

    result = pith_tool_execute_by_name("read", "nested/file.txt");
    check(output_contains(result, "alpha\ndelta\nalpha\n"), "edited file content");
    free_result(result);

    result = pith_tool_execute_by_name(
        "edit", "{\"path\":\"nested/file.txt\",\"edits\":[{\"oldText\":\"alpha\",\"newText\":\"gamma\"}]}");
    check(result_has_status(result, PITH_TOOL_RESULT_ERROR), "ambiguous edit is rejected");
    free_result(result);

    result = pith_tool_execute_by_name(
        "write", "{\"path\":\"multiple.txt\",\"content\":\"one two three\"}");
    free_result(result);
    result = pith_tool_execute_by_name(
        "edit", "{\"path\":\"multiple.txt\",\"edits\":[{\"oldText\":\"three\",\"newText\":\"THREE\"},{\"oldText\":\"one\",\"newText\":\"ONE\"}]}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "multiple disjoint edits");
    free_result(result);
    result = pith_tool_execute_by_name("read", "multiple.txt");
    check(output_contains(result, "ONE two THREE"), "edits apply to original content");
    free_result(result);

    check(chdir(original) == 0, "restore working directory");
}

static void test_edit_forms(const char *temp_dir) {
    char original[4096];
    check(getcwd(original, sizeof(original)) != NULL, "save edit-form working directory");
    check(chdir(temp_dir) == 0, "enter edit-form directory");

    pith_tool_result_t *result = pith_tool_execute_by_name(
        "write", "{\"path\":\"forms.txt\",\"content\":\"one\\r\\ntwo\\r\\nthree\\r\\n\"}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "write CRLF fixture");
    free_result(result);

    /* A serialized edits array and a single edit object are both accepted. */
    result = pith_tool_execute_by_name(
        "edit", "{\"path\":\"forms.txt\",\"edits\":\"[{\\\"oldText\\\":\\\"two\\\",\\\"newText\\\":\\\"TWO\\\"}]\"}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "serialized edits array");
    free_result(result);
    result = pith_tool_execute_by_name(
        "edit", "{\"path\":\"forms.txt\",\"edits\":{\"oldText\":\"three\",\"newText\":\"THREE\"}}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "single edit object");
    free_result(result);

    /* Legacy fields are appended to, rather than replacing, the edits array. */
    result = pith_tool_execute_by_name(
        "edit", "{\"path\":\"forms.txt\",\"edits\":[{\"oldText\":\"one\",\"newText\":\"ONE\"}],\"oldText\":\"TWO\",\"newText\":\"2\"}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "legacy edit appended");
    free_result(result);
    result = pith_tool_execute_by_name("read", "forms.txt");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "read edited CRLF file");
    check(result != NULL && strcmp(pith_tool_result_get_output(result),
                                  "ONE\r\n2\r\nTHREE\r\n") == 0,
          "CRLF and edit forms preserve content");
    free_result(result);

    check(chdir(original) == 0, "restore edit-form working directory");
}

static void test_read_truncation(const char *temp_dir) {
    char original[4096];
    check(getcwd(original, sizeof(original)) != NULL, "save read-truncation working directory");
    check(chdir(temp_dir) == 0, "enter read-truncation directory");

    size_t content_cap = 32768U;
    char *content = (char *)malloc(content_cap);
    char *args = (char *)malloc(content_cap + 128U);
    check(content != NULL && args != NULL, "allocate read-truncation fixtures");
    if (content != NULL && args != NULL) {
        size_t length = 0U;
        int fixture_ok = 1;
        for (size_t i = 0U; i < 2001U; ++i) {
            int written = snprintf(content + length, content_cap - length,
                                   "line%zu\\n", i);
            if (written < 0 || (size_t)written >= content_cap - length) {
                fixture_ok = 0;
                break;
            }
            length += (size_t)written;
        }
        int written = snprintf(args, content_cap + 128U,
                               "{\"path\":\"many.txt\",\"content\":\"%s\"}", content);
        if (!fixture_ok || written < 0 || (size_t)written >= content_cap + 128U) {
            check(0, "build many-lines fixture");
        } else {
            pith_tool_result_t *result = pith_tool_execute_by_name("write", args);
            check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "write many-lines fixture");
            free_result(result);
            result = pith_tool_execute_by_name("read", "many.txt");
            check(output_contains(result, "[Showing lines 1-2000") &&
                  output_contains(result, "offset=2001"),
                  "read reports line truncation and continuation");
            free_result(result);
        }
    }
    free(content);
    free(args);

    size_t long_cap = 51301U;
    char *long_content = (char *)malloc(long_cap);
    char *long_args = (char *)malloc(long_cap + 128U);
    check(long_content != NULL && long_args != NULL, "allocate long-line fixture");
    if (long_content != NULL && long_args != NULL) {
        memset(long_content, 'x', long_cap - 1U);
        long_content[long_cap - 1U] = '\0';
        int written = snprintf(long_args, long_cap + 128U,
                               "{\"path\":\"long.txt\",\"content\":\"%s\"}", long_content);
        if (written < 0 || (size_t)written >= long_cap + 128U) {
            check(0, "build long-line fixture");
        } else {
            pith_tool_result_t *result = pith_tool_execute_by_name("write", long_args);
            check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "write long-line fixture");
            free_result(result);
            result = pith_tool_execute_by_name("read", "long.txt");
            check(output_contains(result, "[Line 1 is") &&
                  output_contains(result, "exceeds 50.0KB limit"),
                  "read identifies an over-long first line");
            free_result(result);
        }
    }
    free(long_content);
    free(long_args);

    /* Upstream read uses text.split("\\n") for totalFileLines. Thus a final
     * newline creates a final empty line for offset/remaining-line notices. */
    {
        pith_tool_result_t *result = pith_tool_execute_by_name(
            "write", "{\"path\":\"trailing.txt\",\"content\":\"a\\nb\\nc\\n\"}");
        free_result(result);
        result = pith_tool_execute_by_name(
            "read", "{\"path\":\"trailing.txt\",\"limit\":1}");
        check(output_contains(result, "[3 more lines in file. Use offset=2 to continue.]"),
              "read preserves upstream trailing-newline line counting");
        free_result(result);
        result = pith_tool_execute_by_name(
            "write", "{\"path\":\"plain.txt\",\"content\":\"a\\nb\\nc\"}");
        free_result(result);
        result = pith_tool_execute_by_name(
            "read", "{\"path\":\"plain.txt\",\"limit\":1}");
        check(output_contains(result, "[2 more lines in file. Use offset=2 to continue.]"),
              "read counts lines without a trailing newline");
        free_result(result);
        result = pith_tool_execute_by_name(
            "write", "{\"path\":\"empty.txt\",\"content\":\"\"}");
        free_result(result);
        result = pith_tool_execute_by_name("read", "empty.txt");
        check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS) &&
              pith_tool_result_get_output(result) != NULL &&
              pith_tool_result_get_output(result)[0] == '\0',
              "read handles an empty file");
        free_result(result);
    }

    check(chdir(original) == 0, "restore read-truncation working directory");
}

static void test_bash_tool(const char *temp_dir) {
    pith_tool_result_t *result = pith_tool_execute_by_name(
        "bash", "{\"command\":\"printf 'out\\n'; printf 'err\\n' >&2\"}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "bash succeeds");
    check(output_contains(result, "out") && output_contains(result, "err"),
          "bash captures stdout and stderr");
    free_result(result);

    result = pith_tool_execute_by_name("bash", "{\"command\":\"exit 7\"}");
    check(result_has_status(result, PITH_TOOL_RESULT_ERROR), "bash reports nonzero exit");
    free_result(result);

    result = pith_tool_execute_by_name(
        "bash", "{\"command\":\"sleep 2\",\"timeout\":0.05}");
    check(result_has_status(result, PITH_TOOL_RESULT_TIMEOUT), "bash timeout");
    free_result(result);

    result = pith_tool_execute_by_name("bash", "printf legacy");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "legacy bash arguments");
    check(output_contains(result, "legacy"), "legacy bash output");
    free_result(result);

    /* The bash tool resolves /bin/bash/PATH itself, not the interactive
     * user's $SHELL. */
    const char *original_shell = getenv("SHELL");
    char *saved_shell = original_shell != NULL ? strdup(original_shell) : NULL;
    check(original_shell == NULL || saved_shell != NULL, "save shell environment");
    if (original_shell == NULL || saved_shell != NULL) {
        check(setenv("SHELL", "/bin/false", 1) == 0, "override interactive shell");
        result = pith_tool_execute_by_name("bash", "printf shell-resolution");
        check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS) &&
              output_contains(result, "shell-resolution"),
              "bash ignores an invalid interactive SHELL");
        free_result(result);
        if (saved_shell != NULL) {
            check(setenv("SHELL", saved_shell, 1) == 0, "restore shell environment");
        } else {
            check(unsetenv("SHELL") == 0, "clear shell environment");
        }
        free(saved_shell);
    }

    /* If the shell exits but a background child keeps the pipes open, the
     * timeout must still kill the process group rather than returning success. */
    char pid_path[4096];
    char command[8192];
    int path_len = snprintf(pid_path, sizeof(pid_path), "%s/background.pid", temp_dir);
    int command_len = snprintf(command, sizeof(command),
                               "{\"command\":\"sleep 5 & echo $! > %s; exit 0\",\"timeout\":0.1}",
                               pid_path);
    check(path_len >= 0 && (size_t)path_len < sizeof(pid_path) &&
          command_len >= 0 && (size_t)command_len < sizeof(command),
          "build background-process fixture");
    if (path_len >= 0 && (size_t)path_len < sizeof(pid_path) &&
        command_len >= 0 && (size_t)command_len < sizeof(command)) {
        result = pith_tool_execute_by_name("bash", command);
        check(result_has_status(result, PITH_TOOL_RESULT_TIMEOUT),
              "bash timeout cleans up background process group");
        free_result(result);
        (void)unlink(pid_path);
    }

    /* Bash keeps a bounded tail, not the head of a large output stream. */
    result = pith_tool_execute_by_name(
        "bash", "{\"command\":\"i=1; while [ $i -le 2001 ]; do echo $i; i=$((i+1)); done\"}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "bash line-count output");
    const char *tail_output = pith_tool_result_get_output(result);
    check(tail_output != NULL && strncmp(tail_output, "2\n", 2) == 0 &&
          output_contains(result, "[Output truncated]"),
          "bash retains the last 2000 lines");
    free_result(result);

    result = pith_tool_execute_by_name(
        "bash", "{\"command\":\"printf '%060000d' 0\"}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "bash byte-count output");
    const char *byte_output = pith_tool_result_get_output(result);
    check(byte_output != NULL && strlen(byte_output) == 51220 &&
          output_contains(result, "[Output truncated]"),
          "bash retains a bounded partial final line");
    free_result(result);

    result = pith_tool_execute_by_name(
        "bash", "{\"command\":\"printf '%060000d' 0; echo; echo\"}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "bash blank-tail output");
    byte_output = pith_tool_result_get_output(result);
    check(byte_output != NULL && strlen(byte_output) == 51220 &&
          output_contains(result, "\n\n\n[Output truncated]"),
          "bash preserves a partial line before blank tail lines");
    free_result(result);
}

static void test_search_tools(const char *temp_dir) {
    char original[4096];
    check(getcwd(original, sizeof(original)) != NULL, "save search working directory");
    check(chdir(temp_dir) == 0, "enter search directory");

    pith_tool_result_t *result = pith_tool_execute_by_name(
        "grep", "{\"pattern\":\"delta\",\"path\":\"nested/file.txt\",\"literal\":true}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "grep finds text");
    check(output_contains(result, "delta"), "grep output contains match");
    free_result(result);

    result = pith_tool_execute_by_name(
        "grep", "{\"pattern\":\"not-present\",\"path\":\"nested/file.txt\"}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "grep no-match is successful");
    check(output_contains(result, "No matches found"), "grep no-match message");
    free_result(result);

    result = pith_tool_execute_by_name(
        "find", "{\"pattern\":\"*.txt\",\"path\":\".\",\"limit\":10}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "find executes fd");
    check(output_contains(result, ".txt"), "find returns paths");
    free_result(result);

    result = pith_tool_execute_by_name("ls", "{\"path\":\".\",\"limit\":10}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "ls executes");
    check(output_contains(result, "nested/"), "ls marks directories");
    free_result(result);

    result = pith_tool_execute_by_name("ls", "{\"path\":\"nested\",\"limit\":1}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "ls limit");
    free_result(result);

    result = pith_tool_execute_by_name(
        "write", "{\"path\":\"grep-a.txt\",\"content\":\"needle\\nneedle\\n\"}");
    free_result(result);
    result = pith_tool_execute_by_name(
        "write", "{\"path\":\"grep-b.txt\",\"content\":\"needle\\n\"}");
    free_result(result);
    result = pith_tool_execute_by_name(
        "grep", "{\"pattern\":\"needle\",\"path\":\".\",\"limit\":1}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "grep global limit");
    check(output_contains(result, ":1: needle") &&
          output_contains(result, "matches limit reached"),
          "grep enforces a global match limit");
    free_result(result);

    /* Numeric limits follow Math.floor upstream rather than rejecting floats. */
    result = pith_tool_execute_by_name(
        "grep", "{\"pattern\":\"needle\",\"path\":\".\",\"limit\":1.9}");
    check(output_contains(result, "1 matches limit reached"),
          "grep floors numeric limits");
    free_result(result);
    result = pith_tool_execute_by_name("find", "{\"pattern\":\"*.txt\",\"path\":\".\",\"limit\":1.9}");
    check(output_contains(result, "1 results limit reached"),
          "find floors numeric limits");
    free_result(result);
    result = pith_tool_execute_by_name("ls", "{\"path\":\".\",\"limit\":1.9}");
    check(output_contains(result, "1 entries limit reached"),
          "ls floors numeric limits");
    free_result(result);

    /* A relative path glob is anchored at the search root, including when
     * the pattern starts with ./; it must not match a nested pkg directory. */
    result = pith_tool_execute_by_name(
        "write", "{\"path\":\"pkg/nested/other.txt\",\"content\":\"other\"}");
    free_result(result);
    result = pith_tool_execute_by_name(
        "find", "{\"pattern\":\"./nested/*.txt\",\"path\":\".\"}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS) &&
          output_contains(result, "nested/file.txt") &&
          !output_contains(result, "pkg/nested/other.txt"),
          "find anchors relative path globs");
    free_result(result);

    /* ripgrep emits base64 bytes for malformed UTF-8. The renderer must
     * decode and replace it rather than dropping the event or emitting raw bytes. */
    result = pith_tool_execute_by_name(
        "bash", "{\"command\":\"printf 'x\\\\377\\\\n' > bad.txt\"}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS), "write malformed UTF-8 fixture");
    free_result(result);
    result = pith_tool_execute_by_name(
        "grep", "{\"pattern\":\"x\",\"path\":\"bad.txt\"}");
    check(result_has_status(result, PITH_TOOL_RESULT_SUCCESS) &&
          output_contains(result, "x\357\277\275"),
          "grep decodes ripgrep bytes and replaces invalid UTF-8");
    free_result(result);

    check(chdir(original) == 0, "restore search working directory");
}

static void test_invalid_arguments(void) {
    pith_tool_result_t *result = pith_tool_execute_by_name("read", "{bad json}");
    check(result_has_status(result, PITH_TOOL_RESULT_ERROR), "invalid JSON is rejected");
    free_result(result);
    result = pith_tool_execute_by_name("write", "{\"path\":\"x\"}");
    check(result_has_status(result, PITH_TOOL_RESULT_ERROR), "missing write content is rejected");
    free_result(result);
    result = pith_tool_execute_by_name("unknown", "{}");
    check(result_has_status(result, PITH_TOOL_RESULT_ERROR), "unknown tool is rejected");
    free_result(result);
}

int main(void) {
    if (pith_init() != PITH_OK) {
        fprintf(stderr, "Failed to initialize pith\n");
        return 1;
    }

    char temp_dir[] = "/tmp/pith-tool-test-XXXXXX";
    check(mkdtemp(temp_dir) != NULL, "create temporary directory");
    if (failures == 0) {
        test_result_api();
        test_builtin_metadata();
        test_file_tools(temp_dir);
        test_edit_forms(temp_dir);
        test_read_truncation(temp_dir);
        test_bash_tool(temp_dir);
        test_search_tools(temp_dir);
        test_invalid_arguments();
    }

    /* The tests only create these known files and directories. */
    (void)unlink("/tmp/pith-tool-test-does-not-exist");
    char path[4096];
    (void)snprintf(path, sizeof(path), "%s/nested/file.txt", temp_dir);
    (void)unlink(path);
    (void)snprintf(path, sizeof(path), "%s/multiple.txt", temp_dir);
    (void)unlink(path);
    (void)snprintf(path, sizeof(path), "%s/forms.txt", temp_dir);
    (void)unlink(path);
    (void)snprintf(path, sizeof(path), "%s/many.txt", temp_dir);
    (void)unlink(path);
    (void)snprintf(path, sizeof(path), "%s/long.txt", temp_dir);
    (void)unlink(path);
    (void)snprintf(path, sizeof(path), "%s/grep-a.txt", temp_dir);
    (void)unlink(path);
    (void)snprintf(path, sizeof(path), "%s/grep-b.txt", temp_dir);
    (void)unlink(path);
    (void)snprintf(path, sizeof(path), "%s/trailing.txt", temp_dir);
    (void)unlink(path);
    (void)snprintf(path, sizeof(path), "%s/plain.txt", temp_dir);
    (void)unlink(path);
    (void)snprintf(path, sizeof(path), "%s/empty.txt", temp_dir);
    (void)unlink(path);
    (void)snprintf(path, sizeof(path), "%s/bad.txt", temp_dir);
    (void)unlink(path);
    (void)snprintf(path, sizeof(path), "%s/pkg/nested/other.txt", temp_dir);
    (void)unlink(path);
    (void)snprintf(path, sizeof(path), "%s/pkg/nested", temp_dir);
    (void)rmdir(path);
    (void)snprintf(path, sizeof(path), "%s/pkg", temp_dir);
    (void)rmdir(path);
    (void)snprintf(path, sizeof(path), "%s/nested", temp_dir);
    (void)rmdir(path);
    (void)rmdir(temp_dir);

    pith_shutdown();
    if (failures == 0) {
        printf("All tool tests passed!\n");
        return 0;
    }
    fprintf(stderr, "%d tool test(s) failed!\n", failures);
    return 1;
}
