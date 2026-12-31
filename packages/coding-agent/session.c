#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1
#endif

#include "coding_agent.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void session_rewrite(const pi_ca_session_t *session);

struct pi_ca_session {
    bool persist;
    char *path;
    char *id;
    char *cwd;
    char *timestamp;
    char *parent_session;
    char *name;
    char *leaf_id;
    pi_json *header;
    pi_json *entries;
    bool header_written;
};

int pi_ca_session_valid_id(const char *id) {
    if (id == NULL || id[0] == '\0') return 0;
    size_t len = strlen(id);
    if (!isalnum((unsigned char)id[0]) || !isalnum((unsigned char)id[len - 1])) return 0;
    for (size_t i = 0; i < len; ++i) {
        char c = id[i];
        if (!isalnum((unsigned char)c) && c != '.' && c != '_' && c != '-') return 0;
    }
    return 1;
}

char *pi_ca_session_new_id(void) {
    char out[37];
    pi_uuid_v7(out);
    return pi_strdup(out);
}

char *pi_ca_default_agent_dir(void) {
    const char *env = getenv("PI_CODING_AGENT_DIR");
    if (env != NULL && env[0] != '\0') return pi_path_absolute(env);
    char *home = pi_home_dir();
    char *dir = pi_path_join(home, ".pi/agent");
    free(home);
    return dir;
}


static char *encoded_dir(const char *cwd, const char *agent_dir) {
    char *resolved = pi_path_absolute(cwd != NULL ? cwd : ".");
    pi_buf_t buf;
    pi_buf_init(&buf);
    pi_buf_append(&buf, "--");
    const char *p = resolved;
    if (*p == '/') p++;
    for (; *p != '\0'; ++p) {
        if (*p == '/' || *p == '\\' || *p == ':') pi_buf_append_char(&buf, '-');
        else pi_buf_append_char(&buf, *p);
    }
    pi_buf_append(&buf, "--");
    free(resolved);
    char *sessions = pi_path_join(agent_dir, "sessions");
    char *dir = pi_path_join(sessions, pi_buf_cstr(&buf));
    free(sessions);
    pi_buf_free(&buf);
    return dir;
}

char *pi_ca_session_dir_encoded(const char *cwd, const char *agent_dir) {
    return encoded_dir(cwd, agent_dir);
}

char *pi_ca_default_session_dir(const char *cwd, const char *agent_dir) {
    return encoded_dir(cwd, agent_dir);
}

char *pi_ca_session_file_name(const char *timestamp, const char *session_id) {
    char *safe = pi_strdup(timestamp != NULL ? timestamp : "");
    for (char *p = safe; *p != '\0'; ++p) {
        if (*p == ':' || *p == '.') *p = '-';
    }
    char *name = pi_asprintf("%s_%s.jsonl", safe, session_id != NULL ? session_id : "session");
    free(safe);
    return name;
}

static char *entry_new_id(const pi_ca_session_t *session) {
    for (int attempt = 0; attempt < 100; ++attempt) {
        char raw[9];
        pi_random_hex(raw, 4);
        if (pi_ca_session_get_entry(session, raw) == NULL) return pi_strdup(raw);
    }
    char out[37];
    pi_uuid_v7(out);
    return pi_strdup(out);
}

pi_ca_session_t *pi_ca_session_new(const pi_ca_session_options_t *options) {
    pi_ca_session_t *session = pi_malloc(sizeof(*session));
    memset(session, 0, sizeof(*session));
    const char *agent_dir = options != NULL && options->agent_dir != NULL && options->agent_dir[0] != '\0'
        ? options->agent_dir : NULL;
    char *computed_agent_dir = NULL;
    if (agent_dir == NULL) {
        computed_agent_dir = pi_ca_default_agent_dir();
        agent_dir = computed_agent_dir;
    }
    char *cwd = options != NULL && options->cwd != NULL && options->cwd[0] != '\0'
        ? pi_path_absolute(options->cwd) : pi_cwd();
    session->cwd = cwd;
    if (options != NULL && options->session_id != NULL) session->id = pi_strdup(options->session_id);
    else session->id = pi_ca_session_new_id();
    char timestamp[64];
    pi_format_iso_now(timestamp, sizeof(timestamp));
    session->timestamp = pi_strdup(timestamp);
    if (options != NULL && options->parent_session != NULL) session->parent_session = pi_strdup(options->parent_session);
    session->header = pi_json_new_object();
    pi_json_object_set_cstr(session->header, "type", "session");
    pi_json_object_set_int(session->header, "version", PI_SESSION_VERSION);
    pi_json_object_set_cstr(session->header, "id", session->id);
    pi_json_object_set_cstr(session->header, "timestamp", session->timestamp);
    pi_json_object_set_cstr(session->header, "cwd", session->cwd);
    if (session->parent_session != NULL) pi_json_object_set_cstr(session->header, "parentSession", session->parent_session);
    session->entries = pi_json_new_array();
    session->persist = !(options != NULL && options->no_session);
    if (session->persist) {
        if (options != NULL && options->session_path != NULL) {
            session->path = pi_path_absolute(options->session_path);
        } else {
            const char *session_dir = options != NULL && options->session_dir != NULL && options->session_dir[0] != '\0'
                ? options->session_dir : NULL;
            char *computed_dir = NULL;
            if (session_dir == NULL) {
                computed_dir = pi_ca_default_session_dir(session->cwd, agent_dir);
                session_dir = computed_dir;
            }
            char *file_name = pi_ca_session_file_name(session->timestamp, session->id);
            session->path = pi_path_join(session_dir, file_name);
            free(file_name);
            free(computed_dir);
        }
        char *dir = pi_path_dirname(session->path);
        pi_mkdir_p(dir);
        free(dir);
    }
    if (options != NULL && options->name != NULL && options->name[0] != '\0') {
        session->name = pi_strdup(options->name);
        pi_json *entry = pi_json_new_object();
        char *eid = entry_new_id(session);
        pi_json_object_set_cstr(entry, "type", "session_info");
        pi_json_object_set_cstr(entry, "id", eid);
        pi_json_object_set(entry, "parentId", pi_json_new_null());
        char ts[64];
        pi_format_iso_now(ts, sizeof(ts));
        pi_json_object_set_cstr(entry, "timestamp", ts);
        pi_json_object_set_cstr(entry, "name", options->name);
        free(eid);
        pi_json_array_push(session->entries, entry);
        session->leaf_id = pi_strdup(pi_json_value_string(entry, "id", ""));
        if (session->persist && session->path != NULL) {
            session_rewrite(session);
            session->header_written = true;
        }
    }
    free(computed_agent_dir);
    return session;
}

int pi_ca_session_save_header(pi_ca_session_t *session) {
    if (session == NULL || !session->persist || session->path == NULL) return 0;
    char *dir = pi_path_dirname(session->path);
    pi_mkdir_p(dir);
    free(dir);
    char *line = pi_json_dump(session->header, -1, NULL);
    if (line == NULL) return -1;
    pi_buf_t buf;
    pi_buf_init(&buf);
    pi_buf_append(&buf, line);
    pi_buf_append_char(&buf, '\n');
    free(line);
    int rc = pi_write_file(session->path, buf.data, buf.len);
    pi_buf_free(&buf);
    if (rc == 0) session->header_written = true;
    return rc;
}

static void session_rewrite(const pi_ca_session_t *session) {
    if (!session->persist || session->path == NULL) return;
    pi_buf_t buf;
    pi_buf_init(&buf);
    char *line = pi_json_dump(session->header, -1, NULL);
    if (line != NULL) {
        pi_buf_append(&buf, line);
        pi_buf_append_char(&buf, '\n');
        free(line);
    }
    for (size_t i = 0; i < session->entries->u.array.count; ++i) {
        char *entry_line = pi_json_dump(session->entries->u.array.items[i], -1, NULL);
        if (entry_line != NULL) {
            pi_buf_append(&buf, entry_line);
            pi_buf_append_char(&buf, '\n');
            free(entry_line);
        }
    }
    pi_write_file(session->path, buf.data, buf.len);
    pi_buf_free(&buf);
}

pi_ca_session_t *pi_ca_session_load(const char *path, const char *cwd_override) {
    if (path == NULL) return NULL;
    size_t len = 0;
    char *text = pi_read_file(path, &len);
    if (text == NULL) return NULL;
    pi_ca_session_t *session = pi_malloc(sizeof(*session));
    memset(session, 0, sizeof(*session));
    session->persist = true;
    session->header_written = true;
    session->path = pi_path_absolute(path);
    session->entries = pi_json_new_array();
    bool first = true;
    bool header_valid = false;
    int version = 1;
    bool migrated = false;
    pi_json *pending = pi_json_new_array();
    const char *line = text;
    while (*line != '\0') {
        const char *end = strchr(line, '\n');
        size_t line_len = end != NULL ? (size_t)(end - line) : strlen(line);
        if (line_len > 0) {
            char *copy = pi_strndup(line, line_len);
            char *error = NULL;
            pi_json *entry = pi_json_parse(copy, line_len, &error);
            free(copy);
            free(error);
            if (entry != NULL && entry->type == PI_JSON_OBJECT) {
                const char *type = pi_json_value_string(entry, "type", "");
                if (first) {
                    first = false;
                    if (strcmp(type, "session") == 0 && pi_json_has(entry, "id")) {
                        session->header = pi_json_copy(entry);
                        version = (int)pi_json_value_int(entry, "version", 1);
                        header_valid = true;
                        pi_json_free(entry);
                        if (end == NULL) break;
                        line = end + 1;
                        continue;
                    } else {
                        pi_json_free(entry);
                        pi_json_free(pending);
                        free(text);
                        free(session->path);
                        free(session->entries);
                        free(session);
                        return NULL;
                    }
                }
                pi_json_array_push(pending, entry);
            } else {
                pi_json_free(entry);
            }
        }
        if (end == NULL) break;
        line = end + 1;
    }
    free(text);
    if (!header_valid) {
        pi_json_free(pending);
        free(session->path);
        free(session->entries);
        free(session);
        return NULL;
    }
    session->id = pi_strdup(pi_json_value_string(session->header, "id", ""));
    session->timestamp = pi_strdup(pi_json_value_string(session->header, "timestamp", ""));
    session->cwd = pi_strdup(cwd_override != NULL && cwd_override[0] != '\0'
        ? cwd_override : pi_json_value_string(session->header, "cwd", ""));
    const char *parent = pi_json_value_string(session->header, "parentSession", NULL);
    if (parent != NULL && parent[0] != '\0') session->parent_session = pi_strdup(parent);
    if (version < PI_SESSION_VERSION) migrated = true;
    char *previous_id = NULL;
    for (size_t i = 0; i < pending->u.array.count; ++i) {
        pi_json *entry = pending->u.array.items[i];
        const char *type = pi_json_value_string(entry, "type", "");
        if (version == 1) {
            char id_buf[17];
            pi_random_hex(id_buf, 8);
            pi_json_object_set_cstr(entry, "id", id_buf);
            if (previous_id == NULL) pi_json_object_set(entry, "parentId", pi_json_new_null());
            else pi_json_object_set_cstr(entry, "parentId", previous_id);
            if (!pi_json_has(entry, "timestamp")) {
                char ts[64];
                pi_format_iso_now(ts, sizeof(ts));
                pi_json_object_set_cstr(entry, "timestamp", ts);
            }
        }
        if (version < 3 && strcmp(type, "message") == 0) {
            pi_json *message = pi_json_object_get(entry, "message");
            if (message != NULL && message->type == PI_JSON_OBJECT) {
                const char *role = pi_json_value_string(message, "role", "");
                if (strcmp(role, "hookMessage") == 0) {
                    pi_json_object_set_cstr(message, "role", "custom");
                    migrated = true;
                }
            }
        }
        if (strcmp(type, "session_info") == 0) {
            const char *name = pi_json_value_string(entry, "name", NULL);
            if (name != NULL) {
                free(session->name);
                session->name = pi_strdup(name);
            }
        }
        if (strcmp(type, "message") == 0) {
            pi_json *message = pi_json_object_get(entry, "message");
            if (message != NULL && strcmp(pi_json_value_string(message, "role", ""), "custom") == 0) {
                const char *custom_type = pi_json_value_string(message, "customType", NULL);
                if (custom_type != NULL && strcmp(custom_type, "custom") != 0 && migrated) {
                    pi_json_object_set_cstr(entry, "customType", custom_type);
                    pi_json_object_set(entry, "content", pi_json_copy(pi_json_object_get(message, "content")));
                    pi_json_object_set_bool(entry, "display", pi_json_value_bool(message, "display", 1));
                }
            }
        }
        if (pi_json_has(entry, "id")) {
            free(session->leaf_id);
            session->leaf_id = pi_strdup(pi_json_value_string(entry, "id", ""));
            free(previous_id);
            previous_id = pi_strdup(session->leaf_id);
        }
        pi_json_array_push(session->entries, pi_json_copy(entry));
    }
    pi_json_free(pending);
    free(previous_id);
    if (migrated) {
        pi_json_object_set_int(session->header, "version", PI_SESSION_VERSION);
        session_rewrite(session);
    }
    return session;
}

void pi_ca_session_free(pi_ca_session_t *session) {
    if (session == NULL) return;
    free(session->path);
    free(session->id);
    free(session->cwd);
    free(session->timestamp);
    free(session->parent_session);
    free(session->name);
    free(session->leaf_id);
    pi_json_free(session->header);
    pi_json_free(session->entries);
    free(session);
}

const char *pi_ca_session_id(const pi_ca_session_t *session) { return session != NULL && session->id != NULL ? session->id : ""; }
const char *pi_ca_session_path(const pi_ca_session_t *session) { return session != NULL && session->path != NULL ? session->path : ""; }
const char *pi_ca_session_cwd(const pi_ca_session_t *session) { return session != NULL && session->cwd != NULL ? session->cwd : ""; }
const char *pi_ca_session_leaf(const pi_ca_session_t *session) { return session != NULL && session->leaf_id != NULL ? session->leaf_id : ""; }
const char *pi_ca_session_name(const pi_ca_session_t *session) { return session != NULL && session->name != NULL ? session->name : ""; }
const pi_json *pi_ca_session_header(const pi_ca_session_t *session) { return session != NULL ? session->header : NULL; }
const pi_json *pi_ca_session_entries(const pi_ca_session_t *session) { return session != NULL ? session->entries : NULL; }
size_t pi_ca_session_entry_count(const pi_ca_session_t *session) { return session != NULL ? session->entries->u.array.count : 0; }

pi_json *pi_ca_session_get_entry(const pi_ca_session_t *session, const char *id) {
    if (session == NULL || id == NULL) return NULL;
    for (size_t i = 0; i < session->entries->u.array.count; ++i) {
        pi_json *entry = session->entries->u.array.items[i];
        if (strcmp(pi_json_value_string(entry, "id", ""), id) == 0) return entry;
    }
    return NULL;
}

int pi_ca_session_append(pi_ca_session_t *session, pi_json *entry) {
    if (session == NULL || entry == NULL) return -1;
    if (!pi_json_has(entry, "id")) {
        char *id = entry_new_id(session);
        pi_json_object_set_cstr(entry, "id", id);
        free(id);
    }
    if (!pi_json_has(entry, "parentId")) {
        if (session->leaf_id != NULL) pi_json_object_set_cstr(entry, "parentId", session->leaf_id);
        else pi_json_object_set(entry, "parentId", pi_json_new_null());
    }
    if (!pi_json_has(entry, "timestamp")) {
        char ts[64];
        pi_format_iso_now(ts, sizeof(ts));
        pi_json_object_set_cstr(entry, "timestamp", ts);
    }
    const char *id = pi_json_value_string(entry, "id", "");
    free(session->leaf_id);
    session->leaf_id = pi_strdup(id);
    pi_json_array_push(session->entries, entry);
    if (session->persist && session->path != NULL) {
        if (!session->header_written) {
            if (pi_ca_session_save_header(session) != 0) return -1;
        }
        char *line = pi_json_dump(entry, -1, NULL);
        if (line == NULL) return -1;
        pi_buf_t buf;
        pi_buf_init(&buf);
        pi_buf_append(&buf, line);
        pi_buf_append_char(&buf, '\n');
        free(line);
        int rc = pi_append_file(session->path, buf.data, buf.len);
        pi_buf_free(&buf);
        if (rc != 0) return -1;
    }
    return 0;
}

int pi_ca_session_append_message(pi_ca_session_t *session, pi_json *message) {
    if (session == NULL || message == NULL) return -1;
    pi_json *entry = pi_json_new_object();
    pi_json_object_set_cstr(entry, "type", "message");
    pi_json_object_set(entry, "message", pi_json_copy(message));
    int rc = pi_ca_session_append(session, entry);
    if (rc != 0) pi_json_free(entry);
    return rc;
}

int pi_ca_session_append_system_message(pi_ca_session_t *session, const char *content,
                                        const pi_json *sections, const pi_json *tools_added,
                                        const pi_json *tools_removed) {
    pi_json *message = pi_json_new_object();
    pi_json_object_set_cstr(message, "role", "system");
    pi_json_object_set_cstr(message, "content", content != NULL ? content : "");
    if (sections != NULL) pi_json_object_set(message, "sections", pi_json_copy(sections));
    if (tools_added != NULL) pi_json_object_set(message, "toolsAdded", pi_json_copy(tools_added));
    if (tools_removed != NULL) pi_json_object_set(message, "toolsRemoved", pi_json_copy(tools_removed));
    pi_json_object_set_int(message, "timestamp", (long long)pi_now_ms());
    int rc = pi_ca_session_append_message(session, message);
    pi_json_free(message);
    return rc;
}

int pi_ca_session_append_model_change(pi_ca_session_t *session, const char *provider, const char *model_id) {
    pi_json *entry = pi_json_new_object();
    pi_json_object_set_cstr(entry, "type", "model_change");
    pi_json_object_set_cstr(entry, "provider", provider != NULL ? provider : "");
    pi_json_object_set_cstr(entry, "modelId", model_id != NULL ? model_id : "");
    int rc = pi_ca_session_append(session, entry);
    if (rc != 0) pi_json_free(entry);
    return rc;
}

int pi_ca_session_append_thinking_change(pi_ca_session_t *session, const char *level) {
    pi_json *entry = pi_json_new_object();
    pi_json_object_set_cstr(entry, "type", "thinking_level_change");
    pi_json_object_set_cstr(entry, "thinkingLevel", level != NULL ? level : "off");
    int rc = pi_ca_session_append(session, entry);
    if (rc != 0) pi_json_free(entry);
    return rc;
}

int pi_ca_session_append_session_info(pi_ca_session_t *session, const char *name) {
    pi_json *entry = pi_json_new_object();
    pi_json_object_set_cstr(entry, "type", "session_info");
    if (name != NULL) pi_json_object_set_cstr(entry, "name", name);
    int rc = pi_ca_session_append(session, entry);
    if (rc == 0) {
        free(session->name);
        session->name = name != NULL ? pi_strdup(name) : NULL;
    } else pi_json_free(entry);
    return rc;
}

int pi_ca_session_append_custom(pi_ca_session_t *session, const char *custom_type, const pi_json *data) {
    pi_json *entry = pi_json_new_object();
    pi_json_object_set_cstr(entry, "type", "custom");
    pi_json_object_set_cstr(entry, "customType", custom_type != NULL ? custom_type : "");
    if (data != NULL) pi_json_object_set(entry, "data", pi_json_copy(data));
    int rc = pi_ca_session_append(session, entry);
    if (rc != 0) pi_json_free(entry);
    return rc;
}

int pi_ca_session_append_label(pi_ca_session_t *session, const char *target_id, const char *label) {
    pi_json *entry = pi_json_new_object();
    pi_json_object_set_cstr(entry, "type", "label");
    pi_json_object_set_cstr(entry, "targetId", target_id != NULL ? target_id : "");
    if (label != NULL) pi_json_object_set_cstr(entry, "label", label);
    int rc = pi_ca_session_append(session, entry);
    if (rc != 0) pi_json_free(entry);
    return rc;
}

int pi_ca_session_append_compaction(pi_ca_session_t *session, const char *summary,
                                    const char *first_kept_id, long long tokens_before,
                                    const pi_json *usage, const pi_json *details,
                                    const pi_json *system_message) {
    pi_json *entry = pi_json_new_object();
    pi_json_object_set_cstr(entry, "type", "compaction");
    pi_json_object_set_cstr(entry, "summary", summary != NULL ? summary : "");
    pi_json_object_set_cstr(entry, "firstKeptEntryId", first_kept_id != NULL ? first_kept_id : "");
    pi_json_object_set_int(entry, "tokensBefore", tokens_before);
    if (usage != NULL) pi_json_object_set(entry, "usage", pi_json_copy(usage));
    if (details != NULL) pi_json_object_set(entry, "details", pi_json_copy(details));
    if (system_message != NULL) pi_json_object_set(entry, "systemMessage", pi_json_copy(system_message));
    int rc = pi_ca_session_append(session, entry);
    if (rc != 0) pi_json_free(entry);
    return rc;
}

int pi_ca_session_append_branch_summary(pi_ca_session_t *session, const char *from_id,
                                        const char *summary, const pi_json *usage, const pi_json *details) {
    pi_json *entry = pi_json_new_object();
    pi_json_object_set_cstr(entry, "type", "branch_summary");
    pi_json_object_set_cstr(entry, "fromId", from_id != NULL ? from_id : "");
    pi_json_object_set_cstr(entry, "summary", summary != NULL ? summary : "");
    if (usage != NULL) pi_json_object_set(entry, "usage", pi_json_copy(usage));
    if (details != NULL) pi_json_object_set(entry, "details", pi_json_copy(details));
    int rc = pi_ca_session_append(session, entry);
    if (rc != 0) pi_json_free(entry);
    return rc;
}

int pi_ca_session_append_context_edit(pi_ca_session_t *session, const char *target_id,
                                      const pi_json *replacement) {
    pi_json *entry = pi_json_new_object();
    pi_json_object_set_cstr(entry, "type", "context_edit");
    pi_json_object_set_cstr(entry, "targetId", target_id != NULL ? target_id : "");
    pi_json_object_set(entry, "replacement", replacement != NULL ? pi_json_copy(replacement) : pi_json_new_null());
    int rc = pi_ca_session_append(session, entry);
    if (rc != 0) pi_json_free(entry);
    return rc;
}

pi_json *pi_ca_session_active_path(const pi_ca_session_t *session) {
    pi_json *path = pi_json_new_array();
    if (session == NULL || session->entries->u.array.count == 0) return path;
    const char *leaf_id = session->leaf_id;
    if (leaf_id == NULL || leaf_id[0] == '\0') {
        pi_json *last = session->entries->u.array.items[session->entries->u.array.count - 1];
        leaf_id = pi_json_value_string(last, "id", "");
    }
    pi_json *chain = pi_json_new_array();
    const char *current_id = leaf_id;
    while (current_id != NULL && current_id[0] != '\0') {
        pi_json *entry = pi_ca_session_get_entry(session, current_id);
        if (entry == NULL) break;
        pi_json_array_push(chain, pi_json_copy(entry));
        current_id = pi_json_value_string(entry, "parentId", NULL);
    }
    for (size_t i = chain->u.array.count; i > 0; --i) {
        pi_json_array_push(path, pi_json_copy(chain->u.array.items[i - 1]));
    }
    pi_json_free(chain);
    return path;
}

int pi_ca_session_set_leaf(pi_ca_session_t *session, const char *leaf_id) {
    if (session == NULL) return -1;
    if (leaf_id != NULL && leaf_id[0] != '\0' && pi_ca_session_get_entry(session, leaf_id) == NULL) return -1;
    free(session->leaf_id);
    session->leaf_id = leaf_id != NULL ? pi_strdup(leaf_id) : NULL;
    return 0;
}

static pi_json *build_context_messages_internal(const pi_ca_session_t *session) {
    pi_json *path = pi_ca_session_active_path(session);
    pi_json *messages = pi_json_new_array();
    const pi_json *compaction = NULL;
    size_t compaction_index = 0;
    for (size_t i = 0; i < path->u.array.count; ++i) {
        pi_json *entry = path->u.array.items[i];
        if (strcmp(pi_json_value_string(entry, "type", ""), "compaction") == 0) {
            compaction = entry;
            compaction_index = i;
        }
    }
    pi_json *context_entries = pi_json_new_array();
    if (compaction == NULL) {
        for (size_t i = 0; i < path->u.array.count; ++i) pi_json_array_push(context_entries, pi_json_copy(path->u.array.items[i]));
    } else {
        pi_json_array_push(context_entries, pi_json_copy(compaction));
        const char *first_kept = pi_json_value_string(compaction, "firstKeptEntryId", "");
        bool found = false;
        for (size_t i = 0; i < compaction_index; ++i) {
            pi_json *entry = path->u.array.items[i];
            if (strcmp(pi_json_value_string(entry, "id", ""), first_kept) == 0) found = true;
            if (found) {
                if (strcmp(pi_json_value_string(entry, "type", ""), "message") == 0) {
                    pi_json *message = pi_json_object_get(entry, "message");
                    if (message != NULL && strcmp(pi_json_value_string(message, "role", ""), "system") == 0) continue;
                }
                pi_json_array_push(context_entries, pi_json_copy(entry));
            }
        }
        for (size_t i = compaction_index + 1; i < path->u.array.count; ++i) {
            pi_json_array_push(context_entries, pi_json_copy(path->u.array.items[i]));
        }
    }
    pi_json *edits = pi_json_new_object();
    for (size_t i = 0; i < context_entries->u.array.count; ++i) {
        pi_json *entry = context_entries->u.array.items[i];
        if (strcmp(pi_json_value_string(entry, "type", ""), "context_edit") == 0) {
            const char *target = pi_json_value_string(entry, "targetId", "");
            pi_json *replacement = pi_json_object_get(entry, "replacement");
            pi_json_object_set(edits, target, replacement != NULL ? pi_json_copy(replacement) : pi_json_new_null());
        }
    }
    for (size_t i = 0; i < context_entries->u.array.count; ++i) {
        pi_json *entry = context_entries->u.array.items[i];
        const char *type = pi_json_value_string(entry, "type", "");
        const char *entry_id = pi_json_value_string(entry, "id", "");
        bool edited = pi_json_has(edits, entry_id);
        pi_json *replacement = edited ? pi_json_object_get(edits, entry_id) : NULL;
        if (edited && (replacement == NULL || replacement->type == PI_JSON_NULL)) continue;
        if (strcmp(type, "message") == 0) {
            pi_json *message = pi_json_object_get(entry, "message");
            if (message == NULL) continue;
            pi_json *copy = pi_json_copy(message);
            if (edited && replacement != NULL && replacement->type == PI_JSON_OBJECT) {
                pi_json *content = pi_json_object_get(replacement, "content");
                if (content != NULL) pi_json_object_set(copy, "content", pi_json_copy(content));
            }
            const char *role = pi_json_value_string(copy, "role", "");
            if (strcmp(role, "user") == 0 || strcmp(role, "assistant") == 0 || strcmp(role, "toolResult") == 0) {
                if (!pi_json_has(copy, "content")) pi_json_object_set(copy, "content", pi_json_new_array());
            }
            pi_json_array_push(messages, copy);
        } else if (strcmp(type, "custom_message") == 0) {
            pi_json *message = pi_json_new_object();
            pi_json_object_set_cstr(message, "role", "custom");
            pi_json_object_set_cstr(message, "customType", pi_json_value_string(entry, "customType", ""));
            pi_json *content = pi_json_object_get(entry, "content");
            pi_json_object_set(message, "content", content != NULL ? pi_json_copy(content) : pi_json_new_cstr(""));
            pi_json_object_set_bool(message, "display", pi_json_value_bool(entry, "display", 1));
            pi_json *details = pi_json_object_get(entry, "details");
            if (details != NULL) pi_json_object_set(message, "details", pi_json_copy(details));
            pi_json_object_set_int(message, "timestamp", (long long)pi_now_ms());
            pi_json_array_push(messages, message);
        } else if (strcmp(type, "branch_summary") == 0) {
            const char *summary = pi_json_value_string(entry, "summary", "");
            if (summary[0] != '\0') {
                pi_json *message = pi_json_new_object();
                pi_json_object_set_cstr(message, "role", "branchSummary");
                pi_json_object_set_cstr(message, "summary", summary);
                pi_json_object_set_cstr(message, "fromId", pi_json_value_string(entry, "fromId", ""));
                pi_json_object_set_int(message, "timestamp", (long long)pi_now_ms());
                pi_json_array_push(messages, message);
            }
        } else if (strcmp(type, "compaction") == 0 && i == 0) {
            pi_json *system_message = pi_json_object_get(entry, "systemMessage");
            if (system_message != NULL && system_message->type == PI_JSON_OBJECT) {
                pi_json_array_push(messages, pi_json_copy(system_message));
            }
            pi_json *message = pi_json_new_object();
            pi_json_object_set_cstr(message, "role", "compactionSummary");
            pi_json_object_set_cstr(message, "summary", pi_json_value_string(entry, "summary", ""));
            pi_json_object_set_int(message, "tokensBefore", pi_json_value_int(entry, "tokensBefore", 0));
            pi_json_object_set_int(message, "timestamp", (long long)pi_now_ms());
            pi_json_array_push(messages, message);
        }
    }
    pi_json_free(edits);
    pi_json_free(context_entries);
    pi_json_free(path);
    return messages;
}

pi_json *pi_ca_session_context_messages(const pi_ca_session_t *session) {
    if (session == NULL) return pi_json_new_array();
    return build_context_messages_internal(session);
}

static void tree_build_children(const pi_ca_session_t *session, const char *parent_id,
                                pi_json *labels, pi_json *nodes) {
    for (size_t i = 0; i < session->entries->u.array.count; ++i) {
        pi_json *entry = session->entries->u.array.items[i];
        const char *entry_parent = pi_json_value_string(entry, "parentId", "");
        bool match = (parent_id == NULL && entry_parent[0] == '\0');
        if (parent_id != NULL && strcmp(entry_parent, parent_id) == 0) match = true;
        if (!match) continue;
        pi_json *node = pi_json_new_object();
        pi_json_object_set(node, "entry", pi_json_copy(entry));
        const char *id = pi_json_value_string(entry, "id", "");
        pi_json *label = pi_json_object_get(labels, id);
        if (label != NULL && label->type == PI_JSON_OBJECT) {
            pi_json *text = pi_json_object_get(label, "label");
            if (text != NULL) pi_json_object_set(node, "label", pi_json_copy(text));
            pi_json *ts = pi_json_object_get(label, "timestamp");
            if (ts != NULL) pi_json_object_set(node, "labelTimestamp", pi_json_copy(ts));
        }
        pi_json *children = pi_json_new_array();
        /* Entries without an id cannot be referenced as a parent; recursing on
         * an empty id would match the entry against itself forever. */
        if (id[0] != '\0') tree_build_children(session, id, labels, children);
        pi_json_object_set(node, "children", children);
        pi_json_array_push(nodes, node);
    }
}

pi_json *pi_ca_session_get_tree(const pi_ca_session_t *session) {
    pi_json *result = pi_json_new_object();
    pi_json *tree = pi_json_new_array();
    pi_json *labels = pi_json_new_object();
    if (session != NULL) {
        for (size_t i = 0; i < session->entries->u.array.count; ++i) {
            pi_json *entry = session->entries->u.array.items[i];
            if (strcmp(pi_json_value_string(entry, "type", ""), "label") == 0) {
                const char *target = pi_json_value_string(entry, "targetId", "");
                pi_json *label = pi_json_new_object();
                pi_json *text = pi_json_object_get(entry, "label");
                pi_json_object_set(label, "label", text != NULL ? pi_json_copy(text) : pi_json_new_null());
                pi_json_object_set(label, "timestamp", pi_json_copy(pi_json_object_get(entry, "timestamp")));
                pi_json_object_set(labels, target, label);
            }
        }
        pi_json *index = pi_json_new_object();
        for (size_t i = 0; i < session->entries->u.array.count; ++i) {
            pi_json *entry = session->entries->u.array.items[i];
            pi_json_object_set_bool(index, pi_json_value_string(entry, "id", ""), 1);
        }
        tree_build_children(session, NULL, labels, tree);
        for (size_t i = 0; i < session->entries->u.array.count; ++i) {
            pi_json *entry = session->entries->u.array.items[i];
            const char *parent = pi_json_value_string(entry, "parentId", "");
            if (parent[0] != '\0' && !pi_json_has(index, parent)) {
                pi_json *node = pi_json_new_object();
                pi_json_object_set(node, "entry", pi_json_copy(entry));
                pi_json_object_set(node, "children", pi_json_new_array());
                pi_json_array_push(tree, node);
            }
        }
        pi_json_free(index);
    }
    pi_json_object_set(result, "tree", tree);
    if (session != NULL && session->leaf_id != NULL) pi_json_object_set_cstr(result, "leafId", session->leaf_id);
    else pi_json_object_set(result, "leafId", pi_json_new_null());
    pi_json_free(labels);
    return result;
}

pi_ca_session_t *pi_ca_session_fork(const pi_ca_session_t *session, const char *target_cwd,
                            const char *session_dir, const char *agent_dir,
                            const char *session_id, const char *name, char **error) {
    if (session == NULL) {
        if (error != NULL) *error = pi_strdup("No session to fork");
        return NULL;
    }
    pi_ca_session_options_t options;
    memset(&options, 0, sizeof(options));
    options.cwd = target_cwd != NULL ? target_cwd : session->cwd;
    options.session_dir = session_dir;
    options.agent_dir = agent_dir;
    options.session_id = session_id;
    options.parent_session = session->path;
    pi_ca_session_t *forked = pi_ca_session_new(&options);
    for (size_t i = 0; i < session->entries->u.array.count; ++i) {
        pi_json *entry = session->entries->u.array.items[i];
        pi_json_array_push(forked->entries, pi_json_copy(entry));
    }
    free(forked->leaf_id);
    forked->leaf_id = session->leaf_id != NULL ? pi_strdup(session->leaf_id) : NULL;
    if (name != NULL && name[0] != '\0') {
        free(forked->name);
        forked->name = pi_strdup(name);
        pi_json *entry = pi_json_new_object();
        pi_json_object_set_cstr(entry, "type", "session_info");
        pi_json_object_set_cstr(entry, "name", name);
        pi_ca_session_append(forked, entry);
    } else if (session->name != NULL) {
        free(forked->name);
        forked->name = pi_strdup(session->name);
    }
    session_rewrite(forked);
    forked->header_written = true;
    return forked;
}


pi_ca_session_t *pi_ca_session_fork_at(const pi_ca_session_t *session, const char *leaf_id,
                                       const char *session_dir, const char *agent_dir, char **error) {
    if (session == NULL) {
        if (error != NULL) *error = pi_strdup("No session");
        return NULL;
    }
    pi_ca_session_options_t options;
    memset(&options, 0, sizeof(options));
    options.cwd = session->cwd;
    options.session_dir = session_dir;
    options.agent_dir = agent_dir;
    options.no_session = !session->persist;
    options.parent_session = session->path;
    pi_ca_session_t *forked = pi_ca_session_new(&options);
    if (forked == NULL) return NULL;
    if (leaf_id != NULL && leaf_id[0] != '\0') {
        pi_json *chain = pi_json_new_array();
        const char *current_id = leaf_id;
        const pi_json *target = pi_ca_session_get_entry(session, leaf_id);
        if (target == NULL) {
            pi_json_free(chain);
            pi_ca_session_free(forked);
            if (error != NULL) *error = pi_asprintf("Entry not found: %s", leaf_id);
            return NULL;
        }
        while (current_id != NULL && current_id[0] != '\0') {
            pi_json *entry = pi_ca_session_get_entry(session, current_id);
            if (entry == NULL) break;
            pi_json_array_push(chain, pi_json_copy(entry));
            current_id = pi_json_value_string(entry, "parentId", NULL);
        }
        for (size_t i = chain->u.array.count; i > 0; --i) {
            pi_json *entry = chain->u.array.items[i - 1];
            if (strcmp(pi_json_value_string(entry, "type", ""), "label") == 0) continue;
            pi_json_array_push(forked->entries, pi_json_copy(entry));
        }
        free(forked->leaf_id);
        forked->leaf_id = pi_strdup(leaf_id);
        pi_json_free(chain);
        /* ensure leaf exists in copied entries */
        if (pi_ca_session_get_entry(forked, leaf_id) == NULL) {
            const pi_json *last = forked->entries->u.array.count > 0
                ? forked->entries->u.array.items[forked->entries->u.array.count - 1] : NULL;
            free(forked->leaf_id);
            forked->leaf_id = last != NULL ? pi_strdup(pi_json_value_string(last, "id", "")) : NULL;
        }
    }
    session_rewrite(forked);
    forked->header_written = true;
    return forked;
}

int pi_ca_session_append_model_info(pi_ca_session_t *session, const pi_json *assistant_message) {
    (void)session;
    (void)assistant_message;
    return 0;
}

static char *path_read_header_cwd(const char *path) {
    size_t len = 0;
    char *text = pi_read_file(path, &len);
    if (text == NULL) return NULL;
    const char *end = strchr(text, '\n');
    size_t line_len = end != NULL ? (size_t)(end - text) : strlen(text);
    char *line = pi_strndup(text, line_len);
    free(text);
    char *error = NULL;
    pi_json *header = pi_json_parse(line, line_len, &error);
    free(line);
    free(error);
    if (header == NULL) return NULL;
    const char *cwd = pi_json_value_string(header, "cwd", NULL);
    char *result = cwd != NULL ? pi_strdup(cwd) : NULL;
    pi_json_free(header);
    return result;
}

char *pi_ca_session_continue_path(const char *cwd, const char *agent_dir, const char *session_dir) {
    char *default_dir = pi_ca_default_session_dir(cwd, agent_dir);
    bool custom = session_dir != NULL && session_dir[0] != '\0';
    char *dir = custom ? pi_path_absolute(session_dir) : pi_strdup(default_dir);
    DIR *dp = opendir(dir);
    char *best = NULL;
    long long best_time = -1;
    if (dp != NULL) {
        struct dirent *entry;
        while ((entry = readdir(dp)) != NULL) {
            if (!pi_str_endswith(entry->d_name, ".jsonl")) continue;
            char *path = pi_path_join(dir, entry->d_name);
            if (custom) {
                char *header_cwd = path_read_header_cwd(path);
                if (header_cwd == NULL || strcmp(header_cwd, cwd) != 0) {
                    free(header_cwd);
                    free(path);
                    continue;
                }
                free(header_cwd);
            }
            struct stat st;
            if (stat(path, &st) == 0) {
#if defined(__APPLE__)
                long long mtime = (long long)st.st_mtime * 1000LL + (long long)st.st_mtimespec.tv_nsec / 1000000LL;
#elif defined(_WIN32)
                long long mtime = (long long)st.st_mtime * 1000LL;
#else
                long long mtime = (long long)st.st_mtime * 1000LL + (long long)st.st_mtim.tv_nsec / 1000000LL;
#endif
                if (mtime > best_time) {
                    best_time = mtime;
                    free(best);
                    best = pi_strdup(path);
                }
            }
            free(path);
        }
        closedir(dp);
    }
    free(dir);
    free(default_dir);
    return best;
}

static char *match_in_dir(const char *dir, const char *wanted, bool prefix) {
    DIR *dp = opendir(dir);
    if (dp == NULL) return NULL;
    struct dirent *entry;
    char *best = NULL;
    while ((entry = readdir(dp)) != NULL) {
        if (!pi_str_endswith(entry->d_name, ".jsonl")) continue;
        char *path = pi_path_join(dir, entry->d_name);
        size_t len = 0;
        char *text = pi_read_file(path, &len);
        if (text != NULL) {
            const char *end = strchr(text, '\n');
            size_t line_len = end != NULL ? (size_t)(end - text) : strlen(text);
            char *line = pi_strndup(text, line_len);
            free(text);
            char *error = NULL;
            pi_json *header = pi_json_parse(line, line_len, &error);
            free(line);
            free(error);
            if (header != NULL) {
                const char *id = pi_json_value_string(header, "id", "");
                bool match = prefix ? pi_str_startswith(id, wanted) : strcmp(id, wanted) == 0;
                if (match && best == NULL) best = pi_strdup(path);
                pi_json_free(header);
            }
        }
        free(path);
    }
    closedir(dp);
    return best;
}

char *pi_ca_session_find_path(const char *cwd, const char *agent_dir, const char *session_dir,
                              const char *id, char **error) {
    if (id == NULL || id[0] == '\0') {
        if (error != NULL) *error = pi_strdup("Session id is required");
        return NULL;
    }
    if (strchr(id, '/') != NULL || pi_str_endswith(id, ".jsonl") || pi_path_exists(id)) {
        char *abs = pi_path_absolute(id);
        if (pi_path_exists(abs)) return abs;
        free(abs);
    }
    char *default_dir = pi_ca_default_session_dir(cwd, agent_dir);
    const char *dir = session_dir != NULL && session_dir[0] != '\0' ? session_dir : default_dir;
    char *found = match_in_dir(dir, id, false);
    if (found == NULL) found = match_in_dir(dir, id, true);
    if (found == NULL && (session_dir == NULL || session_dir[0] == '\0')) {
        char *sessions = pi_path_join(agent_dir, "sessions");
        DIR *dp = opendir(sessions);
        if (dp != NULL) {
            struct dirent *entry;
            while ((entry = readdir(dp)) != NULL) {
                if (entry->d_name[0] == '.') continue;
                char *sub = pi_path_join(sessions, entry->d_name);
                if (pi_path_is_dir(sub)) {
                    found = match_in_dir(sub, id, false);
                    if (found == NULL) found = match_in_dir(sub, id, true);
                }
                free(sub);
                if (found != NULL) break;
            }
            closedir(dp);
        }
        free(sessions);
    }
    if (found == NULL) {
        char *candidate = pi_path_absolute(id);
        if (pi_path_exists(candidate)) {
            free(default_dir);
            return candidate;
        }
        free(candidate);
        if (error != NULL) *error = pi_asprintf("No session found matching '%s'", id);
    }
    free(default_dir);
    return found;
}

typedef struct session_list_item {
    char *path;
    char *id;
    char *name;
    char *cwd;
    char *parent_session;
    char *first_message;
    char *created_at;
    long long modified;
    size_t message_count;
} session_list_item_t;

static long long session_stat_mtime_ms(const struct stat *st) {
#if defined(_WIN32)
    return (long long)st->st_mtime * 1000LL;
#elif defined(__APPLE__)
    return (long long)st->st_mtimespec.tv_sec * 1000LL + (long long)st->st_mtimespec.tv_nsec / 1000000LL;
#else
    return (long long)st->st_mtim.tv_sec * 1000LL + (long long)st->st_mtim.tv_nsec / 1000000LL;
#endif
}

static int cmp_list_item(const void *a, const void *b) {
    const session_list_item_t *left = a;
    const session_list_item_t *right = b;
    if (left->modified > right->modified) return -1;
    if (left->modified < right->modified) return 1;
    /* Equal filesystem timestamps (coarse mtime granularity) fall back to the
     * session creation timestamp, then the path, so ordering is deterministic
     * across filesystems that return directory entries in arbitrary order. */
    const char *lc = left->created_at != NULL ? left->created_at : "";
    const char *rc = right->created_at != NULL ? right->created_at : "";
    int cmp = strcmp(rc, lc);
    if (cmp != 0) return cmp;
    return strcmp(left->path, right->path);
}

pi_json *pi_ca_session_list(const char *agent_dir, const char *session_dir, bool all_projects) {
    pi_json *result = pi_json_new_array();
    pi_strlist_t dirs;
    pi_strlist_init(&dirs);
    if (session_dir != NULL && session_dir[0] != '\0') {
        pi_strlist_push(&dirs, session_dir);
    } else {
        char *sessions = pi_path_join(agent_dir, "sessions");
        if (all_projects) {
            DIR *dp = opendir(sessions);
            if (dp != NULL) {
                struct dirent *entry;
                while ((entry = readdir(dp)) != NULL) {
                    if (entry->d_name[0] == '.') continue;
                    char *sub = pi_path_join(sessions, entry->d_name);
                    if (pi_path_is_dir(sub)) pi_strlist_push_owned(&dirs, sub);
                    else free(sub);
                }
                closedir(dp);
            }
        }
        free(sessions);
    }
    session_list_item_t *items = NULL;
    size_t item_count = 0;
    size_t item_cap = 0;
    for (size_t d = 0; d < dirs.count; ++d) {
        DIR *dp = opendir(dirs.items[d]);
        if (dp == NULL) continue;
        struct dirent *entry;
        while ((entry = readdir(dp)) != NULL) {
            if (!pi_str_endswith(entry->d_name, ".jsonl")) continue;
            char *path = pi_path_join(dirs.items[d], entry->d_name);
            struct stat st;
            if (stat(path, &st) != 0) { free(path); continue; }
            size_t len = 0;
            char *text = pi_read_file(path, &len);
            if (text == NULL) { free(path); continue; }
            pi_ca_session_t *loaded = pi_ca_session_load(path, NULL);
            if (loaded == NULL) { free(text); free(path); continue; }
            if (item_count == item_cap) {
                size_t cap = item_cap == 0 ? 16 : item_cap * 2;
                items = pi_realloc(items, cap * sizeof(session_list_item_t));
                item_cap = cap;
            }
            session_list_item_t *item = &items[item_count++];
            memset(item, 0, sizeof(*item));
            item->path = path;
            item->id = pi_strdup(pi_ca_session_id(loaded));
            item->name = pi_strdup(pi_ca_session_name(loaded));
            item->cwd = pi_strdup(pi_ca_session_cwd(loaded));
            const pi_json *header = pi_ca_session_header(loaded);
            const char *parent = header != NULL ? pi_json_value_string(header, "parentSession", NULL) : NULL;
            item->parent_session = parent != NULL && parent[0] != '\0' ? pi_strdup(parent) : NULL;
            item->created_at = pi_strdup(loaded->timestamp != NULL ? loaded->timestamp : "");
            item->modified = session_stat_mtime_ms(&st);
            pi_json *messages = pi_ca_session_context_messages(loaded);
            item->message_count = messages->u.array.count;
            for (size_t m = 0; m < messages->u.array.count; ++m) {
                pi_json *msg = messages->u.array.items[m];
                if (strcmp(pi_json_value_string(msg, "role", ""), "user") == 0) {
                    item->first_message = pi_ai_content_text_alloc(pi_json_object_get(msg, "content"));
                    break;
                }
            }
            pi_json_free(messages);
            pi_ca_session_free(loaded);
            free(text);
        }
        closedir(dp);
    }
    if (item_count > 1) qsort(items, item_count, sizeof(session_list_item_t), cmp_list_item);
    for (size_t i = 0; i < item_count; ++i) {
        pi_json *object = pi_json_new_object();
        pi_json_object_set_cstr(object, "path", items[i].path);
        pi_json_object_set_cstr(object, "id", items[i].id);
        pi_json_object_set_cstr(object, "cwd", items[i].cwd);
        if (items[i].name != NULL && items[i].name[0] != '\0') pi_json_object_set_cstr(object, "name", items[i].name);
        if (items[i].parent_session != NULL && items[i].parent_session[0] != '\0') {
            pi_json_object_set_cstr(object, "parentSession", items[i].parent_session);
        }
        if (items[i].first_message != NULL) pi_json_object_set_cstr(object, "firstMessage", items[i].first_message);
        pi_json_object_set_int(object, "messageCount", (long long)items[i].message_count);
        pi_json_object_set_int(object, "modified", items[i].modified);
        pi_json_array_push(result, object);
        free(items[i].path);
        free(items[i].id);
        free(items[i].name);
        free(items[i].cwd);
        free(items[i].parent_session);
        free(items[i].first_message);
        free(items[i].created_at);
    }
    free(items);
    pi_strlist_free(&dirs);
    return result;
}

static void html_escape(pi_buf_t *buf, const char *text) {
    if (text == NULL) return;
    for (const char *p = text; *p != '\0'; ++p) {
        switch (*p) {
            case '&': pi_buf_append(buf, "&amp;"); break;
            case '<': pi_buf_append(buf, "&lt;"); break;
            case '>': pi_buf_append(buf, "&gt;"); break;
            case '"': pi_buf_append(buf, "&quot;"); break;
            default: pi_buf_append_char(buf, *p); break;
        }
    }
}

int pi_ca_session_export_html(const pi_ca_session_t *session, const char *output_path, char **error) {
    if (session == NULL) {
        if (error != NULL) *error = pi_strdup("No session");
        return -1;
    }
    char *dest = NULL;
    if (output_path != NULL && output_path[0] != '\0') {
        dest = pi_path_absolute(output_path);
    } else if (session->path != NULL) {
        size_t len = strlen(session->path);
        char *base = pi_strndup(session->path, len > 6 ? len - 6 : len);
        dest = pi_asprintf("%s.html", base);
        free(base);
    } else {
        char *cwd = pi_cwd();
        dest = pi_asprintf("%s/session-%s.html", cwd, session->id != NULL ? session->id : "export");
        free(cwd);
    }
    pi_buf_t html;
    pi_buf_init(&html);
    pi_buf_append(&html, "<!doctype html><html><head><meta charset=\"utf-8\"><title>Pi session</title>"
                         "<style>body{font-family:system-ui,sans-serif;max-width:900px;margin:2rem auto;padding:0 1rem;line-height:1.5}"
                         ".user{background:#eef;padding:.75rem;border-radius:8px;margin:.75rem 0}"
                         ".assistant{background:#f6f6f6;padding:.75rem;border-radius:8px;margin:.75rem 0}"
                         ".tool{background:#fff7e6;padding:.75rem;border-radius:8px;margin:.75rem 0;font-family:monospace;white-space:pre-wrap}"
                         "pre{white-space:pre-wrap}</style></head><body><h1>Pi Session</h1>");
    pi_buf_append(&html, "<p><strong>ID:</strong> ");
    html_escape(&html, session->id);
    pi_buf_append(&html, "<br><strong>Working directory:</strong> ");
    html_escape(&html, session->cwd);
    pi_buf_append(&html, "</p>");
    pi_json *messages = pi_ca_session_context_messages(session);
    for (size_t i = 0; i < messages->u.array.count; ++i) {
        pi_json *message = messages->u.array.items[i];
        const char *role = pi_json_value_string(message, "role", "message");
        pi_buf_appendf(&html, "<div class=\"%s\"><strong>%s</strong><pre>",
                       strcmp(role, "user") == 0 ? "user" : (strcmp(role, "assistant") == 0 ? "assistant" : "tool"),
                       role);
        pi_json *content = pi_json_object_get(message, "content");
        if (content != NULL && content->type == PI_JSON_STRING) {
            html_escape(&html, content->u.string.ptr);
        } else if (content != NULL && content->type == PI_JSON_ARRAY) {
            for (size_t b = 0; b < content->u.array.count; ++b) {
                pi_json *block = content->u.array.items[b];
                const char *btype = pi_json_value_string(block, "type", "");
                if (strcmp(btype, "text") == 0) {
                    html_escape(&html, pi_json_value_string(block, "text", ""));
                    pi_buf_append_char(&html, '\n');
                } else if (strcmp(btype, "thinking") == 0) {
                    pi_buf_append(&html, "<em>");
                    html_escape(&html, pi_json_value_string(block, "thinking", ""));
                    pi_buf_append(&html, "</em>\n");
                } else if (strcmp(btype, "toolCall") == 0) {
                    pi_buf_append(&html, "toolCall: ");
                    html_escape(&html, pi_json_value_string(block, "name", ""));
                    pi_buf_append_char(&html, '\n');
                } else if (strcmp(btype, "image") == 0) {
                    pi_buf_append(&html, "[image]\n");
                }
            }
        } else if (strcmp(role, "toolResult") == 0) {
            html_escape(&html, pi_json_value_string(message, "toolName", ""));
        } else if (strcmp(role, "compactionSummary") == 0 || strcmp(role, "branchSummary") == 0) {
            html_escape(&html, pi_json_value_string(message, "summary", ""));
        }
        pi_buf_append(&html, "</pre></div>\n");
    }
    pi_json_free(messages);
    pi_buf_append(&html, "</body></html>\n");
    char *dir = pi_path_dirname(dest);
    pi_mkdir_p(dir);
    free(dir);
    int rc = pi_write_file(dest, html.data, html.len);
    pi_buf_free(&html);
    if (rc != 0 && error != NULL) *error = pi_asprintf("Cannot write %s", dest);
    free(dest);
    return rc;
}
