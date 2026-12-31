#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pi/mcp/pi_mcp.h"
#include "pi/base/pi_http.h"
#include "pi/base/pi_process.h"
#include "pi/base/pi_util.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static char *error_dup(const char *message) {
    return pi_strdup(message != NULL ? message : "MCP error");
}

pi_mcp_client_t *pi_mcp_client_new_stdio(const char *name, const char *command,
                                         const pi_json *args, const pi_json *env,
                                         const char *cwd) {
    if (name == NULL || command == NULL) return NULL;
    pi_mcp_client_t *client = pi_malloc(sizeof(*client));
    memset(client, 0, sizeof(*client));
    client->name = pi_strdup(name);
    client->command = pi_strdup(command);
    client->args = args != NULL ? pi_json_copy(args) : pi_json_new_array();
    client->env = env != NULL ? pi_json_copy(env) : pi_json_new_object();
    client->cwd = cwd != NULL ? pi_strdup(cwd) : NULL;
    client->stdin_fd = -1;
    client->stdout_fd = -1;
    client->stderr_fd = -1;
    client->next_id = 1;
    return client;
}

pi_mcp_client_t *pi_mcp_client_new_http(const char *name, const char *url,
                                        const pi_json *headers) {
    if (name == NULL || url == NULL) return NULL;
    pi_mcp_client_t *client = pi_malloc(sizeof(*client));
    memset(client, 0, sizeof(*client));
    client->name = pi_strdup(name);
    client->http = true;
    client->url = pi_strdup(url);
    client->headers = headers != NULL ? pi_json_copy(headers) : pi_json_new_object();
    client->stdin_fd = -1;
    client->stdout_fd = -1;
    client->stderr_fd = -1;
    client->next_id = 1;
    return client;
}

void pi_mcp_client_free(pi_mcp_client_t *client) {
    if (client == NULL) return;
    if (client->pid > 0) {
        if (client->stdin_fd >= 0) close(client->stdin_fd);
        if (client->stdout_fd >= 0) close(client->stdout_fd);
        if (client->stderr_fd >= 0) close(client->stderr_fd);
        pi_process_wait((pid_t)client->pid, NULL);
    }
    free(client->name);
    free(client->url);
    free(client->session_id);
    pi_json_free(client->headers);
    free(client->command);
    pi_json_free(client->args);
    pi_json_free(client->env);
    free(client->cwd);
    pi_json_free(client->server_info);
    pi_json_free(client->capabilities);
    free(client->read_buffer);
    free(client);
}

static int start_stdio(pi_mcp_client_t *client, char **error) {
    if (client->pid > 0) return 0;
    pi_strlist_t argv;
    pi_strlist_init(&argv);
    bool has_env = client->env != NULL && client->env->type == PI_JSON_OBJECT && client->env->u.object.count > 0;
    if (has_env) pi_strlist_push(&argv, "env");
    if (has_env) {
        for (size_t i = 0; i < client->env->u.object.count; ++i) {
            const pi_json_pair *pair = &client->env->u.object.pairs[i];
            if (pair->value != NULL && pair->value->type == PI_JSON_STRING) {
                char *entry = pi_asprintf("%s=%s", pair->key, pair->value->u.string.ptr);
                pi_strlist_push_owned(&argv, entry);
            }
        }
    }
    pi_strlist_push(&argv, client->command);
    if (client->args != NULL && client->args->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < client->args->u.array.count; ++i) {
            const pi_json *arg = client->args->u.array.items[i];
            if (arg != NULL && arg->type == PI_JSON_STRING) pi_strlist_push(&argv, arg->u.string.ptr);
        }
    }
    pi_strlist_push_owned(&argv, NULL);
    int in_fd = -1, out_fd = -1, err_fd = -1;
    pid_t pid = -1;
    if (pi_process_spawn((const char *const *)argv.items, client->cwd, &in_fd, &out_fd, &err_fd, &pid) != 0) {
        if (error != NULL) *error = error_dup("Failed to start MCP server");
        pi_strlist_free(&argv);
        return -1;
    }
    pi_strlist_free(&argv);
    client->stdin_fd = in_fd;
    client->stdout_fd = out_fd;
    client->stderr_fd = err_fd;
    client->pid = (long long)pid;
    return 0;
}

static int write_all(int fd, const char *data, size_t len) {
    size_t written = 0;
    while (written < len) {
        ssize_t n = write(fd, data + written, len - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        written += (size_t)n;
    }
    return 0;
}

static int stdio_send(pi_mcp_client_t *client, const pi_json *message, char **error) {
    if (start_stdio(client, error) != 0) return -1;
    char *text = pi_json_dump(message, -1, NULL);
    if (text == NULL) {
        if (error != NULL) *error = error_dup("Could not serialize MCP message");
        return -1;
    }
    size_t len = strlen(text);
    pi_buf_t buf;
    pi_buf_init(&buf);
    pi_buf_append_n(&buf, text, len);
    pi_buf_append_char(&buf, '\n');
    free(text);
    int rc = write_all(client->stdin_fd, buf.data, buf.len);
    pi_buf_free(&buf);
    if (rc != 0 && error != NULL) *error = error_dup("Failed to write to MCP server");
    return rc;
}

static int read_byte_timeout(int fd, char *out, int timeout_ms) {
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int ready = poll(&pfd, 1, timeout_ms);
    if (ready <= 0) return ready == 0 ? -2 : -1;
    ssize_t n = read(fd, out, 1);
    if (n == 1) return 1;
    if (n == 0) return 0;
    if (errno == EINTR) return read_byte_timeout(fd, out, timeout_ms);
    return -1;
}

static char *stdio_read_line(pi_mcp_client_t *client, int timeout_ms) {
    pi_buf_t line;
    pi_buf_init(&line);
    for (;;) {
        char c = '\0';
        int rc = read_byte_timeout(client->stdout_fd, &c, timeout_ms);
        if (rc == 0) {
            if (line.len == 0) {
                pi_buf_free(&line);
                return NULL;
            }
            break;
        }
        if (rc < 0) {
            pi_buf_free(&line);
            return NULL;
        }
        if (c == '\n') break;
        if (c != '\r') pi_buf_append_char(&line, c);
    }
    if (line.data == NULL) return pi_strdup("");
    return pi_buf_steal(&line);
}

static int stdio_read_message(pi_mcp_client_t *client, pi_json **out, char **error) {
    for (;;) {
        char *line = stdio_read_line(client, 120000);
        if (line == NULL) {
            if (error != NULL) *error = error_dup("MCP server closed the connection");
            return -1;
        }
        if (line[0] == '\0') {
            free(line);
            continue;
        }
        if (pi_str_startswith(line, "Content-Length:")) {
            size_t length = (size_t)strtoul(line + 15, NULL, 10);
            free(line);
            for (;;) {
                char *header = stdio_read_line(client, 120000);
                if (header == NULL || header[0] == '\0') {
                    free(header);
                    break;
                }
                free(header);
            }
            char *body = pi_malloc(length + 1);
            size_t got = 0;
            while (got < length) {
                int rc = read_byte_timeout(client->stdout_fd, body + got, 120000);
                if (rc <= 0) break;
                got++;
            }
            body[got] = '\0';
            char *perr = NULL;
            pi_json *parsed = pi_json_parse(body, got, &perr);
            free(perr);
            free(body);
            if (parsed == NULL) continue;
            *out = parsed;
            return 0;
        }
        char *perr = NULL;
        pi_json *parsed = pi_json_parse(line, strlen(line), &perr);
        free(perr);
        free(line);
        if (parsed == NULL) continue;
        *out = parsed;
        return 0;
    }
}

static int http_rpc(pi_mcp_client_t *client, const pi_json *message, pi_json **result, char **error) {
    char *body = pi_json_dump(message, -1, NULL);
    pi_http_headers_t headers;
    pi_http_headers_init(&headers);
    pi_http_headers_add(&headers, "Content-Type", "application/json");
    pi_http_headers_add(&headers, "Accept", "application/json, text/event-stream");
    if (client->session_id != NULL) pi_http_headers_add(&headers, "Mcp-Session-Id", client->session_id);
    if (client->headers != NULL && client->headers->type == PI_JSON_OBJECT) {
        for (size_t i = 0; i < client->headers->u.object.count; ++i) {
            const pi_json_pair *pair = &client->headers->u.object.pairs[i];
            if (pair->value != NULL && pair->value->type == PI_JSON_STRING) {
                pi_http_headers_add(&headers, pair->key, pair->value->u.string.ptr);
            }
        }
    }
    pi_http_response_t response;
    pi_http_request("POST", client->url, &headers, body, strlen(body), 120000, &response);
    free(body);
    if (response.headers != NULL) {
        const char *line = response.headers;
        while (*line != '\0') {
            const char *end = strchr(line, '\n');
            size_t len = end != NULL ? (size_t)(end - line) : strlen(line);
            if (len > 17 && strncasecmp(line, "Mcp-Session-Id:", 15) == 0) {
                char *value = pi_strndup(line + 15, len - 15);
                char *trimmed = pi_str_trim_dup(value);
                free(value);
                free(client->session_id);
                client->session_id = trimmed;
            }
            if (end == NULL) break;
            line = end + 1;
        }
    }
    if (response.status >= 400 || response.exit_code != 0) {
        if (error != NULL) *error = pi_asprintf("MCP HTTP error: %ld %s", response.status,
                                                response.error != NULL ? response.error : "");
        pi_http_response_free(&response);
        pi_http_headers_free(&headers);
        return -1;
    }
    pi_json *parsed = NULL;
    const char *text = response.body != NULL ? response.body : "";
    while (*text == ' ' || *text == '\n' || *text == '\r' || *text == '\t') text++;
    if (pi_str_startswith(text, "event:") || pi_str_startswith(text, "data:")) {
        const char *p = text;
        while (p != NULL && *p != '\0') {
            if (pi_str_startswith(p, "data:")) {
                const char *start = p + 5;
                while (*start == ' ') start++;
                const char *end = strchr(start, '\n');
                size_t len = end != NULL ? (size_t)(end - start) : strlen(start);
                while (len > 0 && (start[len - 1] == '\r' || start[len - 1] == ' ')) len--;
                char *payload = pi_strndup(start, len);
                char *perr = NULL;
                pi_json *candidate = pi_json_parse(payload, strlen(payload), &perr);
                free(perr);
                free(payload);
                if (candidate != NULL) {
                    if (parsed != NULL) pi_json_free(parsed);
                    parsed = candidate;
                }
                if (end == NULL) break;
                p = end + 1;
            } else {
                const char *end = strchr(p, '\n');
                if (end == NULL) break;
                p = end + 1;
            }
        }
    } else if (*text != '\0') {
        char *perr = NULL;
        parsed = pi_json_parse(text, strlen(text), &perr);
        free(perr);
    }
    pi_http_response_free(&response);
    pi_http_headers_free(&headers);
    if (parsed == NULL) {
        if (result != NULL) *result = pi_json_new_object();
        return 0;
    }
    if (result != NULL) *result = parsed;
    else pi_json_free(parsed);
    return 0;
}

static int client_request(pi_mcp_client_t *client, const char *method, const pi_json *params,
                          pi_json **result, char **error) {
    if (error != NULL) *error = NULL;
    long long id = client->next_id++;
    pi_json *request = pi_json_new_object();
    pi_json_object_set_cstr(request, "jsonrpc", "2.0");
    pi_json_object_set_int(request, "id", id);
    pi_json_object_set_cstr(request, "method", method);
    if (params != NULL) pi_json_object_set(request, "params", pi_json_copy(params));
    else pi_json_object_set(request, "params", pi_json_new_object());
    int rc = 0;
    if (client->http) {
        pi_json *response = NULL;
        rc = http_rpc(client, request, &response, error);
        pi_json_free(request);
        if (rc != 0) return -1;
        if (response != NULL) {
            pi_json *err = pi_json_object_get(response, "error");
            if (err != NULL && err->type != PI_JSON_NULL) {
                const char *msg = pi_json_value_string(err, "message", "MCP error");
                if (error != NULL) *error = pi_strdup(msg);
                pi_json_free(response);
                return -1;
            }
            if (result != NULL) *result = pi_json_copy(pi_json_object_get(response, "result"));
            pi_json_free(response);
        }
        return 0;
    }
    rc = stdio_send(client, request, error);
    pi_json_free(request);
    if (rc != 0) return -1;
    for (;;) {
        pi_json *message = NULL;
        if (stdio_read_message(client, &message, error) != 0) return -1;
        pi_json *msg_id = pi_json_object_get(message, "id");
        long long got_id = msg_id != NULL && (msg_id->type == PI_JSON_INT || msg_id->type == PI_JSON_UINT)
            ? pi_json_value_int(message, "id", -1) : -1;
        if (got_id != id) {
            pi_json_free(message);
            continue;
        }
        pi_json *err = pi_json_object_get(message, "error");
        if (err != NULL && err->type != PI_JSON_NULL) {
            const char *msg = pi_json_value_string(err, "message", "MCP error");
            if (error != NULL) *error = pi_strdup(msg);
            pi_json_free(message);
            return -1;
        }
        if (result != NULL) {
            pi_json *res = pi_json_object_get(message, "result");
            *result = res != NULL ? pi_json_copy(res) : pi_json_new_object();
        }
        pi_json_free(message);
        return 0;
    }
}

static int client_notify(pi_mcp_client_t *client, const char *method, const pi_json *params) {
    pi_json *message = pi_json_new_object();
    pi_json_object_set_cstr(message, "jsonrpc", "2.0");
    pi_json_object_set_cstr(message, "method", method);
    if (params != NULL) pi_json_object_set(message, "params", pi_json_copy(params));
    int rc;
    if (client->http) {
        pi_json *unused = NULL;
        char *error = NULL;
        rc = http_rpc(client, message, &unused, &error);
        free(error);
        pi_json_free(unused);
    } else {
        char *error = NULL;
        rc = stdio_send(client, message, &error);
        free(error);
    }
    pi_json_free(message);
    return rc;
}

int pi_mcp_client_initialize(pi_mcp_client_t *client, char **error) {
    if (client == NULL) {
        if (error != NULL) *error = error_dup("Missing client");
        return -1;
    }
    if (client->initialized) return 0;
    pi_json *params = pi_json_new_object();
    pi_json_object_set_cstr(params, "protocolVersion", "2025-06-18");
    pi_json_object_set(params, "capabilities", pi_json_new_object());
    pi_json *info = pi_json_new_object();
    pi_json_object_set_cstr(info, "name", "pi-c");
    pi_json_object_set_cstr(info, "version", "1.12.0");
    pi_json_object_set(params, "clientInfo", info);
    pi_json *result = NULL;
    int rc = client_request(client, "initialize", params, &result, error);
    pi_json_free(params);
    if (rc != 0) return -1;
    client->server_info = pi_json_copy(pi_json_object_get(result, "serverInfo"));
    client->capabilities = pi_json_copy(pi_json_object_get(result, "capabilities"));
    pi_json_free(result);
    client_notify(client, "notifications/initialized", NULL);
    client->initialized = true;
    return 0;
}

int pi_mcp_client_list_tools(pi_mcp_client_t *client, pi_json **tools, char **error) {
    if (client->initialized == false && pi_mcp_client_initialize(client, error) != 0) return -1;
    pi_json *all = pi_json_new_array();
    char *cursor = NULL;
    for (;;) {
        pi_json *params = pi_json_new_object();
        if (cursor != NULL) pi_json_object_set_cstr(params, "cursor", cursor);
        pi_json *result = NULL;
        int rc = client_request(client, "tools/list", params, &result, error);
        pi_json_free(params);
        if (rc != 0) {
            pi_json_free(all);
            free(cursor);
            return -1;
        }
        pi_json *list = pi_json_object_get(result, "tools");
        if (list != NULL && list->type == PI_JSON_ARRAY) {
            for (size_t i = 0; i < list->u.array.count; ++i) {
                pi_json_array_push(all, pi_json_copy(list->u.array.items[i]));
            }
        }
        const char *next = pi_json_value_string(result, "nextCursor", NULL);
        free(cursor);
        cursor = next != NULL && next[0] != '\0' ? pi_strdup(next) : NULL;
        pi_json_free(result);
        if (cursor == NULL) break;
    }
    if (tools != NULL) *tools = all;
    else pi_json_free(all);
    return 0;
}

int pi_mcp_client_call_tool(pi_mcp_client_t *client, const char *name, const pi_json *args,
                            pi_json **result, char **error) {
    if (client->initialized == false && pi_mcp_client_initialize(client, error) != 0) return -1;
    pi_json *params = pi_json_new_object();
    pi_json_object_set_cstr(params, "name", name);
    pi_json_object_set(params, "arguments", args != NULL ? pi_json_copy(args) : pi_json_new_object());
    int rc = client_request(client, "tools/call", params, result, error);
    pi_json_free(params);
    return rc;
}

int pi_mcp_client_list_resources(pi_mcp_client_t *client, pi_json **resources, char **error) {
    if (client->initialized == false && pi_mcp_client_initialize(client, error) != 0) return -1;
    pi_json *result = NULL;
    int rc = client_request(client, "resources/list", NULL, &result, error);
    if (rc != 0) return -1;
    pi_json *list = pi_json_object_get(result, "resources");
    if (resources != NULL) *resources = list != NULL ? pi_json_copy(list) : pi_json_new_array();
    pi_json_free(result);
    return 0;
}

int pi_mcp_client_read_resource(pi_mcp_client_t *client, const char *uri,
                                pi_json **result, char **error) {
    if (client->initialized == false && pi_mcp_client_initialize(client, error) != 0) return -1;
    pi_json *params = pi_json_new_object();
    pi_json_object_set_cstr(params, "uri", uri);
    int rc = client_request(client, "resources/read", params, result, error);
    pi_json_free(params);
    return rc;
}

int pi_mcp_client_list_resource_templates(pi_mcp_client_t *client, pi_json **templates, char **error) {
    if (client->initialized == false && pi_mcp_client_initialize(client, error) != 0) return -1;
    pi_json *result = NULL;
    int rc = client_request(client, "resources/templates/list", NULL, &result, error);
    if (rc != 0) return -1;
    pi_json *list = pi_json_object_get(result, "resourceTemplates");
    if (templates != NULL) *templates = list != NULL ? pi_json_copy(list) : pi_json_new_array();
    pi_json_free(result);
    return 0;
}

int pi_mcp_client_list_prompts(pi_mcp_client_t *client, pi_json **prompts, char **error) {
    if (client->initialized == false && pi_mcp_client_initialize(client, error) != 0) return -1;
    pi_json *result = NULL;
    int rc = client_request(client, "prompts/list", NULL, &result, error);
    if (rc != 0) return -1;
    pi_json *list = pi_json_object_get(result, "prompts");
    if (prompts != NULL) *prompts = list != NULL ? pi_json_copy(list) : pi_json_new_array();
    pi_json_free(result);
    return 0;
}

int pi_mcp_client_get_prompt(pi_mcp_client_t *client, const char *name, const pi_json *args,
                             pi_json **result, char **error) {
    if (client->initialized == false && pi_mcp_client_initialize(client, error) != 0) return -1;
    pi_json *params = pi_json_new_object();
    pi_json_object_set_cstr(params, "name", name);
    if (args != NULL) pi_json_object_set(params, "arguments", pi_json_copy(args));
    int rc = client_request(client, "prompts/get", params, result, error);
    pi_json_free(params);
    return rc;
}

static pi_json *config_servers(pi_json *config, bool create) {
    if (config == NULL || config->type != PI_JSON_OBJECT) return NULL;
    pi_json *servers = pi_json_object_get(config, "mcpServers");
    if (servers == NULL && create) {
        servers = pi_json_new_object();
        pi_json_object_set(config, "mcpServers", servers);
    }
    return servers != NULL && servers->type == PI_JSON_OBJECT ? servers : NULL;
}

pi_json *pi_mcp_config_load(const char *path) {
    if (path != NULL && pi_path_exists(path)) {
        char *error = NULL;
        pi_json *config = pi_read_json_file(path, &error);
        free(error);
        if (config != NULL && config->type == PI_JSON_OBJECT) {
            if (config_servers(config, true) == NULL) {
                pi_json_free(config);
                config = NULL;
            }
        }
        if (config != NULL) return config;
    }
    pi_json *config = pi_json_new_object();
    pi_json_object_set(config, "mcpServers", pi_json_new_object());
    return config;
}

int pi_mcp_config_save(const char *path, const pi_json *config) {
    return pi_write_json_file(path, config);
}

int pi_mcp_config_add_stdio(pi_json *config, const char *name, const char *command,
                            const pi_json *args, const pi_json *env, const char *cwd) {
    pi_json *servers = config_servers(config, true);
    if (servers == NULL || name == NULL || command == NULL) return -1;
    pi_json *entry = pi_json_new_object();
    pi_json_object_set_cstr(entry, "command", command);
    pi_json_object_set(entry, "args", args != NULL ? pi_json_copy(args) : pi_json_new_array());
    if (env != NULL) pi_json_object_set(entry, "env", pi_json_copy(env));
    if (cwd != NULL && cwd[0] != '\0') pi_json_object_set_cstr(entry, "cwd", cwd);
    pi_json_object_set(servers, name, entry);
    return 0;
}

int pi_mcp_config_add_http(pi_json *config, const char *name, const char *url,
                           const pi_json *headers) {
    pi_json *servers = config_servers(config, true);
    if (servers == NULL || name == NULL || url == NULL) return -1;
    pi_json *entry = pi_json_new_object();
    pi_json_object_set_cstr(entry, "url", url);
    if (headers != NULL) pi_json_object_set(entry, "headers", pi_json_copy(headers));
    pi_json_object_set(servers, name, entry);
    return 0;
}

int pi_mcp_config_remove(pi_json *config, const char *name) {
    pi_json *servers = config_servers(config, false);
    if (servers == NULL || name == NULL) return -1;
    return pi_json_object_remove(servers, name) ? 0 : -1;
}

char *pi_mcp_tool_full_name(const char *server, const char *tool) {
    return pi_asprintf("mcp__%s__%s", server != NULL ? server : "", tool != NULL ? tool : "");
}

static bool mcp_property_name_valid(const char *name) {
    if (name == NULL) return false;
    size_t len = strlen(name);
    if (len < 1 || len > 64) return false;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (!(isalnum(c) || c == '_' || c == '.' || c == '-')) return false;
    }
    return true;
}

bool pi_mcp_input_schema_declarable(const pi_json *schema) {
    if (schema == NULL) return true;
    if (schema->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < schema->u.array.count; ++i) {
            if (!pi_mcp_input_schema_declarable(schema->u.array.items[i])) return false;
        }
        return true;
    }
    if (schema->type != PI_JSON_OBJECT) return true;
    for (size_t i = 0; i < schema->u.object.count; ++i) {
        const pi_json_pair *pair = &schema->u.object.pairs[i];
        if (strcmp(pair->key, "properties") == 0 && pair->value != NULL && pair->value->type == PI_JSON_OBJECT) {
            for (size_t j = 0; j < pair->value->u.object.count; ++j) {
                const pi_json_pair *prop = &pair->value->u.object.pairs[j];
                if (!mcp_property_name_valid(prop->key)) return false;
                if (!pi_mcp_input_schema_declarable(prop->value)) return false;
            }
        } else if (strcmp(pair->key, "const") == 0 || strcmp(pair->key, "enum") == 0 ||
                   strcmp(pair->key, "default") == 0 || strcmp(pair->key, "examples") == 0) {
            continue;
        } else if (!pi_mcp_input_schema_declarable(pair->value)) {
            return false;
        }
    }
    return true;
}

pi_json *pi_mcp_normalize_input_schema(const pi_json *schema) {
    pi_json *result = schema != NULL && schema->type == PI_JSON_OBJECT ? pi_json_copy(schema) : pi_json_new_object();
    if (!pi_json_has(result, "type")) pi_json_object_set_cstr(result, "type", "object");
    if (!pi_json_has(result, "properties")) pi_json_object_set(result, "properties", pi_json_new_object());
    return result;
}
