/**
 * @file pith_provider.h
 * @brief LLM provider integration (OpenAI-compatible and Anthropic APIs)
 *
 * The provider performs chat completions over HTTP using the `curl` command
 * line tool (no libcurl development headers required). API keys are resolved
 * from the environment when not supplied explicitly:
 *
 *   OpenAI:       OPENAI_API_KEY, then PITH_API_KEY
 *   Anthropic:    ANTHROPIC_API_KEY, then PITH_API_KEY
 *   compatible:   PITH_API_KEY, then OPENAI_API_KEY
 *
 * A custom base URL (for OpenAI-compatible endpoints and local mocks) can be
 * supplied explicitly or through the PITH_BASE_URL environment variable.
 */

#ifndef PITH_PROVIDER_H
#define PITH_PROVIDER_H

#include <stddef.h>

#include "pith/base/json.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PITH_PROVIDER_KIND_OPENAI = 0,
    PITH_PROVIDER_KIND_ANTHROPIC = 1,
    PITH_PROVIDER_KIND_OPENAI_COMPAT = 2
} pith_provider_kind_t;

/* Opaque provider handle; storage is private to pith_provider.c. */
typedef struct pith_provider pith_provider_t;

/**
 * Tool call returned by a provider. Strings are owned by the containing
 * pith_provider_response_t. @c arguments is a JSON object encoded as text.
 */
typedef struct pith_provider_tool_call {
    char *id;
    char *name;
    char *arguments;
} pith_provider_tool_call_t;

/**
 * Tool definition sent to a provider.
 * @c parameters is a JSON Schema object encoded as text.
 * All strings are borrowed from the caller.
 */
typedef struct pith_provider_tool {
    const char *name;
    const char *description;
    const char *parameters;
} pith_provider_tool_t;

/**
 * Full chat-completion result, including text and optional tool calls.
 */
typedef struct pith_provider_response {
    char *content;
    size_t content_len;
    pith_provider_tool_call_t *tool_calls;
    size_t tool_call_count;
    size_t prompt_tokens;
    size_t completion_tokens;
} pith_provider_response_t;

/**
 * @brief Create a provider.
 *
 * @param name    "openai", "anthropic", or any name for a compatible endpoint.
 * @param model   Model identifier (required, non-empty).
 * @param api_key API key, or NULL/empty to resolve from the environment.
 * @param base_url Base URL override (e.g. "http://127.0.0.1:8080/v1"), or
 *                NULL/empty to use the provider default. Required for names
 *                other than "openai" and "anthropic".
 * @return New provider, or NULL on invalid arguments/allocation failure.
 */
pith_provider_t *pith_provider_create(const char *name, const char *model,
                                      const char *api_key, const char *base_url);

/* Deep copy a provider (the copy owns its strings). */
pith_provider_t *pith_provider_copy(const pith_provider_t *provider);

void pith_provider_free(pith_provider_t *provider);

const char *pith_provider_get_name(const pith_provider_t *provider);
const char *pith_provider_get_model(const pith_provider_t *provider);
const char *pith_provider_get_base_url(const pith_provider_t *provider);
pith_provider_kind_t pith_provider_get_kind(const pith_provider_t *provider);

/**
 * @brief Build a chat completion request body from a messages array.
 *
 * @param messages Array of objects with string "role" and "content" fields.
 * @return malloc'd JSON request body, or NULL on failure. Free with free().
 */
char *pith_provider_build_request(const pith_provider_t *provider,
                                  const pi_json *messages);

/**
 * @brief Parse a provider response body.
 *
 * On success returns PITH_OK and allocates @p content (free with free()).
 * Token usage is optional; pass NULL for either pointer to ignore it.
 * On an API error body returns PITH_ERR_HTTP_ERROR and fills @p error.
 */
int pith_provider_parse_response(const pith_provider_t *provider,
                                 const char *body, size_t body_len,
                                 char **content, size_t *content_len,
                                 size_t *prompt_tokens,
                                 size_t *completion_tokens,
                                 char *error, size_t error_size);

/**
 * @brief POST a request body to the provider endpoint using curl.
 *
 * The response body is malloc'd into @p response (free with free()).
 * @p error optionally receives a diagnostic message.
 */
int pith_provider_post(const pith_provider_t *provider, const char *body,
                       char **response, size_t *response_len,
                       char *error, size_t error_size);

/**
 * @brief Build request, POST it, and parse the response in one call.
 */
int pith_provider_chat(const pith_provider_t *provider,
                       const pi_json *messages,
                       char **content, size_t *content_len,
                       size_t *prompt_tokens, size_t *completion_tokens,
                       char *error, size_t error_size);

/**
 * @brief Initialize/free a full provider response.
 * pith_provider_response_init zeroes the structure; free releases strings.
 */
void pith_provider_response_init(pith_provider_response_t *response);
void pith_provider_response_free(pith_provider_response_t *response);

/**
 * @brief Build a request body from pi-style messages and optional tools.
 *
 * Messages may use simple string content or pi content-block arrays. Roles are
 * "system", "user", "assistant" (with optional toolCall blocks) and
 * "toolResult" (with toolCallId/toolName/isError). They are converted to each
 * provider's wire format; tool definitions are sent as OpenAI functions or
 * Anthropic tools.
 *
 * @return malloc'd JSON request body, or NULL on failure.
 */
char *pith_provider_build_request_with_tools(
    const pith_provider_t *provider, const pi_json *messages,
    const pith_provider_tool_t *tools, size_t tool_count);

/**
 * @brief Parse a provider response including tool calls and usage.
 */
int pith_provider_parse_response_full(const pith_provider_t *provider,
                                      const char *body, size_t body_len,
                                      pith_provider_response_t *response,
                                      char *error, size_t error_size);

/**
 * @brief Build, POST, and parse a chat completion with optional tools.
 */
int pith_provider_chat_full(const pith_provider_t *provider,
                            const pi_json *messages,
                            const pith_provider_tool_t *tools,
                            size_t tool_count,
                            pith_provider_response_t *response,
                            char *error, size_t error_size);

#ifdef __cplusplus
}
#endif

#endif /* PITH_PROVIDER_H */
