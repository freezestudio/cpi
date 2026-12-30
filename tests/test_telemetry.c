#include "pi/telemetry/pi_telemetry.h"
#include "pi/base/pi_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    pi_telemetry_t *telemetry = pi_telemetry_new();
    pi_json *attrs = pi_json_new_object();
    pi_json_object_set_cstr(attrs, "model", "test");
    pi_span_t *root = pi_telemetry_start_span(telemetry, NULL, NULL, "request", attrs);
    pi_json *child_attrs = pi_json_new_object();
    pi_json_object_set_int(child_attrs, "count", 2);
    pi_span_t *child = pi_telemetry_start_span(telemetry, root->trace_id, root->id, "tool", child_attrs);
    pi_telemetry_span_add_event(child, "started", NULL);
    pi_telemetry_span_add_link(child, "trace", "span", NULL);
    pi_telemetry_span_set_status(child, true, NULL, NULL);
    pi_telemetry_span_end(child);
    pi_telemetry_span_end(root);
    pi_json *trace = pi_telemetry_get_trace(telemetry, root->trace_id);
    if (trace == NULL) { fprintf(stderr, "trace missing\n"); return 1; }
    pi_json *spans = pi_json_object_get(trace, "spans");
    if (pi_json_array_count(spans) != 2) { fprintf(stderr, "span count wrong\n"); return 1; }
    pi_json *found = pi_telemetry_find_traces(telemetry, "request", 0, 0, 10);
    if (pi_json_array_count(found) != 1) { fprintf(stderr, "find wrong\n"); return 1; }
    pi_json_free(found);
    char *rendered = pi_telemetry_render_trace(spans);
    if (rendered == NULL || strstr(rendered, "tool") == NULL) { fprintf(stderr, "render wrong\n"); return 1; }
    free(rendered);
    pi_json_free(trace);
    pi_telemetry_record_metric(telemetry, "requests", "counter", "count", attrs, 1.0);
    pi_telemetry_record_metric(telemetry, "requests", "counter", "count", attrs, 3.0);
    pi_json *metrics = pi_telemetry_find_metrics(telemetry, "requests");
    pi_json *metric = pi_json_array_get(metrics, 0);
    if (pi_json_value_int(metric, "count", 0) != 2 || pi_json_value_double(metric, "sum", 0) != 4.0) { fprintf(stderr, "metrics wrong\n"); return 1; }
    pi_json_free(metrics);
    pi_json_free(attrs);
    pi_json_free(child_attrs);
    pi_telemetry_free(telemetry);
    printf("telemetry tests passed\n");
    return 0;
}
