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
    test_missing_api_key();

    pith_shutdown();

    if (failures == 0) {
        printf("All provider tests passed!\n");
        return 0;
    }
    fprintf(stderr, "%d provider test(s) failed!\n", failures);
    return 1;
}
