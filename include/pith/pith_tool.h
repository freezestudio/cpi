/**
 * @file pith_tool.h
 * @brief Tool system header
 */

#ifndef PITH_TOOL_H
#define PITH_TOOL_H

#include "pith/pith.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Tool Result
 * ============================================================================ */

pith_tool_result_t *pith_tool_result_create(
    pith_tool_result_status_t status,
    const char *output,
    const char *error,
    uint64_t duration_ms);

void pith_tool_result_free(pith_tool_result_t *result);

pith_tool_result_status_t pith_tool_result_get_status(
    const pith_tool_result_t *result);

const char *pith_tool_result_get_output(const pith_tool_result_t *result);

const char *pith_tool_result_get_error(const pith_tool_result_t *result);

uint64_t pith_tool_result_get_duration(const pith_tool_result_t *result);

/* ============================================================================
 * Built-in Tools
 * ============================================================================ */

/**
 * @brief Get the array of built-in tools
 * @return Array of tool info (never NULL)
 */
const pith_tool_info_t *pith_tool_get_builtin_tools(void);

/* ============================================================================
 * Tool Execution
 * ============================================================================ */

pith_tool_t *pith_tool_create(const pith_tool_info_t *info);
void pith_tool_free(pith_tool_t *tool);
pith_tool_result_t *pith_tool_execute(pith_tool_t *tool, const char *args);
pith_tool_result_t *pith_tool_execute_by_name(const char *name,
                                               const char *args);

#ifdef __cplusplus
}
#endif

#endif /* PITH_TOOL_H */
