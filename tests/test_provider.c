/**
 * @file test_provider.c
 * @brief Provider request building and response parsing tests (offline).
 */

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pith/pith.h"
#include "pith/pith_provider.h"
#include "pith/base/json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_env(const char *key, const char *value) {
#ifdef _WIN32
    _putenv_s(key, value);
#else
    setenv(key, value, 1);
#endif
}

static void unset_env(const char *key) {
#ifdef _WIN32
    _putenv_s(key, "");
#else
    unsetenv(key);
#endif
}

static int failures = 0;

#define CHECK(cond, msg)                                                    \
    do {                                                                    \
        if (!(cond)) {                                                      \
            fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);   \
            failures++;                                                     \
        }                                                                   \
    } while (0)

static int set_owned(pi_json *object, const char *key, pi_json *value) {
    if (value == NULL) {
        return 0;
    }
    if (!pi_json_object_set(object, key, value)) {
        pi_json_free(value);
        return 0;
    }
    return 1;
}

static pi_json *messages_two(void) {
    pi_json *messages = pi_json_new_array();
    pi_json *first = pi_json_new_object();
    pi_json *second = pi_json_new_object();
    if (messages == NULL || first == NULL || second == NULL) {
        pi_json_free(messages);
        pi_json_free(first);
        pi_json_free(second);
        return NULL;
    }

    if (!set_owned(first, "role", pi_json_new_string("user", 4U)) ||
        !set_owned(first, "content",
                   pi_json_new_string("say \"hi\"\nnow", 12U)) ||
        !set_owned(second, "role",
                   pi_json_new_string("assistant", 9U)) ||
        !set_owned(second, "content", pi_json_new_string("hello", 5U))) {
        pi_json_free(first);
        pi_json_free(second);
        pi_json_free(messages);
        return NULL;
    }
    if (!pi_json_array_push(messages, first)) {
        pi_json_free(first);
        pi_json_free(second);
        pi_json_free(messages);
        return NULL;
    }
    if (!pi_json_array_push(messages, second)) {
        pi_json_free(second);
        pi_json_free(messages);
        return NULL;
    }
    return messages;
}

static void test_create(void) {
    set_env("OPENAI_API_KEY", "test-key");
    set_env("ANTHROPIC_API_KEY", "test-key");

    pith_provider_t *openai =
        pith_provider_create("openai", "test-model", NULL, NULL);
    CHECK(openai != NULL, "create openai provider");
    if (openai != NULL) {
        CHECK(pith_provider_get_kind(openai) == PITH_PROVIDER_KIND_OPENAI,
              "openai kind");
        CHECK(strcmp(pith_provider_get_base_url(openai),
                     "https://api.openai.com/v1") == 0,
              "openai default base URL");
        CHECK(strcmp(pith_provider_get_model(openai), "test-model") == 0,
              "openai model");

        pith_provider_t *copy = pith_provider_copy(openai);
        CHECK(copy != NULL, "copy provider");
        pith_provider_free(openai);
        if (copy != NULL) {
            CHECK(strcmp(pith_provider_get_name(copy), "openai") == 0,
                  "copied provider name");
            pith_provider_free(copy);
        }
    }

    pith_provider_t *anthropic =
        pith_provider_create("anthropic", "claude-test", NULL, NULL);
    CHECK(anthropic != NULL, "create anthropic provider");
    if (anthropic != NULL) {
        CHECK(pith_provider_get_kind(anthropic) == PITH_PROVIDER_KIND_ANTHROPIC,
              "anthropic kind");
        CHECK(strcmp(pith_provider_get_base_url(anthropic),
                     "https://api.anthropic.com/v1") == 0,
              "anthropic default base URL");
        pith_provider_free(anthropic);
    }

    CHECK(pith_provider_create("unknown", "m", NULL, NULL) == NULL,
          "unknown provider without base URL is rejected");

    pith_provider_t *compat = pith_provider_create(
        "myapi", "my-model", NULL, "http://127.0.0.1:9999/v1/");
    CHECK(compat != NULL, "create compatible provider");
    if (compat != NULL) {
        CHECK(pith_provider_get_kind(compat) == PITH_PROVIDER_KIND_OPENAI_COMPAT,
              "compatible kind");
        CHECK(strcmp(pith_provider_get_base_url(compat),
                     "http://127.0.0.1:9999/v1") == 0,
              "base URL trailing slash stripped");
        pith_provider_free(compat);
    }

    CHECK(pith_provider_create(NULL, "m", NULL, NULL) == NULL,
          "NULL name rejected");
    CHECK(pith_provider_create("openai", "", NULL, NULL) == NULL,
          "empty model rejected");
}

static void test_build_request(void) {
    set_env("OPENAI_API_KEY", "test-key");
    pith_provider_t *provider =
        pith_provider_create("openai", "test-model", NULL, NULL);
    CHECK(provider != NULL, "provider for request build");
    if (provider == NULL) {
        return;
    }

    pi_json *messages = messages_two();
    CHECK(messages != NULL, "build messages");
    if (messages == NULL) {
        pith_provider_free(provider);
        return;
    }

    char *request = pith_provider_build_request(provider, messages);
    CHECK(request != NULL, "build request body");
    if (request != NULL) {
        char *error = NULL;
        pi_json *root = pi_json_parse(request, strlen(request), &error);
        free(error);
        CHECK(root != NULL && root->type == PI_JSON_OBJECT,
              "request is a JSON object");
        if (root != NULL) {
            const char *model = NULL;
            size_t model_len = 0U;
            CHECK(pi_json_get_string(root, "model", &model, &model_len) &&
                      model_len == 10U &&
                      memcmp(model, "test-model", 10U) == 0,
                  "request model");
            pi_json *sent = pi_json_object_get(root, "messages");
            CHECK(sent != NULL && sent->type == PI_JSON_ARRAY &&
                      sent->u.array.count == 2U,
                  "request messages count");
            if (sent != NULL && sent->type == PI_JSON_ARRAY &&
                sent->u.array.count == 2U) {
                pi_json *first = sent->u.array.items[0];
                const char *content = NULL;
                size_t content_len = 0U;
                CHECK(pi_json_get_string(first, "content", &content,
                                         &content_len) &&
                          content_len == 12U &&
                          memcmp(content, "say \"hi\"\nnow", 12U) == 0,
                      "message content round-trip with escapes");
            }
            pi_json_free(root);
        }
        free(request);
    }
    pi_json_free(messages);
    pith_provider_free(provider);

    /* Anthropic requests must include max_tokens. */
    set_env("ANTHROPIC_API_KEY", "test-key");
    provider = pith_provider_create("anthropic", "claude-test", NULL, NULL);
    CHECK(provider != NULL, "anthropic provider for request build");
    if (provider != NULL) {
        messages = messages_two();
        if (messages != NULL) {
            request = pith_provider_build_request(provider, messages);
            CHECK(request != NULL, "build anthropic request");
            if (request != NULL) {
                char *error = NULL;
                pi_json *root = pi_json_parse(request, strlen(request), &error);
                free(error);
                CHECK(root != NULL &&
                          pi_json_value_int(root, "max_tokens", -1) == 4096LL,
                      "anthropic max_tokens");
                pi_json_free(root);
                free(request);
            }
            pi_json_free(messages);
        }
        pith_provider_free(provider);
    }
}

static void test_parse_response(void) {
    set_env("OPENAI_API_KEY", "test-key");
    pith_provider_t *openai =
        pith_provider_create("openai", "test-model", NULL, NULL);
    CHECK(openai != NULL, "openai provider for parsing");
    if (openai != NULL) {
        const char *body =
            "{\"id\":\"x\",\"choices\":[{\"message\":{\"role\":\"assistant\","
            "\"content\":\"Hello \\\"world\\\"\"}}],"
            "\"usage\":{\"prompt_tokens\":10,\"completion_tokens\":5}}";
        char *content = NULL;
        size_t content_len = 0U;
        size_t prompt = 0U;
        size_t completion = 0U;
        char error[256];
        int ret = pith_provider_parse_response(
            openai, body, strlen(body), &content, &content_len, &prompt,
            &completion, error, sizeof(error));
        CHECK(ret == PITH_OK, "parse openai response");
        CHECK(content != NULL && content_len == 13U &&
                  memcmp(content, "Hello \"world\"", 13U) == 0,
              "openai content with escaped quotes");
        CHECK(prompt == 10U && completion == 5U, "openai usage tokens");
        free(content);
        pith_provider_free(openai);
    }

    set_env("ANTHROPIC_API_KEY", "test-key");
    pith_provider_t *anthropic =
        pith_provider_create("anthropic", "claude-test", NULL, NULL);
    CHECK(anthropic != NULL, "anthropic provider for parsing");
    if (anthropic != NULL) {
        const char *body =
            "{\"content\":[{\"type\":\"text\",\"text\":\"Hi there\"}],"
            "\"usage\":{\"input_tokens\":7,\"completion_tokens\":3}}";
        char *content = NULL;
        size_t content_len = 0U;
        size_t prompt = 0U;
        size_t completion = 0U;
        char error[256];
        int ret = pith_provider_parse_response(
            anthropic, body, strlen(body), &content, &content_len, &prompt,
            &completion, error, sizeof(error));
        CHECK(ret == PITH_OK, "parse anthropic response");
        CHECK(content != NULL && content_len == 8U &&
                  memcmp(content, "Hi there", 8U) == 0,
              "anthropic text block content");
        CHECK(prompt == 7U && completion == 3U, "anthropic usage tokens");
        free(content);

        const char *error_body = "{\"error\":{\"message\":\"bad key\"}}";
        content = NULL;
        ret = pith_provider_parse_response(anthropic, error_body,
                                           strlen(error_body), &content, NULL,
                                           NULL, NULL, error, sizeof(error));
        CHECK(ret == PITH_ERR_HTTP_ERROR, "anthropic error body status");
        CHECK(content == NULL, "error body has no content");
        CHECK(strstr(error, "bad key") != NULL, "error message extracted");
        pith_provider_free(anthropic);
    }

    set_env("OPENAI_API_KEY", "test-key");
    openai = pith_provider_create("openai", "test-model", NULL, NULL);
    if (openai != NULL) {
        char error[256];
        char *content = NULL;
        int ret = pith_provider_parse_response(openai, "not json", 8U, &content,
                                               NULL, NULL, NULL, error,
                                               sizeof(error));
        CHECK(ret == PITH_ERR_JSON_PARSE_ERROR, "invalid JSON status");

        const char *empty = "{\"choices\":[]}";
        ret = pith_provider_parse_response(openai, empty, strlen(empty), &content,
                                           NULL, NULL, NULL, error,
                                           sizeof(error));
        CHECK(ret == PITH_ERR_MALFORMED_RESPONSE,
              "missing content is malformed");
        pith_provider_free(openai);
    }
}

static void test_build_request_with_tools(void) {
    set_env("OPENAI_API_KEY", "test-key");
    set_env("ANTHROPIC_API_KEY", "test-key");
    const char *messages_text =
        "[{\"role\":\"system\",\"content\":\"sys\"},"
        "{\"role\":\"user\",\"content\":\"hi\"},"
        "{\"role\":\"assistant\",\"content\":["
        "{\"type\":\"text\",\"text\":\"let me check\"},"
        "{\"type\":\"toolCall\",\"id\":\"c1\",\"name\":\"read\","
        "\"arguments\":{\"path\":\"a.txt\"}}]},"
        "{\"role\":\"toolResult\",\"toolCallId\":\"c1\","
        "\"toolName\":\"read\",\"content\":[{\"type\":\"text\","
        "\"text\":\"alpha\"}],\"isError\":false}]";
    pi_json *messages = pi_json_parse(messages_text, strlen(messages_text), NULL);
    CHECK(messages != NULL, "parse tool messages fixture");
    pith_provider_tool_t tools[1];
    tools[0].name = "read";
    tools[0].description = "Read file";
    tools[0].parameters =
        "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}}}";

    pith_provider_t *openai =
        pith_provider_create("openai", "test-model", NULL, NULL);
    CHECK(openai != NULL, "openai provider for tool request");
    if (openai != NULL && messages != NULL) {
        char *request =
            pith_provider_build_request_with_tools(openai, messages, tools, 1U);
        CHECK(request != NULL, "build openai tool request");
        if (request != NULL) {
            pi_json *root = pi_json_parse(request, strlen(request), NULL);
            CHECK(root != NULL, "parse openai tool request");
            if (root != NULL) {
                pi_json *sent_tools = pi_json_object_get(root, "tools");
                CHECK(sent_tools != NULL && sent_tools->type == PI_JSON_ARRAY &&
                          sent_tools->u.array.count == 1U,
                      "openai tools array");
                if (sent_tools != NULL && sent_tools->type == PI_JSON_ARRAY &&
                    sent_tools->u.array.count == 1U) {
                    pi_json *fn = pi_json_object_get(
                        pi_json_object_get(sent_tools->u.array.items[0],
                                           "function"),
                        "name");
                    const char *name = NULL;
                    size_t name_len = 0U;
                    CHECK(fn != NULL && fn->type == PI_JSON_STRING &&
                              pi_json_get_string(
                                  pi_json_object_get(
                                      sent_tools->u.array.items[0], "function"),
                                  "name", &name, &name_len) &&
                              name_len == 4U && memcmp(name, "read", 4U) == 0,
                          "openai tool function name");
                }
                pi_json *sent_messages = pi_json_object_get(root, "messages");
                CHECK(sent_messages != NULL &&
                          sent_messages->type == PI_JSON_ARRAY &&
                          sent_messages->u.array.count == 4U,
                      "openai converted messages count");
                if (sent_messages != NULL &&
                    sent_messages->type == PI_JSON_ARRAY &&
                    sent_messages->u.array.count == 4U) {
                    pi_json *assistant = sent_messages->u.array.items[2];
                    pi_json *calls = pi_json_object_get(assistant, "tool_calls");
                    CHECK(calls != NULL && calls->type == PI_JSON_ARRAY &&
                              calls->u.array.count == 1U,
                          "openai assistant tool_calls");
                    if (calls != NULL && calls->type == PI_JSON_ARRAY &&
                        calls->u.array.count == 1U) {
                        pi_json *call = calls->u.array.items[0];
                        pi_json *fn = pi_json_object_get(call, "function");
                        const char *args = NULL;
                        size_t args_len = 0U;
                        CHECK(pi_json_get_string(call, "id", &args, &args_len) &&
                                  args_len == 2U &&
                                  memcmp(args, "c1", 2U) == 0,
                              "openai tool call id");
                        CHECK(fn != NULL &&
                                  pi_json_get_string(fn, "arguments", &args,
                                                     &args_len) &&
                                  strstr(args, "a.txt") != NULL,
                              "openai tool arguments JSON string");
                    }
                    pi_json *tool = sent_messages->u.array.items[3];
                    const char *role = NULL;
                    const char *content = NULL;
                    size_t len = 0U;
                    CHECK(pi_json_get_string(tool, "role", &role, &len) &&
                              len == 4U && memcmp(role, "tool", 4U) == 0,
                          "openai toolResult becomes role tool");
                    CHECK(pi_json_get_string(tool, "tool_call_id", &role,
                                             &len) && len == 2U &&
                              memcmp(role, "c1", 2U) == 0,
                          "openai tool_call_id");
                    CHECK(pi_json_get_string(tool, "content", &content,
                                             &len) && len == 5U &&
                              memcmp(content, "alpha", 5U) == 0,
                          "openai tool content");
                }
            }
            pi_json_free(root);
            free(request);
        }
        pith_provider_free(openai);
    }

    pith_provider_t *anthropic =
        pith_provider_create("anthropic", "claude-test", NULL, NULL);
    CHECK(anthropic != NULL, "anthropic provider for tool request");
    if (anthropic != NULL && messages != NULL) {
        char *request = pith_provider_build_request_with_tools(
            anthropic, messages, tools, 1U);
        CHECK(request != NULL, "build anthropic tool request");
        if (request != NULL) {
            pi_json *root = pi_json_parse(request, strlen(request), NULL);
            CHECK(root != NULL, "parse anthropic tool request");
            if (root != NULL) {
                const char *system = NULL;
                size_t system_len = 0U;
                CHECK(pi_json_get_string(root, "system", &system,
                                         &system_len) &&
                          system_len == 3U && memcmp(system, "sys", 3U) == 0,
                      "anthropic top-level system");
                CHECK(pi_json_value_int(root, "max_tokens", -1) == 4096LL,
                      "anthropic max_tokens with tools");
                pi_json *sent_tools = pi_json_object_get(root, "tools");
                CHECK(sent_tools != NULL && sent_tools->type == PI_JSON_ARRAY &&
                          sent_tools->u.array.count == 1U,
                      "anthropic tools array");
                if (sent_tools != NULL && sent_tools->type == PI_JSON_ARRAY &&
                    sent_tools->u.array.count == 1U) {
                    pi_json *tool = sent_tools->u.array.items[0];
                    pi_json *schema = pi_json_object_get(tool, "input_schema");
                    CHECK(schema != NULL && schema->type == PI_JSON_OBJECT,
                          "anthropic input_schema object");
                }
                pi_json *sent_messages = pi_json_object_get(root, "messages");
                CHECK(sent_messages != NULL &&
                          sent_messages->type == PI_JSON_ARRAY &&
                          sent_messages->u.array.count == 3U,
                      "anthropic converted messages count");
                if (sent_messages != NULL &&
                    sent_messages->type == PI_JSON_ARRAY &&
                    sent_messages->u.array.count == 3U) {
                    pi_json *assistant = sent_messages->u.array.items[1];
                    pi_json *blocks = pi_json_object_get(assistant, "content");
                    bool saw_tool_use = false;
                    if (blocks != NULL && blocks->type == PI_JSON_ARRAY) {
                        for (size_t i = 0U; i < blocks->u.array.count; ++i) {
                            pi_json *block = blocks->u.array.items[i];
                            const char *type = NULL;
                            size_t type_len = 0U;
                            if (block != NULL &&
                                pi_json_get_string(block, "type", &type,
                                                   &type_len) &&
                                type_len == 8U &&
                                memcmp(type, "tool_use", 8U) == 0) {
                                saw_tool_use = true;
                                pi_json *input =
                                    pi_json_object_get(block, "input");
                                const char *path = NULL;
                                size_t path_len = 0U;
                                CHECK(input != NULL &&
                                          pi_json_get_string(input, "path",
                                                             &path, &path_len) &&
                                          path_len == 5U &&
                                          memcmp(path, "a.txt", 5U) == 0,
                                      "anthropic tool_use input");
                            }
                        }
                    }
                    CHECK(saw_tool_use, "anthropic assistant tool_use block");
                    pi_json *user = sent_messages->u.array.items[2];
                    pi_json *user_blocks =
                        pi_json_object_get(user, "content");
                    bool saw_tool_result = false;
                    if (user_blocks != NULL &&
                        user_blocks->type == PI_JSON_ARRAY) {
                        for (size_t i = 0U; i < user_blocks->u.array.count;
                             ++i) {
                            pi_json *block = user_blocks->u.array.items[i];
                            const char *type = NULL;
                            size_t type_len = 0U;
                            if (block != NULL &&
                                pi_json_get_string(block, "type", &type,
                                                   &type_len) &&
                                type_len == 11U &&
                                memcmp(type, "tool_result", 11U) == 0) {
                                saw_tool_result = true;
                                const char *id = NULL;
                                size_t id_len = 0U;
                                CHECK(pi_json_get_string(
                                          block, "tool_use_id", &id, &id_len) &&
                                          id_len == 2U &&
                                          memcmp(id, "c1", 2U) == 0,
                                      "anthropic tool_result tool_use_id");
                            }
                        }
                    }
                    CHECK(saw_tool_result,
                          "anthropic user tool_result block");
                }
            }
            pi_json_free(root);
            free(request);
        }
        pith_provider_free(anthropic);
    }
    pi_json_free(messages);
}

static void test_parse_tool_responses(void) {
    set_env("OPENAI_API_KEY", "test-key");
    set_env("ANTHROPIC_API_KEY", "test-key");
    pith_provider_t *openai =
        pith_provider_create("openai", "test-model", NULL, NULL);
    CHECK(openai != NULL, "openai provider for tool parse");
    if (openai != NULL) {
        const char *body =
            "{\"choices\":[{\"message\":{\"role\":\"assistant\","
            "\"content\":null,\"tool_calls\":[{\"id\":\"c1\","
            "\"type\":\"function\",\"function\":{\"name\":\"read\","
            "\"arguments\":\"{\\\"path\\\":\\\"a\\\"}\"}}]}}],"
            "\"usage\":{\"prompt_tokens\":11,\"completion_tokens\":2}}";
        pith_provider_response_t response;
        char error[256];
        int ret = pith_provider_parse_response_full(
            openai, body, strlen(body), &response, error, sizeof(error));
        CHECK(ret == PITH_OK, "parse openai tool response");
        CHECK(response.content != NULL && response.content_len == 0U,
              "openai null content normalized to empty");
        CHECK(response.tool_call_count == 1U, "openai tool call count");
        if (response.tool_call_count == 1U) {
            CHECK(strcmp(response.tool_calls[0].id, "c1") == 0,
                  "openai parsed tool id");
            CHECK(strcmp(response.tool_calls[0].name, "read") == 0,
                  "openai parsed tool name");
            pi_json *args = pi_json_parse(response.tool_calls[0].arguments,
                                          strlen(response.tool_calls[0].arguments),
                                          NULL);
            const char *path = NULL;
            size_t path_len = 0U;
            CHECK(args != NULL &&
                      pi_json_get_string(args, "path", &path, &path_len) &&
                      path_len == 1U && memcmp(path, "a", 1U) == 0,
                  "openai parsed tool arguments");
            pi_json_free(args);
        }
        CHECK(response.prompt_tokens == 11U &&
                  response.completion_tokens == 2U,
              "openai tool response usage");
        pith_provider_response_free(&response);
        pith_provider_free(openai);
    }

    pith_provider_t *anthropic =
        pith_provider_create("anthropic", "claude-test", NULL, NULL);
    CHECK(anthropic != NULL, "anthropic provider for tool parse");
    if (anthropic != NULL) {
        const char *body =
            "{\"content\":[{\"type\":\"text\",\"text\":\"calling\"},"
            "{\"type\":\"tool_use\",\"id\":\"t1\",\"name\":\"bash\","
            "\"input\":{\"command\":\"echo hi\"}}],"
            "\"usage\":{\"input_tokens\":9,\"output_tokens\":4}}";
        pith_provider_response_t response;
        char error[256];
        int ret = pith_provider_parse_response_full(
            anthropic, body, strlen(body), &response, error, sizeof(error));
        CHECK(ret == PITH_OK, "parse anthropic tool response");
        CHECK(response.content != NULL &&
                  strcmp(response.content, "calling") == 0,
              "anthropic mixed text content");
        CHECK(response.tool_call_count == 1U, "anthropic tool call count");
        if (response.tool_call_count == 1U) {
            CHECK(strcmp(response.tool_calls[0].id, "t1") == 0,
                  "anthropic parsed tool id");
            CHECK(strcmp(response.tool_calls[0].name, "bash") == 0,
                  "anthropic parsed tool name");
            CHECK(strstr(response.tool_calls[0].arguments, "echo hi") != NULL,
                  "anthropic parsed tool input");
        }
        CHECK(response.prompt_tokens == 9U &&
                  response.completion_tokens == 4U,
              "anthropic output_tokens usage");
        pith_provider_response_free(&response);
        pith_provider_free(anthropic);
    }
}

static void test_missing_api_key(void) {
    unset_env("OPENAI_API_KEY");
    unset_env("ANTHROPIC_API_KEY");
    unset_env("PITH_API_KEY");

    pith_provider_t *provider =
        pith_provider_create("openai", "test-model", NULL, NULL);
    CHECK(provider != NULL, "provider without key can still be created");
    if (provider == NULL) {
        return;
    }

    pi_json *messages = pi_json_new_array();
    char error[256];
    char *content = NULL;
    int ret = pith_provider_chat(provider, messages, &content, NULL, NULL, NULL,
                                 error, sizeof(error));
    CHECK(ret == PITH_ERR_CONFIG_ERROR, "chat without API key fails");
    CHECK(content == NULL, "no content without API key");
    CHECK(strstr(error, "API key") != NULL, "missing key diagnostic");

    ret = pith_provider_post(provider, "{}", &content, NULL, error,
                             sizeof(error));
    CHECK(ret == PITH_ERR_CONFIG_ERROR, "post without API key fails");

    pi_json_free(messages);
    pith_provider_free(provider);
}

int main(void) {
    pith_init();

    test_create();
    test_build_request();
    test_parse_response();
    test_build_request_with_tools();
    test_parse_tool_responses();
    test_missing_api_key();

    pith_shutdown();

    if (failures == 0) {
        printf("All provider tests passed!\n");
        return 0;
    }
    fprintf(stderr, "%d provider test(s) failed!\n", failures);
    return 1;
}
