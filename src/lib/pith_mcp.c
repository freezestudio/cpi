/**
 * @file pith_mcp.c
 * @brief Model Context Protocol implementation
 */

#include "pith/pith_mcp.h"
#include "pith/pith_error.h"
#include "pith/pith_util.h"
#include "pith/pith_platform.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* ============================================================================
 * MCP Server
 * ============================================================================ */

pith_mcp_server_t *pith_mcp_server_create(void) {
    pith_mcp_server_t *server = NULL;
    
    server = (pith_mcp_server_t *)malloc(sizeof(pith_mcp_server_t));
    if (server == NULL) {
        return NULL;
    }
    
    server->transport = NULL;
    server->tools = NULL;
    server->tool_count = 0;
    server->resources = NULL;
    server->resource_count = 0;
    server->prompts = NULL;
    server->prompt_count = 0;
    server->is_started = false;
    
    return server;
}

void pith_mcp_server_free(pith_mcp_server_t *server) {
    if (server == NULL) {
        return;
    }
    
    if (server->transport != NULL) {
        pith_mcp_free_transport(server->transport);
        server->transport = NULL;
    }
    
    for (size_t i = 0; i < server->tool_count; i++) {
        free(server->tools[i].name);
        free(server->tools[i].description);
        free(server->tools[i].parameters);
    }
    free(server->tools);
    
    for (size_t i = 0; i < server->resource_count; i++) {
        free(server->resources[i].uri);
        free(server->resources[i].name);
        free(server->resources[i].description);
    }
    free(server->resources);
    
    for (size_t i = 0; i < server->prompt_count; i++) {
        free(server->prompts[i].name);
        free(server->prompts[i].description);
    }
    free(server->prompts);
    
    free(server);
}

int pith_mcp_server_add_tool(pith_mcp_server_t *server,
                              const char *name,
                              const char *description,
                              const char *parameters) {
    if (server == NULL || name == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    
    /* Check for duplicate */
    for (size_t i = 0; i < server->tool_count; i++) {
        if (strcmp(server->tools[i].name, name) == 0) {
            return PITH_ERR_INTERNAL_ERROR;
        }
    }
    
    /* Expand tool array */
    size_t new_count = server->tool_count + 1;
    pith_mcp_tool_t *new_tools = (pith_mcp_tool_t *)realloc(server->tools,
                                                            new_count * sizeof(pith_mcp_tool_t));
    if (new_tools == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    server->tools = new_tools;
    
    /* Add new tool */
    server->tools[server->tool_count].name = pith_util_strdup(name);
    server->tools[server->tool_count].description = pith_util_strdup(description);
    server->tools[server->tool_count].parameters = pith_util_strdup(parameters);
    server->tools[server->tool_count].callback = NULL;
    
    server->tool_count = new_count;
    
    return PITH_OK;
}

int pith_mcp_server_add_resource(pith_mcp_server_t *server,
                                  const char *uri,
                                  const char *name,
                                  const char *description) {
    if (server == NULL || uri == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    
    /* Expand resource array */
    size_t new_count = server->resource_count + 1;
    pith_mcp_resource_t *new_resources = (pith_mcp_resource_t *)realloc(server->resources,
                                                                          new_count * sizeof(pith_mcp_resource_t));
    if (new_resources == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    server->resources = new_resources;
    
    /* Add new resource */
    server->resources[server->resource_count].uri = pith_util_strdup(uri);
    server->resources[server->resource_count].name = pith_util_strdup(name);
    server->resources[server->resource_count].description = pith_util_strdup(description);
    
    server->resource_count = new_count;
    
    return PITH_OK;
}

int pith_mcp_server_add_prompt(pith_mcp_server_t *server,
                                const char *name,
                                const char *description) {
    if (server == NULL || name == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    
    /* Expand prompt array */
    size_t new_count = server->prompt_count + 1;
    pith_mcp_prompt_t *new_prompts = (pith_mcp_prompt_t *)realloc(server->prompts,
                                                                   new_count * sizeof(pith_mcp_prompt_t));
    if (new_prompts == NULL) {
        return PITH_ERR_NO_MEMORY;
    }
    server->prompts = new_prompts;
    
    /* Add new prompt */
    server->prompts[server->prompt_count].name = pith_util_strdup(name);
    server->prompts[server->prompt_count].description = pith_util_strdup(description);
    
    server->prompt_count = new_count;
    
    return PITH_OK;
}

pith_tool_result_t *pith_mcp_server_call_tool(pith_mcp_server_t *server,
                                               const char *name,
                                               const char *arguments) {
    if (server == NULL || name == NULL) {
        return NULL;
    }
    
    /* Find tool */
    for (size_t i = 0; i < server->tool_count; i++) {
        if (strcmp(server->tools[i].name, name) == 0) {
            if (server->tools[i].callback != NULL) {
                pith_tool_context_t ctx = {NULL};
                pith_tool_result_t *result = server->tools[i].callback(&ctx, arguments);
    if (result == NULL) return NULL;
    return result;
            }
            break;
        }
    }
    
    /* Tool not found */
    pith_tool_result_t *result = pith_tool_result_create(
        PITH_TOOL_RESULT_ERROR,
        NULL,
        "Tool not found",
        0);
    return result;
}

pith_tool_result_t *pith_mcp_server_read_resource(pith_mcp_server_t *server,
                                                   const char *uri) {
    if (server == NULL || uri == NULL) {
        return NULL;
    }
    
    /* Find resource */
    for (size_t i = 0; i < server->resource_count; i++) {
        if (strcmp(server->resources[i].uri, uri) == 0) {
            /* In a full implementation, this would read the resource */
            return pith_tool_result_create(
                PITH_TOOL_RESULT_SUCCESS,
                "Resource content",
                NULL,
                0);
        }
    }
    
    /* Resource not found */
    pith_tool_result_t *result = pith_tool_result_create(
        PITH_TOOL_RESULT_ERROR,
        NULL,
        "Resource not found",
        0);
    return result;
}

int pith_mcp_server_list_tools(pith_mcp_server_t *server,
                                char *names, size_t names_size,
                                size_t *count) {
    if (server == NULL || count == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    
    *count = server->tool_count;
    
    if (names != NULL && server->tool_count > 0 && names_size > 0) {
        for (size_t i = 0; i < server->tool_count && i < names_size / 64; i++) {
            strncpy(names + (i * 64), server->tools[i].name, 63);
            names[(i * 64) + 63] = '\0';
        }
    }
    
    return PITH_OK;
}

int pith_mcp_server_list_resources(pith_mcp_server_t *server,
                                    char *uris, size_t uris_size,
                                    size_t *count) {
    if (server == NULL || count == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    
    *count = server->resource_count;
    
    if (uris != NULL && server->resource_count > 0 && uris_size > 0) {
        for (size_t i = 0; i < server->resource_count && i < uris_size / 64; i++) {
            strncpy(uris + (i * 64), server->resources[i].uri, 63);
            uris[(i * 64) + 63] = '\0';
        }
    }
    
    return PITH_OK;
}

int pith_mcp_server_list_prompts(pith_mcp_server_t *server,
                                  char *names, size_t names_size,
                                  size_t *count) {
    if (server == NULL || count == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    
    *count = server->prompt_count;
    
    if (names != NULL && server->prompt_count > 0 && names_size > 0) {
        for (size_t i = 0; i < server->prompt_count && i < names_size / 64; i++) {
            strncpy(names + (i * 64), server->prompts[i].name, 63);
            names[(i * 64) + 63] = '\0';
        }
    }
    
    return PITH_OK;
}

int pith_mcp_server_start(pith_mcp_server_t *server) {
    if (server == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    
    if (server->transport != NULL) {
        /* In a full implementation, this would start the transport */
        server->is_started = true;
        return PITH_OK;
    }
    
    return PITH_ERR_INTERNAL_ERROR;
}

int pith_mcp_server_stop(pith_mcp_server_t *server) {
    if (server == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    
    server->is_started = false;
    return PITH_OK;
}

/* ============================================================================
 * MCP Transport
 * ============================================================================ */

void *pith_mcp_create_stdio_transport(void) {
    return (void *)malloc(sizeof(char)); /* Placeholder */
}

void *pith_mcp_create_http_transport(const char *url,
                                      const char *auth_token) {
    (void)url;
    (void)auth_token;
    return (void *)malloc(sizeof(char)); /* Placeholder */
}

void pith_mcp_free_transport(void *transport) {
    free(transport);
}
