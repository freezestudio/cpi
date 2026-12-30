#ifndef PI_TELEMETRY_H
#define PI_TELEMETRY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pi/base/json.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pi_telemetry pi_telemetry_t;

typedef struct pi_span {
    char id[17];
    char trace_id[33];
    char parent_id[17];
    char *name;
    uint64_t started_ms;
    uint64_t ended_ms;
    pi_json *attributes;
    pi_json *events;
    pi_json *links;
    char *status;
    char *error_name;
    char *error_message;
    bool ended;
} pi_span_t;

pi_telemetry_t *pi_telemetry_new(void);
void pi_telemetry_free(pi_telemetry_t *telemetry);

pi_span_t *pi_telemetry_start_span(pi_telemetry_t *telemetry,
                                   const char *trace_id,
                                   const char *parent_id,
                                   const char *name,
                                   const pi_json *attributes);
void pi_telemetry_span_add_event(pi_span_t *span, const char *name,
                                 const pi_json *attributes);
void pi_telemetry_span_add_link(pi_span_t *span, const char *trace_id,
                                const char *span_id, const pi_json *attributes);
void pi_telemetry_span_set_attributes(pi_span_t *span, const pi_json *attributes);
void pi_telemetry_span_set_status(pi_span_t *span, bool ok,
                                  const char *error_name, const char *error_message);
void pi_telemetry_span_end(pi_span_t *span);

pi_json *pi_telemetry_get_trace(const pi_telemetry_t *telemetry, const char *trace_id);
pi_json *pi_telemetry_find_traces(const pi_telemetry_t *telemetry, const char *name,
                                  unsigned long long start_min,
                                  unsigned long long start_max, size_t limit);
void pi_telemetry_record_metric(pi_telemetry_t *telemetry, const char *name,
                                const char *kind, const char *unit,
                                const pi_json *attributes, double value);
pi_json *pi_telemetry_find_metrics(const pi_telemetry_t *telemetry, const char *name);
char *pi_telemetry_render_trace(const pi_json *spans);

#ifdef __cplusplus
}
#endif

#endif
