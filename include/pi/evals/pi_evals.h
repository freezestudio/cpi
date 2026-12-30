#ifndef PI_EVALS_H
#define PI_EVALS_H

#include <stdbool.h>
#include <stddef.h>

#include "pi/base/json.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pi_eval_suite pi_eval_suite_t;

typedef int (*pi_eval_run_fn)(const char *case_name, const char *task, const char *variant,
                              void *user_data, char **output, char **error);
typedef double (*pi_eval_score_fn)(const char *output, const char *case_name,
                                   const char *variant, void *user_data);
typedef int (*pi_eval_variant_setup_fn)(const char *variant, void *user_data);

pi_eval_suite_t *pi_eval_suite_new(const char *name);
void pi_eval_suite_free(pi_eval_suite_t *suite);
int pi_eval_suite_add_case(pi_eval_suite_t *suite, const char *name, const char *task,
                           const char *expected);
int pi_eval_suite_add_variant(pi_eval_suite_t *suite, const char *name,
                              pi_eval_variant_setup_fn setup);
int pi_eval_suite_set_runner(pi_eval_suite_t *suite, pi_eval_run_fn run,
                             pi_eval_score_fn score, void *user_data);
pi_json *pi_eval_suite_run(pi_eval_suite_t *suite, int runs_per_variant);
int pi_eval_suite_write_report(const pi_eval_suite_t *suite, const pi_json *report, const char *path);

#ifdef __cplusplus
}
#endif

#endif
