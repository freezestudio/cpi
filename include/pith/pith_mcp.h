/**
 * @file pith_mcp.h
 * @brief Model Context Protocol (MCP) header
 */

#ifndef PITH_MCP_H
#define PITH_MCP_H

#include "pith/pith.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * MCP Tool
 * ============================================================================ */

/**
 * @brief MCP Tool structure
 */
typedef struct pith_mcp_tool {
    char *name;
    char *description;
    char *parameters;
    pith_tool_callback_t callback;
} pith_mcp_tool_t;

/* ============================================================================
 * MCP Resource
 * ============================================================================ */

/**
 * @brief MCP Resource structure
 */
typedef struct pith_mcp_resource {
    char *uri;
    char *name;
    char *description;
} pith_mcp_resource_t;

/* ============================================================================
 * MCP Prompt
 * ============================================================================ */

/**
 * @brief MCP Prompt structure
 */
typedef struct pith_mcp_prompt {
    char *name;
    char *description;
} pith_mcp_prompt_t;

/* ============================================================================
 * MCP Server
 * ============================================================================ */

/**
 * @brief MCP Server structure
 */
typedef struct pith_mcp_server {
    void *transport;
    pith_mcp_tool_t *tools;
    size_t tool_count;
    pith_mcp_resource_t *resources;
    size_t resource_count;
    pith_mcp_prompt_t *prompts;
    size_t prompt_count;
    bool is_started;
} pith_mcp_server_t;

/* ============================================================================
 * MCP Functions
 * ============================================================================ */

/**
 * @brief Create MCP server
 * @return New server or NULL on error
 */
pith_mcp_server_t *pith_mcp_server_create(void);

/**
 * @brief Free MCP server
 * @param server Server to free
 */
void pith_mcp_server_free(pith_mcp_server_t *server);

/**
 * @brief Add tool to MCP server
 * @param server Server
 * @param name Tool name
 * @param description Tool description
 * @param parameters Tool parameters schema
 * @return 0 on success, error code on failure
 */
int pith_mcp_server_add_tool(pith_mcp_server_t *server,
                              const char *name,
                              const char *description,
                              const char *parameters);

/**
 * @brief Add resource to MCP server
 * @param server Server
 * @param uri Resource URI
 * @param name Resource name
 * @param description Resource description
 * @return 0 on success, error code on failure
 */
int pith_mcp_server_add_resource(pith_mcp_server_t *server,
                                  const char *uri,
                                  const char *name,
                                  const char *description);

/**
 * @brief Add prompt to MCP server
 * @param server Server
 * @param name Prompt name
 * @param description Prompt description
 * @return 0 on success, error code on failure
 */
int pith_mcp_server_add_prompt(pith_mcp_server_t *server,
                                const char *name,
                                const char *description);

/**
 * @brief Call MCP tool
 * @param server Server
 * @param name Tool name
 * @param arguments Tool arguments
 * @return Tool result or NULL on error
 */
pith_tool_result_t *pith_mcp_server_call_tool(
    pith_mcp_server_t *server,
    const char *name,
    const char *arguments);

/**
 * @brief Call MCP resource
 * @param server Server
 * @param uri Resource URI
 * @return Tool result or NULL on error
 */
pith_tool_result_t *pith_mcp_server_read_resource(
    pith_mcp_server_t *server,
    const char *uri);

/**
 * @brief List MCP tools
 * @param server Server
 * @param names Output buffer for tool names
 * @param names_size Output buffer size
 * @param count Output for number of tools
 * @return 0 on success, error code on failure
 */
int pith_mcp_server_list_tools(pith_mcp_server_t *server,
                                char *names, size_t names_size,
                                size_t *count);

/**
 * @brief List MCP resources
 * @param server Server
 * @param uris Output buffer for URIs
 * @param uris_size Output buffer size
 * @param count Output for number of resources
 * @return 0 on success, error code on failure
 */
int pith_mcp_server_list_resources(pith_mcp_server_t *server,
                                    char *uris, size_t uris_size,
                                    size_t *count);

/**
 * @brief List MCP prompts
 * @param server Server
 * @param names Output buffer for prompt names
 * @param names_size Output buffer size
 * @param count Output for number of prompts
 * @return 0 on success, error code on failure
 */
int pith_mcp_server_list_prompts(pith_mcp_server_t *server,
                                  char *names, size_t names_size,
                                  size_t *count);

/**
 * @brief Start MCP server (transport-specific)
 * @param server Server
 * @return 0 on success, error code on failure
 */
int pith_mcp_server_start(pith_mcp_server_t *server);

/**
 * @brief Stop MCP server
 * @param server Server
 * @return 0 on success, error code on failure
 */
int pith_mcp_server_stop(pith_mcp_server_t *server);

/* ============================================================================
 * MCP Transport
 * ============================================================================ */

/**
 * @brief Create stdio transport
 * @return Transport or NULL on error
 */
void *pith_mcp_create_stdio_transport(void);

/**
 * @brief Create HTTP transport
 * @param url Server URL
 * @param auth_token Authorization token
 * @return Transport or NULL on error
 */
void *pith_mcp_create_http_transport(const char *url,
                                      const char *auth_token);

/**
 * @brief Free transport
 * @param transport Transport to free
 */
void pith_mcp_free_transport(void *transport);

#ifdef __cplusplus
}
#endif

#endif /* PITH_MCP_H */
