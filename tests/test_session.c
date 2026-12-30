/**
 * @file test_session.c
 * @brief Session tests
 */

#include "pith/pith.h"
#include "pith/base/json.h"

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

static int file_has_entry_id(const char *path, const char *wanted_id) {
    char contents[16384];
    if (pith_file_read(path, contents, sizeof(contents), NULL) != PITH_OK) {
        return 0;
    }
    int found = 0;
    char *cursor = contents;
    while (*cursor != '\0') {
        char *line_end = strchr(cursor, '\n');
        if (line_end != NULL) {
            *line_end = '\0';
        }
        char *error = NULL;
        pi_json *entry = pi_json_parse(cursor, strlen(cursor), &error);
        free(error);
        if (entry != NULL) {
            const char *id = NULL;
            size_t id_len = 0U;
            if (pi_json_get_string(entry, "id", &id, &id_len) &&
                id_len == strlen(wanted_id) &&
                memcmp(id, wanted_id, id_len) == 0) {
                found = 1;
            }
            pi_json_free(entry);
        }
        if (found || line_end == NULL) {
            break;
        }
        cursor = line_end + 1;
    }
    return found;
}

static int test_session_fork_full_history(void) {
    const char *source_path = "test-session-branches.jsonl";
    const char *fork_path = "test-session-full-fork.jsonl";
    const char *fixture =
        "{\"type\":\"session\",\"version\":3,\"id\":\"branch-source\","
        "\"timestamp\":\"2026-01-01T00:00:00.000Z\",\"cwd\":\"/tmp\"}\n"
        "{\"type\":\"message\",\"id\":\"root\",\"parentId\":null,"
        "\"timestamp\":\"2026-01-01T00:00:01.000Z\",\"message\":"
        "{\"role\":\"user\",\"content\":\"root\",\"timestamp\":1}}\n"
        "{\"type\":\"message\",\"id\":\"active\",\"parentId\":\"root\","
        "\"timestamp\":\"2026-01-01T00:00:02.000Z\",\"message\":"
        "{\"role\":\"assistant\",\"content\":[{\"type\":\"text\","
        "\"text\":\"active\"}],\"timestamp\":2}}\n"
        "{\"type\":\"message\",\"id\":\"abandoned\",\"parentId\":\"root\","
        "\"timestamp\":\"2026-01-01T00:00:03.000Z\",\"message\":"
        "{\"role\":\"assistant\",\"content\":[{\"type\":\"text\","
        "\"text\":\"abandoned\"}],\"timestamp\":3}}\n";
    pith_file_remove(source_path);
    pith_file_remove(fork_path);
    pith_session_t *source = NULL;
    pith_session_t *forked = NULL;
    int ret = 1;
    if (pith_file_write(source_path, fixture) == PITH_OK) {
        source = pith_session_load(source_path);
    }
    if (source != NULL) {
        forked = pith_session_fork(source, "full-fork", "Full fork");
    }
    if (forked != NULL && pith_session_save(forked, fork_path) == PITH_OK &&
        file_has_entry_id(fork_path, "root") &&
        file_has_entry_id(fork_path, "active") &&
        file_has_entry_id(fork_path, "abandoned")) {
        ret = 0;
    } else {
        fprintf(stderr, "FAIL: Fork did not preserve all stored branches\n");
    }
    pith_session_free(forked);
    pith_session_free(source);
    pith_file_remove(source_path);
    pith_file_remove(fork_path);
    if (ret == 0) {
        printf("PASS: Fork preserves the complete stored history\n");
    }
    return ret;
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
    failures += test_session_fork_full_history();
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
