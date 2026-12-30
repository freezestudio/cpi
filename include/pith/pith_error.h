/**
 * @file pith_error.h
 * @brief Error handling header
 */

#ifndef PITH_ERROR_H
#define PITH_ERROR_H

#include "pith/pith.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Error message functions */
const char *pith_error_message(pith_error_code_t code);

/* Error creation and destruction */
pith_error_t *pith_error_create(pith_error_code_t code);
void pith_error_free(pith_error_t *error);

/* Utility functions */

#ifdef __cplusplus
}
#endif

#endif /* PITH_ERROR_H */
