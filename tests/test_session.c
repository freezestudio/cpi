#include "coding_agent.h"
#include "pi/base/pi_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); return 1; } } while (0)

int main(void) {
    char temp[] = "/tmp/pi-session-XXXXXX";
    if (mkdtemp(temp) == NULL) { perror("mkdtemp"); return 1; }
    pi_ca_session_options_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.cwd = temp;
    opts.session_dir = temp;
    opts.agent_dir = temp;
    opts.name = "demo";
    pi_ca_session_t *session = pi_ca_session_new(&opts);
    CHECK(session != NULL && strcmp(pi_ca_session_name(session), "demo") == 0, "new session");
    CHECK(pi_ca_session_valid_id(pi_ca_session_id(session)), "valid session id");
    pi_json *msg = pi_json_new_object();
    pi_json_object_set_cstr(msg, "role", "user");
    pi_json_object_set_cstr(msg, "content", "hello");
    pi_ca_session_append_message(session, msg);
    pi_json_free(msg);
    msg = pi_json_new_object();
    pi_json_object_set_cstr(msg, "role", "assistant");
    pi_json_object_set_cstr(msg, "content", "world");
    pi_ca_session_append_message(session, msg);
    pi_json_free(msg);
    pi_ca_session_append_model_change(session, "openai", "gpt-4o");
    pi_ca_session_append_thinking_change(session, "high");
    pi_ca_session_append_label(session, pi_ca_session_leaf(session), "checkpoint");
    pi_ca_session_append_context_edit(session, pi_ca_session_leaf(session), NULL);
    pi_ca_session_append_branch_summary(session, pi_ca_session_leaf(session), "branch info", NULL, NULL);
    CHECK(pi_ca_session_entry_count(session) >= 7, "entry count");
    pi_json *context = pi_ca_session_context_messages(session);
    CHECK(pi_json_array_count(context) >= 2, "context messages");
    pi_json_free(context);
    pi_json *tree = pi_ca_session_get_tree(session);
    CHECK(tree != NULL && pi_json_object_get(tree, "tree") != NULL, "tree");
    pi_json_free(tree);
    char *path = pi_strdup(pi_ca_session_path(session));
    char *id = pi_strdup(pi_ca_session_id(session));
    pi_json *header = pi_json_copy(pi_ca_session_header(session));
    pi_ca_session_free(session);
    pi_ca_session_t *loaded = pi_ca_session_load(path, NULL);
    CHECK(loaded != NULL && strcmp(pi_ca_session_id(loaded), id) == 0, "load session");
    CHECK(strcmp(pi_ca_session_name(loaded), "demo") == 0, "loaded name");
    CHECK(pi_ca_session_entry_count(loaded) >= 7, "loaded entries");
    pi_ca_session_t *forked = pi_ca_session_fork(loaded, temp, temp, temp, "forked-id", "fork", NULL);
    CHECK(forked != NULL && strcmp(pi_ca_session_id(forked), "forked-id") == 0, "fork session");
    CHECK(pi_ca_session_entry_count(forked) >= pi_ca_session_entry_count(loaded), "fork entries");
    char *html_path = pi_path_join(temp, "session.html");
    CHECK(pi_ca_session_export_html(forked, html_path, NULL) == 0, "export html");
    char *html = pi_read_file(html_path, NULL);
    CHECK(html != NULL && strstr(html, "Pi Session") && strstr(html, "hello"), "html content");
    free(html);
    free(html_path);
    pi_ca_session_free(forked);
    pi_ca_session_free(loaded);
    free(path);
    free(id);
    pi_json_free(header);
    /* v1 migration */
    char *legacy_path = pi_path_join(temp, "legacy.jsonl");
    const char *legacy = "{\"type\":\"session\",\"id\":\"legacy-id\",\"timestamp\":\"2024-01-01T00:00:00.000Z\",\"cwd\":\"/tmp\"}\n{\"type\":\"message\",\"message\":{\"role\":\"user\",\"content\":\"old\"}}\n{\"type\":\"message\",\"message\":{\"role\":\"hookMessage\",\"content\":\"custom\"}}\n";
    CHECK(pi_write_file(legacy_path, legacy, strlen(legacy)) == 0, "write legacy");
    pi_ca_session_t *migrated = pi_ca_session_load(legacy_path, NULL);
    CHECK(migrated != NULL && pi_ca_session_entry_count(migrated) == 2, "migrate v1");
    pi_json *entries = (pi_json *)pi_ca_session_entries(migrated);
    CHECK(pi_json_has(pi_json_array_get(entries, 0), "id") && pi_json_has(pi_json_array_get(entries, 1), "parentId"), "migration ids");
    pi_ca_session_free(migrated);
    free(legacy_path);
#if !defined(_WIN32)
    CHECK(pi_remove_tree(temp) == 0, "cleanup");
#endif
    printf("session tests passed\n");
    return 0;
}
