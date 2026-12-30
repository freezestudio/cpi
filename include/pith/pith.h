/**
 * @file pith.h
 * @brief Pith - Agent framework core header
 *
 * This is the single canonical public header. Types whose storage is
 * private to an implementation file (sessions, agents, configs, plugins)
 * are only forward-declared here.
 */

#ifndef PITH_H
#define PITH_H

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Includes
 * ============================================================================ */

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

#include "pith/pith_platform.h"
#include "pith/pith_provider.h"
#include "pith/fuzzy.h"

/* ============================================================================
 * Constants
 * ============================================================================ */

#define PITH_VERSION_MAJOR 1
#define PITH_VERSION_MINOR 0
#define PITH_VERSION_PATCH 0

#define PITH_MAX_SESSIONS 1024
#define PITH_MAX_AGENT_TURNS 1024
#define PITH_MAX_TURN_CONTENT 65536
#define PITH_MAX_PROMPT 4096
#define PITH_MAX_HISTORY_SIZE 1000

/* ============================================================================
 * Error Codes
 * ============================================================================ */

typedef enum {
    PITH_OK = 0,
    PITH_ERR_INVALID_ARGS = 1,
    PITH_ERR_NO_MEMORY = 2,
    PITH_ERR_FILE_NOT_FOUND = 3,
    PITH_ERR_FILE_NOT_READABLE = 4,
    PITH_ERR_FILE_NOT_WRITABLE = 5,
    PITH_ERR_FILE_EXISTS = 6,
    PITH_ERR_INVALID_SESSION = 7,
    PITH_ERR_SESSION_NOT_FOUND = 8,
    PITH_ERR_AGENT_NOT_FOUND = 9,
    PITH_ERR_TOOL_NOT_FOUND = 10,
    PITH_ERR_TOOL_PERMISSION_DENIED = 11,
    PITH_ERR_TOOL_TIMEOUT = 12,
    PITH_ERR_NETWORK_ERROR = 13,
    PITH_ERR_HTTP_ERROR = 14,
    PITH_ERR_TLS_ERROR = 15,
    PITH_ERR_MALFORMED_RESPONSE = 16,
    PITH_ERR_JSON_PARSE_ERROR = 17,
    PITH_ERR_CONFIG_ERROR = 18,
    PITH_ERR_PLUGIN_ERROR = 19,
    PITH_ERR_MCP_ERROR = 20,
    PITH_ERR_INTERNAL_ERROR = 21
} pith_error_code_t;

/**
 * @brief Error object
 */
typedef struct pith_error {
    pith_error_code_t code;
    const char *message;
    const char *file;
    int line;
} pith_error_t;

/* ============================================================================
 * Logging
 * ============================================================================ */

typedef enum {
    PITH_LOG_DEBUG = 0,
    PITH_LOG_INFO = 1,
    PITH_LOG_WARNING = 2,
    PITH_LOG_ERROR = 3,
    PITH_LOG_FATAL = 4
} pith_log_level_t;

/* ============================================================================
 * Tool Types
 * ============================================================================ */

/**
 * @brief Tool type
 */
typedef enum {
    PITH_TOOL_READ,
    PITH_TOOL_WRITE,
    PITH_TOOL_EDIT,
    PITH_TOOL_BASH,
    PITH_TOOL_GREP,
    PITH_TOOL_FIND,
    PITH_TOOL_LS
} pith_tool_type_t;

/**
 * @brief Tool execution result status
 */
typedef enum {
    PITH_TOOL_RESULT_SUCCESS,
    PITH_TOOL_RESULT_ERROR,
    PITH_TOOL_RESULT_TIMEOUT
} pith_tool_result_status_t;

/**
 * @brief Tool execution result
 */
typedef struct {
    pith_tool_result_status_t status;
    char *output;
    char *error;
    uint64_t duration_ms;
} pith_tool_result_t;

/**
 * @brief Tool context passed to callbacks
 */
typedef struct {
    void *user_data;
} pith_tool_context_t;

/**
 * @brief Tool callback type
 */
typedef pith_tool_result_t *(*pith_tool_callback_t)(pith_tool_context_t *ctx,
                                                    const char *args);

/**
 * @brief Tool information
 */
typedef struct {
    pith_tool_type_t type;
    const char *name;
    const char *description;
    const char *parameters;
    pith_tool_callback_t callback;
    bool is_builtin;
} pith_tool_info_t;

/**
 * @brief Opaque tool handle
 */
typedef struct pith_tool pith_tool_t;

/* ============================================================================
 * Session Types
 * ============================================================================ */

/**
 * @brief Session type
 */
typedef enum {
    PITH_SESSION_TYPE_CONVERSATION,
    PITH_SESSION_TYPE_CHAT,
    PITH_SESSION_TYPE_EDIT,
    PITH_SESSION_TYPE_CODE
} pith_session_type_t;

/**
 * @brief Session (storage private to pith_session.c)
 */
typedef struct pith_session pith_session_t;

/**
 * @brief Session metadata snapshot
 */
typedef struct pith_session_info {
    char *id;
    char *title;
    char *content;
    pith_session_type_t type;
    bool is_private;
    uint64_t created_at;
    uint64_t updated_at;
    size_t token_count;
} pith_session_info_t;

/* ============================================================================
 * Agent Types
 * ============================================================================ */

/**
 * @brief Agent state
 */
typedef enum {
    PITH_AGENT_STATE_IDLE,
    PITH_AGENT_STATE_RUNNING,
    PITH_AGENT_STATE_PAUSED,
    PITH_AGENT_STATE_COMPLETED,
    PITH_AGENT_STATE_ERROR
} pith_agent_state_t;

/**
 * @brief Agent (storage private to pith_agent.c)
 */
typedef struct pith_agent pith_agent_t;

/* ============================================================================
 * Config / Plugin Types (storage private)
 * ============================================================================ */

typedef enum {
    PITH_PLUGIN_TYPE_NATIVE,
    PITH_PLUGIN_TYPE_JSON,
    PITH_PLUGIN_TYPE_SCRIPT
} pith_plugin_type_t;

typedef struct pith_plugin pith_plugin_t;

/* ============================================================================
 * Version
 * ============================================================================ */

const char *pith_version_string(void);
void pith_version(int *major, int *minor, int *patch);

/* ============================================================================
 * Error Handling
 * ============================================================================ */

const char *pith_error_message(pith_error_code_t code);
pith_error_t *pith_error_create(pith_error_code_t code);
void pith_error_free(pith_error_t *error);

/* ============================================================================
 * String / Text Utilities
 * ============================================================================ */

size_t pith_utf8_width(const char *str, size_t len);
size_t pith_token_count(const char *str, size_t len);
size_t pith_json_escape(const char *input, char *output, size_t output_size);
size_t pith_json_unescape(const char *input, char *output, size_t output_size);

/* ============================================================================
 * Logging API
 * ============================================================================ */

void pith_log_set_level(pith_log_level_t level);
pith_log_level_t pith_log_get_level(void);
void pith_log(pith_log_level_t level, const char *format, ...);
void pith_log_with_context(pith_log_level_t level,
                           const char *context,
                           const char *format, ...);

/* ============================================================================
 * Time / Format Utilities
 * ============================================================================ */

uint64_t pith_get_timestamp_ms(void);
void pith_sleep_ms(uint64_t ms);
size_t pith_format_bytes(uint64_t bytes, char *buffer, size_t buffer_size);

/* ============================================================================
 * Path / File Utilities
 * ============================================================================ */

int pith_get_home_dir(char *buffer, size_t buffer_size);
int pith_get_data_dir(char *buffer, size_t buffer_size);
int pith_get_cwd(char *buffer, size_t buffer_size);
bool pith_path_is_absolute(const char *path);
int pith_path_make_absolute(const char *path, char *output, size_t output_size);

int pith_file_read(const char *path, char *contents, size_t contents_size,
                   size_t *out_size);
int pith_file_write(const char *path, const char *contents);
bool pith_file_exists(const char *path);
bool pith_file_readable(const char *path);
bool pith_file_writable(const char *path);
int pith_file_remove(const char *path);

bool pith_dir_exists(const char *path);
int pith_dir_create(const char *path);
int pith_dir_remove(const char *path);
int pith_dir_list(const char *path, char *entries, size_t entries_size,
                  size_t *count);

/* ============================================================================
 * Session API
 * ============================================================================ */

pith_session_t *pith_session_new(const char *id, const char *title);
void pith_session_free(pith_session_t *session);
const char *pith_session_get_id(const pith_session_t *session);
const char *pith_session_get_title(const pith_session_t *session);
pith_session_info_t *pith_session_get_info(const pith_session_t *session);
int pith_session_append(pith_session_t *session, const char *content);
int pith_session_append_message(pith_session_t *session, const char *role,
                                const char *content);
/* Persist an assistant message with text and/or pi-style toolCall blocks. */
int pith_session_append_assistant_message(
    pith_session_t *session, const char *text,
    const pith_provider_tool_call_t *tool_calls, size_t tool_call_count);
/* Persist a toolResult message linked to its assistant toolCallId. */
int pith_session_append_tool_result(pith_session_t *session,
                                    const char *tool_call_id,
                                    const char *tool_name,
                                    const char *content, bool is_error);
/* Full model-context view (user, assistant, toolResult) as pi JSON objects. */
size_t pith_session_context_message_count(const pith_session_t *session);
int pith_session_get_context_message(const pith_session_t *session,
                                     size_t index, pi_json **message);
size_t pith_session_message_count(const pith_session_t *session);
int pith_session_get_message(const pith_session_t *session, size_t index,
                             char **role, char **content);
int pith_session_set_title(pith_session_t *session, const char *title);
int pith_session_set_cwd(pith_session_t *session, const char *cwd);
const char *pith_session_get_cwd(const pith_session_t *session);
int pith_session_set_path(pith_session_t *session, const char *path);
const char *pith_session_get_path(const pith_session_t *session);
int pith_session_save(const pith_session_t *session, const char *path);
pith_session_t *pith_session_load(const char *path);
pith_session_t *pith_session_fork(const pith_session_t *session,
                                  const char *id, const char *title);

/* ============================================================================
 * Agent API
 * ============================================================================ */

pith_agent_t *pith_agent_new(pith_session_t *session);
void pith_agent_free(pith_agent_t *agent);
pith_agent_state_t pith_agent_get_state(const pith_agent_t *agent);
int pith_agent_run(pith_agent_t *agent, const char *prompt);
/** Restore user/assistant turns from the session's active branch. */
int pith_agent_restore(pith_agent_t *agent);
int pith_agent_run_file(pith_agent_t *agent, const char *filepath);
int pith_agent_abort(pith_agent_t *agent);
int pith_agent_get_response(const pith_agent_t *agent,
                            char *output, size_t output_size,
                            size_t *token_count);
void pith_agent_set_system_prompt(pith_agent_t *agent, const char *prompt);
void pith_agent_append_system_prompt(pith_agent_t *agent, const char *prompt);
void pith_agent_set_context_window(pith_agent_t *agent, size_t window_size);

/* Attach a provider for real chat completions. The agent keeps its own copy;
 * the caller may free the passed provider immediately. Without a provider,
 * pith_agent_run keeps the legacy placeholder response. */
int pith_agent_set_provider(pith_agent_t *agent,
                            const pith_provider_t *provider);

/* Enable/disable a built-in tool for the provider tool-call loop. All seven
 * built-in tools are enabled by default; the CLI applies its selection mask. */
void pith_agent_set_tool_enabled(pith_agent_t *agent,
                                 pith_tool_type_t tool, bool enabled);
void pith_agent_set_all_tools_enabled(pith_agent_t *agent, bool enabled);

/* ============================================================================
 * Tool API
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

const pith_tool_info_t *pith_tool_get_builtin_tools(void);
pith_tool_t *pith_tool_create(const pith_tool_info_t *info);
void pith_tool_free(pith_tool_t *tool);
pith_tool_result_t *pith_tool_execute(pith_tool_t *tool, const char *args);
pith_tool_result_t *pith_tool_execute_by_name(const char *name,
                                               const char *args);

/* ============================================================================
 * Config API
 * ============================================================================ */

#include "pith_config.h"

/* ============================================================================
 * Initialization
 * ============================================================================ */

int pith_init(void);
int pith_shutdown(void);
bool pith_is_initialized(void);

#ifdef __cplusplus
}
#endif

#endif /* PITH_H */
