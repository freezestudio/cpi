#ifndef PI_AI_MODELS_GENERATED_H
#define PI_AI_MODELS_GENERATED_H

#include <stddef.h>

typedef struct pi_ai_builtin_model {
    const char *provider;
    const char *id;
    const char *name;
    const char *api;
    const char *base_url;
    int reasoning;
    int image_input;
    long context_window;
    long max_tokens;
    double cost_in;
    double cost_out;
    double cost_read;
    double cost_write;
    const char *type;
    const char *compat_json;
    const char *thinking_level_map_json;
    const char *input_limits_json;
} pi_ai_builtin_model_t;

extern const pi_ai_builtin_model_t pi_ai_builtin_models[];
extern const size_t pi_ai_builtin_models_count;

#endif
