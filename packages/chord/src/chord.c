#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pi/chord/pi_chord.h"
#include "pi/base/pi_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static char *decode_token(const char *start, size_t len) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    for (size_t i = 0; i < len; ++i) {
        if (start[i] == '~' && i + 1 < len) {
            if (start[i + 1] == '1') { pi_buf_append_char(&buf, '/'); i++; continue; }
            if (start[i + 1] == '0') { pi_buf_append_char(&buf, '~'); i++; continue; }
        }
        pi_buf_append_char(&buf, start[i]);
    }
    return pi_buf_steal(&buf);
}

pi_json *pi_chord_json_pointer_get(const pi_json *root, const char *path) {
    if (root == NULL) return NULL;
    if (path == NULL || path[0] == '\0') return pi_json_copy(root);
    if (path[0] != '/') return NULL;
    const pi_json *current = root;
    const char *p = path + 1;
    while (*p != '\0') {
        const char *start = p;
        while (*p != '\0' && *p != '/') p++;
        char *token = decode_token(start, (size_t)(p - start));
        if (current->type == PI_JSON_OBJECT) {
            current = pi_json_object_get(current, token);
        } else if (current->type == PI_JSON_ARRAY) {
            char *end = NULL;
            unsigned long index = strtoul(token, &end, 10);
            if (end == token || *end != '\0' || index >= current->u.array.count) current = NULL;
            else current = current->u.array.items[index];
        } else {
            current = NULL;
        }
        free(token);
        if (current == NULL) return NULL;
        if (*p == '/') p++;
    }
    return pi_json_copy(current);
}

static pi_json *pointer_set_recursive(pi_json *current, const char *p, const pi_json *value) {
    if (*p == '\0') return value != NULL ? pi_json_copy(value) : pi_json_new_null();
    if (*p != '/') return current;
    p++;
    const char *start = p;
    while (*p != '\0' && *p != '/') p++;
    char *token = decode_token(start, (size_t)(p - start));
    const char *rest = p;
    if (current == NULL) current = pi_json_new_object();
    if (current->type == PI_JSON_ARRAY) {
        char *end = NULL;
        unsigned long index = strtoul(token, &end, 10);
        if (end != token && *end == '\0') {
            while (current->u.array.count <= index) pi_json_array_push(current, pi_json_new_null());
            pi_json *updated = pointer_set_recursive(current->u.array.items[index], rest, value);
            pi_json_free(current->u.array.items[index]);
            current->u.array.items[index] = updated;
        }
    } else if (current->type == PI_JSON_OBJECT) {
        pi_json *child = pi_json_object_get(current, token);
        pi_json *updated = pointer_set_recursive(child, rest, value);
        pi_json_object_set(current, token, updated);
    }
    free(token);
    return current;
}

int pi_chord_json_pointer_set(pi_json *root, const char *path, const pi_json *value) {
    if (root == NULL) return -1;
    if (path == NULL || path[0] != '/') return -1;
    pointer_set_recursive(root, path, value);
    return 0;
}

static int pointer_delete_recursive(pi_json *current, const char *p) {
    if (current == NULL || *p != '/') return -1;
    p++;
    const char *start = p;
    while (*p != '\0' && *p != '/') p++;
    char *token = decode_token(start, (size_t)(p - start));
    int rc = -1;
    if (*p == '\0') {
        if (current->type == PI_JSON_OBJECT) {
            rc = pi_json_object_remove(current, token) ? 0 : -1;
        } else if (current->type == PI_JSON_ARRAY) {
            char *end = NULL;
            unsigned long index = strtoul(token, &end, 10);
            if (end != token && *end == '\0' && index < current->u.array.count) {
                pi_json_free(current->u.array.items[index]);
                for (size_t i = index + 1; i < current->u.array.count; ++i) current->u.array.items[i - 1] = current->u.array.items[i];
                current->u.array.count--;
                rc = 0;
            }
        }
    } else if (current->type == PI_JSON_OBJECT) {
        pi_json *child = pi_json_object_get(current, token);
        rc = pointer_delete_recursive(child, p);
    } else if (current->type == PI_JSON_ARRAY) {
        char *end = NULL;
        unsigned long index = strtoul(token, &end, 10);
        if (end != token && *end == '\0' && index < current->u.array.count) {
            rc = pointer_delete_recursive(current->u.array.items[index], p);
        }
    }
    free(token);
    return rc;
}

int pi_chord_json_pointer_delete(pi_json *root, const char *path) {
    if (root == NULL || path == NULL || path[0] != '/') return -1;
    return pointer_delete_recursive(root, path);
}

typedef struct chord_watcher {
    pi_chord_watch_cb callback;
    void *user_data;
} chord_watcher_t;

struct pi_chord_store {
    char *path;
    pi_json *document;
    long long version;
    chord_watcher_t *watchers;
    size_t watcher_count;
    size_t watcher_cap;
};

static void store_persist(pi_chord_store_t *store) {
    if (store->path != NULL) pi_write_json_file(store->path, store->document);
}

pi_chord_store_t *pi_chord_store_open(const char *path) {
    pi_chord_store_t *store = pi_malloc(sizeof(*store));
    memset(store, 0, sizeof(*store));
    if (path != NULL) {
        store->path = pi_path_absolute(path);
        if (pi_path_exists(store->path)) {
            char *error = NULL;
            pi_json *doc = pi_read_json_file(store->path, &error);
            free(error);
            if (doc != NULL && doc->type == PI_JSON_OBJECT) store->document = doc;
            else pi_json_free(doc);
        }
    }
    if (store->document == NULL) store->document = pi_json_new_object();
    return store;
}

void pi_chord_store_free(pi_chord_store_t *store) {
    if (store == NULL) return;
    free(store->path);
    pi_json_free(store->document);
    free(store->watchers);
    free(store);
}

long long pi_chord_store_version(const pi_chord_store_t *store) {
    return store != NULL ? store->version : 0;
}

pi_json *pi_chord_store_get(const pi_chord_store_t *store, const char *path) {
    if (store == NULL) return NULL;
    return pi_chord_json_pointer_get(store->document, path);
}

int pi_chord_store_apply(pi_chord_store_t *store, const char *path, const pi_json *value, bool deleted) {
    if (store == NULL || path == NULL) return -1;
    if (deleted) pi_chord_json_pointer_delete(store->document, path);
    else if (pi_chord_json_pointer_set(store->document, path, value) != 0) return -1;
    store->version++;
    store_persist(store);
    for (size_t i = 0; i < store->watcher_count; ++i) {
        store->watchers[i].callback(store->version, path, deleted ? NULL : value, store->watchers[i].user_data);
    }
    return 0;
}

int pi_chord_store_set(pi_chord_store_t *store, const char *path, const pi_json *value) {
    return pi_chord_store_apply(store, path, value, false);
}

int pi_chord_store_delete(pi_chord_store_t *store, const char *path) {
    return pi_chord_store_apply(store, path, NULL, true);
}

int pi_chord_store_export(const pi_chord_store_t *store, const char *path, pi_json **out) {
    if (store == NULL || out == NULL) return -1;
    *out = path == NULL || path[0] == '\0' ? pi_json_copy(store->document) : pi_chord_json_pointer_get(store->document, path);
    return *out != NULL ? 0 : -1;
}

int pi_chord_store_import(pi_chord_store_t *store, const pi_json *document) {
    if (store == NULL || document == NULL) return -1;
    pi_json_free(store->document);
    store->document = pi_json_copy(document);
    store->version++;
    store_persist(store);
    return 0;
}

void pi_chord_store_watch(pi_chord_store_t *store, pi_chord_watch_cb callback, void *user_data) {
    if (store == NULL || callback == NULL) return;
    if (store->watcher_count == store->watcher_cap) {
        size_t cap = store->watcher_cap == 0 ? 4 : store->watcher_cap * 2;
        store->watchers = pi_realloc(store->watchers, cap * sizeof(chord_watcher_t));
        store->watcher_cap = cap;
    }
    store->watchers[store->watcher_count].callback = callback;
    store->watchers[store->watcher_count].user_data = user_data;
    store->watcher_count++;
}

typedef struct chord_tx_op {
    char *path;
    pi_json *value;
    bool deleted;
} chord_tx_op_t;

struct pi_chord_tx {
    pi_chord_store_t *store;
    long long expected_version;
    chord_tx_op_t *ops;
    size_t count;
    size_t cap;
    bool finished;
};

pi_chord_tx_t *pi_chord_tx_begin(pi_chord_store_t *store, long long expected_version) {
    if (store == NULL) return NULL;
    pi_chord_tx_t *tx = pi_malloc(sizeof(*tx));
    memset(tx, 0, sizeof(*tx));
    tx->store = store;
    tx->expected_version = expected_version;
    return tx;
}

void pi_chord_tx_free(pi_chord_tx_t *tx) {
    if (tx == NULL) return;
    for (size_t i = 0; i < tx->count; ++i) {
        free(tx->ops[i].path);
        pi_json_free(tx->ops[i].value);
    }
    free(tx->ops);
    free(tx);
}

static void tx_add(pi_chord_tx_t *tx, const char *path, const pi_json *value, bool deleted) {
    if (tx->count == tx->cap) {
        size_t cap = tx->cap == 0 ? 8 : tx->cap * 2;
        tx->ops = pi_realloc(tx->ops, cap * sizeof(chord_tx_op_t));
        tx->cap = cap;
    }
    tx->ops[tx->count].path = pi_strdup(path);
    tx->ops[tx->count].value = value != NULL ? pi_json_copy(value) : NULL;
    tx->ops[tx->count].deleted = deleted;
    tx->count++;
}

int pi_chord_tx_set(pi_chord_tx_t *tx, const char *path, const pi_json *value) {
    if (tx == NULL || tx->finished || path == NULL) return -1;
    tx_add(tx, path, value, false);
    return 0;
}

int pi_chord_tx_delete(pi_chord_tx_t *tx, const char *path) {
    if (tx == NULL || tx->finished || path == NULL) return -1;
    tx_add(tx, path, NULL, true);
    return 0;
}

size_t pi_chord_tx_change_count(const pi_chord_tx_t *tx) {
    return tx != NULL ? tx->count : 0;
}

int pi_chord_tx_commit(pi_chord_tx_t *tx, char **error) {
    if (tx == NULL || tx->finished) return -1;
    if (tx->expected_version >= 0 && tx->store->version != tx->expected_version) {
        if (error != NULL) *error = pi_asprintf("Version conflict: expected %lld, actual %lld",
                                                tx->expected_version, tx->store->version);
        tx->finished = true;
        return -1;
    }
    pi_json *before = pi_json_copy(tx->store->document);
    for (size_t i = 0; i < tx->count; ++i) {
        int rc = tx->ops[i].deleted
            ? pi_chord_json_pointer_delete(tx->store->document, tx->ops[i].path)
            : pi_chord_json_pointer_set(tx->store->document, tx->ops[i].path, tx->ops[i].value);
        if (rc != 0) {
            pi_json_free(tx->store->document);
            tx->store->document = before;
            tx->finished = true;
            if (error != NULL) *error = pi_asprintf("Invalid path: %s", tx->ops[i].path);
            return -1;
        }
    }
    pi_json_free(before);
    tx->store->version++;
    store_persist(tx->store);
    tx->finished = true;
    for (size_t i = 0; i < tx->count; ++i) {
        for (size_t w = 0; w < tx->store->watcher_count; ++w) {
            tx->store->watchers[w].callback(tx->store->version, tx->ops[i].path,
                                            tx->ops[i].deleted ? NULL : tx->ops[i].value,
                                            tx->store->watchers[w].user_data);
        }
    }
    return 0;
}

void pi_chord_tx_rollback(pi_chord_tx_t *tx) {
    if (tx != NULL) tx->finished = true;
}

typedef struct chord_type {
    char *name;
    int version;
    pi_chord_factory_fn factory;
    pi_chord_method_def_t *methods;
    size_t method_count;
    void *user_data;
} chord_type_t;

typedef struct chord_facet {
    char *name;
    pi_chord_register_fn register_fn;
    void *user_data;
    long long generation;
} chord_facet_t;

typedef struct chord_object {
    long long id;
    char *type;
    char *params_key;
    char *principal;
    pi_json *state;
    void *user_data;
    size_t ref_count;
    bool alive;
} chord_object_t;

struct pi_chord_host {
    void *user_data;
    chord_type_t *types;
    size_t type_count;
    size_t type_cap;
    chord_facet_t *facets;
    size_t facet_count;
    size_t facet_cap;
    chord_object_t *objects;
    size_t object_count;
    size_t object_cap;
    long long next_object_id;
    long long closed;
};

pi_chord_host_t *pi_chord_host_new(void *user_data) {
    pi_chord_host_t *host = pi_malloc(sizeof(*host));
    memset(host, 0, sizeof(*host));
    host->user_data = user_data;
    host->next_object_id = 1;
    return host;
}

void pi_chord_host_free(pi_chord_host_t *host) {
    if (host == NULL) return;
    for (size_t i = 0; i < host->type_count; ++i) {
        free(host->types[i].name);
        free(host->types[i].methods);
    }
    free(host->types);
    for (size_t i = 0; i < host->facet_count; ++i) free(host->facets[i].name);
    free(host->facets);
    for (size_t i = 0; i < host->object_count; ++i) {
        free(host->objects[i].type);
        free(host->objects[i].params_key);
        free(host->objects[i].principal);
        pi_json_free(host->objects[i].state);
    }
    free(host->objects);
    free(host);
}

int pi_chord_host_define_type(pi_chord_host_t *host, const char *name, int version,
                              pi_chord_factory_fn factory,
                              const pi_chord_method_def_t *methods, size_t method_count,
                              void *user_data) {
    if (host == NULL || name == NULL) return -1;
    for (size_t i = 0; i < host->type_count; ++i) {
        if (strcmp(host->types[i].name, name) == 0) {
            free(host->types[i].methods);
            host->types[i].version = version;
            host->types[i].factory = factory;
            host->types[i].methods = method_count > 0 ? pi_malloc(method_count * sizeof(pi_chord_method_def_t)) : NULL;
            if (method_count > 0) memcpy(host->types[i].methods, methods, method_count * sizeof(pi_chord_method_def_t));
            host->types[i].method_count = method_count;
            host->types[i].user_data = user_data;
            return 0;
        }
    }
    if (host->type_count == host->type_cap) {
        size_t cap = host->type_cap == 0 ? 8 : host->type_cap * 2;
        host->types = pi_realloc(host->types, cap * sizeof(chord_type_t));
        host->type_cap = cap;
    }
    chord_type_t *type = &host->types[host->type_count++];
    memset(type, 0, sizeof(*type));
    type->name = pi_strdup(name);
    type->version = version;
    type->factory = factory;
    type->methods = method_count > 0 ? pi_malloc(method_count * sizeof(pi_chord_method_def_t)) : NULL;
    if (method_count > 0) memcpy(type->methods, methods, method_count * sizeof(pi_chord_method_def_t));
    type->method_count = method_count;
    type->user_data = user_data;
    return 0;
}

int pi_chord_host_load_facet(pi_chord_host_t *host, const char *name,
                             pi_chord_register_fn register_fn, void *user_data, char **error) {
    if (host == NULL || name == NULL || register_fn == NULL) {
        if (error != NULL) *error = pi_strdup("Invalid facet");
        return -1;
    }
    register_fn(host, user_data);
    for (size_t i = 0; i < host->facet_count; ++i) {
        if (strcmp(host->facets[i].name, name) == 0) {
            host->facets[i].register_fn = register_fn;
            host->facets[i].user_data = user_data;
            host->facets[i].generation++;
            return 0;
        }
    }
    if (host->facet_count == host->facet_cap) {
        size_t cap = host->facet_cap == 0 ? 8 : host->facet_cap * 2;
        host->facets = pi_realloc(host->facets, cap * sizeof(chord_facet_t));
        host->facet_cap = cap;
    }
    chord_facet_t *facet = &host->facets[host->facet_count++];
    facet->name = pi_strdup(name);
    facet->register_fn = register_fn;
    facet->user_data = user_data;
    facet->generation = 1;
    return 0;
}

int pi_chord_host_reload_facet(pi_chord_host_t *host, const char *name,
                               pi_chord_register_fn register_fn, void *user_data, char **error) {
    if (host == NULL || name == NULL || register_fn == NULL) return -1;
    for (size_t i = 0; i < host->facet_count; ++i) {
        if (strcmp(host->facets[i].name, name) == 0) {
            host->facets[i].register_fn = register_fn;
            host->facets[i].user_data = user_data;
            host->facets[i].generation++;
            register_fn(host, user_data);
            return 0;
        }
    }
    return pi_chord_host_load_facet(host, name, register_fn, user_data, error);
}

int pi_chord_host_unload_facet(pi_chord_host_t *host, const char *name, char **error) {
    if (host == NULL || name == NULL) return -1;
    for (size_t i = 0; i < host->facet_count; ++i) {
        if (strcmp(host->facets[i].name, name) == 0) {
            free(host->facets[i].name);
            for (size_t j = i + 1; j < host->facet_count; ++j) host->facets[j - 1] = host->facets[j];
            host->facet_count--;
            return 0;
        }
    }
    if (error != NULL) *error = pi_asprintf("Unknown facet: %s", name);
    return -1;
}

pi_json *pi_chord_host_facets(const pi_chord_host_t *host) {
    pi_json *array = pi_json_new_array();
    if (host == NULL) return array;
    for (size_t i = 0; i < host->facet_count; ++i) {
        pi_json *object = pi_json_new_object();
        pi_json_object_set_cstr(object, "name", host->facets[i].name);
        pi_json_object_set_int(object, "generation", host->facets[i].generation);
        pi_json_array_push(array, object);
    }
    return array;
}

static chord_type_t *find_type(pi_chord_host_t *host, const char *name) {
    for (size_t i = 0; i < host->type_count; ++i) {
        if (strcmp(host->types[i].name, name) == 0) return &host->types[i];
    }
    return NULL;
}

long long pi_chord_host_get(pi_chord_host_t *host, const char *type_name, const pi_json *params,
                            const char *principal, char **error) {
    if (host == NULL || type_name == NULL) return 0;
    chord_type_t *type = find_type(host, type_name);
    if (type == NULL) {
        if (error != NULL) *error = pi_asprintf("Unknown type: %s", type_name);
        return 0;
    }
    char *params_key = params != NULL ? pi_json_dump(params, -1, NULL) : pi_strdup("null");
    const char *principal_key = principal != NULL ? principal : "";
    for (size_t i = 0; i < host->object_count; ++i) {
        chord_object_t *obj = &host->objects[i];
        if (!obj->alive) continue;
        if (strcmp(obj->type, type_name) == 0 && strcmp(obj->params_key, params_key) == 0 &&
            strcmp(obj->principal, principal_key) == 0) {
            obj->ref_count++;
            free(params_key);
            return obj->id;
        }
    }
    pi_json *state = type->factory != NULL ? type->factory(params, type->user_data) : pi_json_new_object();
    if (state == NULL) state = pi_json_new_object();
    if (host->object_count == host->object_cap) {
        size_t cap = host->object_cap == 0 ? 8 : host->object_cap * 2;
        host->objects = pi_realloc(host->objects, cap * sizeof(chord_object_t));
        host->object_cap = cap;
    }
    chord_object_t *obj = &host->objects[host->object_count++];
    memset(obj, 0, sizeof(*obj));
    obj->id = host->next_object_id++;
    obj->type = pi_strdup(type_name);
    obj->params_key = params_key;
    obj->principal = pi_strdup(principal_key);
    obj->state = state;
    obj->user_data = type->user_data;
    obj->ref_count = 1;
    obj->alive = true;
    return obj->id;
}

static chord_object_t *find_object(pi_chord_host_t *host, long long id) {
    for (size_t i = 0; i < host->object_count; ++i) {
        if (host->objects[i].id == id && host->objects[i].alive) return &host->objects[i];
    }
    return NULL;
}

int pi_chord_host_release(pi_chord_host_t *host, long long object_id) {
    chord_object_t *obj = find_object(host, object_id);
    if (obj == NULL) return -1;
    if (obj->ref_count > 0) obj->ref_count--;
    if (obj->ref_count == 0) {
        obj->alive = false;
        pi_json_free(obj->state);
        obj->state = NULL;
    }
    return 0;
}

long long pi_chord_host_ref_count(const pi_chord_host_t *host, long long object_id) {
    for (size_t i = 0; i < host->object_count; ++i) {
        if (host->objects[i].id == object_id && host->objects[i].alive) return (long long)host->objects[i].ref_count;
    }
    return 0;
}

pi_json *pi_chord_host_state(const pi_chord_host_t *host, long long object_id) {
    for (size_t i = 0; i < host->object_count; ++i) {
        if (host->objects[i].id == object_id && host->objects[i].alive) return pi_json_copy(host->objects[i].state);
    }
    return NULL;
}

pi_json *pi_chord_host_call(pi_chord_host_t *host, long long object_id, const char *method,
                            const pi_json *args, char **error) {
    chord_object_t *obj = find_object(host, object_id);
    if (obj == NULL) {
        if (error != NULL) *error = pi_asprintf("Unknown object: %lld", object_id);
        return NULL;
    }
    chord_type_t *type = find_type(host, obj->type);
    if (type == NULL) {
        if (error != NULL) *error = pi_asprintf("Unknown type: %s", obj->type);
        return NULL;
    }
    for (size_t i = 0; i < type->method_count; ++i) {
        if (strcmp(type->methods[i].name, method) == 0 && type->methods[i].callback != NULL) {
            return type->methods[i].callback(args != NULL ? args : NULL, obj->state, obj->user_data);
        }
    }
    if (error != NULL) *error = pi_asprintf("Unknown method: %s", method);
    return NULL;
}

int pi_chord_host_object_count(const pi_chord_host_t *host) {
    if (host == NULL) return 0;
    int count = 0;
    for (size_t i = 0; i < host->object_count; ++i) if (host->objects[i].alive) count++;
    return count;
}

int pi_chord_host_close(pi_chord_host_t *host) {
    if (host == NULL) return 0;
    host->closed = 1;
    return 0;
}

char *pi_chord_format_time(uint64_t epoch_ms, const char *locale) {
    (void)locale;
    time_t seconds = (time_t)(epoch_ms / 1000ULL);
    struct tm tm;
    localtime_r(&seconds, &tm);
    char buffer[64];
    strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M", &tm);
    return pi_strdup(buffer);
}

char *pi_chord_format_number(double value, const char *locale) {
    bool comma = locale != NULL && (pi_str_startswith(locale, "de") || pi_str_startswith(locale, "fr"));
    char buffer[128];
    snprintf(buffer, sizeof(buffer), "%.2f", value);
    char *out = pi_strdup(buffer);
    if (comma) {
        for (char *p = out; *p != '\0'; ++p) {
            if (*p == '.') *p = ',';
            else if (*p == ',') *p = '.';
        }
    }
    return out;
}
