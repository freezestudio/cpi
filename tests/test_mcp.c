#include "pi/mcp/pi_mcp.h"
#include "pi/base/pi_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); return 1; } } while (0)

#ifndef MCP_PYTHON
#define MCP_PYTHON "python3"
#endif

int main(void) {
    char temp[] = "/tmp/pi-mcp-XXXXXX";
    if (mkdtemp(temp) == NULL) { perror("mkdtemp"); return 1; }
    char *path = pi_path_join(temp, "mcp.json");
    pi_json *config = pi_mcp_config_load(path);
    pi_json *args = pi_json_new_array();
    pi_json_array_push_cstr(args, MCP_SERVER_SCRIPT);
    pi_json *env = pi_json_new_object();
    CHECK(pi_mcp_config_add_stdio(config, "demo", MCP_PYTHON, args, env, NULL) == 0, "add server");
    pi_json_free(args);
    pi_json_free(env);
    CHECK(pi_mcp_config_save(path, config) == 0, "save config");
    pi_json_free(config);
    pi_json *reloaded = pi_mcp_config_load(path);
    pi_json *servers = pi_json_object_get(reloaded, "mcpServers");
    CHECK(servers != NULL && pi_json_has(servers, "demo"), "reloaded config");
    pi_mcp_config_remove(reloaded, "demo");
    pi_json_free(reloaded);
    free(path);
    args = pi_json_new_array();
    pi_json_array_push_cstr(args, MCP_SERVER_SCRIPT);
    pi_mcp_client_t *client = pi_mcp_client_new_stdio("demo", MCP_PYTHON, args, NULL, NULL);
    pi_json_free(args);
    char *error = NULL;
    CHECK(pi_mcp_client_initialize(client, &error) == 0, "initialize");
    pi_json *tools = NULL;
    CHECK(pi_mcp_client_list_tools(client, &tools, &error) == 0 && pi_json_array_count(tools) == 1, "list tools");
    const pi_json *tool = pi_json_array_get(tools, 0);
    CHECK(strcmp(pi_json_value_string(tool, "name", ""), "echo") == 0, "tool name");
    pi_json *call_args = pi_json_new_object();
    pi_json_object_set_cstr(call_args, "text", "hello");
    pi_json *result = NULL;
    CHECK(pi_mcp_client_call_tool(client, "echo", call_args, &result, &error) == 0, "call tool");
    pi_json *content = pi_json_object_get(result, "content");
    CHECK(content != NULL && pi_json_array_count(content) == 1 && strstr(pi_json_value_string(pi_json_array_get(content, 0), "text", ""), "ECHO:hello") != NULL, "tool result");
    pi_json_free(call_args);
    pi_json_free(result);
    pi_json *resources = NULL;
    CHECK(pi_mcp_client_list_resources(client, &resources, &error) == 0 && pi_json_array_count(resources) == 1, "list resources");
    pi_json_free(resources);
    pi_json *templates = NULL;
    CHECK(pi_mcp_client_list_resource_templates(client, &templates, &error) == 0 && pi_json_array_count(templates) == 1, "list resource templates");
    pi_json_free(templates);
    pi_json *resource_result = NULL;
    CHECK(pi_mcp_client_read_resource(client, "file:///demo.txt", &resource_result, &error) == 0, "read resource");
    char *resource_dump = pi_json_dump(resource_result, -1, NULL);
    CHECK(resource_dump != NULL && strstr(resource_dump, "RESOURCE:file:///demo.txt") != NULL, "resource content");
    free(resource_dump);
    pi_json_free(resource_result);
    pi_json_free(tools);
    pi_mcp_client_free(client);
    free(error);
    char *full = pi_mcp_tool_full_name("demo", "echo");
    CHECK(strcmp(full, "mcp__demo__echo") == 0, "tool full name");
    free(full);
    char *schema_error = NULL;
    const char *ok_schema_text = "{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\"}}}";
    pi_json *ok_schema = pi_json_parse(ok_schema_text, strlen(ok_schema_text), &schema_error);
    free(schema_error);
    CHECK(pi_mcp_input_schema_declarable(ok_schema), "declarable schema");
    pi_json_free(ok_schema);
    schema_error = NULL;
    const char *bad_schema_text = "{\"type\":\"object\",\"properties\":{\"$vectorSearch\":{\"type\":\"string\"}}}";
    pi_json *bad_schema = pi_json_parse(bad_schema_text, strlen(bad_schema_text), &schema_error);
    free(schema_error);
    CHECK(!pi_mcp_input_schema_declarable(bad_schema), "non-declarable property");
    pi_json_free(bad_schema);
    pi_json *empty_schema = pi_json_new_object();
    pi_json *normalized = pi_mcp_normalize_input_schema(empty_schema);
    CHECK(strcmp(pi_json_value_string(normalized, "type", ""), "object") == 0 && pi_json_has(normalized, "properties"), "normalized schema");
    pi_json_free(normalized);
    pi_json_free(empty_schema);
    pi_remove_tree(temp);
    printf("mcp tests passed\n");
    return 0;
}
