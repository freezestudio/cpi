#ifndef PI_DURABLE_H
#define PI_DURABLE_H

#include <stdbool.h>
#include <stddef.h>

#include "pi/base/json.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pi_durable pi_durable_t;

typedef struct pi_durable_entry {
    long long id;
    long long seq;
    long long conversation_id;
    char *type;
    pi_json *data;
    char *timestamp;
} pi_durable_entry_t;

typedef struct pi_durable_task {
    long long id;
    long long conversation_id;
    char *name;
    char *status;
    char *phase;
    int attempts;
    pi_json *input;
    pi_json *output;
    char *error;
    pi_json *checkpoint;
} pi_durable_task_t;

typedef void (*pi_durable_observer_cb)(const pi_json *commit, void *user_data);

pi_durable_t *pi_durable_open(const char *directory);
void pi_durable_close(pi_durable_t *durable);
int pi_durable_flush(pi_durable_t *durable);
bool pi_durable_is_read_only(const pi_durable_t *durable);
const char *pi_durable_directory(const pi_durable_t *durable);
void pi_durable_watch(pi_durable_t *durable, pi_durable_observer_cb callback, void *user_data);

long long pi_durable_conversation_root(pi_durable_t *durable);
long long pi_durable_conversation_create(pi_durable_t *durable, long long parent_id, long long at_entry);
int pi_durable_conversation_exists(const pi_durable_t *durable, long long conversation_id);
long long pi_durable_entry_count(const pi_durable_t *durable, long long conversation_id);
pi_json *pi_durable_entries(const pi_durable_t *durable, long long conversation_id);
pi_json *pi_durable_entries_since(const pi_durable_t *durable, long long conversation_id, long long since_entry);
const pi_durable_entry_t *pi_durable_entry_at(const pi_durable_t *durable, long long conversation_id, size_t index);
long long pi_durable_append(pi_durable_t *durable, long long conversation_id,
                            const char *type, const pi_json *data);

pi_json *pi_durable_document_get(const pi_durable_t *durable, const char *name);
int pi_durable_document_set(pi_durable_t *durable, const char *name, const pi_json *value);
int pi_durable_document_delete(pi_durable_t *durable, const char *name);
pi_json *pi_durable_documents(const pi_durable_t *durable);

long long pi_durable_submit(pi_durable_t *durable, long long conversation_id,
                            const char *content, const char *request_id);
long long pi_durable_find_submission_by_request(const pi_durable_t *durable, const char *request_id);
int pi_durable_submission_complete(pi_durable_t *durable, long long submission_id,
                                   const pi_json *result, bool ok, const char *error);
pi_json *pi_durable_submissions(const pi_durable_t *durable, long long conversation_id);

long long pi_durable_task_create(pi_durable_t *durable, long long conversation_id,
                                 const char *name, const pi_json *input);
int pi_durable_task_update(pi_durable_t *durable, long long task_id,
                           const char *status, const char *phase,
                           const pi_json *output, const char *error,
                           const pi_json *checkpoint);
int pi_durable_task_increment_attempt(pi_durable_t *durable, long long task_id, const char *phase);
pi_json *pi_durable_task_get(const pi_durable_t *durable, long long task_id);
pi_json *pi_durable_tasks(const pi_durable_t *durable, long long conversation_id, bool only_open);
int pi_durable_task_resume_attempts(pi_durable_t *durable, long long task_id);

pi_json *pi_durable_usage_totals(const pi_durable_t *durable, long long conversation_id);
pi_json *pi_durable_transcript(const pi_durable_t *durable, long long conversation_id);
int pi_durable_compact(pi_durable_t *durable, long long conversation_id,
                       const char *summary, long long first_kept_entry);

#ifdef __cplusplus
}
#endif

#endif
