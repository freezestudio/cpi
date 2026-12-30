#include "pi/chord/pi_chord.h"
#include "pi/base/pi_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); return 1; } } while (0)

typedef struct { int total; } calc_data_t;

static pi_json *calc_factory(const pi_json *params, void *user) {
    (void)params;
    calc_data_t *data = user;
    pi_json *state = pi_json_new_object();
    pi_json_object_set_int(state, "value", data != NULL ? data->total : 0);
    return state;
}

static pi_json *calc_add(const pi_json *args, pi_json *state, void *user) {
    (void)user;
    long long amount = pi_json_value_int(args, "amount", 1);
    long long value = pi_json_value_int(state, "value", 0) + amount;
    pi_json_object_set_int(state, "value", value);
    pi_json *result = pi_json_new_object();
    pi_json_object_set_int(result, "value", value);
    return result;
}

static void register_facet(pi_chord_host_t *host, void *user) {
    int *version = user;
    pi_chord_method_def_t methods[] = {{"add", calc_add}};
    pi_chord_host_define_type(host, "calc", version != NULL ? *version : 1, calc_factory, methods, 1, NULL);
}

static int watch_count = 0;
static int on_watch(long long version, const char *path, const pi_json *value, void *user) {
    (void)version; (void)path; (void)value; (void)user;
    watch_count++;
    return 0;
}

int main(void) {
    char temp[] = "/tmp/pi-chord-XXXXXX";
    if (mkdtemp(temp) == NULL) { perror("mkdtemp"); return 1; }
    char *path = pi_path_join(temp, "store.json");
    pi_chord_store_t *store = pi_chord_store_open(path);
    CHECK(store != NULL, "store open");
    pi_chord_store_watch(store, on_watch, NULL);
    pi_json *v = pi_json_new_object();
    pi_json_object_set_int(v, "a", 1);
    CHECK(pi_chord_store_set(store, "/root", v) == 0, "set root");
    pi_json_free(v);
    CHECK(pi_chord_store_set(store, "/root/b", pi_json_new_int(2)) == 0, "set nested");
    pi_json *got = pi_chord_store_get(store, "/root/b");
    CHECK(got != NULL && got->type == PI_JSON_INT && got->u.integer == 2, "get nested");
    pi_json_free(got);
    CHECK(pi_chord_store_delete(store, "/root/b") == 0 && pi_chord_store_get(store, "/root/b") == NULL, "delete nested");
    long long version = pi_chord_store_version(store);
    pi_chord_tx_t *tx = pi_chord_tx_begin(store, version);
    CHECK(pi_chord_tx_set(tx, "/tx", pi_json_new_cstr("ok")) == 0, "tx set");
    CHECK(pi_chord_tx_commit(tx, NULL) == 0, "tx commit");
    pi_chord_tx_free(tx);
    pi_chord_tx_t *stale = pi_chord_tx_begin(store, version);
    CHECK(pi_chord_tx_commit(stale, NULL) != 0, "stale tx conflict");
    pi_chord_tx_free(stale);
    CHECK(watch_count >= 3, "watchers called");
    pi_json *exported = NULL;
    CHECK(pi_chord_store_export(store, "/tx", &exported) == 0 && exported != NULL && strcmp(exported->u.string.ptr, "ok") == 0, "export");
    pi_json_free(exported);
    pi_chord_store_free(store);
    pi_chord_store_t *reopened = pi_chord_store_open(path);
    pi_json *persisted = pi_chord_store_get(reopened, "/tx");
    CHECK(persisted != NULL && strcmp(persisted->u.string.ptr, "ok") == 0, "persisted");
    pi_json_free(persisted);
    pi_chord_store_free(reopened);
    free(path);
    calc_data_t data = {0};
    pi_chord_host_t *host = pi_chord_host_new(&data);
    int version_gen = 1;
    char *error = NULL;
    CHECK(pi_chord_host_load_facet(host, "calc", register_facet, &version_gen, &error) == 0, "load facet");
    pi_json *params = pi_json_new_object();
    pi_json_object_set_cstr(params, "language", "en");
    long long ref1 = pi_chord_host_get(host, "calc", params, "alice", &error);
    long long ref2 = pi_chord_host_get(host, "calc", params, "alice", &error);
    CHECK(ref1 > 0 && ref1 == ref2 && pi_chord_host_ref_count(host, ref1) == 2, "object refs");
    pi_json *args = pi_json_new_object();
    pi_json_object_set_int(args, "amount", 5);
    pi_json *result = pi_chord_host_call(host, ref1, "add", args, &error);
    CHECK(result != NULL && pi_json_value_int(result, "value", 0) == 5, "method call");
    pi_json_free(result);
    pi_json_free(args);
    pi_json_free(params);
    CHECK(pi_chord_host_reload_facet(host, "calc", register_facet, &version_gen, &error) == 0, "reload facet");
    pi_json *facets = pi_chord_host_facets(host);
    CHECK(pi_json_array_count(facets) == 1, "facets list");
    pi_json_free(facets);
    CHECK(pi_chord_host_release(host, ref1) == 0 && pi_chord_host_ref_count(host, ref1) == 1, "release ref");
    pi_chord_host_free(host);
    free(error);
    pi_remove_tree(temp);
    printf("chord tests passed\n");
    return 0;
}
