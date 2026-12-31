#include "pi/env/pi_env.h"
#include "pi/base/pi_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); return 1; } } while (0)

int main(void) {
    unsigned char *frame = NULL;
    size_t frame_len = 0;
    const char *payload = "bytes";
    CHECK(pi_env_frame_encode(&frame, &frame_len, 1, 42, "{\"op\":\"hello\"}", 13, payload, 5) == 0, "encode frame");
    uint8_t type = 0;
    uint32_t id = 0;
    char *json = NULL;
    char *out_payload = NULL;
    size_t out_len = 0, consumed = 0;
    CHECK(pi_env_frame_decode(frame, frame_len, &type, &id, &json, &out_payload, &out_len, &consumed) == 1, "decode frame");
    CHECK(type == 1 && id == 42 && out_len == 5 && memcmp(out_payload, "bytes", 5) == 0 && strstr(json, "hello"), "frame fields");
    free(frame); free(json); free(out_payload);
    char temp[] = "/tmp/pi-env-XXXXXX";
    if (mkdtemp(temp) == NULL) { perror("mkdtemp"); return 1; }
    pi_env_t *local = pi_env_local_new(temp);
    char *error = NULL;
    CHECK(pi_env_write_file(local, "dir/a.txt", "hello", 5, false, &error) == 0, "local write");
    char *data = NULL;
    size_t len = 0;
    CHECK(pi_env_read_file(local, "dir/a.txt", &data, &len, &error) == 0 && len == 5 && memcmp(data, "hello", 5) == 0, "local read");
    free(data);
    pi_env_info_t info;
    CHECK(pi_env_stat(local, "dir/a.txt", &info, &error) == 0 && info.exists && info.is_file && info.size == 5, "local stat");
    pi_env_listing_t listing;
    CHECK(pi_env_list_files(local, ".", 100, NULL, &listing, &error) == 0 && listing.count >= 2 && !listing.truncated, "local list");
    pi_env_listing_free(&listing);
#ifdef _WIN32
    const char *argv[] = {"cmd.exe", "/d", "/s", "/c", "echo env-exec", NULL};
#else
    const char *argv[] = {"/bin/sh", "-c", "printf env-exec", NULL};
#endif
    pi_env_exec_result_t exec;
    CHECK(pi_env_exec(local, argv, temp, 5000, NULL, 0, &exec, &error) == 0 && exec.exit_code == 0 && strstr(exec.stdout_data, "env-exec"), "local exec");
    pi_env_exec_result_free(&exec);
    pi_env_free(local);
    const char *daemon_argv[] = {PI_ENV_BINARY, NULL};
    pi_env_client_t *client = pi_env_client_connect(daemon_argv, "testtoken", &error);
    CHECK(client != NULL, "connect daemon");
    pi_json *hello = NULL;
    CHECK(pi_env_client_hello(client, &hello, &error) == 0 && hello != NULL && pi_json_value_int(hello, "protocol", 0) >= 1, "daemon hello");
    pi_json_free(hello);
    pi_env_t *remote = pi_env_remote_new(client, "test", temp);
    CHECK(pi_env_write_file(remote, "remote/b.txt", "remote-data", 11, false, &error) == 0, "remote write");
    data = NULL; len = 0;
    CHECK(pi_env_read_file(remote, "remote/b.txt", &data, &len, &error) == 0 && len == 11 && strcmp(data, "remote-data") == 0, "remote read");
    free(data);
    CHECK(pi_env_list_files(remote, ".", 100, NULL, &listing, &error) == 0 && listing.count >= 1, "remote list");
    pi_env_listing_free(&listing);
    memset(&exec, 0, sizeof(exec));
    CHECK(pi_env_exec(remote, argv, temp, 5000, NULL, 0, &exec, &error) == 0 && exec.exit_code == 0 && strstr(exec.stdout_data, "env-exec"), "remote exec");
    pi_env_exec_result_free(&exec);
    pi_env_free(remote);
    free(error);
    pi_remove_tree(temp);
    printf("env tests passed\n");
    return 0;
}
