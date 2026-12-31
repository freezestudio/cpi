#include "pi/telemetry/pi_telemetry.h"
#include "pi/base/pi_util.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct pi_metric {
    char *name;
    char *kind;
    char *unit;
    pi_json *attributes;
    char *attributes_key;
    uint64_t interval_ms;
    uint64_t count;
    double sum;
    double min;
    double max;
} pi_metric_t;

struct pi_telemetry {
    pi_span_t **spans;
    size_t span_count;
    size_t span_cap;
    pi_metric_t *metrics;
    size_t metric_count;
    size_t metric_cap;
};

pi_telemetry_t *pi_telemetry_new(void) {
    pi_telemetry_t *telemetry = pi_malloc(sizeof(*telemetry));
    memset(telemetry, 0, sizeof(*telemetry));
    return telemetry;
}

static void span_free(pi_span_t *span) {
    if (span == NULL) return;
    free(span->name);
    pi_json_free(span->attributes);
    pi_json_free(span->events);
    pi_json_free(span->links);
    free(span->status);
    free(span->error_name);
    free(span->error_message);
    free(span);
}

void pi_telemetry_free(pi_telemetry_t *telemetry) {
    if (telemetry == NULL) return;
    for (size_t i = 0; i < telemetry->span_count; ++i) span_free(telemetry->spans[i]);
    free(telemetry->spans);
    for (size_t i = 0; i < telemetry->metric_count; ++i) {
        free(telemetry->metrics[i].name);
        free(telemetry->metrics[i].kind);
        free(telemetry->metrics[i].unit);
        pi_json_free(telemetry->metrics[i].attributes);
        free(telemetry->metrics[i].attributes_key);
    }
    free(telemetry->metrics);
    free(telemetry);
}

static void generate_id(char *out, size_t bytes) {
    char raw[65];
    pi_random_hex(raw, bytes);
    memcpy(out, raw, bytes * 2);
    out[bytes * 2] = '\0';
}

pi_span_t *pi_telemetry_start_span(pi_telemetry_t *telemetry,
                                   const char *trace_id,
                                   const char *parent_id,
                                   const char *name,
                                   const pi_json *attributes) {
    if (telemetry == NULL || name == NULL) return NULL;
    pi_span_t *span = pi_malloc(sizeof(*span));
    memset(span, 0, sizeof(*span));
    generate_id(span->id, 8);
    if (trace_id != NULL && trace_id[0] != '\0' && strlen(trace_id) < sizeof(span->trace_id)) {
        strcpy(span->trace_id, trace_id);
    } else {
        generate_id(span->trace_id, 16);
    }
    if (parent_id != NULL && strlen(parent_id) < sizeof(span->parent_id)) strcpy(span->parent_id, parent_id);
    span->name = pi_strdup(name);
    span->started_ms = pi_now_ms();
    span->ended_ms = span->started_ms;
    span->attributes = attributes != NULL ? pi_json_copy(attributes) : pi_json_new_object();
    span->events = pi_json_new_array();
    span->links = pi_json_new_array();
    span->status = pi_strdup("ok");
    if (telemetry->span_count == telemetry->span_cap) {
        size_t cap = telemetry->span_cap == 0 ? 16 : telemetry->span_cap * 2;
        telemetry->spans = pi_realloc(telemetry->spans, cap * sizeof(pi_span_t *));
        telemetry->span_cap = cap;
    }
    telemetry->spans[telemetry->span_count++] = span;
    return span;
}

void pi_telemetry_span_add_event(pi_span_t *span, const char *name, const pi_json *attributes) {
    if (span == NULL || name == NULL) return;
    pi_json *event = pi_json_new_object();
    pi_json_object_set_cstr(event, "name", name);
    pi_json_object_set_int(event, "timeMs", (long long)(pi_now_ms() - span->started_ms));
    pi_json_object_set(event, "attributes",
                       attributes != NULL ? pi_json_copy(attributes) : pi_json_new_object());
    pi_json_array_push(span->events, event);
}

void pi_telemetry_span_add_link(pi_span_t *span, const char *trace_id,
                                const char *span_id, const pi_json *attributes) {
    if (span == NULL || trace_id == NULL || span_id == NULL) return;
    pi_json *link = pi_json_new_object();
    pi_json_object_set_cstr(link, "traceId", trace_id);
    pi_json_object_set_cstr(link, "spanId", span_id);
    if (attributes != NULL) pi_json_object_set(link, "attributes", pi_json_copy(attributes));
    pi_json_array_push(span->links, link);
}

static void merge_attributes(pi_json *target, const pi_json *attributes) {
    if (target == NULL || attributes == NULL || attributes->type != PI_JSON_OBJECT) return;
    for (size_t i = 0; i < attributes->u.object.count; ++i) {
        const pi_json_pair *pair = &attributes->u.object.pairs[i];
        pi_json_object_set(target, pair->key, pi_json_copy(pair->value));
    }
}

void pi_telemetry_span_set_attributes(pi_span_t *span, const pi_json *attributes) {
    if (span == NULL) return;
    merge_attributes(span->attributes, attributes);
}

void pi_telemetry_span_set_status(pi_span_t *span, bool ok,
                                  const char *error_name, const char *error_message) {
    if (span == NULL) return;
    free(span->status);
    span->status = pi_strdup(ok ? "ok" : "error");
    free(span->error_name);
    free(span->error_message);
    span->error_name = ok ? NULL : pi_strdup(error_name != NULL ? error_name : "Error");
    span->error_message = ok ? NULL : pi_strdup(error_message != NULL ? error_message : "");
}

void pi_telemetry_span_end(pi_span_t *span) {
    if (span == NULL) return;
    span->ended_ms = pi_now_ms();
    span->ended = true;
}

static pi_json *span_to_json(const pi_span_t *span) {
    pi_json *object = pi_json_new_object();
    pi_json_object_set_cstr(object, "id", span->id);
    pi_json_object_set_cstr(object, "traceId", span->trace_id);
    if (span->parent_id[0] != '\0') pi_json_object_set_cstr(object, "parentId", span->parent_id);
    pi_json_object_set_cstr(object, "name", span->name);
    pi_json_object_set_int(object, "startedMs", (long long)span->started_ms);
    pi_json_object_set_int(object, "endedMs", (long long)span->ended_ms);
    pi_json_object_set(object, "attributes", pi_json_copy(span->attributes));
    pi_json_object_set(object, "events", pi_json_copy(span->events));
    pi_json_object_set(object, "links", pi_json_copy(span->links));
    pi_json *status = pi_json_new_object();
    pi_json_object_set_cstr(status, "status", span->status != NULL ? span->status : "ok");
    if (span->error_message != NULL) {
        pi_json *error = pi_json_new_object();
        pi_json_object_set_cstr(error, "name", span->error_name != NULL ? span->error_name : "Error");
        pi_json_object_set_cstr(error, "message", span->error_message);
        pi_json_object_set(status, "error", error);
    }
    pi_json_object_set(object, "status", status);
    return object;
}

pi_json *pi_telemetry_get_trace(const pi_telemetry_t *telemetry, const char *trace_id) {
    if (telemetry == NULL || trace_id == NULL) return NULL;
    bool found = false;
    pi_json *spans = pi_json_new_array();
    for (size_t i = 0; i < telemetry->span_count; ++i) {
        if (strcmp(telemetry->spans[i]->trace_id, trace_id) == 0) {
            found = true;
            pi_json_array_push(spans, span_to_json(telemetry->spans[i]));
        }
    }
    if (!found) {
        pi_json_free(spans);
        return NULL;
    }
    pi_json *trace = pi_json_new_object();
    pi_json_object_set_cstr(trace, "traceId", trace_id);
    pi_json_object_set(trace, "spans", spans);
    return trace;
}

pi_json *pi_telemetry_find_traces(const pi_telemetry_t *telemetry, const char *name,
                                  unsigned long long start_min,
                                  unsigned long long start_max, size_t limit) {
    if (limit == 0) limit = 20;
    pi_json *traces = pi_json_new_array();
    if (telemetry == NULL) return traces;
    pi_strlist_t seen;
    pi_strlist_init(&seen);
    for (size_t i = 0; i < telemetry->span_count; ++i) {
        const pi_span_t *span = telemetry->spans[i];
        if (name != NULL && strcmp(span->name, name) != 0) continue;
        if (start_min > 0 && span->started_ms < start_min) continue;
        if (start_max > 0 && span->started_ms > start_max) continue;
        if (pi_strlist_contains(&seen, span->trace_id)) continue;
        pi_strlist_push(&seen, span->trace_id);
        pi_json *trace = pi_telemetry_get_trace(telemetry, span->trace_id);
        if (trace != NULL) pi_json_array_push(traces, trace);
        if (traces->u.array.count >= limit) break;
    }
    pi_strlist_free(&seen);
    return traces;
}

static char *attributes_key(const pi_json *attributes) {
    if (attributes == NULL) return pi_strdup("{}");
    char *error = NULL;
    char *key = pi_json_dump(attributes, -1, &error);
    free(error);
    return key != NULL ? key : pi_strdup("{}");
}

void pi_telemetry_record_metric(pi_telemetry_t *telemetry, const char *name,
                                const char *kind, const char *unit,
                                const pi_json *attributes, double value) {
    if (telemetry == NULL || name == NULL) return;
    char *key = attributes_key(attributes);
    for (size_t i = 0; i < telemetry->metric_count; ++i) {
        pi_metric_t *metric = &telemetry->metrics[i];
        if (strcmp(metric->name, name) == 0 &&
            strcmp(metric->kind, kind != NULL ? kind : "counter") == 0 &&
            strcmp(metric->attributes_key, key) == 0) {
            metric->count++;
            metric->sum += value;
            if (value < metric->min) metric->min = value;
            if (value > metric->max) metric->max = value;
            free(key);
            return;
        }
    }
    if (telemetry->metric_count == telemetry->metric_cap) {
        size_t cap = telemetry->metric_cap == 0 ? 8 : telemetry->metric_cap * 2;
        telemetry->metrics = pi_realloc(telemetry->metrics, cap * sizeof(pi_metric_t));
        telemetry->metric_cap = cap;
    }
    pi_metric_t *metric = &telemetry->metrics[telemetry->metric_count++];
    memset(metric, 0, sizeof(*metric));
    metric->name = pi_strdup(name);
    metric->kind = pi_strdup(kind != NULL ? kind : "counter");
    metric->unit = unit != NULL ? pi_strdup(unit) : NULL;
    metric->attributes = attributes != NULL ? pi_json_copy(attributes) : pi_json_new_object();
    metric->attributes_key = key;
    metric->interval_ms = 10000;
    metric->count = 1;
    metric->sum = value;
    metric->min = value;
    metric->max = value;
}

pi_json *pi_telemetry_find_metrics(const pi_telemetry_t *telemetry, const char *name) {
    pi_json *result = pi_json_new_array();
    if (telemetry == NULL) return result;
    for (size_t i = 0; i < telemetry->metric_count; ++i) {
        const pi_metric_t *metric = &telemetry->metrics[i];
        if (name != NULL && strcmp(metric->name, name) != 0) continue;
        pi_json *object = pi_json_new_object();
        pi_json_object_set_int(object, "intervalMs", (long long)metric->interval_ms);
        pi_json_object_set_cstr(object, "name", metric->name);
        pi_json_object_set_cstr(object, "kind", metric->kind);
        if (metric->unit != NULL) pi_json_object_set_cstr(object, "unit", metric->unit);
        pi_json_object_set(object, "attributes", pi_json_copy(metric->attributes));
        pi_json_object_set_int(object, "count", (long long)metric->count);
        pi_json_object_set_double(object, "sum", metric->sum);
        pi_json_object_set_double(object, "min", metric->min);
        pi_json_object_set_double(object, "max", metric->max);
        pi_json_array_push(result, object);
    }
    return result;
}

static void append_span_tree(pi_buf_t *buf, const pi_json *spans, const char *parent_id, int depth) {
    if (depth > 128) return;
    for (size_t i = 0; i < spans->u.array.count; ++i) {
        const pi_json *span = spans->u.array.items[i];
        const char *pid = pi_json_value_string(span, "parentId", "");
        const char *span_parent = parent_id != NULL ? parent_id : "";
        if (strcmp(pid, span_parent) != 0) continue;
        for (int d = 0; d < depth; ++d) pi_buf_append(buf, "  ");
        long long start = pi_json_value_int(span, "startedMs", 0);
        long long end = pi_json_value_int(span, "endedMs", 0);
        const char *name = pi_json_value_string(span, "name", "");
        const char *status = "ok";
        pi_json *st = pi_json_object_get(span, "status");
        if (st != NULL) status = pi_json_value_string(st, "status", "ok");
        pi_buf_appendf(buf, "%s (%lldms) [%s]\n", name, end - start, status);
        append_span_tree(buf, spans, pi_json_value_string(span, "id", ""), depth + 1);
    }
}

char *pi_telemetry_render_trace(const pi_json *spans) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    if (spans != NULL && spans->type == PI_JSON_ARRAY) append_span_tree(&buf, spans, "", 0);
    return pi_buf_steal(&buf);
}
