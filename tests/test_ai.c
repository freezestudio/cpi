#include "pi/ai/pi_ai.h"
#include "pi/base/pi_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); return 1; } } while (0)

int main(void) {
    pi_ai_model_list_t list;
    pi_ai_model_list_init(&list);
    pi_ai_models_load_builtin(&list);
    CHECK(list.count > 20, "builtin catalog");
    pi_ai_model_t *m = pi_ai_model_find(&list, "sonnet", NULL, NULL);
    CHECK(m != NULL && strcmp(m->provider, "anthropic") == 0, "find fuzzy model");
    m = pi_ai_model_find_exact(&list, "openai", "gpt-4o");
    CHECK(m != NULL, "exact model");
    pi_ai_model_t *copy = pi_ai_model_copy(m);
    CHECK(copy != NULL && strcmp(copy->id, "gpt-4o") == 0, "copy model");
    pi_ai_model_free(copy);
    setenv("TEST_PROVIDER_KEY", "secret", 1);
    CHECK(strcmp(pi_ai_model_find_exact(&list, "anthropic", "claude-sonnet-4-5")->id, "claude-sonnet-4-5") == 0, "anthropic model");
    char *key = pi_ai_resolve_api_key("openai", "explicit", NULL);
    CHECK(key != NULL && strcmp(key, "explicit") == 0, "explicit key");
    free(key);
    unsetenv("OPENAI_API_KEY");
    unsetenv("PI_API_KEY");
    key = pi_ai_resolve_api_key("openai", NULL, NULL);
    CHECK(key == NULL, "missing key");
    setenv("OPENAI_API_KEY", "env-key", 1);
    key = pi_ai_resolve_api_key("openai", NULL, NULL);
    CHECK(key != NULL && strcmp(key, "env-key") == 0, "env key");
    free(key);
    char temp[] = "/tmp/opencode/pi-ai-XXXXXX";
    char *dir = mkdtemp(temp);
    CHECK(dir != NULL, "temp dir");
    char *config_path = pi_path_join(temp, "models.json");
    const char *config = "{\"providers\":{\"custom\":{\"baseUrl\":\"http://127.0.0.1:9999/v1\",\"api\":\"openai-completions\",\"apiKey\":\"$OPENAI_API_KEY\",\"models\":[{\"id\":\"my-model\",\"name\":\"My Model\",\"contextWindow\":4096,\"maxTokens\":512,\"cost\":{\"input\":1,\"output\":2,\"cacheRead\":0,\"cacheWrite\":0}}]}}}";
    CHECK(pi_write_file(config_path, config, strlen(config)) == 0, "write models config");
    CHECK(pi_ai_models_load_file(config_path, &list) == 1, "load models config");
    pi_ai_model_t *custom = pi_ai_model_find_exact(&list, "custom", "my-model");
    CHECK(custom != NULL && custom->context_window == 4096 && custom->max_tokens == 512, "custom model fields");
    free(config_path);
    pi_ai_model_t model;
    memset(&model, 0, sizeof(model));
    model.provider = "anthropic";
    model.id = "claude-test";
    model.api = "anthropic-messages";
    model.base_url = "https://api.anthropic.com";
    model.max_tokens = 1024;
    model.reasoning = true;
    pi_json *messages = pi_json_new_array();
    pi_json *sys = pi_json_new_object();
    pi_json_object_set_cstr(sys, "role", "system");
    pi_json_object_set_cstr(sys, "content", "Be helpful");
    pi_json_array_push(messages, sys);
    pi_json *user = pi_json_new_object();
    pi_json_object_set_cstr(user, "role", "user");
    pi_json_object_set_cstr(user, "content", "Hello");
    pi_json_array_push(messages, user);
    pi_ai_request_t req;
    memset(&req, 0, sizeof(req));
    req.messages = messages;
    req.api_key = "k";
    char *body = pi_ai_build_request_body(&model, &req);
    CHECK(body != NULL && strstr(body, "\"model\":\"claude-test\"") && strstr(body, "\"system\":\"Be helpful\"") && strstr(body, "\"text\":\"Hello\""), "anthropic body");
    free(body);
    pi_ai_response_t response;
    const char *anthropic_json = "{\"id\":\"m1\",\"type\":\"message\",\"role\":\"assistant\",\"model\":\"claude-test\",\"content\":[{\"type\":\"text\",\"text\":\"Hi\"},{\"type\":\"tool_use\",\"id\":\"t1\",\"name\":\"read\",\"input\":{\"path\":\"x\"}}],\"stop_reason\":\"tool_use\",\"usage\":{\"input_tokens\":10,\"output_tokens\":5}}";
    CHECK(pi_ai_parse_response_json(&model, anthropic_json, strlen(anthropic_json), &response) == 0, "parse anthropic");
    CHECK(strcmp(response.stop_reason, "toolUse") == 0 && pi_json_array_count(response.content) == 2 && response.usage.input == 10, "anthropic parse");
    pi_ai_response_free(&response);
    memset(&model, 0, sizeof(model));
    model.provider = "openai";
    model.id = "gpt-4o";
    model.api = "openai-completions";
    model.base_url = "https://api.openai.com/v1";
    model.max_tokens = 1024;
    req.stream = true;
    body = pi_ai_build_request_body(&model, &req);
    CHECK(body != NULL && strstr(body, "\"stream\":true") && strstr(body, "\"model\":\"gpt-4o\""), "openai body");
    free(body);
    const char *openai_json = "{\"id\":\"c1\",\"model\":\"gpt-4o\",\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\"Hello\",\"tool_calls\":[{\"id\":\"call1\",\"type\":\"function\",\"function\":{\"name\":\"bash\",\"arguments\":\"{\\\"command\\\":\\\"ls\\\"}\"}}]},\"finish_reason\":\"tool_calls\"}],\"usage\":{\"prompt_tokens\":7,\"completion_tokens\":3,\"total_tokens\":10}}";
    CHECK(pi_ai_parse_response_json(&model, openai_json, strlen(openai_json), &response) == 0, "parse openai");
    CHECK(strcmp(response.stop_reason, "toolUse") == 0 && pi_json_array_count(response.content) == 2 && response.usage.total_tokens == 10, "openai parse");
    pi_ai_response_free(&response);
    memset(&model, 0, sizeof(model));
    model.provider = "google";
    model.id = "gemini-test";
    model.api = "google-generative-ai";
    model.base_url = "https://generativelanguage.googleapis.com";
    req.stream = false;
    body = pi_ai_build_request_body(&model, &req);
    CHECK(body != NULL && strstr(body, "\"contents\"") != NULL, "google body");
    free(body);
    const char *google_json = "{\"candidates\":[{\"content\":{\"role\":\"model\",\"parts\":[{\"text\":\"Gem\"}]},\"finishReason\":\"STOP\"}],\"usageMetadata\":{\"promptTokenCount\":2,\"candidatesTokenCount\":3,\"totalTokenCount\":5}}";
    CHECK(pi_ai_parse_response_json(&model, google_json, strlen(google_json), &response) == 0, "parse google");
    CHECK(strcmp(response.stop_reason, "stop") == 0 && response.usage.total_tokens == 5, "google parse");
    pi_ai_response_free(&response);
    pi_ai_usage_t usage;
    memset(&usage, 0, sizeof(usage));
    usage.input = 1000000;
    usage.output = 1000000;
    pi_ai_cost_t cost = {1, 2, 0, 0};
    pi_ai_model_t priced;
    memset(&priced, 0, sizeof(priced));
    priced.cost = cost;
    pi_ai_usage_calculate_cost(&priced, &usage);
    CHECK(usage.cost.input == 1.0 && usage.cost.output == 2.0, "cost");
    pi_json_free(messages);
    pi_ai_model_list_free(&list);
    pi_remove_tree(temp);
    printf("ai tests passed\n");
    return 0;
}
