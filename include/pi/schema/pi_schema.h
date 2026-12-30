#ifndef PI_SCHEMA_H
#define PI_SCHEMA_H

#include <stddef.h>

#include "pi/base/json.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pi_schema_error {
    char *path;
    char *keyword;
    char *message;
} pi_schema_error_t;

typedef struct pi_schema_errors {
    pi_schema_error_t *items;
    size_t count;
    size_t cap;
} pi_schema_errors_t;

void pi_schema_errors_init(pi_schema_errors_t *errors);
void pi_schema_errors_free(pi_schema_errors_t *errors);
void pi_schema_errors_add(pi_schema_errors_t *errors, const char *path,
                          const char *keyword, const char *message);
int pi_schema_validate(const pi_json *schema, const pi_json *value,
                       pi_schema_errors_t *errors);
pi_json *pi_schema_errors_to_json(const pi_schema_errors_t *errors);

#ifdef __cplusplus
}
#endif

#endif
