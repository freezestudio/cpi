#ifndef PI_MCP_H
#define PI_MCP_H

#include <stdbool.h>
#include <stddef.h>

#include "pi/base/json.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pi_mcp_client {
    char *name;
    bool http;
    char *url;
    char *session_id;
    pi_json *headers;
    char *command;
    pi_json *args;
    pi_json *env;
    char *cwd;
    int stdin_fd;
    int stdout_fd;
    int stderr_fd;
    long long pid;
    long long next_id;
    pi_json *server_info;
    pi_json *capabilities;
    char *read_buffer;
    size_t read_len;
    size_t read_cap;
    bool initialized;
    bool closed;
} pi_mcp_client_t;

pi_mcp_client_t *pi_mcp_client_new_stdio(const char *name, const char *command,
                                         const pi_json *args, const pi_json *env,
                                         const char *cwd);
pi_mcp_client_t *pi_mcp_client_new_http(const char *name, const char *url,
                                        const pi_json *headers);
void pi_mcp_client_free(pi_mcp_client_t *client);
int pi_mcp_client_initialize(pi_mcp_client_t *client, char **error);
int pi_mcp_client_list_tools(pi_mcp_client_t *client, pi_json **tools, char **error);
int pi_mcp_client_call_tool(pi_mcp_client_t *client, const char *name, const pi_json *args,
                            pi_json **result, char **error);
int pi_mcp_client_list_resources(pi_mcp_client_t *client, pi_json **resources, char **error);
int pi_mcp_client_read_resource(pi_mcp_client_t *client, const char *uri,
                                pi_json **result, char **error);
int pi_mcp_client_list_prompts(pi_mcp_client_t *client, pi_json **prompts, char **error);
int pi_mcp_client_get_prompt(pi_mcp_client_t *client, const char *name, const pi_json *args,
                             pi_json **result, char **error);
int pi_mcp_client_list_resource_templates(pi_mcp_client_t *client, pi_json **templates, char **error);

pi_json *pi_mcp_config_load(const char *path);
int pi_mcp_config_save(const char *path, const pi_json *config);
int pi_mcp_config_add_stdio(pi_json *config, const char *name, const char *command,
                            const pi_json *args, const pi_json *env, const char *cwd);
int pi_mcp_config_add_http(pi_json *config, const char *name, const char *url,
                           const pi_json *headers);
int pi_mcp_config_remove(pi_json *config, const char *name);
char *pi_mcp_tool_full_name(const char *server, const char *tool);
bool pi_mcp_input_schema_declarable(const pi_json *schema);
pi_json *pi_mcp_normalize_input_schema(const pi_json *schema);

#ifdef __cplusplus
}
#endif

#endif
