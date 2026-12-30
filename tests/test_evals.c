#include "pi/evals/pi_evals.h"
#include "pi/base/pi_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); return 1; } } while (0)

static int runner(const char *case_name, const char *task, const char *variant,
                  void *user, char **output, char **error) {
    (void)case_name; (void)task; (void)error; (void)user;
    *output = strcmp(variant, "with_docs") == 0 ? pi_strdup("answer includes docs") : pi_strdup("answer");
    return 0;
}

int main(void) {
    pi_eval_suite_t *suite = pi_eval_suite_new("smoke");
    pi_eval_suite_add_case(suite, "c1", "task", "docs");
    pi_eval_suite_add_variant(suite, "without_docs", NULL);
    pi_eval_suite_add_variant(suite, "with_docs", NULL);
    CHECK(pi_eval_suite_set_runner(suite, runner, NULL, NULL) == 0, "set runner");
    pi_json *report = pi_eval_suite_run(suite, 2);
    CHECK(report != NULL && pi_json_value_double(report, "meanLift", 0) == 1.0, "lift computed");
    pi_json *results = pi_json_object_get(report, "results");
    CHECK(pi_json_array_count(results) == 1, "results");
    char *dump = pi_json_dump(report, -1, NULL);
    CHECK(dump != NULL && strstr(dump, "with_docs") != NULL, "report dump");
    free(dump);
    pi_json_free(report);
    pi_eval_suite_free(suite);
    printf("evals tests passed\n");
    return 0;
}
