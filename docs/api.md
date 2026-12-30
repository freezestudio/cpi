# Pith-C API Reference

This document describes the C API for pith-C.

## Quick Start

```c
#include "pith/pith.h"

int main(void) {
    pith_init();
    
    /* Create session */
    pith_session_t *session = pith_session_new(NULL, "My Session");
    
    /* Create agent */
    pith_agent_t *agent = pith_agent_new(session);
    
    /* Run agent */
    pith_agent_run(agent, "Hello, pith!");
    
    /* Get response */
    char response[4096];
    pith_agent_get_response(agent, response, sizeof(response), NULL);
    
    /* Cleanup */
    pith_agent_free(agent);
    pith_session_free(session);
    pith_shutdown();
    
    return 0;
}
```

## Core Types

### Session

```c
typedef struct pith_session pith_session_t;

/* Create a new session */
pith_session_t *pith_session_new(const char *id, const char *title);

/* Free session */
void pith_session_free(pith_session_t *session);

/* Append a legacy user message (retained for API compatibility) */
int pith_session_append(pith_session_t *session, const char *content);

/* Append a typed user/assistant message and inspect the active branch */
int pith_session_append_message(pith_session_t *session, const char *role,
                                const char *content);
size_t pith_session_message_count(const pith_session_t *session);
int pith_session_get_message(const pith_session_t *session, size_t index,
                             char **role, char **content);

/* Tool-call persistence and full context (user/assistant/toolResult) */
int pith_session_append_assistant_message(
    pith_session_t *session, const char *text,
    const pith_provider_tool_call_t *tool_calls, size_t tool_call_count);
int pith_session_append_tool_result(pith_session_t *session,
                                    const char *tool_call_id,
                                    const char *tool_name,
                                    const char *content, bool is_error);
size_t pith_session_context_message_count(const pith_session_t *session);
int pith_session_get_context_message(const pith_session_t *session,
                                     size_t index, pi_json **message);

/* Session metadata and persistence */
const char *pith_session_get_id(const pith_session_t *session);
const char *pith_session_get_title(const pith_session_t *session);
const char *pith_session_get_cwd(const pith_session_t *session);
const char *pith_session_get_path(const pith_session_t *session);
int pith_session_set_title(pith_session_t *session, const char *title);
int pith_session_set_cwd(pith_session_t *session, const char *cwd);
int pith_session_set_path(pith_session_t *session, const char *path);

/* Save session to file */
int pith_session_save(const pith_session_t *session, const char *path);

/* Load session from file */
pith_session_t *pith_session_load(const char *path);

/* Fork session */
pith_session_t *pith_session_fork(const pith_session_t *session,
                                  const char *id, const char *title);
```

### Agent

```c
typedef struct pith_agent pith_agent_t;

/* Create a new agent */
pith_agent_t *pith_agent_new(pith_session_t *session);

/* Free agent */
void pith_agent_free(pith_agent_t *agent);

/* Run agent with a prompt */
int pith_agent_run(pith_agent_t *agent, const char *prompt);

/* Run agent with a file */
int pith_agent_run_file(pith_agent_t *agent, const char *filepath);

/* Abort agent execution */
int pith_agent_abort(pith_agent_t *agent);

/* Get agent response */
int pith_agent_get_response(const pith_agent_t *agent,
                             char *output, size_t output_size,
                             size_t *token_count);

/* Attach a provider (the agent keeps its own copy; NULL clears it) */
int pith_agent_set_provider(pith_agent_t *agent,
                            const pith_provider_t *provider);

/* Set/append the system prompt sent with provider requests */
void pith_agent_set_system_prompt(pith_agent_t *agent, const char *prompt);
void pith_agent_append_system_prompt(pith_agent_t *agent, const char *prompt);

/* Restore messages (including tool calls/results) from the active branch */
int pith_agent_restore(pith_agent_t *agent);

/* Restrict the built-in tools advertised/executed by the provider loop.
 * All seven built-in tools are enabled by default. */
void pith_agent_set_tool_enabled(pith_agent_t *agent,
                                 pith_tool_type_t tool, bool enabled);
void pith_agent_set_all_tools_enabled(pith_agent_t *agent, bool enabled);
```

### Provider

```c
typedef struct pith_provider pith_provider_t;

typedef enum {
    PITH_PROVIDER_KIND_OPENAI,
    PITH_PROVIDER_KIND_ANTHROPIC,
    PITH_PROVIDER_KIND_OPENAI_COMPAT
} pith_provider_kind_t;

/* name: "openai", "anthropic", or a compatible endpoint name.
 * api_key/base_url may be NULL to use environment defaults. */
pith_provider_t *pith_provider_create(const char *name, const char *model,
                                      const char *api_key, const char *base_url);
pith_provider_t *pith_provider_copy(const pith_provider_t *provider);
void pith_provider_free(pith_provider_t *provider);

/* Build a request body from an array of {role, content} messages. */
char *pith_provider_build_request(const pith_provider_t *provider,
                                  const pi_json *messages);

/* Parse a response body into malloc'd content plus token usage. */
int pith_provider_parse_response(const pith_provider_t *provider,
                                 const char *body, size_t body_len,
                                 char **content, size_t *content_len,
                                 size_t *prompt_tokens,
                                 size_t *completion_tokens,
                                 char *error, size_t error_size);

/* POST via the curl command line tool; response is malloc'd. */
int pith_provider_post(const pith_provider_t *provider, const char *body,
                       char **response, size_t *response_len,
                       char *error, size_t error_size);

/* Build + POST + parse in one call. */
int pith_provider_chat(const pith_provider_t *provider,
                       const pi_json *messages,
                       char **content, size_t *content_len,
                       size_t *prompt_tokens, size_t *completion_tokens,
                       char *error, size_t error_size);

/* Tool-aware provider API */
typedef struct {
    char *id;
    char *name;
    char *arguments;   /* JSON object encoded as text */
} pith_provider_tool_call_t;

typedef struct {
    const char *name;
    const char *description;
    const char *parameters; /* JSON Schema encoded as text */
} pith_provider_tool_t;

typedef struct {
    char *content;
    size_t content_len;
    pith_provider_tool_call_t *tool_calls;
    size_t tool_call_count;
    size_t prompt_tokens;
    size_t completion_tokens;
} pith_provider_response_t;

void pith_provider_response_init(pith_provider_response_t *response);
void pith_provider_response_free(pith_provider_response_t *response);
char *pith_provider_build_request_with_tools(
    const pith_provider_t *provider, const pi_json *messages,
    const pith_provider_tool_t *tools, size_t tool_count);
int pith_provider_parse_response_full(const pith_provider_t *provider,
                                      const char *body, size_t body_len,
                                      pith_provider_response_t *response,
                                      char *error, size_t error_size);
int pith_provider_chat_full(const pith_provider_t *provider,
                            const pi_json *messages,
                            const pith_provider_tool_t *tools,
                            size_t tool_count,
                            pith_provider_response_t *response,
                            char *error, size_t error_size);
```

The tool-aware API accepts pi-style messages: simple string content, assistant
`toolCall` blocks, and `toolResult` messages (`toolCallId`, `toolName`,
`isError`). It converts them to OpenAI functions/tool calls or Anthropic
tools/`tool_use`/`tool_result` wire formats.

### Fuzzy matching

```c
typedef struct { bool matches; double score; } FuzzyMatch;
FuzzyMatch pith_fuzzy_match(const char *query, const char *text);
size_t pith_fuzzy_filter(const void *items, size_t item_count,
                         const char *query,
                         const char *(*get_text)(const void *item),
                         const void ***out_items);
```

`pith_fuzzy_filter` expects an array of element pointers and returns a malloc'd
array of matching element pointers that the caller frees.

API keys resolve from `OPENAI_API_KEY`, `ANTHROPIC_API_KEY`, or `PITH_API_KEY`;
`PITH_BASE_URL` can override the endpoint (also usable for local mocks).

### Tools

```c
/* Execute tool by type */
pith_tool_result_t *pith_tool_execute(pith_tool_type_t tool_type,
                                       const char *args);

/* Execute tool by name */
pith_tool_result_t *pith_tool_execute_by_name(const char *name,
                                               const char *args);

/* Create tool result */
pith_tool_result_t *pith_tool_result_create(
    pith_tool_result_t status,
    const char *output,
    const char *error,
    uint64_t duration_ms);

/* Free tool result */
void pith_tool_result_free(pith_tool_result_t *result);

/* Get tool result status */
pith_tool_result_t pith_tool_result_get_status(const pith_tool_result_t *result);

/* Get tool result output */
const char *pith_tool_result_get_output(const pith_tool_result_t *result);

/* Get tool result error */
const char *pith_tool_result_get_error(const pith_tool_result_t *result);
```

### MCP

```c
/* Create MCP server */
pith_mcp_server_t *pith_mcp_server_create(void);

/* Free MCP server */
void pith_mcp_server_free(pith_mcp_server_t *server);

/* Add tool to MCP server */
int pith_mcp_server_add_tool(pith_mcp_server_t *server,
                              const char *name,
                              const char *description,
                              const char *parameters);

/* Add resource to MCP server */
int pith_mcp_server_add_resource(pith_mcp_server_t *server,
                                  const char *uri,
                                  const char *name,
                                  const char *description);

/* Add prompt to MCP server */
int pith_mcp_server_add_prompt(pith_mcp_server_t *server,
                                const char *name,
                                const char *description);

/* Call MCP tool */
pith_tool_result_t *pith_mcp_server_call_tool(
    pith_mcp_server_t *server,
    const char *name,
    const char *arguments);

/* List MCP tools */
int pith_mcp_server_list_tools(pith_mcp_server_t *server,
                                char *names, size_t names_size,
                                size_t *count);

/* List MCP resources */
int pith_mcp_server_list_resources(pith_mcp_server_t *server,
                                    char *uris, size_t uris_size,
                                    size_t *count);
```

### Configuration

```c
/* Create new configuration */
pith_config_t *pith_config_new(void);

/* Free configuration */
void pith_config_free(pith_config_t *config);

/* Load configuration from file */
pith_config_t *pith_config_load(const char *path);

/* Save configuration to file */
int pith_config_save(const pith_config_t *config, const char *path);

/* Get configuration value */
int pith_config_get(const pith_config_t *config, const char *key,
                    char *value, size_t value_size);

/* Set configuration value */
int pith_config_set(pith_config_t *config, const char *key, const char *value);

/* Get boolean configuration value */
bool pith_config_get_bool(const pith_config_t *config, const char *key,
                          bool default_value);
```

## Utility Functions

```c
/* Get version string */
const char *pith_version_string(void);

/* Get current timestamp in milliseconds */
uint64_t pith_get_timestamp_ms(void);

/* Sleep for specified milliseconds */
void pith_sleep_ms(uint64_t ms);

/* Format bytes to human-readable string */
size_t pith_format_bytes(uint64_t bytes, char *buffer, size_t buffer_size);

/* Get home directory */
int pith_get_home_dir(char *buffer, size_t buffer_size);

/* Get data directory (e.g., ~/.pith) */
int pith_get_data_dir(char *buffer, size_t buffer_size);

/* Get current working directory */
int pith_get_cwd(char *buffer, size_t buffer_size);

/* Read file */
int pith_file_read(const char *path, char *contents, size_t contents_size,
                   size_t *out_size);

/* Write file */
int pith_file_write(const char *path, const char *contents);

/* Check if file exists */
bool pith_file_exists(const char *path);

/* Check if directory exists */
bool pith_dir_exists(const char *path);

/* Create directory */
int pith_dir_create(const char *path);

/* Remove file */
int pith_file_remove(const char *path);

/* List directory entries */
int pith_dir_list(const char *path, char *entries, size_t entries_size,
                  size_t *count);
```

## Error Handling

```c
/* Check if error code indicates success */
bool pith_error_is_ok(pith_error_code_t code);

/* Get error message */
const char *pith_error_message(pith_error_code_t code);

/* Create error */
pith_error_t *pith_error_create(pith_error_code_t code);

/* Free error */
void pith_error_free(pith_error_t *error);
```

## Logging

```c
/* Set log level */
void pith_log_set_level(pith_log_level_t level);

/* Get current log level */
pith_log_level_t pith_log_get_level(void);

/* Log message */
void pith_log(pith_log_level_t level, const char *format, ...);

/* Log with context */
void pith_log_with_context(pith_log_level_t level,
                           const char *context,
                           const char *format, ...);
```

## Initialization

```c
/* Initialize pith library */
int pith_init(void);

/* Shutdown pith library */
int pith_shutdown(void);

/* Check if library is initialized */
bool pith_is_initialized(void);
```
