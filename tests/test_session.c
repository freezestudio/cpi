/**
 * @file test_session.c
 * @brief Session tests
 */

#include "pith/pith.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Test Functions
 * ============================================================================ */

static int test_session_create(void) {
    pith_session_t *session = pith_session_new("test-session-1", "Test Session");
    
    if (session == NULL) {
        fprintf(stderr, "FAIL: Failed to create session\n");
        return 1;
    }
    
    printf("PASS: Session created successfully\n");
    printf("  ID: %s\n", pith_session_get_id(session));
    printf("  Title: %s\n", pith_session_get_title(session));
    
    pith_session_free(session);
    return 0;
}

static int test_session_auto_id(void) {
    pith_session_t *session = pith_session_new(NULL, "Auto ID Session");
    
    if (session == NULL) {
        fprintf(stderr, "FAIL: Failed to create session with auto ID\n");
        return 1;
    }
    
    printf("PASS: Session with auto-generated ID created\n");
    printf("  ID: %s\n", pith_session_get_id(session));
    printf("  Title: %s\n", pith_session_get_title(session));
    
    pith_session_free(session);
    return 0;
}

static int test_session_append(void) {
    pith_session_t *session = pith_session_new("test-append", "Append Test");
    
    if (session == NULL) {
        fprintf(stderr, "FAIL: Failed to create session\n");
        return 1;
    }
    
    int ret = pith_session_append(session, "Hello, pith!");
    if (ret != PITH_OK) {
        fprintf(stderr, "FAIL: Failed to append content\n");
        pith_session_free(session);
        return 1;
    }
    
    ret = pith_session_append(session, " How are you?");
    if (ret != PITH_OK) {
        fprintf(stderr, "FAIL: Failed to append more content\n");
        pith_session_free(session);
        return 1;
    }
    
    printf("PASS: Content appended successfully\n");
    
    pith_session_free(session);
    return 0;
}

static int test_session_set_title(void) {
    pith_session_t *session = pith_session_new("test-title", "Old Title");
    
    if (session == NULL) {
        fprintf(stderr, "FAIL: Failed to create session\n");
        return 1;
    }
    
    int ret = pith_session_set_title(session, "New Title");
    if (ret != PITH_OK) {
        fprintf(stderr, "FAIL: Failed to set title\n");
        pith_session_free(session);
        return 1;
    }
    
    printf("PASS: Title changed successfully\n");
    
    pith_session_free(session);
    return 0;
}

static int test_session_fork(void) {
    pith_session_t *session = pith_session_new("test-fork-source", "Source");
    pith_session_t *forked = pith_session_fork(session, "fork-1", "Forked");
    
    if (session == NULL) {
        fprintf(stderr, "FAIL: Failed to create source session\n");
        return 1;
    }
    
    if (forked == NULL) {
        fprintf(stderr, "FAIL: Failed to create forked session\n");
        pith_session_free(session);
        return 1;
    }
    
    printf("PASS: Session forked successfully\n");
    printf("  Source ID: %s\n", pith_session_get_id(session));
    printf("  Forked ID: %s\n", pith_session_get_id(forked));
    
    pith_session_free(session);
    pith_session_free(forked);
    return 0;
}

static int test_session_persistence(void) {
    const char *path = "test-session-persist.jsonl";
    const char *fork_path = "test-session-fork-persist.jsonl";
    pith_file_remove(path);
    pith_file_remove(fork_path);

    pith_session_t *session = pith_session_new("persist-id", "Persist \"title\"");
    if (session == NULL ||
        pith_session_append_message(session, "user", "a\"b\\c\n") != PITH_OK ||
        pith_session_append_message(session, "assistant", "response") != PITH_OK ||
        pith_session_save(session, path) != PITH_OK) {
        fprintf(stderr, "FAIL: Could not save session\n");
        pith_session_free(session);
        return 1;
    }
    pith_session_free(session);

    session = pith_session_load(path);
    if (session == NULL || strcmp(pith_session_get_id(session), "persist-id") != 0 ||
        strcmp(pith_session_get_title(session), "Persist \"title\"") != 0 ||
        pith_session_message_count(session) != 2U) {
        fprintf(stderr, "FAIL: Could not reload session metadata/messages\n");
        pith_session_free(session);
        pith_file_remove(path);
        return 1;
    }
    char *role = NULL;
    char *content = NULL;
    if (pith_session_get_message(session, 0U, &role, &content) != PITH_OK ||
        strcmp(role, "user") != 0 || strcmp(content, "a\"b\\c\n") != 0) {
        fprintf(stderr, "FAIL: Escaped message did not round-trip\n");
        free(role);
        free(content);
        pith_session_free(session);
        pith_file_remove(path);
        return 1;
    }
    free(role);
    free(content);

    pith_session_t *forked = pith_session_fork(session, "fork-id", "Forked");
    if (forked == NULL || pith_session_message_count(forked) != 2U ||
        pith_session_append_message(forked, "user", "branch") != PITH_OK ||
        pith_session_save(forked, fork_path) != PITH_OK) {
        fprintf(stderr, "FAIL: Could not fork/save session\n");
        pith_session_free(forked);
        pith_session_free(session);
        pith_file_remove(path);
        return 1;
    }
    pith_session_free(forked);
    forked = pith_session_load(fork_path);
    if (forked == NULL || pith_session_message_count(forked) != 3U) {
        fprintf(stderr, "FAIL: Could not reload forked session\n");
        pith_session_free(forked);
        pith_session_free(session);
        pith_file_remove(path);
        pith_file_remove(fork_path);
        return 1;
    }
    pith_session_free(forked);
    pith_session_free(session);
    pith_file_remove(path);
    pith_file_remove(fork_path);
    printf("PASS: JSONL persistence, escaping, and fork round-trip\n");
    return 0;
}

/* ============================================================================
 * Test Runner
 * ============================================================================ */

static int run_tests(void) {
    int failures = 0;
    
    printf("Running session tests...\n\n");
    
    failures += test_session_create();
    failures += test_session_auto_id();
    failures += test_session_append();
    failures += test_session_set_title();
    failures += test_session_fork();
    failures += test_session_persistence();
    
    printf("\n");
    if (failures == 0) {
        printf("All session tests passed!\n");
    } else {
        printf("%d session test(s) failed!\n", failures);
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
