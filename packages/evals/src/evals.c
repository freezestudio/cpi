#include "pi/evals/pi_evals.h"
#include "pi/base/pi_util.h"

#include <stdlib.h>
#include <string.h>

typedef struct eval_case {
    char *name;
    char *task;
    char *expected;
} eval_case_t;

typedef struct eval_variant {
    char *name;
    pi_eval_variant_setup_fn setup;
} eval_variant_t;

struct pi_eval_suite {
    char *name;
    eval_case_t *cases;
    size_t case_count;
    size_t case_cap;
    eval_variant_t *variants;
    size_t variant_count;
    size_t variant_cap;
    pi_eval_run_fn run;
    pi_eval_score_fn score;
    void *user_data;
};

pi_eval_suite_t *pi_eval_suite_new(const char *name) {
    pi_eval_suite_t *suite = pi_malloc(sizeof(*suite));
    memset(suite, 0, sizeof(*suite));
    suite->name = pi_strdup(name != NULL ? name : "suite");
    return suite;
}

void pi_eval_suite_free(pi_eval_suite_t *suite) {
    if (suite == NULL) return;
    free(suite->name);
    for (size_t i = 0; i < suite->case_count; ++i) {
        free(suite->cases[i].name);
        free(suite->cases[i].task);
        free(suite->cases[i].expected);
    }
    free(suite->cases);
    for (size_t i = 0; i < suite->variant_count; ++i) free(suite->variants[i].name);
    free(suite->variants);
    free(suite);
}

int pi_eval_suite_add_case(pi_eval_suite_t *suite, const char *name, const char *task,
                           const char *expected) {
    if (suite == NULL || name == NULL) return -1;
    if (suite->case_count == suite->case_cap) {
        size_t cap = suite->case_cap == 0 ? 8 : suite->case_cap * 2;
        suite->cases = pi_realloc(suite->cases, cap * sizeof(eval_case_t));
        suite->case_cap = cap;
    }
    eval_case_t *entry = &suite->cases[suite->case_count++];
    entry->name = pi_strdup(name);
    entry->task = pi_strdup(task != NULL ? task : "");
    entry->expected = expected != NULL ? pi_strdup(expected) : NULL;
    return 0;
}

int pi_eval_suite_add_variant(pi_eval_suite_t *suite, const char *name,
                              pi_eval_variant_setup_fn setup) {
    if (suite == NULL || name == NULL) return -1;
    if (suite->variant_count == suite->variant_cap) {
        size_t cap = suite->variant_cap == 0 ? 4 : suite->variant_cap * 2;
        suite->variants = pi_realloc(suite->variants, cap * sizeof(eval_variant_t));
        suite->variant_cap = cap;
    }
    suite->variants[suite->variant_count].name = pi_strdup(name);
    suite->variants[suite->variant_count].setup = setup;
    suite->variant_count++;
    return 0;
}

int pi_eval_suite_set_runner(pi_eval_suite_t *suite, pi_eval_run_fn run,
                             pi_eval_score_fn score, void *user_data) {
    if (suite == NULL || run == NULL) return -1;
    suite->run = run;
    suite->score = score;
    suite->user_data = user_data;
    return 0;
}

pi_json *pi_eval_suite_run(pi_eval_suite_t *suite, int runs_per_variant) {
    if (suite == NULL) return NULL;
    if (runs_per_variant <= 0) runs_per_variant = 1;
    if (suite->variant_count == 0) pi_eval_suite_add_variant(suite, "default", NULL);
    pi_json *report = pi_json_new_object();
    pi_json_object_set_cstr(report, "suite", suite->name);
    pi_json_object_set_int(report, "runsPerVariant", runs_per_variant);
    pi_json *results = pi_json_new_array();
    double total_lift = 0;
    size_t lift_count = 0;
    for (size_t ci = 0; ci < suite->case_count; ++ci) {
        const eval_case_t *case_def = &suite->cases[ci];
        pi_json *case_json = pi_json_new_object();
        pi_json_object_set_cstr(case_json, "name", case_def->name);
        pi_json_object_set_cstr(case_json, "task", case_def->task);
        if (case_def->expected != NULL) pi_json_object_set_cstr(case_json, "expected", case_def->expected);
        pi_json *arms = pi_json_new_array();
        double variant_means[16];
        size_t variant_count = suite->variant_count < 16 ? suite->variant_count : 16;
        for (size_t vi = 0; vi < variant_count; ++vi) {
            const eval_variant_t *variant = &suite->variants[vi];
            double sum = 0;
            for (int run = 0; run < runs_per_variant; ++run) {
                if (variant->setup != NULL) variant->setup(variant->name, suite->user_data);
                char *output = NULL;
                char *error = NULL;
                int rc = suite->run(case_def->name, case_def->task, variant->name,
                                    suite->user_data, &output, &error);
                double score = 0;
                if (rc == 0) {
                    if (suite->score != NULL) score = suite->score(output, case_def->name, variant->name, suite->user_data);
                    else if (case_def->expected != NULL) score = output != NULL && strstr(output, case_def->expected) != NULL ? 1.0 : 0.0;
                    else score = 1.0;
                }
                pi_json *arm = pi_json_new_object();
                pi_json_object_set_cstr(arm, "variant", variant->name);
                pi_json_object_set_int(arm, "run", run + 1);
                pi_json_object_set_double(arm, "score", score);
                pi_json_object_set_bool(arm, "ok", rc == 0);
                if (output != NULL) pi_json_object_set_cstr(arm, "output", output);
                if (error != NULL) pi_json_object_set_cstr(arm, "error", error);
                pi_json_array_push(arms, arm);
                free(output);
                free(error);
                sum += score;
            }
            variant_means[vi] = sum / (double)runs_per_variant;
        }
        for (size_t vi = 0; vi < variant_count; ++vi) {
            pi_json_object_set_double(case_json, suite->variants[vi].name, variant_means[vi]);
        }
        if (variant_count >= 2) {
            double lift = variant_means[1] - variant_means[0];
            pi_json_object_set_double(case_json, "lift", lift);
            total_lift += lift;
            lift_count++;
        }
        pi_json_object_set(case_json, "arms", arms);
        pi_json_array_push(results, case_json);
    }
    pi_json_object_set(report, "results", results);
    if (lift_count > 0) pi_json_object_set_double(report, "meanLift", total_lift / (double)lift_count);
    return report;
}

int pi_eval_suite_write_report(const pi_eval_suite_t *suite, const pi_json *report, const char *path) {
    (void)suite;
    if (report == NULL || path == NULL) return -1;
    return pi_write_json_file(path, report);
}
