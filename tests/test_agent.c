/**
 * @file test_agent.c
 * @brief Agent tests
 */

#include "pith/pith.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Test Functions
 * ============================================================================ */

static int test_agent_create(void) {
    pith_session_t *session = pith_session_new("test-agent", "Agent Test");
    pith_agent_t *agent = pith_agent_new(session);
    
    if (session == NULL) {
        fprintf(stderr, "FAIL: Failed to create session\n");
        return 1;
    }
    
    if (agent == NULL) {
        fprintf(stderr, "FAIL: Failed to create agent\n");
        pith_session_free(session);
        return 1;
    }
    
    printf("PASS: Agent created successfully\n");
    printf("  Session: %s\n", pith_session_get_id(session));
    printf("  State: %d\n", (int)pith_agent_get_state(agent));
    
    pith_agent_free(agent);
    pith_session_free(session);
    return 0;
}

static int test_agent_run(void) {
    pith_session_t *session = pith_session_new("test-run", "Run Test");
    pith_agent_t *agent = pith_agent_new(session);
    
    if (session == NULL || agent == NULL) {
        fprintf(stderr, "FAIL: Failed to create session/agent\n");
        return 1;
    }
    
    int ret = pith_agent_run(agent, "Hello, pith! What can you do?");
    
    if (ret != PITH_OK) {
        fprintf(stderr, "FAIL: Failed to run agent\n");
        pith_agent_free(agent);
        pith_session_free(session);
        return 1;
    }
    
    printf("PASS: Agent executed successfully\n");
    
    char response[4096];
    ret = pith_agent_get_response(agent, response, sizeof(response), NULL);
    if (ret == PITH_OK) {
        printf("  Response length: %zu bytes\n", strlen(response));
        printf("  Response preview: %.*s\n", 100, response);
    }
    
    pith_agent_free(agent);
    pith_session_free(session);
    return 0;
}

static int test_agent_state(void) {
    pith_session_t *session = pith_session_new("test-state", "State Test");
    pith_agent_t *agent = pith_agent_new(session);
    
    if (session == NULL || agent == NULL) {
        fprintf(stderr, "FAIL: Failed to create session/agent\n");
        return 1;
    }
    
    /* Check initial state */
    pith_agent_state_t state = pith_agent_get_state(agent);
    if (state != PITH_AGENT_STATE_IDLE) {
        fprintf(stderr, "FAIL: Initial state should be IDLE\n");
        pith_agent_free(agent);
        pith_session_free(session);
        return 1;
    }
    
    printf("PASS: Initial state is IDLE\n");
    
    /* Run agent */
    pith_agent_run(agent, "Test prompt");
    
    state = pith_agent_get_state(agent);
    if (state != PITH_AGENT_STATE_COMPLETED) {
        fprintf(stderr, "FAIL: State should be COMPLETED after run\n");
        pith_agent_free(agent);
        pith_session_free(session);
        return 1;
    }
    
    printf("PASS: State is COMPLETED after run\n");
    
    pith_agent_free(agent);
    pith_session_free(session);
    return 0;
}

static int test_agent_multiturn(void) {
    pith_session_t *session = pith_session_new("test-multiturn", "Multi Turn");
    pith_agent_t *agent = pith_agent_new(session);

    if (session == NULL || agent == NULL) {
        fprintf(stderr, "FAIL: Failed to create session/agent\n");
        return 1;
    }

    int ret = pith_agent_run(agent, "first prompt");
    if (ret != PITH_OK) {
        fprintf(stderr, "FAIL: First run failed\n");
        pith_agent_free(agent);
        pith_session_free(session);
        return 1;
    }

    /* A completed agent must accept a follow-up turn. */
    ret = pith_agent_run(agent, "second prompt");
    if (ret != PITH_OK) {
        fprintf(stderr, "FAIL: Second run failed (multi-turn unsupported)\n");
        pith_agent_free(agent);
        pith_session_free(session);
        return 1;
    }

    char response[16384];
    ret = pith_agent_get_response(agent, response, sizeof(response), NULL);
    if (ret != PITH_OK || strstr(response, "second prompt") == NULL) {
        fprintf(stderr, "FAIL: Multi-turn response does not contain second prompt\n");
        pith_agent_free(agent);
        pith_session_free(session);
        return 1;
    }

    printf("PASS: Multi-turn agent run succeeded\n");
    pith_agent_free(agent);
    pith_session_free(session);
    return 0;
}

/* ============================================================================
 * Test Runner
 * ============================================================================ */

static int run_tests(void) {
    int failures = 0;
    
    printf("Running agent tests...\n\n");
    
    failures += test_agent_create();
    failures += test_agent_run();
    failures += test_agent_state();
    failures += test_agent_multiturn();
    
    printf("\n");
    if (failures == 0) {
        printf("All agent tests passed!\n");
    } else {
        printf("%d agent test(s) failed!\n", failures);
    }
    
    return failures;
}

/* ============================================================================
 * Main
 * ============================================================================ */

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;
    
    pith_init();
    
    int ret = run_tests();
    
    pith_shutdown();
    return ret;
}
