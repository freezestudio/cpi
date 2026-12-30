/**
 * @file test_config.c
 * @brief Configuration tests
 */

#include "pith/pith.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int test_config_new(void) {
    pith_config_t *config = pith_config_new();
    
    if (config == NULL) {
        fprintf(stderr, "FAIL: Failed to create config\n");
        return 1;
    }
    
    printf("PASS: Config created successfully\n");
    
    pith_config_free(config);
    return 0;
}

static int test_config_set_get(void) {
    pith_config_t *config = pith_config_new();
    
    if (config == NULL) {
        fprintf(stderr, "FAIL: Failed to create config\n");
        return 1;
    }
    
    int ret = pith_config_set(config, "model", "test-model");
    if (ret == PITH_OK) {
        ret = pith_config_set(config, "session_dir", "relative-sessions");
    }
    if (ret != PITH_OK) {
        fprintf(stderr, "FAIL: Failed to set config value\n");
        pith_config_free(config);
        return 1;
    }
    
    char value[256];
    ret = pith_config_get(config, "model", value, sizeof(value));
    if (ret != PITH_OK) {
        fprintf(stderr, "FAIL: Failed to get config value\n");
        pith_config_free(config);
        return 1;
    }
    
    if (strcmp(value, "test-model") != 0) {
        fprintf(stderr, "FAIL: Config value mismatch\n");
        pith_config_free(config);
        return 1;
    }
    ret = pith_config_get(config, "session_dir", value, sizeof(value));
    if (ret != PITH_OK || strcmp(value, "relative-sessions") != 0) {
        fprintf(stderr, "FAIL: Config session_dir value mismatch\n");
        pith_config_free(config);
        return 1;
    }
    
    printf("PASS: Config set/get works\n");
    printf("  Value: %s\n", value);
    
    pith_config_free(config);
    return 0;
}

static int test_config_bool(void) {
    pith_config_t *config = pith_config_new();
    
    if (config == NULL) {
        fprintf(stderr, "FAIL: Failed to create config\n");
        return 1;
    }
    
    bool value = pith_config_get_bool(config, "tool_execution", true);
    if (value != true) {
        fprintf(stderr, "FAIL: Default bool should be true\n");
        pith_config_free(config);
        return 1;
    }
    
    printf("PASS: Config bool works\n");
    
    pith_config_free(config);
    return 0;
}

static int test_config_json_roundtrip(void) {
    char path[128];
    int path_len = snprintf(path, sizeof(path), "pith-config-test-%llu.json",
                            (unsigned long long)pith_get_timestamp_ms());
    if (path_len < 0 || (size_t)path_len >= sizeof(path)) {
        fprintf(stderr, "FAIL: Could not create config test path\n");
        return 1;
    }

    pith_config_t *config = pith_config_new();
    pith_config_t *loaded = NULL;
    pith_config_t *roundtrip = NULL;
    int failed = 0;
    if (config == NULL ||
        pith_config_set(config, "model", "model \"quoted\" \\ slash") != PITH_OK ||
        pith_config_set(config, "session_id", "session-1") != PITH_OK ||
        pith_config_set(config, "session_dir", "sessions/custom") != PITH_OK ||
        pith_config_save(config, path) != PITH_OK) {
        failed = 1;
        goto done;
    }

    loaded = pith_config_load(path);
    char value[256];
    if (loaded == NULL ||
        pith_config_get(loaded, "model", value, sizeof(value)) != PITH_OK ||
        strcmp(value, "model \"quoted\" \\ slash") != 0 ||
        pith_config_get(loaded, "session_id", value, sizeof(value)) != PITH_OK ||
        strcmp(value, "session-1") != 0 ||
        pith_config_get(loaded, "session_dir", value, sizeof(value)) != PITH_OK ||
        strcmp(value, "sessions/custom") != 0) {
        failed = 1;
        goto done;
    }

    /* Whitespace, escaped strings, JSON booleans, and upstream aliases must
     * be parsed as JSON rather than by substring matching. */
    const char *settings =
        "{\n  \"model\": \"foo\\\"bar\",\n"
        "  \"allow_bash\": false,\n"
        "  \"readOnly\": true,\n"
        "  \"debugMode\": true,\n"
        "  \"max_tokens\": 42\n}\n";
    if (pith_file_write(path, settings) != PITH_OK) {
        failed = 1;
        goto done;
    }
    pith_config_free(loaded);
    loaded = pith_config_load(path);
    if (loaded == NULL ||
        pith_config_get(loaded, "model", value, sizeof(value)) != PITH_OK ||
        strcmp(value, "foo\"bar") != 0 ||
        pith_config_get_bool(loaded, "allow_bash", true) ||
        !pith_config_get_bool(loaded, "read_only_mode", false) ||
        !pith_config_get_bool(loaded, "debug_mode", false)) {
        failed = 1;
        goto done;
    }

    if (pith_config_save(loaded, path) != PITH_OK) {
        failed = 1;
        goto done;
    }
    roundtrip = pith_config_load(path);
    if (roundtrip == NULL ||
        pith_config_get(roundtrip, "model", value, sizeof(value)) != PITH_OK ||
        strcmp(value, "foo\"bar") != 0 ||
        pith_config_get_bool(roundtrip, "allow_bash", true) ||
        !pith_config_get_bool(roundtrip, "read_only_mode", false)) {
        failed = 1;
    }
    if (!failed &&
        (pith_config_set(roundtrip, "defaultTools", "[\"grep\",\"+read\"]") != PITH_OK ||
         pith_config_save(roundtrip, path) != PITH_OK)) {
        failed = 1;
    }
    if (!failed) {
        pith_config_free(roundtrip);
        roundtrip = pith_config_load(path);
        if (roundtrip == NULL ||
            pith_config_get(roundtrip, "defaultTools", value, sizeof(value)) != PITH_OK ||
            strcmp(value, "[\"grep\",\"+read\"]") != 0) {
            failed = 1;
        }
    }

done:
    pith_config_free(config);
    pith_config_free(loaded);
    pith_config_free(roundtrip);
    (void)remove(path);
    if (failed) {
        fprintf(stderr, "FAIL: JSON config load/save roundtrip\n");
        return 1;
    }
    printf("PASS: JSON config load/save roundtrip\n");
    return 0;
}

static int run_tests(void) {
    int failures = 0;
    
    printf("Running config tests...\n\n");
    
    failures += test_config_new();
    failures += test_config_set_get();
    failures += test_config_bool();
    failures += test_config_json_roundtrip();
    
    printf("\n");
    if (failures == 0) {
        printf("All config tests passed!\n");
    } else {
        printf("%d config test(s) failed!\n", failures);
    }
    
    return failures;
}

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;
    
    pith_init();
    
    int ret = run_tests();
    
    pith_shutdown();
    return ret;
}
