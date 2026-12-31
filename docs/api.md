# Pi C API Reference

Public headers live under `include/<package>/`. Each package is an
independent C11 static library linked through CMake targets `pi_<package>`.

## Base utilities (`pi_base`)

Headers: `base/json.h`, `base/pi_util.h`, `base/pi_http.h`,
`base/pi_process.h`.

### Ordered JSON

```c
#include "base/json.h"

pi_json *value = pi_json_parse("{\"a\":1}", 7, NULL);
pi_json *obj = pi_json_new_object();
pi_json_object_set_cstr(obj, "name", "pi");
pi_json_object_set_int(obj, "count", 2);
char *text = pi_json_dump(obj, -1, NULL);
free(text);
pi_json_free(obj);
pi_json_free(value);
```

Key insertion order is preserved; replacing an existing key keeps its position.
`pi_json_equal` performs deep structural equality. Convenience setters/getters
cover strings, integers, doubles, and booleans.

### Strings, paths, files, and processes

```c
#include "base/pi_util.h"
#include "base/pi_process.h"

pi_buf_t buf;
pi_buf_init(&buf);
pi_buf_appendf(&buf, "value=%d", 42);
char *text = pi_buf_steal(&buf);

char *abs = pi_path_absolute("file.txt");
char *content = pi_read_file(abs, NULL);
int rc = pi_write_file(abs, "data", 4);

pi_exec_result_t result;
pi_exec_result_init(&result);
const char *argv[] = {"sh", "-c", "printf ok", NULL};
pi_exec_run(argv, NULL, NULL, 0, 5000, &result);
pi_exec_result_free(&result);
```

Utilities include dynamic buffers, string lists, splitting/joining, path
normalization and expansion, recursive directory creation/removal, JSON file
helpers, ISO timestamps, UUIDv7 generation, base64 encoding/decoding, UTF-8
width/truncation, token estimation, and shell quoting.

Glob helpers match Pi-style patterns: `pi_glob_match(pattern, text, flags)`
supports `*`, `?`, `**`, `[abc]`/`[!a-z]` character classes, `{a,b}` brace
lists, numeric and alphabetic `{1..3}`/`{a..c}` ranges, and backslash escapes.
Extglob groups `@(...)`, `?(...)`, `+(...)`, `*(...)`, and `!(...)` support
`|` alternatives and nested groups; `PI_GLOB_PATHNAME` keeps them within a
single path segment.
`PI_GLOB_CASE_INSENSITIVE` enables case-insensitive matching and
`PI_GLOB_PATHNAME` restricts `*`/`?`/classes to path segments while `**`
crosses directories. `pi_glob_split_patterns` splits comma-separated pattern
lists without breaking commas inside braces or classes, and
`pi_glob_has_magic` detects unescaped glob metacharacters.

### HTTP

```c
#include "base/pi_http.h"

pi_http_headers_t headers;
pi_http_headers_init(&headers);
pi_http_headers_add(&headers, "Content-Type", "application/json");
pi_http_response_t response;
pi_http_post("http://127.0.0.1:8080/v1/chat/completions",
             &headers, body, body_len, 30000, &response);
```

HTTP uses the `curl` executable (no libcurl headers required), supports status
and header capture, request bodies through temporary files, and streaming chunk
callbacks for SSE responses.

## Schema (`pi_schema`)

Header: `schema/pi_schema.h`.

```c
pi_schema_errors_t errors;
int ok = pi_schema_validate(schema, value, &errors);
pi_json *report = pi_schema_errors_to_json(&errors);
pi_schema_errors_free(&errors);
```

Supports boolean schemas, local `$ref`, `$defs`, type checks, enum/const,
numeric bounds and `multipleOf`, string lengths/pattern/format, array
items/prefixItems/additionalItems/uniqueItems/contains, object
properties/patternProperties/additionalProperties/required/dependentRequired/
dependentSchemas/propertyNames, and `allOf`/`anyOf`/`oneOf`/`not`/`if-then-else`.
Errors carry JSON Pointer paths and failing keywords.

## Telemetry (`pi_telemetry`)

Header: `telemetry/pi_telemetry.h`.

```c
pi_telemetry_t *telemetry = pi_telemetry_new();
pi_span_t *span = pi_telemetry_start_span(telemetry, NULL, NULL, "request", attrs);
pi_telemetry_span_add_event(span, "started", NULL);
pi_telemetry_span_end(span);
pi_json *trace = pi_telemetry_get_trace(telemetry, span->trace_id);
```

Spans track trace and parent IDs, wall-clock times, attributes, events, links,
and status/errors. `pi_telemetry_find_traces` filters by name/time/limit.
Metrics aggregate count, sum, min, and max per name/kind/unit/attributes.
`pi_telemetry_render_trace` formats a tree view.

## AI providers (`pi_ai`)

Header: `ai/pi_ai.h`.

```c
pi_ai_model_list_t models;
pi_ai_model_list_init(&models);
pi_ai_models_load_builtin(&models);
pi_ai_models_load_file("~/.pi/agent/models.json", &models);

pi_ai_model_t *model = pi_ai_model_find(&models, "sonnet", NULL, NULL);
char *key = pi_ai_resolve_api_key(model->provider, NULL,
                                  "~/.pi/agent/auth.json");

pi_ai_request_t request = {0};
request.messages = messages;
request.tools = tools;
request.api_key = key;
request.stream = true;
request.on_event = on_event;

pi_ai_response_t response;
pi_ai_complete(model, &request, &response);

pi_ai_response_free(&response);
pi_ai_model_list_free(&models);
```

Supported APIs:

- `openai-completions` (OpenAI-compatible chat completions, streaming and
  non-streaming, tools, reasoning fields, images, usage)
- `openai-responses` (OpenAI Responses API, streaming events and non-streaming
  output items)
- `anthropic-messages` (Anthropic Messages API, thinking blocks, tool use,
  tool results, cache usage)
- `google-generative-ai` (Gemini content/parts, function calls, usage)

The built-in catalog is generated from Pi 1.12.0 and contains 1422 models that
target the four implemented wire APIs, including provider/base URL, pricing,
context/output limits, image input, compat flags, thinking-level maps and input
limits. `models.json` adds providers/models and overrides base URLs, costs,
limits, thinking maps and input limits. Usage cost is calculated per million
tokens. API keys resolve from explicit values, provider environment variables,
`auth.json`, and `PI_API_KEY` / `PITH_API_KEY` fallbacks. Base URLs with
`{CLOUDFLARE_ACCOUNT_ID}` / `{CLOUDFLARE_GATEWAY_ID}` placeholders resolve from
the environment at request time.

## Agent core (`pi_agent`)

Header: `agent/pi_agent.h`.

```c
pi_agent_options_t options = {0};
options.stream = true;
options.on_event = on_event;
options.on_tool = on_tool;
pi_agent_t *agent = pi_agent_new(model, &options);

pi_agent_set_system_prompt(agent, "You are helpful.");
/* Or pass a structured system message with sections/toolsAdded. */
pi_agent_set_system_message(agent, system_message_json);
pi_agent_set_tool(agent, "read", "Read files", schema);
pi_agent_steer(agent, "change direction");
int rc = pi_agent_prompt(agent, "hello");
```

The agent loop emits `agent_start`, `turn_start`, `message_start`,
`message_update`, `message_end`, `tool_execution_start`, `tool_execution_end`,
`turn_end`, `auto_retry_start`, `auto_retry_end`, `agent_end`, and
`agent_settled`. System messages are emitted once per run from
`pi_agent_set_system_message` or the plain system prompt; user messages use
content-block arrays; assistant messages include usage, duration, and thinking
level metadata. Tool calls execute sequentially, tool results are appended as
`toolResult` messages, and retries retry transient provider failures. Steering
messages enter after the current turn; follow-up messages enter when the run
would otherwise finish. Queue modes are `all` and `one-at-a-time`.

## MCP client (`pi_mcp`)

Header: `mcp/pi_mcp.h`.

```c
pi_mcp_client_t *client = pi_mcp_client_new_stdio(
    "demo", "python3", args, env, cwd);
char *error = NULL;
pi_mcp_client_initialize(client, &error);
pi_json *tools = NULL;
pi_mcp_client_list_tools(client, &tools, &error);
pi_json *result = NULL;
pi_mcp_client_call_tool(client, "echo", arguments, &result, &error);
```

Also supports HTTP endpoints (`pi_mcp_client_new_http`) and
`resources/list`, `resources/read`, `resources/templates/list`,
`prompts/list`, `prompts/get`. Configuration helpers load, modify, and save
`mcp.json` (`mcpServers` object with stdio `command`/`args`/`env`/`cwd` or
streamable HTTP `url`/`headers`). The coding-agent runtime merges global and
trusted project MCP files, applies project overrides for
`enabled`/`exposure`/`toolExposure`, and maps each tool's exposure to direct,
codemode (including nested calls with a runtime callback), tool_search
deferred loading, or hidden.

## TUI (`pi_tui`)

Headers: `tui/pi_tui.h`, `tui/pi_fuzzy.h`.

- Terminal raw mode, alternate screen, size detection, key reading
- Key parser for UTF-8, arrows, navigation, delete, page keys, bracketed paste,
  Kitty CSI-u modifiers/alternate keys/release events, and SGR mouse events
- Differential screen buffer with resize and fullscreen redraw
- Themes (markdown and syntax color tokens, variable/OKHSL/OKLCH resolution), ANSI styling, markdown rendering (headings, lists, tables, blockquotes, links, emphasis, fenced code), and multi-language syntax highlighting
- Interactive TUI mapping of parsed pi theme JSON onto its semantic palette
- Single-line input, multiline editor with history, fuzzy select list, scroll
  view, loader frames, UTF-8 width and truncation, and constrained editor range
  replacement for completion insertion
- Fuzzy matching and filtering aligned with Pi's scoring (anchors, consecutive
  runs, word boundaries, tokenized filters, swapped alpha-numeric tokens)

## Codemode (`pi_codemode`)

Header: `codemode/pi_codemode.h`.

```c
pi_codemode_context_t ctx = {
    .call_tool = call_tool,
    .user_data = user,
    .tools = tool_definitions,
    .store = json_store,
};
pi_codemode_result_t result;
char *error = NULL;
pi_codemode_run("const r = await tools.read({path: 'x'}); return r;",
                &ctx, &result, &error);
```

The JavaScript subset supports variables, expressions, objects/arrays, member
and index access, optional chaining (`?.` for properties, indexes, and calls),
spread in arrays/objects/calls, rest parameters, object property shorthand,
array callbacks (`map`, `filter`, `forEach`, `find`, `some`, `every`,
`reduce`), `await`, `const`/`let`/`var`, `return`, conditionals, loops,
`if`/`else`, `try`/`catch`/`throw`, template literals, and function
declarations.
Globals include `tools.<name>`, `text()`, `image()`, `console.*`, `store()`,
`load()`, `Promise.allSettled`, `Promise.all`, `JSON`, `Object`, `Array`,
`String`, `Number`, `Boolean`, `parseInt`, `parseFloat`, `isNaN`,
`searchTools`, `describeTool`, `api`, and `ALL_TOOLS`. Scripts honor the
`// @options:` line for `max_output_tokens` and `timeout_ms`.

## Durable runtime (`pi_durable`)

Header: `durable/pi_durable.h`.

`pi_durable_open` opens an append-only JSONL commit log (or an in-memory
session when passed `NULL`). Conversations form a forkable tree of typed
entries. Documents are JSON values changed in commits. Submissions support
idempotent `requestId` retries and completion status. Tasks are durable
checkpointed records with status, phase, attempts, input, output, error, and
checkpoint data. Usage totals aggregate assistant and compaction usage.
`pi_durable_compact` appends a compaction entry; `pi_durable_transcript`
projects compaction-aware messages. Observers receive every durable commit.

## Remote environment (`pi_env`)

Header: `env/pi_env.h`.

The wire protocol uses big-endian frames with request/result/error/event/
cancel/ping types and a `PI-ENV <token>` sync line. `pi-env serve --token <hex>`
is the daemon; `pi-env paths` prints data/state/tools directories.

`pi_env_local_new` provides direct local operations. `pi_env_remote_new` wraps
a `pi_env_client_t` connected to a daemon (locally or through SSH). Operations
cover `hello`, `lstat`, `realpath`, read/write/append, mkdir, rm, rename,
`listFiles` with exclusions/limits, and `exec` with cwd, timeout, and streamed
stdout/stderr events. Clients support stdio and SSH connections with strict
host-key options.

## Chord (`pi_chord`)

Header: `chord/pi_chord.h`.

- `pi_chord_store_*`: persistent JSON document store with JSON Pointer get/set/
  delete, versioning, watchers, export/import
- `pi_chord_tx_*`: optimistic transactions with expected-version checks,
  commit/rollback, and conflict errors
- `pi_chord_host_*`: typed object host with factories, methods, per-principal
  params-keyed object instances, reference counting, facet load/reload/unload,
  and facet listing
- JSON Pointer helpers, locale number formatting, and time formatting

## Evals (`pi_evals`)

Header: `evals/pi_evals.h`.

Suites collect cases, task text, expected output, and variants. A runner
callback executes an arm and a scorer ranks it. `pi_eval_suite_run` repeats
variants, computes mean scores and lift between the first two variants, and
returns a JSON report. `pi_eval_suite_write_report` persists it.

## Coding agent internals (`pi_coding_agent`)

The CLI package is organized into modules under
`packages/coding-agent/`:

- `main.c` — argument parsing, validation, prompt assembly, print/JSON/RPC/
  interactive dispatch, legacy tool command
- `runtime.c` — runtime setup, model/tool selection, agent event bridge,
  session persistence, compaction, cwd/session rebinding, RPC loop, and the
  interactive terminal loop
- `interactive.c` — fullscreen TUI rendering, autocomplete/search/selectors,
  cross-project session picker and missing-cwd resolution, theme/setting
  application, and the prompt worker UI
- `session.c` — JSONL v3 session trees, context projection, compaction/edit
  handling, fork/clone, discovery, migration, HTML export
- `tools.c` — read, write, edit, bash, powershell, grep, find, ls, codemode,
  tool_search with Pi-compatible output truncation and selection rules
- `config.c` — settings merge and trust, `models.json` catalog loading, auth
  resolution and provider display names
- `resources.c` — context files, structured system prompt sections and builder,
  skills (including `~/.agents/skills`), prompt templates, themes, extensions,
  command expansion, MCP config merging/overrides
- `commands.c` — package, auth, and MCP subcommands matching Pi output and JSON
  shapes
