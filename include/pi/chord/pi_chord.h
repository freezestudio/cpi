#ifndef PI_CHORD_H
#define PI_CHORD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pi/base/json.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pi_chord_store pi_chord_store_t;
typedef struct pi_chord_tx pi_chord_tx_t;
typedef struct pi_chord_host pi_chord_host_t;

typedef int (*pi_chord_apply_cb)(const char *path, const pi_json *value, bool deleted, void *user_data);
typedef int (*pi_chord_watch_cb)(long long version, const char *path, const pi_json *value, void *user_data);

pi_chord_store_t *pi_chord_store_open(const char *path);
void pi_chord_store_free(pi_chord_store_t *store);
long long pi_chord_store_version(const pi_chord_store_t *store);
pi_json *pi_chord_store_get(const pi_chord_store_t *store, const char *path);
int pi_chord_store_apply(pi_chord_store_t *store, const char *path, const pi_json *value, bool deleted);
int pi_chord_store_set(pi_chord_store_t *store, const char *path, const pi_json *value);
int pi_chord_store_delete(pi_chord_store_t *store, const char *path);
int pi_chord_store_export(const pi_chord_store_t *store, const char *path, pi_json **out);
int pi_chord_store_import(pi_chord_store_t *store, const pi_json *document);
void pi_chord_store_watch(pi_chord_store_t *store, pi_chord_watch_cb callback, void *user_data);

pi_chord_tx_t *pi_chord_tx_begin(pi_chord_store_t *store, long long expected_version);
void pi_chord_tx_free(pi_chord_tx_t *tx);
int pi_chord_tx_set(pi_chord_tx_t *tx, const char *path, const pi_json *value);
int pi_chord_tx_delete(pi_chord_tx_t *tx, const char *path);
size_t pi_chord_tx_change_count(const pi_chord_tx_t *tx);
int pi_chord_tx_commit(pi_chord_tx_t *tx, char **error);
void pi_chord_tx_rollback(pi_chord_tx_t *tx);

typedef pi_json *(*pi_chord_factory_fn)(const pi_json *params, void *user_data);
typedef pi_json *(*pi_chord_method_fn)(const pi_json *args, pi_json *state, void *user_data);
typedef void (*pi_chord_register_fn)(pi_chord_host_t *host, void *user_data);

typedef struct pi_chord_method_def {
    const char *name;
    pi_chord_method_fn callback;
} pi_chord_method_def_t;

pi_chord_host_t *pi_chord_host_new(void *user_data);
void pi_chord_host_free(pi_chord_host_t *host);
int pi_chord_host_define_type(pi_chord_host_t *host, const char *name, int version,
                              pi_chord_factory_fn factory,
                              const pi_chord_method_def_t *methods, size_t method_count,
                              void *user_data);
int pi_chord_host_load_facet(pi_chord_host_t *host, const char *name,
                             pi_chord_register_fn register_fn, void *user_data, char **error);
int pi_chord_host_reload_facet(pi_chord_host_t *host, const char *name,
                               pi_chord_register_fn register_fn, void *user_data, char **error);
int pi_chord_host_unload_facet(pi_chord_host_t *host, const char *name, char **error);
pi_json *pi_chord_host_facets(const pi_chord_host_t *host);
long long pi_chord_host_get(pi_chord_host_t *host, const char *type, const pi_json *params,
                            const char *principal, char **error);
int pi_chord_host_release(pi_chord_host_t *host, long long object_id);
long long pi_chord_host_ref_count(const pi_chord_host_t *host, long long object_id);
pi_json *pi_chord_host_call(pi_chord_host_t *host, long long object_id, const char *method,
                            const pi_json *args, char **error);
pi_json *pi_chord_host_state(const pi_chord_host_t *host, long long object_id);
int pi_chord_host_object_count(const pi_chord_host_t *host);
int pi_chord_host_close(pi_chord_host_t *host);

pi_json *pi_chord_json_pointer_get(const pi_json *root, const char *path);
int pi_chord_json_pointer_set(pi_json *root, const char *path, const pi_json *value);
int pi_chord_json_pointer_delete(pi_json *root, const char *path);
char *pi_chord_format_time(uint64_t epoch_ms, const char *locale);
char *pi_chord_format_number(double value, const char *locale);

#ifdef __cplusplus
}
#endif

#endif
