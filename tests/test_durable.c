#include "pi/durable/pi_durable.h"
#include "pi/base/pi_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); return 1; } } while (0)

static int watched = 0;
static void on_commit(const pi_json *commit, void *user) {
    (void)user;
    if (commit != NULL) watched++;
}

int main(void) {
    char temp[] = "/tmp/pi-durable-XXXXXX";
    if (mkdtemp(temp) == NULL) { perror("mkdtemp"); return 1; }
    pi_durable_t *d = pi_durable_open(temp);
    CHECK(d != NULL && !pi_durable_is_read_only(d), "open durable");
    pi_durable_watch(d, on_commit, NULL);
    long long root = pi_durable_conversation_root(d);
    CHECK(root == 1, "root conversation");
    pi_json *doc = pi_json_new_object();
    pi_json_object_set_cstr(doc, "status", "running");
    CHECK(pi_durable_document_set(d, "state", doc) == 0, "set document");
    pi_json_free(doc);
    pi_json *got = pi_durable_document_get(d, "state");
    CHECK(got != NULL && strcmp(pi_json_value_string(got, "status", ""), "running") == 0, "get document");
    pi_json_free(got);
    long long sub1 = pi_durable_submit(d, 1, "hello", "req-1");
    long long sub2 = pi_durable_submit(d, 1, "hello", "req-1");
    CHECK(sub1 > 0 && sub1 == sub2, "idempotent submit");
    pi_json *result = pi_json_new_object();
    pi_json_object_set_cstr(result, "answer", "hi");
    CHECK(pi_durable_submission_complete(d, sub1, result, true, NULL) == 0, "complete submission");
    pi_json_free(result);
    long long task = pi_durable_task_create(d, 1, "generate", NULL);
    CHECK(task > 0, "create task");
    CHECK(pi_durable_task_update(d, task, "done", "final", NULL, NULL, NULL) == 0, "task update");
    pi_json *entry_data = pi_json_new_object();
    pi_json_object_set_cstr(entry_data, "content", "assistant text");
    pi_json *usage = pi_json_new_object();
    pi_json_object_set_int(usage, "input", 10);
    pi_json_object_set_int(usage, "output", 5);
    pi_json_object_set_int(usage, "totalTokens", 15);
    pi_json_object_set(entry_data, "usage", usage);
    CHECK(pi_durable_append(d, 1, "pi.assistant", entry_data) > 0, "append entry");
    pi_json_free(entry_data);
    long long child = pi_durable_conversation_create(d, 1, 2);
    CHECK(child > 1 && pi_durable_conversation_exists(d, child), "fork conversation");
    CHECK(pi_durable_entry_count(d, child) >= 1, "fork copied entries");
    CHECK(pi_durable_compact(d, 1, "summary", 1) == 0, "compact");
    pi_json *transcript = pi_durable_transcript(d, 1);
    CHECK(transcript != NULL, "transcript");
    char *tdump = pi_json_dump(transcript, -1, NULL);
    CHECK(tdump != NULL && strstr(tdump, "Compaction summary") != NULL, "compaction in transcript");
    free(tdump);
    pi_json_free(transcript);
    pi_json *totals = pi_durable_usage_totals(d, 1);
    CHECK(totals != NULL && pi_json_value_int(totals, "input", 0) == 10 && pi_json_value_int(totals, "output", 0) == 5, "usage totals");
    pi_json_free(totals);
    pi_json *tasks = pi_durable_tasks(d, 1, false);
    CHECK(pi_json_array_count(tasks) == 1, "tasks list");
    pi_json_free(tasks);
    pi_json *subs = pi_durable_submissions(d, 1);
    CHECK(pi_json_array_count(subs) == 1, "submissions list");
    pi_json_free(subs);
    pi_durable_close(d);
    CHECK(watched > 0, "watch callbacks");
    pi_durable_t *reopened = pi_durable_open(temp);
    CHECK(reopened != NULL, "reopen");
    pi_json *after = pi_durable_document_get(reopened, "state");
    CHECK(after != NULL && strcmp(pi_json_value_string(after, "status", ""), "running") == 0, "persisted document");
    pi_json_free(after);
    CHECK(pi_durable_entry_count(reopened, 1) >= 3, "persisted entries");
    pi_durable_close(reopened);
    pi_remove_tree(temp);
    printf("durable tests passed\n");
    return 0;
}
