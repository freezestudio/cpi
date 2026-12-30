#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pi/durable/pi_durable.h"
#include "pi/base/pi_util.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct durable_conversation {
    long long id;
    long long parent_id;
    long long at_entry;
    pi_durable_entry_t *entries;
    size_t entry_count;
    size_t entry_cap;
    long long next_entry_id;
} durable_conversation_t;

typedef struct durable_submission {
    long long id;
    long long conversation_id;
    char *request_id;
    char *content;
    char *status;
    pi_json *result;
    char *error;
} durable_submission_t;

typedef struct durable_observer {
    pi_durable_observer_cb callback;
    void *user_data;
} durable_observer_t;

struct pi_durable {
    char *directory;
    char *log_path;
    int log_fd;
    bool read_only;
    long long seq;
    durable_conversation_t *conversations;
    size_t conversation_count;
    size_t conversation_cap;
    pi_json *documents;
    durable_submission_t *submissions;
    size_t submission_count;
    size_t submission_cap;
    long long next_submission_id;
    pi_durable_task_t *tasks;
    size_t task_count;
    size_t task_cap;
    long long next_task_id;
    durable_observer_t *observers;
    size_t observer_count;
    size_t observer_cap;
};

static void entry_free(pi_durable_entry_t *entry) {
    free(entry->type);
    pi_json_free(entry->data);
    free(entry->timestamp);
    memset(entry, 0, sizeof(*entry));
}

static void task_free(pi_durable_task_t *task) {
    free(task->name);
    free(task->status);
    free(task->phase);
    pi_json_free(task->input);
    pi_json_free(task->output);
    free(task->error);
    pi_json_free(task->checkpoint);
    memset(task, 0, sizeof(*task));
}

static durable_conversation_t *find_conversation(pi_durable_t *durable, long long id, bool create) {
    for (size_t i = 0; i < durable->conversation_count; ++i) {
        if (durable->conversations[i].id == id) return &durable->conversations[i];
    }
    if (!create) return NULL;
    if (durable->conversation_count == durable->conversation_cap) {
        size_t cap = durable->conversation_cap == 0 ? 8 : durable->conversation_cap * 2;
        durable->conversations = pi_realloc(durable->conversations, cap * sizeof(durable_conversation_t));
        durable->conversation_cap = cap;
    }
    durable_conversation_t *conv = &durable->conversations[durable->conversation_count++];
    memset(conv, 0, sizeof(*conv));
    conv->id = id;
    conv->parent_id = 0;
    conv->at_entry = 0;
    conv->next_entry_id = 1;
    return conv;
}

static const durable_conversation_t *find_conversation_const(const pi_durable_t *durable, long long id) {
    for (size_t i = 0; i < durable->conversation_count; ++i) {
        if (durable->conversations[i].id == id) return &durable->conversations[i];
    }
    return NULL;
}

static void conversation_add_entry(durable_conversation_t *conv, const pi_json *entry_json) {
    if (conv->entry_count == conv->entry_cap) {
        size_t cap = conv->entry_cap == 0 ? 16 : conv->entry_cap * 2;
        conv->entries = pi_realloc(conv->entries, cap * sizeof(pi_durable_entry_t));
        conv->entry_cap = cap;
    }
    pi_durable_entry_t *entry = &conv->entries[conv->entry_count++];
    memset(entry, 0, sizeof(*entry));
    entry->id = pi_json_value_int(entry_json, "id", conv->next_entry_id);
    entry->conversation_id = conv->id;
    entry->type = pi_strdup(pi_json_value_string(entry_json, "type", "message"));
    entry->data = pi_json_copy(pi_json_object_get(entry_json, "data"));
    entry->timestamp = pi_strdup(pi_json_value_string(entry_json, "timestamp", ""));
    if (entry->id >= conv->next_entry_id) conv->next_entry_id = entry->id + 1;
}

static durable_submission_t *find_submission(pi_durable_t *durable, long long id) {
    for (size_t i = 0; i < durable->submission_count; ++i) {
        if (durable->submissions[i].id == id) return &durable->submissions[i];
    }
    return NULL;
}

static durable_submission_t *add_submission(pi_durable_t *durable, const pi_json *data) {
    if (durable->submission_count == durable->submission_cap) {
        size_t cap = durable->submission_cap == 0 ? 8 : durable->submission_cap * 2;
        durable->submissions = pi_realloc(durable->submissions, cap * sizeof(durable_submission_t));
        durable->submission_cap = cap;
    }
    durable_submission_t *sub = &durable->submissions[durable->submission_count++];
    memset(sub, 0, sizeof(*sub));
    sub->id = pi_json_value_int(data, "id", durable->next_submission_id);
    sub->conversation_id = pi_json_value_int(data, "conversation", 1);
    sub->request_id = pi_strdup(pi_json_value_string(data, "requestId", ""));
    sub->content = pi_strdup(pi_json_value_string(data, "content", ""));
    sub->status = pi_strdup(pi_json_value_string(data, "status", "pending"));
    sub->result = pi_json_copy(pi_json_object_get(data, "result"));
    sub->error = pi_strdup(pi_json_value_string(data, "error", ""));
    if (sub->id >= durable->next_submission_id) durable->next_submission_id = sub->id + 1;
    return sub;
}

static durable_submission_t *find_submission_by_request(pi_durable_t *durable, const char *request_id) {
    if (request_id == NULL || request_id[0] == '\0') return NULL;
    for (size_t i = 0; i < durable->submission_count; ++i) {
        if (strcmp(durable->submissions[i].request_id, request_id) == 0) return &durable->submissions[i];
    }
    return NULL;
}

static pi_durable_task_t *find_task(pi_durable_t *durable, long long id) {
    for (size_t i = 0; i < durable->task_count; ++i) {
        if (durable->tasks[i].id == id) return &durable->tasks[i];
    }
    return NULL;
}

static pi_durable_task_t *upsert_task(pi_durable_t *durable, const pi_json *data) {
    long long id = pi_json_value_int(data, "id", durable->next_task_id);
    pi_durable_task_t *task = find_task(durable, id);
    if (task == NULL) {
        if (durable->task_count == durable->task_cap) {
            size_t cap = durable->task_cap == 0 ? 8 : durable->task_cap * 2;
            durable->tasks = pi_realloc(durable->tasks, cap * sizeof(pi_durable_task_t));
            durable->task_cap = cap;
        }
        task = &durable->tasks[durable->task_count++];
        memset(task, 0, sizeof(*task));
        task->id = id;
    } else {
        task_free(task);
        task->id = id;
    }
    if (id >= durable->next_task_id) durable->next_task_id = id + 1;
    task->conversation_id = pi_json_value_int(data, "conversation", 1);
    task->name = pi_strdup(pi_json_value_string(data, "name", ""));
    task->status = pi_strdup(pi_json_value_string(data, "status", "pending"));
    task->phase = pi_strdup(pi_json_value_string(data, "phase", ""));
    task->attempts = (int)pi_json_value_int(data, "attempts", 0);
    task->input = pi_json_copy(pi_json_object_get(data, "input"));
    task->output = pi_json_copy(pi_json_object_get(data, "output"));
    const char *error = pi_json_value_string(data, "error", "");
    task->error = error[0] != '\0' ? pi_strdup(error) : NULL;
    task->checkpoint = pi_json_copy(pi_json_object_get(data, "checkpoint"));
    return task;
}

static void apply_commit(pi_durable_t *durable, const pi_json *commit) {
    const char *type = pi_json_value_string(commit, "type", "");
    long long seq = pi_json_value_int(commit, "seq", 0);
    if (seq > durable->seq) durable->seq = seq;
    if (strcmp(type, "conversation") == 0) {
        long long id = pi_json_value_int(commit, "id", 0);
        if (id > 0) {
            durable_conversation_t *conv = find_conversation(durable, id, true);
            conv->parent_id = pi_json_value_int(commit, "parent", 0);
            conv->at_entry = pi_json_value_int(commit, "at", 0);
        }
    } else if (strcmp(type, "entry") == 0) {
        long long conv_id = pi_json_value_int(commit, "conversation", 1);
        durable_conversation_t *conv = find_conversation(durable, conv_id, true);
        pi_json *entry = pi_json_object_get(commit, "entry");
        if (entry != NULL) conversation_add_entry(conv, entry);
    } else if (strcmp(type, "submit") == 0) {
        long long conv_id = pi_json_value_int(commit, "conversation", 1);
        durable_conversation_t *conv = find_conversation(durable, conv_id, true);
        pi_json *entry = pi_json_object_get(commit, "entry");
        if (entry != NULL) conversation_add_entry(conv, entry);
        pi_json *submission = pi_json_object_get(commit, "submission");
        if (submission != NULL) add_submission(durable, submission);
    } else if (strcmp(type, "submission") == 0) {
        pi_json *submission = pi_json_object_get(commit, "submission");
        if (submission != NULL) {
            long long id = pi_json_value_int(submission, "id", 0);
            durable_submission_t *sub = find_submission(durable, id);
            if (sub == NULL) sub = add_submission(durable, submission);
            else {
                free(sub->status);
                sub->status = pi_strdup(pi_json_value_string(submission, "status", "pending"));
                pi_json_free(sub->result);
                sub->result = pi_json_copy(pi_json_object_get(submission, "result"));
                free(sub->error);
                sub->error = pi_strdup(pi_json_value_string(submission, "error", ""));
            }
        }
    } else if (strcmp(type, "document") == 0) {
        const char *name = pi_json_value_string(commit, "name", "");
        pi_json *value = pi_json_object_get(commit, "value");
        if (value == NULL) pi_json_object_remove(durable->documents, name);
        else pi_json_object_set(durable->documents, name, pi_json_copy(value));
    } else if (strcmp(type, "task") == 0) {
        pi_json *task = pi_json_object_get(commit, "task");
        if (task != NULL) upsert_task(durable, task);
    }
}

static void notify_observers(pi_durable_t *durable, const pi_json *commit) {
    for (size_t i = 0; i < durable->observer_count; ++i) {
        durable->observers[i].callback(commit, durable->observers[i].user_data);
    }
}

static int commit_object(pi_durable_t *durable, pi_json *commit) {
    if (durable->read_only) {
        pi_json_free(commit);
        return -1;
    }
    durable->seq++;
    pi_json_object_set_int(commit, "seq", durable->seq);
    char *line = pi_json_dump(commit, -1, NULL);
    if (line == NULL) {
        pi_json_free(commit);
        return -1;
    }
    size_t len = strlen(line);
    (void)len;
    char *with_newline = pi_asprintf("%s\n", line);
    free(line);
    size_t total = strlen(with_newline);
    size_t written = 0;
    int rc = 0;
    while (written < total) {
        ssize_t n = write(durable->log_fd, with_newline + written, total - written);
        if (n < 0) { rc = -1; break; }
        written += (size_t)n;
    }
    if (rc == 0) fsync(durable->log_fd);
    free(with_newline);
    if (rc != 0) {
        pi_json_free(commit);
        return -1;
    }
    apply_commit(durable, commit);
    notify_observers(durable, commit);
    pi_json_free(commit);
    return 0;
}

pi_durable_t *pi_durable_open(const char *directory) {
    pi_durable_t *durable = pi_malloc(sizeof(*durable));
    memset(durable, 0, sizeof(*durable));
    durable->log_fd = -1;
    durable->documents = pi_json_new_object();
    durable->next_submission_id = 1;
    durable->next_task_id = 1;
    durable->read_only = directory == NULL;
    if (directory != NULL) {
        durable->directory = pi_path_absolute(directory);
        pi_mkdir_p(durable->directory);
        durable->log_path = pi_path_join(durable->directory, "session.jsonl");
        if (pi_path_exists(durable->log_path)) {
            size_t len = 0;
            char *text = pi_read_file(durable->log_path, &len);
            if (text != NULL) {
                const char *line = text;
                while (*line != '\0') {
                    const char *end = strchr(line, '\n');
                    size_t line_len = end != NULL ? (size_t)(end - line) : strlen(line);
                    if (line_len > 0) {
                        char *copy = pi_strndup(line, line_len);
                        char *error = NULL;
                        pi_json *commit = pi_json_parse(copy, line_len, &error);
                        free(copy);
                        free(error);
                        if (commit != NULL) apply_commit(durable, commit);
                        pi_json_free(commit);
                    }
                    if (end == NULL) break;
                    line = end + 1;
                }
                free(text);
            }
        }
        durable->log_fd = open(durable->log_path, O_WRONLY | O_CREAT | O_APPEND, 0600);
        if (durable->log_fd < 0) durable->read_only = true;
    }
    if (find_conversation(durable, 1, false) == NULL) {
        find_conversation(durable, 1, true);
    }
    return durable;
}

int pi_durable_flush(pi_durable_t *durable) {
    if (durable == NULL || durable->log_fd < 0) return 0;
    return fsync(durable->log_fd) == 0 ? 0 : -1;
}

void pi_durable_close(pi_durable_t *durable) {
    if (durable == NULL) return;
    if (durable->log_fd >= 0) {
        fsync(durable->log_fd);
        close(durable->log_fd);
    }
    free(durable->directory);
    free(durable->log_path);
    for (size_t i = 0; i < durable->conversation_count; ++i) {
        durable_conversation_t *conv = &durable->conversations[i];
        for (size_t j = 0; j < conv->entry_count; ++j) entry_free(&conv->entries[j]);
        free(conv->entries);
    }
    free(durable->conversations);
    pi_json_free(durable->documents);
    for (size_t i = 0; i < durable->submission_count; ++i) {
        durable_submission_t *sub = &durable->submissions[i];
        free(sub->request_id);
        free(sub->content);
        free(sub->status);
        pi_json_free(sub->result);
        free(sub->error);
    }
    free(durable->submissions);
    for (size_t i = 0; i < durable->task_count; ++i) task_free(&durable->tasks[i]);
    free(durable->tasks);
    free(durable->observers);
    free(durable);
}

bool pi_durable_is_read_only(const pi_durable_t *durable) {
    return durable == NULL || durable->read_only;
}

const char *pi_durable_directory(const pi_durable_t *durable) {
    return durable != NULL && durable->directory != NULL ? durable->directory : "";
}

void pi_durable_watch(pi_durable_t *durable, pi_durable_observer_cb callback, void *user_data) {
    if (durable == NULL || callback == NULL) return;
    if (durable->observer_count == durable->observer_cap) {
        size_t cap = durable->observer_cap == 0 ? 4 : durable->observer_cap * 2;
        durable->observers = pi_realloc(durable->observers, cap * sizeof(durable_observer_t));
        durable->observer_cap = cap;
    }
    durable->observers[durable->observer_count].callback = callback;
    durable->observers[durable->observer_count].user_data = user_data;
    durable->observer_count++;
}

long long pi_durable_conversation_root(pi_durable_t *durable) {
    if (durable == NULL) return 0;
    find_conversation(durable, 1, true);
    return 1;
}

long long pi_durable_conversation_create(pi_durable_t *durable, long long parent_id, long long at_entry) {
    if (durable == NULL) return 0;
    long long id = 1;
    for (size_t i = 0; i < durable->conversation_count; ++i) {
        if (durable->conversations[i].id >= id) id = durable->conversations[i].id + 1;
    }
    pi_json *commit = pi_json_new_object();
    pi_json_object_set_cstr(commit, "type", "conversation");
    pi_json_object_set_int(commit, "id", id);
    pi_json_object_set_int(commit, "parent", parent_id);
    pi_json_object_set_int(commit, "at", at_entry);
    if (commit_object(durable, commit) != 0) return 0;
    durable_conversation_t *conv = find_conversation(durable, id, true);
    if (parent_id > 0) {
        const durable_conversation_t *parent = find_conversation_const(durable, parent_id);
        if (parent != NULL) {
            long long limit = at_entry > 0 ? at_entry : (long long)parent->entry_count;
            for (size_t i = 0; i < parent->entry_count; ++i) {
                if ((long long)parent->entries[i].id > limit) break;
                pi_json *entry = pi_json_new_object();
                pi_json_object_set_int(entry, "id", conv->next_entry_id);
                pi_json_object_set_cstr(entry, "type", parent->entries[i].type);
                pi_json_object_set(entry, "data", parent->entries[i].data != NULL ? pi_json_copy(parent->entries[i].data) : pi_json_new_null());
                pi_json_object_set_cstr(entry, "timestamp", parent->entries[i].timestamp);
                pi_json *copy_commit = pi_json_new_object();
                pi_json_object_set_cstr(copy_commit, "type", "entry");
                pi_json_object_set_int(copy_commit, "conversation", id);
                pi_json_object_set(copy_commit, "entry", entry);
                commit_object(durable, copy_commit);
            }
        }
    }
    return id;
}

int pi_durable_conversation_exists(const pi_durable_t *durable, long long conversation_id) {
    if (durable == NULL) return 0;
    if (conversation_id == 1) return 1;
    return find_conversation_const(durable, conversation_id) != NULL;
}

long long pi_durable_entry_count(const pi_durable_t *durable, long long conversation_id) {
    if (durable == NULL) return 0;
    const durable_conversation_t *conv = find_conversation_const(durable, conversation_id);
    return conv != NULL ? (long long)conv->entry_count : 0;
}

static pi_json *entry_to_json(const pi_durable_entry_t *entry) {
    pi_json *object = pi_json_new_object();
    pi_json_object_set_int(object, "id", entry->id);
    pi_json_object_set_int(object, "seq", entry->seq);
    pi_json_object_set_cstr(object, "type", entry->type);
    pi_json_object_set(object, "data", entry->data != NULL ? pi_json_copy(entry->data) : pi_json_new_null());
    pi_json_object_set_cstr(object, "timestamp", entry->timestamp);
    return object;
}

pi_json *pi_durable_entries(const pi_durable_t *durable, long long conversation_id) {
    pi_json *array = pi_json_new_array();
    if (durable == NULL) return array;
    const durable_conversation_t *conv = find_conversation_const(durable, conversation_id);
    if (conv == NULL) return array;
    for (size_t i = 0; i < conv->entry_count; ++i) {
        pi_json_array_push(array, entry_to_json(&conv->entries[i]));
    }
    return array;
}

pi_json *pi_durable_entries_since(const pi_durable_t *durable, long long conversation_id, long long since_entry) {
    pi_json *array = pi_json_new_array();
    if (durable == NULL) return array;
    const durable_conversation_t *conv = find_conversation_const(durable, conversation_id);
    if (conv == NULL) return array;
    for (size_t i = 0; i < conv->entry_count; ++i) {
        if (conv->entries[i].id > since_entry) pi_json_array_push(array, entry_to_json(&conv->entries[i]));
    }
    return array;
}

const pi_durable_entry_t *pi_durable_entry_at(const pi_durable_t *durable, long long conversation_id, size_t index) {
    if (durable == NULL) return NULL;
    const durable_conversation_t *conv = find_conversation_const(durable, conversation_id);
    if (conv == NULL || index >= conv->entry_count) return NULL;
    return &conv->entries[index];
}

long long pi_durable_append(pi_durable_t *durable, long long conversation_id, const char *type, const pi_json *data) {
    if (durable == NULL || type == NULL) return 0;
    durable_conversation_t *conv = find_conversation(durable, conversation_id, true);
    pi_json *entry = pi_json_new_object();
    pi_json_object_set_int(entry, "id", conv->next_entry_id);
    pi_json_object_set_cstr(entry, "type", type);
    pi_json_object_set(entry, "data", data != NULL ? pi_json_copy(data) : pi_json_new_null());
    char timestamp[64];
    pi_format_iso_now(timestamp, sizeof(timestamp));
    pi_json_object_set_cstr(entry, "timestamp", timestamp);
    pi_json *commit = pi_json_new_object();
    pi_json_object_set_cstr(commit, "type", "entry");
    pi_json_object_set_int(commit, "conversation", conversation_id);
    pi_json_object_set(commit, "entry", entry);
    if (commit_object(durable, commit) != 0) return 0;
    conv = find_conversation(durable, conversation_id, false);
    return conv != NULL && conv->entry_count > 0 ? conv->entries[conv->entry_count - 1].id : 0;
}

pi_json *pi_durable_document_get(const pi_durable_t *durable, const char *name) {
    if (durable == NULL || name == NULL) return NULL;
    return pi_json_copy(pi_json_object_get(durable->documents, name));
}

pi_json *pi_durable_documents(const pi_durable_t *durable) {
    return durable != NULL ? pi_json_copy(durable->documents) : pi_json_new_object();
}

int pi_durable_document_set(pi_durable_t *durable, const char *name, const pi_json *value) {
    if (durable == NULL || name == NULL) return -1;
    pi_json *commit = pi_json_new_object();
    pi_json_object_set_cstr(commit, "type", "document");
    pi_json_object_set_cstr(commit, "name", name);
    if (value != NULL) pi_json_object_set(commit, "value", pi_json_copy(value));
    return commit_object(durable, commit);
}

int pi_durable_document_delete(pi_durable_t *durable, const char *name) {
    if (durable == NULL || name == NULL) return -1;
    pi_json *commit = pi_json_new_object();
    pi_json_object_set_cstr(commit, "type", "document");
    pi_json_object_set_cstr(commit, "name", name);
    return commit_object(durable, commit);
}

long long pi_durable_submit(pi_durable_t *durable, long long conversation_id,
                            const char *content, const char *request_id) {
    if (durable == NULL || content == NULL) return 0;
    durable_submission_t *existing = find_submission_by_request(durable, request_id);
    if (existing != NULL) return existing->id;
    durable_conversation_t *conv = find_conversation(durable, conversation_id, true);
    long long sub_id = durable->next_submission_id++;
    pi_json *entry = pi_json_new_object();
    pi_json_object_set_int(entry, "id", conv->next_entry_id);
    pi_json_object_set_cstr(entry, "type", "pi.user");
    pi_json *data = pi_json_new_object();
    pi_json_object_set_cstr(data, "content", content);
    pi_json_object_set_int(data, "submissionId", sub_id);
    if (request_id != NULL) pi_json_object_set_cstr(data, "requestId", request_id);
    pi_json_object_set(entry, "data", data);
    char timestamp[64];
    pi_format_iso_now(timestamp, sizeof(timestamp));
    pi_json_object_set_cstr(entry, "timestamp", timestamp);
    pi_json *submission = pi_json_new_object();
    pi_json_object_set_int(submission, "id", sub_id);
    pi_json_object_set_int(submission, "conversation", conversation_id);
    pi_json_object_set_cstr(submission, "requestId", request_id != NULL ? request_id : "");
    pi_json_object_set_cstr(submission, "content", content);
    pi_json_object_set_cstr(submission, "status", "pending");
    pi_json *commit = pi_json_new_object();
    pi_json_object_set_cstr(commit, "type", "submit");
    pi_json_object_set_int(commit, "conversation", conversation_id);
    pi_json_object_set(commit, "entry", entry);
    pi_json_object_set(commit, "submission", submission);
    if (commit_object(durable, commit) != 0) return 0;
    return sub_id;
}

long long pi_durable_find_submission_by_request(const pi_durable_t *durable, const char *request_id) {
    if (durable == NULL) return 0;
    for (size_t i = 0; i < durable->submission_count; ++i) {
        if (strcmp(durable->submissions[i].request_id, request_id != NULL ? request_id : "") == 0 &&
            request_id != NULL && request_id[0] != '\0') return durable->submissions[i].id;
    }
    return 0;
}

int pi_durable_submission_complete(pi_durable_t *durable, long long submission_id,
                                   const pi_json *result, bool ok, const char *error) {
    if (durable == NULL) return -1;
    durable_submission_t *sub = find_submission(durable, submission_id);
    if (sub == NULL) return -1;
    pi_json *submission = pi_json_new_object();
    pi_json_object_set_int(submission, "id", sub->id);
    pi_json_object_set_int(submission, "conversation", sub->conversation_id);
    pi_json_object_set_cstr(submission, "requestId", sub->request_id != NULL ? sub->request_id : "");
    pi_json_object_set_cstr(submission, "content", sub->content != NULL ? sub->content : "");
    pi_json_object_set_cstr(submission, "status", ok ? "done" : "failed");
    if (result != NULL) pi_json_object_set(submission, "result", pi_json_copy(result));
    if (error != NULL && error[0] != '\0') pi_json_object_set_cstr(submission, "error", error);
    pi_json *commit = pi_json_new_object();
    pi_json_object_set_cstr(commit, "type", "submission");
    pi_json_object_set(commit, "submission", submission);
    return commit_object(durable, commit);
}

pi_json *pi_durable_submissions(const pi_durable_t *durable, long long conversation_id) {
    pi_json *array = pi_json_new_array();
    if (durable == NULL) return array;
    for (size_t i = 0; i < durable->submission_count; ++i) {
        durable_submission_t *sub = &durable->submissions[i];
        if (conversation_id > 0 && sub->conversation_id != conversation_id) continue;
        pi_json *object = pi_json_new_object();
        pi_json_object_set_int(object, "id", sub->id);
        pi_json_object_set_int(object, "conversation", sub->conversation_id);
        pi_json_object_set_cstr(object, "requestId", sub->request_id != NULL ? sub->request_id : "");
        pi_json_object_set_cstr(object, "content", sub->content != NULL ? sub->content : "");
        pi_json_object_set_cstr(object, "status", sub->status != NULL ? sub->status : "pending");
        if (sub->result != NULL) pi_json_object_set(object, "result", pi_json_copy(sub->result));
        if (sub->error != NULL) pi_json_object_set_cstr(object, "error", sub->error);
        pi_json_array_push(array, object);
    }
    return array;
}

long long pi_durable_task_create(pi_durable_t *durable, long long conversation_id,
                                 const char *name, const pi_json *input) {
    if (durable == NULL || name == NULL) return 0;
    long long id = durable->next_task_id++;
    pi_json *task = pi_json_new_object();
    pi_json_object_set_int(task, "id", id);
    pi_json_object_set_int(task, "conversation", conversation_id);
    pi_json_object_set_cstr(task, "name", name);
    pi_json_object_set_cstr(task, "status", "pending");
    pi_json_object_set_cstr(task, "phase", "");
    pi_json_object_set_int(task, "attempts", 0);
    if (input != NULL) pi_json_object_set(task, "input", pi_json_copy(input));
    pi_json *commit = pi_json_new_object();
    pi_json_object_set_cstr(commit, "type", "task");
    pi_json_object_set(commit, "task", task);
    if (commit_object(durable, commit) != 0) return 0;
    return id;
}

static pi_json *task_to_json(const pi_durable_task_t *task) {
    pi_json *object = pi_json_new_object();
    pi_json_object_set_int(object, "id", task->id);
    pi_json_object_set_int(object, "conversation", task->conversation_id);
    pi_json_object_set_cstr(object, "name", task->name != NULL ? task->name : "");
    pi_json_object_set_cstr(object, "status", task->status != NULL ? task->status : "pending");
    pi_json_object_set_cstr(object, "phase", task->phase != NULL ? task->phase : "");
    pi_json_object_set_int(object, "attempts", task->attempts);
    if (task->input != NULL) pi_json_object_set(object, "input", pi_json_copy(task->input));
    if (task->output != NULL) pi_json_object_set(object, "output", pi_json_copy(task->output));
    if (task->error != NULL) pi_json_object_set_cstr(object, "error", task->error);
    if (task->checkpoint != NULL) pi_json_object_set(object, "checkpoint", pi_json_copy(task->checkpoint));
    return object;
}

int pi_durable_task_update(pi_durable_t *durable, long long task_id,
                           const char *status, const char *phase,
                           const pi_json *output, const char *error,
                           const pi_json *checkpoint) {
    pi_durable_task_t *task = find_task(durable, task_id);
    if (task == NULL) return -1;
    pi_json *json = task_to_json(task);
    if (status != NULL) pi_json_object_set_cstr(json, "status", status);
    if (phase != NULL) pi_json_object_set_cstr(json, "phase", phase);
    if (output != NULL) pi_json_object_set(json, "output", pi_json_copy(output));
    if (error != NULL) pi_json_object_set_cstr(json, "error", error);
    if (checkpoint != NULL) pi_json_object_set(json, "checkpoint", pi_json_copy(checkpoint));
    pi_json *commit = pi_json_new_object();
    pi_json_object_set_cstr(commit, "type", "task");
    pi_json_object_set(commit, "task", json);
    return commit_object(durable, commit);
}

int pi_durable_task_increment_attempt(pi_durable_t *durable, long long task_id, const char *phase) {
    pi_durable_task_t *task = find_task(durable, task_id);
    if (task == NULL) return -1;
    pi_json *json = task_to_json(task);
    pi_json_object_set_int(json, "attempts", task->attempts + 1);
    if (phase != NULL) pi_json_object_set_cstr(json, "phase", phase);
    pi_json_object_set_cstr(json, "status", "running");
    pi_json *commit = pi_json_new_object();
    pi_json_object_set_cstr(commit, "type", "task");
    pi_json_object_set(commit, "task", json);
    return commit_object(durable, commit);
}

pi_json *pi_durable_task_get(const pi_durable_t *durable, long long task_id) {
    if (durable == NULL) return NULL;
    for (size_t i = 0; i < durable->task_count; ++i) {
        if (durable->tasks[i].id == task_id) return task_to_json(&durable->tasks[i]);
    }
    return NULL;
}

pi_json *pi_durable_tasks(const pi_durable_t *durable, long long conversation_id, bool only_open) {
    pi_json *array = pi_json_new_array();
    if (durable == NULL) return array;
    for (size_t i = 0; i < durable->task_count; ++i) {
        const pi_durable_task_t *task = &durable->tasks[i];
        if (conversation_id > 0 && task->conversation_id != conversation_id) continue;
        if (only_open && task->status != NULL && (strcmp(task->status, "done") == 0 || strcmp(task->status, "failed") == 0)) continue;
        pi_json_array_push(array, task_to_json(task));
    }
    return array;
}

int pi_durable_task_resume_attempts(pi_durable_t *durable, long long task_id) {
    pi_durable_task_t *task = find_task(durable, task_id);
    if (task == NULL) return -1;
    return task->attempts;
}

pi_json *pi_durable_usage_totals(const pi_durable_t *durable, long long conversation_id) {
    pi_json *totals = pi_json_new_object();
    long long input = 0, output = 0, cache_read = 0, cache_write = 0, total = 0;
    double cost = 0;
    if (durable != NULL) {
        const durable_conversation_t *conv = find_conversation_const(durable, conversation_id);
        if (conv != NULL) {
            for (size_t i = 0; i < conv->entry_count; ++i) {
                const pi_durable_entry_t *entry = &conv->entries[i];
                if (entry->data == NULL || entry->data->type != PI_JSON_OBJECT) continue;
                pi_json *usage = pi_json_object_get(entry->data, "usage");
                if (usage == NULL || usage->type != PI_JSON_OBJECT) continue;
                input += pi_json_value_int(usage, "input", 0);
                output += pi_json_value_int(usage, "output", 0);
                cache_read += pi_json_value_int(usage, "cacheRead", 0);
                cache_write += pi_json_value_int(usage, "cacheWrite", 0);
                total += pi_json_value_int(usage, "totalTokens", 0);
                pi_json *cost_obj = pi_json_object_get(usage, "cost");
                if (cost_obj != NULL) cost += pi_json_value_double(cost_obj, "total", 0);
            }
        }
    }
    pi_json_object_set_int(totals, "input", input);
    pi_json_object_set_int(totals, "output", output);
    pi_json_object_set_int(totals, "cacheRead", cache_read);
    pi_json_object_set_int(totals, "cacheWrite", cache_write);
    pi_json_object_set_int(totals, "total", total > 0 ? total : input + output + cache_read + cache_write);
    pi_json_object_set_double(totals, "cost", cost);
    return totals;
}

pi_json *pi_durable_transcript(const pi_durable_t *durable, long long conversation_id) {
    pi_json *messages = pi_json_new_array();
    if (durable == NULL) return messages;
    const durable_conversation_t *conv = find_conversation_const(durable, conversation_id);
    if (conv == NULL) return messages;
    long long first_kept = 0;
    const pi_durable_entry_t *latest_compaction = NULL;
    for (size_t i = 0; i < conv->entry_count; ++i) {
        if (strcmp(conv->entries[i].type, "pi.compaction") == 0) {
            latest_compaction = &conv->entries[i];
            pi_json *data = conv->entries[i].data;
            if (data != NULL) first_kept = pi_json_value_int(data, "firstKeptEntryId", 0);
        }
    }
    if (latest_compaction != NULL) {
        pi_json *summary_msg = pi_json_new_object();
        pi_json_object_set_cstr(summary_msg, "role", "user");
        const char *summary = pi_json_value_string(latest_compaction->data, "summary", "");
        char *text = pi_asprintf("[Compaction summary]\n%s", summary);
        pi_json_object_set_cstr(summary_msg, "content", text);
        free(text);
        pi_json_array_push(messages, summary_msg);
    }
    for (size_t i = 0; i < conv->entry_count; ++i) {
        const pi_durable_entry_t *entry = &conv->entries[i];
        if (latest_compaction != NULL) {
            if (entry == latest_compaction) continue;
            if (entry->id < first_kept) continue;
        }
        pi_json *data = entry->data;
        if (strcmp(entry->type, "pi.user") == 0) {
            pi_json *msg = pi_json_new_object();
            pi_json_object_set_cstr(msg, "role", "user");
            pi_json_object_set_cstr(msg, "content", pi_json_value_string(data, "content", ""));
            pi_json_object_set_int(msg, "timestamp", pi_now_ms());
            pi_json_array_push(messages, msg);
        } else if (strcmp(entry->type, "pi.assistant") == 0) {
            pi_json *msg = pi_json_copy(data);
            if (msg == NULL) continue;
            if (!pi_json_has(msg, "role")) pi_json_object_set_cstr(msg, "role", "assistant");
            pi_json_array_push(messages, msg);
        } else if (strcmp(entry->type, "pi.tool-result") == 0) {
            pi_json *msg = pi_json_copy(data);
            if (msg == NULL) continue;
            if (!pi_json_has(msg, "role")) pi_json_object_set_cstr(msg, "role", "toolResult");
            pi_json_array_push(messages, msg);
        } else if (strcmp(entry->type, "pi.system") == 0) {
            pi_json *msg = pi_json_new_object();
            pi_json_object_set_cstr(msg, "role", "system");
            pi_json_object_set_cstr(msg, "content", pi_json_value_string(data, "content", ""));
            pi_json_array_push(messages, msg);
        } else if (strcmp(entry->type, "pi.compaction") == 0) {
            continue;
        } else if (data != NULL && data->type == PI_JSON_OBJECT && pi_json_has(data, "role")) {
            pi_json_array_push(messages, pi_json_copy(data));
        }
    }
    return messages;
}

int pi_durable_compact(pi_durable_t *durable, long long conversation_id,
                       const char *summary, long long first_kept_entry) {
    if (durable == NULL || summary == NULL) return -1;
    pi_json *data = pi_json_new_object();
    pi_json_object_set_cstr(data, "summary", summary);
    pi_json_object_set_int(data, "firstKeptEntryId", first_kept_entry);
    const durable_conversation_t *conv = find_conversation_const(durable, conversation_id);
    size_t before = conv != NULL ? conv->entry_count : 0;
    pi_json_object_set_int(data, "tokensBefore", (long long)before);
    return pi_durable_append(durable, conversation_id, "pi.compaction", data) > 0 ? 0 : -1;
}
