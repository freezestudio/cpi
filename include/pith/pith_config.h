/**
 * @file pith_config.h
 * @brief Public configuration API
 *
 * Configuration storage remains private to the implementation. This header can
 * be included on its own; including pith/pith.h also provides the same API.
 */

#ifndef PITH_CONFIG_H
#define PITH_CONFIG_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pith_config pith_config_t;

pith_config_t *pith_config_new(void);
void pith_config_free(pith_config_t *config);
pith_config_t *pith_config_load(const char *path);
int pith_config_save(const pith_config_t *config, const char *path);
int pith_config_get(const pith_config_t *config, const char *key,
                    char *value, size_t value_size);
int pith_config_set(pith_config_t *config, const char *key,
                    const char *value);
bool pith_config_get_bool(const pith_config_t *config, const char *key,
                          bool default_value);

#ifdef __cplusplus
}
#endif

#endif /* PITH_CONFIG_H */
