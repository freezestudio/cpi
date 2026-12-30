/**
 * @file main.c
 * @brief Pith-C entry point
 */

#include "pith/pith.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>

/* ============================================================================
 * Global State
 * ============================================================================ */

static volatile sig_atomic_t g_running = 1;

/* ============================================================================
 * Signal Handler
 * ============================================================================ */

void signal_handler(int signum) {
    (void)signum;
    g_running = 0;
    printf("\nInterrupted. Goodbye!\n");
}

/* ============================================================================
 * Main Function
 * ============================================================================ */

/* Implemented in src/cli/main.c */
int cli_main(int argc, char *argv[]);

int main(int argc, char *argv[]) {
    /* Set up signal handlers */
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    
    /* Initialize pith */
    int ret = pith_init();
    if (ret != PITH_OK) {
        fprintf(stderr, "Failed to initialize pith\n");
        return 1;
    }
    
    /* Delegate to the CLI front-end when arguments are given
     * (-V, -p, --help, etc.) */
    if (argc > 1) {
        ret = cli_main(argc, argv);
        pith_shutdown();
        return ret;
    }
    
    printf("Pith-C version %s\n", pith_version_string());
    printf("Ready to help!\n");
    
    /* Main loop (placeholder) */
    char prompt[4096];
    char response[16384];
    
    while (g_running) {
        /* Get prompt */
        printf("\n> ");
        fflush(stdout);
        
        if (!fgets(prompt, sizeof(prompt), stdin)) {
            break;
        }
        
        /* Remove trailing newline */
        size_t len = strlen(prompt);
        if (len > 0 && prompt[len - 1] == '\n') {
            prompt[len - 1] = '\0';
        }
        
        if (strcmp(prompt, "exit") == 0 || strcmp(prompt, "quit") == 0) {
            break;
        }
        
        if (strlen(prompt) == 0) {
            continue;
        }
        
        /* Create session and agent */
        pith_session_t *session = pith_session_new(NULL, "Interactive Session");
        pith_agent_t *agent = pith_agent_new(session);
        
        if (session == NULL || agent == NULL) {
            fprintf(stderr, "Failed to create session/agent\n");
            pith_session_free(session);
            pith_agent_free(agent);
            break;
        }
        
        /* Run agent */
        ret = pith_agent_run(agent, prompt);
        if (ret != PITH_OK) {
            fprintf(stderr, "Failed to run agent: %s\n",
                    pith_error_message(ret));
            pith_session_free(session);
            pith_agent_free(agent);
            continue;
        }
        
        /* Get response */
        ret = pith_agent_get_response(agent, response, sizeof(response), NULL);
        if (ret == PITH_OK) {
            printf("\n%s", response);
        }
        
        pith_session_free(session);
        pith_agent_free(agent);
    }
    
    /* Cleanup */
    pith_shutdown();
    
    printf("Goodbye!\n");
    return 0;
}
