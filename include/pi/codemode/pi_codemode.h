#ifndef PI_CODEMODE_H
#define PI_CODEMODE_H

#include <stdbool.h>
#include <stddef.h>

#include "pi/base/json.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef int (*pi_codemode_tool_cb)(const char *name, const pi_json *args,
                                  pi_json **result, char **error, void *user_data);

typedef struct pi_codemode_context {
    pi_codemode_tool_cb call_tool;
    void *user_data;
    const pi_json *tools;
    pi_json *store;
} pi_codemode_context_t;

typedef struct pi_codemode_result {
    char *text;
    bool is_error;
    double wall_time_ms;
    size_t tool_calls;
    pi_json *details;
} pi_codemode_result_t;

void pi_codemode_result_init(pi_codemode_result_t *result);
void pi_codemode_result_free(pi_codemode_result_t *result);
int pi_codemode_run(const char *script, const pi_codemode_context_t *context,
                    pi_codemode_result_t *result, char **error);
char *pi_codemode_render_declarations(const pi_json *tools);
char *pi_codemode_to_identifier(const char *name);

#ifdef __cplusplus
}
#endif

#endif
