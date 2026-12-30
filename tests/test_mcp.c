/**
 * @file test_mcp.c
 * @brief MCP tests
 */

#include "pith/pith_mcp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Test Functions
 * ============================================================================ */

static int test_mcp_server_create(void) {
    pith_mcp_server_t *server = pith_mcp_server_create();
    
    if (server == NULL) {
        fprintf(stderr, "FAIL: Failed to create MCP server\n");
        return 1;
    }
    
    printf("PASS: MCP server created successfully\n");
    
    pith_mcp_server_free(server);
    return 0;
}

static int test_mcp_server_add_tool(void) {
    pith_mcp_server_t *server = pith_mcp_server_create();
    
    if (server == NULL) {
        fprintf(stderr, "FAIL: Failed to create MCP server\n");
        return 1;
    }
    
    int ret = pith_mcp_server_add_tool(
        server,
        "test_tool",
        "A test tool",
        "{\"arg1\": \"string\"}");
    
    if (ret != PITH_OK) {
        fprintf(stderr, "FAIL: Failed to add tool\n");
        pith_mcp_server_free(server);
        return 1;
    }
    
    printf("PASS: Tool added successfully\n");
    
    pith_mcp_server_free(server);
    return 0;
}

static int test_mcp_server_list_tools(void) {
    pith_mcp_server_t *server = pith_mcp_server_create();
    
    if (server == NULL) {
        fprintf(stderr, "FAIL: Failed to create MCP server\n");
        return 1;
    }
    
    /* Add some tools */
    pith_mcp_server_add_tool(server, "tool1", "Tool 1", "{}");
    pith_mcp_server_add_tool(server, "tool2", "Tool 2", "{}");
    pith_mcp_server_add_tool(server, "tool3", "Tool 3", "{}");
    
    char names[1024];
    size_t count = 0;
    
    int ret = pith_mcp_server_list_tools(server, names, sizeof(names), &count);
    
    if (ret != PITH_OK) {
        fprintf(stderr, "FAIL: Failed to list tools\n");
        pith_mcp_server_free(server);
        return 1;
    }
    
    printf("PASS: Listed %zu tools\n", count);
    
    pith_mcp_server_free(server);
    return 0;
}

static int test_mcp_server_add_resource(void) {
    pith_mcp_server_t *server = pith_mcp_server_create();
    
    if (server == NULL) {
        fprintf(stderr, "FAIL: Failed to create MCP server\n");
        return 1;
    }
    
    int ret = pith_mcp_server_add_resource(
        server,
        "file:///test.txt",
        "test.txt",
        "A test file");
    
    if (ret != PITH_OK) {
        fprintf(stderr, "FAIL: Failed to add resource\n");
        pith_mcp_server_free(server);
        return 1;
    }
    
    printf("PASS: Resource added successfully\n");
    
    pith_mcp_server_free(server);
    return 0;
}

static int test_mcp_server_add_prompt(void) {
    pith_mcp_server_t *server = pith_mcp_server_create();
    
    if (server == NULL) {
        fprintf(stderr, "FAIL: Failed to create MCP server\n");
        return 1;
    }
    
    int ret = pith_mcp_server_add_prompt(
        server,
        "test_prompt",
        "A test prompt");
    
    if (ret != PITH_OK) {
        fprintf(stderr, "FAIL: Failed to add prompt\n");
        pith_mcp_server_free(server);
        return 1;
    }
    
    printf("PASS: Prompt added successfully\n");
    
    pith_mcp_server_free(server);
    return 0;
}

/* ============================================================================
 * Test Runner
 * ============================================================================ */

static int run_tests(void) {
    int failures = 0;
    
    printf("Running MCP tests...\n\n");
    
    failures += test_mcp_server_create();
    failures += test_mcp_server_add_tool();
    failures += test_mcp_server_list_tools();
    failures += test_mcp_server_add_resource();
    failures += test_mcp_server_add_prompt();
    
    printf("\n");
    if (failures == 0) {
        printf("All MCP tests passed!\n");
    } else {
        printf("%d MCP test(s) failed!\n", failures);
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
