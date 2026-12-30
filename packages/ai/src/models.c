#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pi/ai/pi_ai.h"
#include "pi/base/pi_process.h"
#include "pi/base/pi_util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void pi_ai_model_list_init(pi_ai_model_list_t *list) {
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

static void model_free_fields(pi_ai_model_t *model) {
    if (model == NULL) return;
    free(model->provider);
    free(model->id);
    free(model->name);
    free(model->api);
    free(model->base_url);
    pi_json_free(model->headers);
    pi_json_free(model->thinking_level_map);
    pi_json_free(model->compat);
}

void pi_ai_model_free(pi_ai_model_t *model) {
    if (model == NULL) return;
    model_free_fields(model);
    free(model);
}

void pi_ai_model_list_free(pi_ai_model_list_t *list) {
    if (list == NULL) return;
    for (size_t i = 0; i < list->count; ++i) {
        model_free_fields(&list->items[i]);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

pi_ai_model_t *pi_ai_model_copy(const pi_ai_model_t *model) {
    if (model == NULL) return NULL;
    pi_ai_model_t *copy = pi_malloc(sizeof(*copy));
    memset(copy, 0, sizeof(*copy));
    copy->provider = pi_strdup(model->provider);
    copy->id = pi_strdup(model->id);
    copy->name = pi_strdup(model->name);
    copy->api = pi_strdup(model->api);
    copy->base_url = pi_strdup(model->base_url);
    copy->reasoning = model->reasoning;
    copy->image_input = model->image_input;
    copy->context_window = model->context_window;
    copy->max_tokens = model->max_tokens;
    copy->cost = model->cost;
    copy->headers = model->headers != NULL ? pi_json_copy(model->headers) : NULL;
    copy->thinking_level_map = model->thinking_level_map != NULL ? pi_json_copy(model->thinking_level_map) : NULL;
    copy->compat = model->compat != NULL ? pi_json_copy(model->compat) : NULL;
    return copy;
}

int pi_ai_model_list_add_owned(pi_ai_model_list_t *list, pi_ai_model_t *model) {
    if (list->count == list->cap) {
        size_t cap = list->cap == 0 ? 16 : list->cap * 2;
        list->items = pi_realloc(list->items, cap * sizeof(pi_ai_model_t));
        list->cap = cap;
    }
    list->items[list->count++] = *model;
    free(model);
    return 1;
}

int pi_ai_model_list_add(pi_ai_model_list_t *list, const pi_ai_model_t *model) {
    pi_ai_model_t *copy = pi_ai_model_copy(model);
    if (copy == NULL) return 0;
    return pi_ai_model_list_add_owned(list, copy);
}

static void add_builtin(pi_ai_model_list_t *list, const char *provider, const char *id,
                        const char *name, const char *api, const char *base_url,
                        int reasoning, int image, long context, long max_tokens,
                        double cost_in, double cost_out, double cost_read, double cost_write) {
    pi_ai_model_t model;
    memset(&model, 0, sizeof(model));
    model.provider = (char *)provider;
    model.id = (char *)id;
    model.name = (char *)name;
    model.api = (char *)api;
    model.base_url = (char *)base_url;
    model.reasoning = reasoning != 0;
    model.image_input = image != 0;
    model.context_window = context;
    model.max_tokens = max_tokens;
    model.cost.input = cost_in;
    model.cost.output = cost_out;
    model.cost.cache_read = cost_read;
    model.cost.cache_write = cost_write;
    pi_ai_model_list_add(list, &model);
}

const char *pi_ai_provider_env_var(const char *provider) {
    static const struct { const char *provider; const char *env; } table[] = {
        {"anthropic", "ANTHROPIC_API_KEY"},
        {"openai", "OPENAI_API_KEY"},
        {"openai-codex", "OPENAI_API_KEY"},
        {"google", "GEMINI_API_KEY"},
        {"google-ai-ultra", "GEMINI_API_KEY"},
        {"google-vertex", "GOOGLE_CLOUD_API_KEY"},
        {"azure", "AZURE_OPENAI_API_KEY"},
        {"deepseek", "DEEPSEEK_API_KEY"},
        {"nvidia", "NVIDIA_API_KEY"},
        {"github-copilot", "COPILOT_GITHUB_TOKEN"},
        {"mistral", "MISTRAL_API_KEY"},
        {"groq", "GROQ_API_KEY"},
        {"cerebras", "CEREBRAS_API_KEY"},
        {"xai", "XAI_API_KEY"},
        {"openrouter", "OPENROUTER_API_KEY"},
        {"vercel-ai-gateway", "AI_GATEWAY_API_KEY"},
        {"zai", "ZAI_API_KEY"},
        {"zai-coding-cn", "ZAI_CODING_CN_API_KEY"},
        {"opencode", "OPENCODE_API_KEY"},
        {"opencode-go", "OPENCODE_API_KEY"},
        {"radius", "RADIUS_API_KEY"},
        {"huggingface", "HF_TOKEN"},
        {"fireworks", "FIREWORKS_API_KEY"},
        {"together", "TOGETHER_API_KEY"},
        {"baseten", "BASETEN_API_KEY"},
        {"kimi-coding", "KIMI_API_KEY"},
        {"meta", "META_API_KEY"},
        {"minimax", "MINIMAX_API_KEY"},
        {"minimax-cn", "MINIMAX_CN_API_KEY"},
        {"moonshotai", "MOONSHOT_API_KEY"},
        {"moonshotai-cn", "MOONSHOT_API_KEY"},
        {"ant-ling", "ANT_LING_API_KEY"},
        {"cloudflare-workers-ai", "CLOUDFLARE_API_KEY"},
        {"cloudflare-ai-gateway", "CLOUDFLARE_API_KEY"},
        {"qwen-token-plan", "QWEN_TOKEN_PLAN_TEAM_API_KEY"},
        {"qwen-token-plan-cn", "QWEN_TOKEN_PLAN_TEAM_CN_API_KEY"},
        {"qwen-token-plan-individual", "QWEN_TOKEN_PLAN_INDIVIDUAL_API_KEY"},
        {"qwen-token-plan-individual-cn", "QWEN_TOKEN_PLAN_INDIVIDUAL_CN_API_KEY"},
        {"xiaomi", "XIAOMI_API_KEY"},
        {"xiaomi-token-plan-cn", "XIAOMI_TOKEN_PLAN_CN_API_KEY"},
        {"xiaomi-token-plan-ams", "XIAOMI_TOKEN_PLAN_AMS_API_KEY"},
        {"xiaomi-token-plan-sgp", "XIAOMI_TOKEN_PLAN_SGP_API_KEY"},
        {"typesafe", "TYPESAFE_API_KEY"},
        {"amazon-bedrock", "AWS_PROFILE"},
        {NULL, NULL}
    };
    for (size_t i = 0; table[i].provider != NULL; ++i) {
        if (strcmp(table[i].provider, provider) == 0) return table[i].env;
    }
    return NULL;
}

const char *pi_ai_default_base_url(const char *provider) {
    if (provider == NULL) return NULL;
    static const struct { const char *provider; const char *url; } table[] = {
        {"anthropic", "https://api.anthropic.com"},
        {"openai", "https://api.openai.com/v1"},
        {"openai-codex", "https://api.openai.com/v1"},
        {"google", "https://generativelanguage.googleapis.com"},
        {"google-ai-ultra", "https://generativelanguage.googleapis.com"},
        {"azure", "https://api.openai.com/v1"},
        {"deepseek", "https://api.deepseek.com"},
        {"nvidia", "https://integrate.api.nvidia.com/v1"},
        {"github-copilot", "https://api.githubcopilot.com"},
        {"mistral", "https://api.mistral.ai/v1"},
        {"groq", "https://api.groq.com/openai/v1"},
        {"cerebras", "https://api.cerebras.ai/v1"},
        {"xai", "https://api.x.ai/v1"},
        {"openrouter", "https://openrouter.ai/api/v1"},
        {"vercel-ai-gateway", "https://ai-gateway.vercel.sh/v1"},
        {"zai", "https://api.z.ai/api/paas/v4"},
        {"zai-coding-cn", "https://open.bigmodel.cn/api/coding/paas/v4"},
        {"opencode", "https://opencode.ai/zen/v1"},
        {"opencode-go", "https://opencode.ai/zen/go/v1"},
        {"radius", "https://radius.earendil.com/api/v1"},
        {"huggingface", "https://router.huggingface.co/v1"},
        {"fireworks", "https://api.fireworks.ai/inference/v1"},
        {"together", "https://api.together.xyz/v1"},
        {"baseten", "https://inference.baseten.co/v1"},
        {"kimi-coding", "https://api.kimi.com/coding/v1"},
        {"minimax", "https://api.minimax.io/v1"},
        {"minimax-cn", "https://api.minimaxi.com/v1"},
        {"moonshotai", "https://api.moonshot.ai/v1"},
        {"moonshotai-cn", "https://api.moonshot.cn/v1"},
        {"ant-ling", "https://api.antling.ai/v1"},
        {"typesafe", "https://api.typesafe.ai/v1"},
        {"opencode-go", "https://opencode.ai/zen/go/v1"},
        {NULL, NULL}
    };
    for (size_t i = 0; table[i].provider != NULL; ++i) {
        if (strcmp(table[i].provider, provider) == 0) return table[i].url;
    }
    return NULL;
}

void pi_ai_models_load_builtin(pi_ai_model_list_t *list) {
    const char *openai = "https://api.openai.com/v1";
    const char *anthropic = "https://api.anthropic.com";
    const char *google = "https://generativelanguage.googleapis.com";
    add_builtin(list, "anthropic", "claude-sonnet-4-5", "Claude Sonnet 4.5", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 3, 15, 0.3, 3.75);
    add_builtin(list, "anthropic", "claude-sonnet-4-5-20250929", "Claude Sonnet 4.5", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 3, 15, 0.3, 3.75);
    add_builtin(list, "anthropic", "claude-opus-4-5", "Claude Opus 4.5", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 5, 25, 0.5, 6.25);
    add_builtin(list, "anthropic", "claude-haiku-4-5", "Claude Haiku 4.5", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 1, 5, 0.1, 1.25);
    add_builtin(list, "anthropic", "claude-opus-4-1", "Claude Opus 4.1", "anthropic-messages", anthropic, 1, 1, 200000, 32000, 15, 75, 1.5, 18.75);
    add_builtin(list, "anthropic", "claude-opus-4-0", "Claude Opus 4", "anthropic-messages", anthropic, 1, 1, 200000, 32000, 15, 75, 1.5, 18.75);
    add_builtin(list, "anthropic", "claude-sonnet-4-0", "Claude Sonnet 4", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 3, 15, 0.3, 3.75);
    add_builtin(list, "anthropic", "claude-3-7-sonnet-20250219", "Claude Sonnet 3.7", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 3, 15, 0.3, 3.75);
    add_builtin(list, "anthropic", "claude-3-5-haiku-20241022", "Claude Haiku 3.5", "anthropic-messages", anthropic, 0, 1, 200000, 8192, 0.8, 4, 0.08, 1);
    add_builtin(list, "anthropic", "claude-opus-5-5", "Claude Opus 5.5", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 5, 25, 0.5, 6.25);
    add_builtin(list, "anthropic", "claude-sonnet-5-5", "Claude Sonnet 5.5", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 3, 15, 0.3, 3.75);
    add_builtin(list, "anthropic", "claude-opus-4-5-20251101", "Claude Opus 4.5", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 5, 25, 0.5, 6.25);
    add_builtin(list, "anthropic", "claude-opus-4-6", "Claude Opus 4.6", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 5, 25, 0.5, 6.25);
    add_builtin(list, "anthropic", "claude-opus-4-8", "Claude Opus 4.8", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 5, 25, 0.5, 6.25);
    add_builtin(list, "anthropic", "claude-sonnet-4-6", "Claude Sonnet 4.6", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 3, 15, 0.3, 3.75);
    add_builtin(list, "anthropic", "claude-sonnet-4-20250514", "Claude Sonnet 4", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 3, 15, 0.3, 3.75);
    add_builtin(list, "anthropic", "claude-sonnet-5", "Claude Sonnet 5", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 3, 15, 0.3, 3.75);
    add_builtin(list, "anthropic", "claude-fable-5", "Claude Fable 5", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 3, 15, 0.3, 3.75);
    add_builtin(list, "anthropic", "claude-fable-5-1", "Claude Fable 5.1", "anthropic-messages", anthropic, 1, 1, 200000, 64000, 3, 15, 0.3, 3.75);

    add_builtin(list, "openai", "gpt-4o", "GPT-4o", "openai-completions", openai, 0, 1, 128000, 16384, 2.5, 10, 1.25, 0);
    add_builtin(list, "openai", "gpt-4o-mini", "GPT-4o mini", "openai-completions", openai, 0, 1, 128000, 16384, 0.15, 0.6, 0.075, 0);
    add_builtin(list, "openai", "gpt-4.1", "GPT-4.1", "openai-completions", openai, 0, 1, 1047576, 32768, 2, 8, 0.5, 0);
    add_builtin(list, "openai", "gpt-4.1-mini", "GPT-4.1 mini", "openai-completions", openai, 0, 1, 1047576, 32768, 0.4, 1.6, 0.1, 0);
    add_builtin(list, "openai", "gpt-4.1-nano", "GPT-4.1 nano", "openai-completions", openai, 0, 1, 1047576, 32768, 0.1, 0.4, 0.025, 0);
    add_builtin(list, "openai", "gpt-5", "GPT-5", "openai-responses", openai, 1, 1, 400000, 128000, 1.25, 10, 0.125, 0);
    add_builtin(list, "openai", "gpt-5-mini", "GPT-5 mini", "openai-responses", openai, 1, 1, 400000, 128000, 0.25, 2, 0.025, 0);
    add_builtin(list, "openai", "gpt-5-nano", "GPT-5 nano", "openai-responses", openai, 1, 1, 400000, 128000, 0.05, 0.4, 0.005, 0);
    add_builtin(list, "openai", "gpt-5-codex", "GPT-5 Codex", "openai-responses", openai, 1, 1, 400000, 128000, 1.25, 10, 0.125, 0);
    add_builtin(list, "openai", "gpt-5.2", "GPT-5.2", "openai-responses", openai, 1, 1, 400000, 128000, 1.75, 14, 0.175, 0);
    add_builtin(list, "openai", "o3", "o3", "openai-responses", openai, 1, 1, 200000, 100000, 2, 8, 0.5, 0);
    add_builtin(list, "openai", "o4-mini", "o4-mini", "openai-responses", openai, 1, 1, 200000, 100000, 1.1, 4.4, 0.275, 0);
    add_builtin(list, "openai", "gpt-5.4", "GPT-5.4", "openai-responses", openai, 1, 1, 400000, 128000, 2.5, 15, 0.25, 0);
    add_builtin(list, "openai", "gpt-5.6-sol", "GPT-5.6 Sol", "openai-responses", openai, 1, 1, 400000, 128000, 2.5, 15, 0.25, 0);
    add_builtin(list, "openai", "gpt-6-sol", "GPT-6 Sol", "openai-responses", openai, 1, 1, 400000, 128000, 3, 18, 0.3, 0);
    add_builtin(list, "openai", "gpt-6-luna", "GPT-6 Luna", "openai-responses", openai, 1, 1, 400000, 128000, 1.5, 9, 0.15, 0);
    add_builtin(list, "openai", "gpt-5.1", "GPT-5.1", "openai-responses", openai, 1, 1, 400000, 128000, 1.25, 10, 0.125, 0);
    add_builtin(list, "openai", "gpt-5.1-codex", "GPT-5.1 Codex", "openai-responses", openai, 1, 1, 400000, 128000, 1.25, 10, 0.125, 0);
    add_builtin(list, "openai", "gpt-5.2-codex", "GPT-5.2 Codex", "openai-responses", openai, 1, 1, 400000, 128000, 1.75, 14, 0.175, 0);
    add_builtin(list, "openai", "gpt-5.3-codex", "GPT-5.3 Codex", "openai-responses", openai, 1, 1, 400000, 128000, 1.75, 14, 0.175, 0);
    add_builtin(list, "openai", "gpt-5.4-mini", "GPT-5.4 mini", "openai-responses", openai, 1, 1, 400000, 128000, 0.25, 2, 0.025, 0);
    add_builtin(list, "openai", "gpt-5.4-nano", "GPT-5.4 nano", "openai-responses", openai, 1, 1, 400000, 128000, 0.05, 0.4, 0.005, 0);
    add_builtin(list, "openai", "gpt-5.5", "GPT-5.5", "openai-responses", openai, 1, 1, 400000, 128000, 2.5, 15, 0.25, 0);
    add_builtin(list, "openai", "gpt-5.6-terra", "GPT-5.6 Terra", "openai-responses", openai, 1, 1, 400000, 128000, 2.5, 15, 0.25, 0);
    add_builtin(list, "openai", "gpt-5.6-luna", "GPT-5.6 Luna", "openai-responses", openai, 1, 1, 400000, 128000, 1.5, 9, 0.15, 0);
    add_builtin(list, "openai", "gpt-6.1-sol", "GPT-6.1 Sol", "openai-responses", openai, 1, 1, 400000, 128000, 3, 18, 0.3, 0);
    add_builtin(list, "openai", "gpt-6.1-terra", "GPT-6.1 Terra", "openai-responses", openai, 1, 1, 400000, 128000, 3, 18, 0.3, 0);
    add_builtin(list, "openai", "gpt-6.2-sol", "GPT-6.2 Sol", "openai-responses", openai, 1, 1, 400000, 128000, 3, 18, 0.3, 0);
    add_builtin(list, "openai", "gpt-6.2-astra", "GPT-6.2 Astra", "openai-responses", openai, 1, 1, 400000, 128000, 3, 18, 0.3, 0);
    add_builtin(list, "openai", "gpt-6.3-astra", "GPT-6.3 Astra", "openai-responses", openai, 1, 1, 400000, 128000, 3.5, 20, 0.35, 0);
    add_builtin(list, "openai", "gpt-6-astra", "GPT-6 Astra", "openai-responses", openai, 1, 1, 400000, 128000, 3, 18, 0.3, 0);
    add_builtin(list, "openai", "gpt-6-terra", "GPT-6 Terra", "openai-responses", openai, 1, 1, 400000, 128000, 3, 18, 0.3, 0);

    add_builtin(list, "google", "gemini-2.5-pro", "Gemini 2.5 Pro", "google-generative-ai", google, 1, 1, 1048576, 65536, 1.25, 10, 0.31, 0);
    add_builtin(list, "google", "gemini-2.5-flash", "Gemini 2.5 Flash", "google-generative-ai", google, 1, 1, 1048576, 65536, 0.3, 2.5, 0.075, 0);
    add_builtin(list, "google", "gemini-2.5-flash-lite", "Gemini 2.5 Flash Lite", "google-generative-ai", google, 1, 1, 1048576, 65536, 0.1, 0.4, 0.025, 0);
    add_builtin(list, "google", "gemini-2.0-flash", "Gemini 2.0 Flash", "google-generative-ai", google, 0, 1, 1048576, 8192, 0.1, 0.4, 0.025, 0);
    add_builtin(list, "google", "gemini-3-pro-preview", "Gemini 3 Pro", "google-generative-ai", google, 1, 1, 1048576, 65536, 2, 12, 0.5, 0);
    add_builtin(list, "google", "gemini-3-flash-preview", "Gemini 3 Flash", "google-generative-ai", google, 1, 1, 1048576, 65536, 0.5, 3, 0.125, 0);

    add_builtin(list, "deepseek", "deepseek-chat", "DeepSeek Chat", "openai-completions", "https://api.deepseek.com", 0, 0, 128000, 8192, 0.27, 1.1, 0.07, 0);
    add_builtin(list, "deepseek", "deepseek-reasoner", "DeepSeek Reasoner", "openai-completions", "https://api.deepseek.com", 1, 0, 128000, 65536, 0.55, 2.19, 0.14, 0);
    add_builtin(list, "deepseek", "deepseek-v4-flash", "DeepSeek V4 Flash", "openai-completions", "https://api.deepseek.com", 1, 0, 256000, 65536, 0.5, 2, 0.1, 0);
    add_builtin(list, "deepseek", "deepseek-v4.1-flash", "DeepSeek V4.1 Flash", "openai-completions", "https://api.deepseek.com", 1, 0, 256000, 65536, 0.5, 2, 0.1, 0);
    add_builtin(list, "deepseek", "deepseek-v4-flash-0731", "DeepSeek V4 Flash", "openai-completions", "https://api.deepseek.com", 1, 0, 256000, 65536, 0.5, 2, 0.1, 0);

    add_builtin(list, "groq", "llama-3.3-70b-versatile", "Llama 3.3 70B", "openai-completions", "https://api.groq.com/openai/v1", 0, 0, 131072, 32768, 0.59, 0.79, 0, 0);
    add_builtin(list, "groq", "openai/gpt-oss-120b", "GPT OSS 120B", "openai-completions", "https://api.groq.com/openai/v1", 1, 0, 131072, 65536, 0.15, 0.75, 0, 0);
    add_builtin(list, "groq", "openai/gpt-oss-20b", "GPT OSS 20B", "openai-completions", "https://api.groq.com/openai/v1", 1, 0, 131072, 32768, 0.075, 0.3, 0, 0);
    add_builtin(list, "mistral", "mistral-large-latest", "Mistral Large", "openai-completions", "https://api.mistral.ai/v1", 0, 1, 128000, 32768, 2, 6, 0.2, 0);
    add_builtin(list, "mistral", "mistral-small-latest", "Mistral Small", "openai-completions", "https://api.mistral.ai/v1", 0, 1, 128000, 32768, 0.1, 0.3, 0.03, 0);
    add_builtin(list, "mistral", "devstral-medium-latest", "Devstral Medium", "openai-completions", "https://api.mistral.ai/v1", 0, 0, 128000, 32768, 0.4, 2, 0.04, 0);
    add_builtin(list, "xai", "grok-4", "Grok 4", "openai-completions", "https://api.x.ai/v1", 1, 1, 256000, 65536, 3, 15, 0.75, 0);
    add_builtin(list, "xai", "grok-4-fast", "Grok 4 Fast", "openai-completions", "https://api.x.ai/v1", 1, 1, 2000000, 65536, 0.2, 0.5, 0.05, 0);
    add_builtin(list, "xai", "grok-code-fast-1", "Grok Code Fast", "openai-completions", "https://api.x.ai/v1", 0, 0, 256000, 32768, 0.2, 1.5, 0.02, 0);
    add_builtin(list, "xai", "grok-4.7", "Grok 4.7", "openai-completions", "https://api.x.ai/v1", 1, 1, 256000, 65536, 3, 15, 0.75, 0);
    add_builtin(list, "xai", "grok-4-fast-non-reasoning", "Grok 4 Fast", "openai-completions", "https://api.x.ai/v1", 0, 1, 2000000, 65536, 0.2, 0.5, 0.05, 0);
    add_builtin(list, "cerebras", "gpt-oss-120b", "GPT OSS 120B", "openai-completions", "https://api.cerebras.ai/v1", 1, 0, 131072, 65536, 0.35, 0.75, 0, 0);
    add_builtin(list, "cerebras", "qwen-3-coder-480b", "Qwen 3 Coder 480B", "openai-completions", "https://api.cerebras.ai/v1", 0, 0, 262144, 65536, 2, 2, 0, 0);

    add_builtin(list, "openrouter", "anthropic/claude-sonnet-4.5", "Claude Sonnet 4.5", "openai-completions", "https://openrouter.ai/api/v1", 1, 1, 200000, 64000, 3, 15, 0.3, 3.75);
    add_builtin(list, "openrouter", "anthropic/claude-opus-4.1", "Claude Opus 4.1", "openai-completions", "https://openrouter.ai/api/v1", 1, 1, 200000, 32000, 15, 75, 1.5, 18.75);
    add_builtin(list, "openrouter", "openai/gpt-5", "GPT-5", "openai-completions", "https://openrouter.ai/api/v1", 1, 1, 400000, 128000, 1.25, 10, 0.125, 0);
    add_builtin(list, "openrouter", "google/gemini-2.5-pro", "Gemini 2.5 Pro", "openai-completions", "https://openrouter.ai/api/v1", 1, 1, 1048576, 65536, 1.25, 10, 0.31, 0);
    add_builtin(list, "openrouter", "deepseek/deepseek-chat", "DeepSeek Chat", "openai-completions", "https://openrouter.ai/api/v1", 0, 0, 128000, 8192, 0.27, 1.1, 0.07, 0);

    add_builtin(list, "together", "meta-llama/Llama-3.3-70B-Instruct-Turbo", "Llama 3.3 70B", "openai-completions", "https://api.together.xyz/v1", 0, 0, 131072, 8192, 0.88, 0.88, 0, 0);
    add_builtin(list, "fireworks", "accounts/fireworks/models/llama-v3p3-70b-instruct", "Llama 3.3 70B", "openai-completions", "https://api.fireworks.ai/inference/v1", 0, 0, 131072, 8192, 0.9, 0.9, 0, 0);
    add_builtin(list, "nvidia", "meta/llama-3.3-70b-instruct", "Llama 3.3 70B", "openai-completions", "https://integrate.api.nvidia.com/v1", 0, 0, 131072, 8192, 0, 0, 0, 0);
    add_builtin(list, "moonshotai", "kimi-k2-thinking", "Kimi K2 Thinking", "openai-completions", "https://api.moonshot.ai/v1", 1, 0, 262144, 65536, 0.6, 2.5, 0.15, 0);
    add_builtin(list, "minimax", "MiniMax-M2", "MiniMax M2", "openai-completions", "https://api.minimax.io/v1", 1, 0, 204800, 65536, 0.3, 1.2, 0, 0);
    add_builtin(list, "zai", "glm-4.6", "GLM 4.6", "openai-completions", "https://api.z.ai/api/paas/v4", 1, 1, 200000, 128000, 0.6, 2.2, 0.11, 0);
    add_builtin(list, "huggingface", "Qwen/Qwen3-Coder-480B-A35B-Instruct", "Qwen3 Coder 480B", "openai-completions", "https://router.huggingface.co/v1", 0, 0, 262144, 65536, 0.9, 0.9, 0, 0);

    add_builtin(list, "github-copilot", "gpt-4o", "GPT-4o", "openai-completions", "https://api.githubcopilot.com", 0, 1, 128000, 16384, 0, 0, 0, 0);
    add_builtin(list, "github-copilot", "claude-sonnet-4.5", "Claude Sonnet 4.5", "anthropic-messages", "https://api.githubcopilot.com", 1, 1, 200000, 64000, 0, 0, 0, 0);
    add_builtin(list, "opencode", "grok-code", "Grok Code", "openai-completions", "https://opencode.ai/zen/v1", 1, 0, 256000, 65536, 0, 0, 0, 0);
    add_builtin(list, "vercel-ai-gateway", "anthropic/claude-sonnet-4.5", "Claude Sonnet 4.5", "openai-completions", "https://ai-gateway.vercel.sh/v1", 1, 1, 200000, 64000, 3, 15, 0.3, 3.75);
}

static pi_json *json_or_null(pi_json *value) {
    return value;
}

int pi_ai_models_load_json(const pi_json *config, pi_ai_model_list_t *list) {
    if (config == NULL || config->type != PI_JSON_OBJECT) return 0;
    pi_json *providers = pi_json_object_get(config, "providers");
    if (providers == NULL || providers->type != PI_JSON_OBJECT) return 0;
    int added = 0;
    for (size_t i = 0; i < providers->u.object.count; ++i) {
        const pi_json_pair *pp = &providers->u.object.pairs[i];
        const char *provider_id = pp->key;
        const pi_json *provider = pp->value;
        if (provider == NULL || provider->type != PI_JSON_OBJECT) continue;
        const char *provider_base = pi_json_value_string(provider, "baseUrl", NULL);
        const char *provider_api = pi_json_value_string(provider, "api", NULL);
        if (provider_base == NULL) provider_base = pi_ai_default_base_url(provider_id);
        pi_json *models = pi_json_object_get(provider, "models");
        if (models != NULL && models->type == PI_JSON_ARRAY) {
            for (size_t j = 0; j < models->u.array.count; ++j) {
                const pi_json *entry = models->u.array.items[j];
                if (entry == NULL || entry->type != PI_JSON_OBJECT) continue;
                const char *type = pi_json_value_string(entry, "type", "chat");
                if (strcmp(type, "chat") != 0) continue;
                const char *id = pi_json_value_string(entry, "id", NULL);
                if (id == NULL || id[0] == '\0') continue;
                pi_ai_model_t model;
                memset(&model, 0, sizeof(model));
                model.provider = (char *)provider_id;
                model.id = (char *)id;
                model.name = (char *)pi_json_value_string(entry, "name", id);
                model.api = (char *)pi_json_value_string(entry, "api", provider_api != NULL ? provider_api : "openai-completions");
                model.base_url = (char *)pi_json_value_string(entry, "baseUrl", provider_base);
                model.reasoning = pi_json_value_bool(entry, "reasoning", 0);
                pi_json *input = pi_json_object_get(entry, "input");
                if (input != NULL && input->type == PI_JSON_ARRAY) {
                    for (size_t k = 0; k < input->u.array.count; ++k) {
                        const char *mod = input->u.array.items[k]->type == PI_JSON_STRING
                            ? input->u.array.items[k]->u.string.ptr : "";
                        if (strcmp(mod, "image") == 0) model.image_input = true;
                    }
                }
                model.context_window = (long)pi_json_value_int(entry, "contextWindow", 128000);
                model.max_tokens = (long)pi_json_value_int(entry, "maxTokens", 16384);
                pi_json *cost = pi_json_object_get(entry, "cost");
                if (cost != NULL) {
                    model.cost.input = pi_json_value_double(cost, "input", 0);
                    model.cost.output = pi_json_value_double(cost, "output", 0);
                    model.cost.cache_read = pi_json_value_double(cost, "cacheRead", 0);
                    model.cost.cache_write = pi_json_value_double(cost, "cacheWrite", 0);
                }
                pi_json *headers = pi_json_object_get(provider, "headers");
                if (headers != NULL) model.headers = pi_json_copy(headers);
                pi_json *entry_headers = pi_json_object_get(entry, "headers");
                if (entry_headers != NULL) {
                    if (model.headers == NULL) model.headers = pi_json_new_object();
                    for (size_t h = 0; h < entry_headers->u.object.count; ++h) {
                        const pi_json_pair *hp = &entry_headers->u.object.pairs[h];
                        pi_json_object_set(model.headers, hp->key, pi_json_copy(hp->value));
                    }
                }
                pi_json *tlm = pi_json_object_get(entry, "thinkingLevelMap");
                if (tlm != NULL) model.thinking_level_map = pi_json_copy(tlm);
                pi_json *compat = pi_json_object_get(entry, "compat");
                if (compat != NULL) model.compat = pi_json_copy(compat);
                pi_ai_model_list_add_owned(list, pi_ai_model_copy(&model));
                pi_json_free(model.headers);
                pi_json_free(model.thinking_level_map);
                pi_json_free(model.compat);
                added++;
            }
        }
        pi_json *overrides = pi_json_object_get(provider, "modelOverrides");
        if (overrides != NULL && overrides->type == PI_JSON_OBJECT) {
            for (size_t j = 0; j < list->count; ++j) {
                pi_ai_model_t *model = &list->items[j];
                if (strcmp(model->provider, provider_id) != 0) continue;
                pi_json *ov = pi_json_object_get(overrides, model->id);
                if (ov == NULL || ov->type != PI_JSON_OBJECT) continue;
                if (pi_json_has(ov, "baseUrl")) {
                    free(model->base_url);
                    model->base_url = pi_strdup(pi_json_value_string(ov, "baseUrl", provider_base != NULL ? provider_base : ""));
                }
                if (pi_json_has(ov, "name")) {
                    free(model->name);
                    model->name = pi_strdup(pi_json_value_string(ov, "name", model->id));
                }
                if (pi_json_has(ov, "contextWindow")) model->context_window = (long)pi_json_value_int(ov, "contextWindow", model->context_window);
                if (pi_json_has(ov, "maxTokens")) model->max_tokens = (long)pi_json_value_int(ov, "maxTokens", model->max_tokens);
                pi_json *cost = pi_json_object_get(ov, "cost");
                if (cost != NULL) {
                    model->cost.input = pi_json_value_double(cost, "input", model->cost.input);
                    model->cost.output = pi_json_value_double(cost, "output", model->cost.output);
                    model->cost.cache_read = pi_json_value_double(cost, "cacheRead", model->cost.cache_read);
                    model->cost.cache_write = pi_json_value_double(cost, "cacheWrite", model->cost.cache_write);
                }
            }
        }
    }
    (void)json_or_null;
    return added;
}

int pi_ai_models_load_file(const char *path, pi_ai_model_list_t *list) {
    if (path == NULL) return 0;
    char *error = NULL;
    pi_json *config = pi_read_json_file(path, &error);
    free(error);
    if (config == NULL) return 0;
    int added = pi_ai_models_load_json(config, list);
    pi_json_free(config);
    return added;
}

char *pi_ai_resolve_api_key(const char *provider, const char *explicit_key,
                            const char *auth_json_path) {
    if (explicit_key != NULL && explicit_key[0] != '\0') return pi_strdup(explicit_key);
    if (provider == NULL) return NULL;
    const char *env_name = pi_ai_provider_env_var(provider);
    if (env_name != NULL) {
        const char *value = getenv(env_name);
        if (value != NULL && value[0] != '\0') return pi_strdup(value);
    }
    const char *fallback = getenv("PI_API_KEY");
    if (fallback != NULL && fallback[0] != '\0') return pi_strdup(fallback);
    if (auth_json_path != NULL) {
        char *error = NULL;
        pi_json *auth = pi_read_json_file(auth_json_path, &error);
        free(error);
        if (auth != NULL) {
            pi_json *entry = pi_json_object_get(auth, provider);
            char *key = NULL;
            if (entry != NULL && entry->type == PI_JSON_OBJECT) {
                const char *stored = pi_json_value_string(entry, "key", NULL);
                if (stored == NULL) stored = pi_json_value_string(entry, "access", NULL);
                if (stored == NULL) stored = pi_json_value_string(entry, "accessToken", NULL);
                if (stored == NULL) stored = pi_json_value_string(entry, "apiKey", NULL);
                if (stored != NULL && stored[0] != '\0') {
                    if (stored[0] == '!') {
                        pi_exec_result_t result;
                        pi_shell_run(stored + 1, NULL, 10000, &result);
                        if (result.exit_code == 0 && result.output != NULL) {
                            char *trimmed = pi_str_trim_dup(result.output);
                            if (trimmed[0] != '\0') key = pi_strdup(trimmed);
                            free(trimmed);
                        }
                        pi_exec_result_free(&result);
                    } else {
                        key = pi_strdup(stored);
                    }
                }
            }
            pi_json_free(auth);
            if (key != NULL) return key;
        }
    }
    if (strcmp(provider, "openai") == 0) {
        const char *value = getenv("PITH_API_KEY");
        if (value != NULL && value[0] != '\0') return pi_strdup(value);
    }
    return NULL;
}

static double fuzzy_score(const char *needle, const char *haystack) {
    size_t nlen = strlen(needle);
    size_t hlen = strlen(haystack);
    if (nlen == 0) return 0;
    if (nlen > hlen) return 1e9;
    size_t hi = 0;
    double score = 0;
    size_t last = 0;
    int have_last = 0;
    for (size_t i = 0; i < nlen; ++i) {
        char c = (char)tolower((unsigned char)needle[i]);
        while (hi < hlen && (char)tolower((unsigned char)haystack[hi]) != c) hi++;
        if (hi >= hlen) return 1e9;
        if (have_last) {
            size_t gap = hi - last - 1;
            if (gap == 0) score -= 2;
            else score += (double)gap * 0.5;
        }
        score += (double)hi * 0.01;
        last = hi;
        have_last = 1;
        hi++;
    }
    return score;
}

pi_ai_model_t *pi_ai_model_find_exact(const pi_ai_model_list_t *list,
                                      const char *provider, const char *id) {
    if (list == NULL || id == NULL) return NULL;
    for (size_t i = 0; i < list->count; ++i) {
        pi_ai_model_t *model = &list->items[i];
        if (provider != NULL && provider[0] != '\0' && strcmp(model->provider, provider) != 0) continue;
        if (strcmp(model->id, id) == 0) return model;
    }
    return NULL;
}

pi_ai_model_t *pi_ai_model_find(const pi_ai_model_list_t *list,
                                const char *pattern, const char *provider,
                                const char *explicit_api_key) {
    if (list == NULL || pattern == NULL || pattern[0] == '\0') return NULL;
    char *lower = pi_str_lower(pattern);
    char *provider_part = NULL;
    const char *search_id = lower;
    const char *slash = strchr(lower, '/');
    if (slash != NULL) {
        provider_part = pi_strndup(lower, (size_t)(slash - lower));
        search_id = slash + 1;
    }
    char *thinking = strchr(lower, ':');
    if (thinking != NULL) *thinking = '\0';
    if (provider_part != NULL) {
        char *p = strchr(provider_part, ':');
        if (p != NULL) *p = '\0';
    }
    pi_ai_model_t *best = NULL;
    double best_score = 1e10;
    for (size_t i = 0; i < list->count; ++i) {
        pi_ai_model_t *model = &list->items[i];
        if (provider != NULL && provider[0] != '\0' && strcmp(model->provider, provider) != 0) continue;
        if (provider_part != NULL && strcmp(model->provider, provider_part) != 0) continue;
        char *mid = pi_str_lower(model->id);
        char *mname = pi_str_lower(model->name != NULL ? model->name : model->id);
        double score;
        if (strcmp(mid, search_id) == 0 || strcmp(mname, search_id) == 0) {
            score = -100.0;
        } else {
            double s1 = fuzzy_score(search_id, mid);
            double s2 = fuzzy_score(search_id, mname);
            if (s2 < s1) s1 = s2;
            if (s1 >= 1e9 && strstr(mid, search_id) == NULL && strstr(mname, search_id) == NULL) {
                free(mid);
                free(mname);
                continue;
            }
            if (s1 >= 1e9) {
                size_t pos = strstr(mid, search_id) != NULL
                    ? (size_t)(strstr(mid, search_id) - mid)
                    : (size_t)(strstr(mname, search_id) - mname);
                s1 = 10.0 + (double)pos * 0.1;
            }
            score = s1;
            if (explicit_api_key != NULL && explicit_api_key[0] != '\0') score -= 0.001;
            else {
                const char *env = pi_ai_provider_env_var(model->provider);
                if (env != NULL && getenv(env) != NULL) score -= 0.0005;
            }
        }
        free(mid);
        free(mname);
        if (score < best_score) {
            best_score = score;
            best = model;
        }
    }
    free(provider_part);
    free(lower);
    return best;
}

pi_json *pi_ai_model_to_json(const pi_ai_model_t *model) {
    if (model == NULL) return NULL;
    pi_json *object = pi_json_new_object();
    pi_json_object_set_cstr(object, "id", model->id);
    pi_json_object_set_cstr(object, "name", model->name);
    pi_json_object_set_cstr(object, "api", model->api);
    pi_json_object_set_cstr(object, "provider", model->provider);
    pi_json_object_set_cstr(object, "baseUrl", model->base_url);
    pi_json_object_set_bool(object, "reasoning", model->reasoning);
    pi_json *input = pi_json_new_array();
    pi_json_array_push_cstr(input, "text");
    if (model->image_input) pi_json_array_push_cstr(input, "image");
    pi_json_object_set(object, "input", input);
    pi_json_object_set_int(object, "contextWindow", model->context_window);
    pi_json_object_set_int(object, "maxTokens", model->max_tokens);
    pi_json *cost = pi_json_new_object();
    pi_json_object_set_double(cost, "input", model->cost.input);
    pi_json_object_set_double(cost, "output", model->cost.output);
    pi_json_object_set_double(cost, "cacheRead", model->cost.cache_read);
    pi_json_object_set_double(cost, "cacheWrite", model->cost.cache_write);
    pi_json_object_set(object, "cost", cost);
    return object;
}
