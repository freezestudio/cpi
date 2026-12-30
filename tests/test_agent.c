#include "pi/agent/pi_agent.h"
#include "pi/base/pi_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); return 1; } } while (0)

int main(void) {
    pi_ai_model_t model;
    memset(&model, 0, sizeof(model));
    model.provider = "test";
    model.id = "test-model";
    model.name = "Test";
    model.api = "openai-completions";
    model.base_url = "http://127.0.0.1:1/v1";
    model.context_window = 100000;
    model.max_tokens = 1000;
    pi_agent_options_t options;
    memset(&options, 0, sizeof(options));
    options.stream = true;
    pi_agent_t *agent = pi_agent_new(&model, &options);
    CHECK(agent != NULL, "agent new");
    CHECK(pi_agent_get_model(agent)->id != NULL && strcmp(pi_agent_get_model(agent)->id, "test-model") == 0, "agent model");
    pi_agent_set_system_prompt(agent, "System");
    pi_agent_append_system_prompt(agent, "More");
    CHECK(strstr(pi_agent_get_system_prompt(agent), "System") != NULL && strstr(pi_agent_get_system_prompt(agent), "More") != NULL, "system prompt");
    pi_json *params = pi_json_new_object();
    pi_json_object_set_cstr(params, "type", "object");
    CHECK(pi_agent_set_tool(agent, "read", "Read", params) == 0 && pi_agent_has_tool(agent, "read"), "set tool");
    CHECK(pi_agent_remove_tool(agent, "read") == 0 && !pi_agent_has_tool(agent, "read"), "remove tool");
    pi_json_free(params);
    pi_agent_steer(agent, "steer me");
    pi_agent_follow_up(agent, "follow me");
    CHECK(pi_agent_pending_count(agent) == 2, "pending count");
    pi_json *queue = pi_agent_clear_queue(agent);
    CHECK(pi_json_array_count(pi_json_object_get(queue, "steering")) == 1 && pi_json_array_count(pi_json_object_get(queue, "followUp")) == 1, "clear queue");
    pi_json_free(queue);
    CHECK(pi_agent_set_queue_modes(agent, "all", "one-at-a-time") == 0, "queue modes");
    pi_json *msg = pi_json_new_object();
    pi_json_object_set_cstr(msg, "role", "user");
    pi_json_object_set_cstr(msg, "content", "hi");
    pi_agent_add_message(agent, msg);
    pi_json_free(msg);
    CHECK(pi_agent_message_count(agent) == 1, "message count");
    pi_agent_free(agent);
    printf("agent tests passed\n");
    return 0;
}
