/**
 * @file pith_plugin.h
 * @brief Plugin system header
 */

#ifndef PITH_PLUGIN_H
#define PITH_PLUGIN_H

#include "pith/pith.h"

#ifdef __cplusplus
extern "C" {
#endif



/**
 * @brief Plugin structure
 */
typedef struct pith_plugin pith_plugin_t;

/**
 * @brief Create plugin from path
 * @param path Path to plugin
 * @param user_data User data pointer
 * @return New plugin or NULL on error
 */
pith_plugin_t *pith_plugin_create(const char *path, void *user_data);

/**
 * @brief Free plugin
 * @param plugin Plugin to free
 */
void pith_plugin_free(pith_plugin_t *plugin);

/**
 * @brief Get plugin type
 * @param plugin Plugin
 * @return Plugin type
 */
pith_plugin_type_t pith_plugin_get_type(const pith_plugin_t *plugin);

/**
 * @brief Get plugin name
 * @param plugin Plugin
 * @return Plugin name or NULL
 */
const char *pith_plugin_get_name(const pith_plugin_t *plugin);

/**
 * @brief Get plugin signature
 * @param plugin Plugin
 * @return Signature or NULL if not signed
 */
const char *pith_plugin_get_signature(const pith_plugin_t *plugin);

/**
 * @brief Load plugin hooks
 * @param plugin Plugin
 * @return 0 on success, error code on failure
 */
int pith_plugin_load_hooks(pith_plugin_t *plugin);

#ifdef __cplusplus
}
#endif

#endif /* PITH_PLUGIN_H */
