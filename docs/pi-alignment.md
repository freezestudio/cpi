# Pi Alignment Notes

Reference: `earendil-works/pi` **1.12.0** (`packages/` only;
`earendil-works/pi-chat` is intentionally excluded).

## Package coverage

| Pi package | Status in this repository |
| --- | --- |
| `@earendil-works/pi-schema` | JSON Schema validator with drafts 7/2020-12 keywords, `$ref`, formats, and JSON Pointer errors |
| `@earendil-works/pi-telemetry` | Spans/traces/events/links/metrics store, query helpers, renderer |
| `@earendil-works/pi-ai` | Generated Pi 1.12.0 built-in model catalog (1422 models for the four implemented wire APIs) + `models.json`, auth resolution, OpenAI completions/responses, Anthropic messages, Google generative AI, streaming SSE and JSON parsing, tool calls, reasoning/thinking, images, cost calculation, compat/thinking-map/input-limit metadata |
| `@earendil-works/pi-agent-core` | Agent loop, streaming deltas, tool execution, steering/follow-up queues, queue modes, retries, abort, finalized messages |
| `@earendil-works/pi-mcp` | JSON-RPC MCP client over stdio and streamable HTTP, initialize/list/call tools, resources, prompts, config editing |
| `@earendil-works/pi-tui` | Raw terminal, alternate screen, differential screen flush, key parsing, input/editor/select/scroll/loader components, themes, markdown, syntax highlighting, fuzzy matcher |
| `@earendil-works/pi-codemode` | JavaScript subset sandbox with injected `tools`, arrow functions, array callbacks (`map`/`filter`/`reduce`/`forEach`/`find`), text/image/console output, `store`/`load`, `Promise.allSettled`, discovery helpers, output/time limits |
| `@earendil-works/pi-durable` | Append-only JSONL commits, conversations/forks, entries, submissions with request IDs, tasks with checkpoints/attempts, documents, usage totals, compaction, observers |
| `@earendil-works/pi-env` | Framed protocol, `pi-env` daemon, sync line, local and remote environments, file operations, listFiles, exec streaming, SSH connection helper |
| `@earendil-works/chord` | JSON document store with pointer operations, transactions/conflicts/watchers, typed object host with factories/methods/refs, facets/reload |
| `@earendil-works/pi-evals` | Suite runner with cases/variants/repetitions, scoring, lift, JSON report |
| `@earendil-works/pi-coding-agent` | CLI, settings/trust, sessions JSONL v3, context/resources/skills/templates, tools, providers, print/JSON/RPC/interactive modes, async RPC prompt/steer/abort handling, MCP tools and resource tools, tool_search loading, package/auth/MCP subcommands |

## CLI alignment highlights

- Argument parsing covers Pi 1.12 options, short aliases (`-nt`, `-nbt`,
  `-xt`, `-ne`, `-ns`, `-np`, `-nc`, `-na`, etc.), validation rules, and
  session-option conflicts.
- `@file` text/image processing, trimmed piped stdin, first-message
  concatenation, and additional print-mode messages are implemented.
- Help and version output match Pi's CLI surface; `--export` prints
  `Exported to: ...` and defaults to `pi-session-<basename>.html`.
- `--list-models` shows credentialed models in Pi's provider/model/context/
  max-out/thinking/images table, with login guidance when none are available
  and `No models matching "..."` for empty filters.
- Model selection supports `provider/id`, fuzzy matching, `:thinking` suffixes,
  `--thinking`, custom `models.json`, `PITH_BASE_URL`, and auth resolution from
  environment, `auth.json`, and `models.json`. Resumed sessions restore the
  latest recorded model and thinking level.
- `pi auth` matches Pi's help, validation, check JSON fields
  (`status`/`provider`/`reason`/`authType`/`credentials`), ready/credential
  output, logout messages, and provider error reporting.
- `pi install`, `remove`, `uninstall`, `update`, `list`, and `config` match Pi's
  subcommand help text and accept the `--approve`, `--no-approve`, and
  `--extension` package flags. Main help lists the supported Qwen and Xiaomi
  provider environment variables and bearer-token auth example.
- `pi list` reports user and project package sections; `pi mcp` matches Pi's
  add/remove/list messages, JSON report shape, and project-scope handling.
- Session files are JSONL v3 with complete entry types, initial
  model/thinking entries, tree reconstruction, compaction-aware context
  building, context edits, branch summaries, custom messages, labels,
  model/thinking changes, usage entries, migration of v1/v2, forking/cloning,
  discovery by path/ID/prefix, and HTML export.
- JSON and RPC events emit Pi-shaped system messages (structured `sections` and
  `toolsAdded`), user content blocks, assistant usage/response metadata/
  duration/thinking level, tool-result duration, and queue/thinking events.
- RPC mode implements the documented command set, JSONL framing, response
  correlation, parse errors, and streaming session events. Prompts run on a
  worker thread so steering, follow-up, abort, queue clearing, and state reads
  are handled while streaming; queue updates are emitted as the queue changes.
  Available-model/thinking-level responses are credential- and model-aware,
  thinking levels clamp like Pi, model cycling uses available/scoped models,
  and session entry/name/message synchronization matches Pi's response shapes.
  `get_state` always returns a model object (Pi's `unknown` placeholder when
  none is selected), `set_thinking_level` accepts and clamps arbitrary levels,
  `get_last_assistant_text` omits missing text, invalid queue modes are
  no-ops, `get_commands` includes the built-in `mcp` command, and RPC bash
  executions update both session entries and agent message state.
  Context token estimates follow Pi's per-message rules (image blocks count as
  4800 characters, `excludeFromContext` is respected, and the last assistant
  usage anchors trailing-message estimates).
- Built-in tools implement Pi's truncation limits (2000 lines / 50KB), tail
  truncation for bash with temp-file saving, exact unique edit replacements
  against original content, `.gitignore`-aware grep/find, ls formatting, image
  reads, codemode, and `tool_search`.
- MCP servers configured in `mcp.json` (global and trusted project files, with
  project overrides for `enabled`/`exposure`/`toolExposure`) are connected at
  startup. Exposures are `codemode` (default, nested calls included), `deferred`
  (`tool_search`), `direct` (`mcp__server__tool`), and `hidden`; codemode and
  tool_search auto-enable when needed (with `autoEnableCodemode` control).
  Resource-capable servers expose `list_mcp_resources`,
  `list_mcp_resource_templates`, and `read_mcp_resource`.
- `tool_search` adds matching deferred built-in and MCP tools to the current
  agent turn and records loaded tools on the session branch for later prompts.
- Skills discover `<agent-dir>/skills`, trusted `.pi/skills`, `~/.agents/skills`,
  and trusted project `.agents/skills` in addition to configured paths.
- Interactive mode provides a minimal fullscreen terminal view with editor,
  transcript, status, slash commands, and prompt execution.

## Known differences

- The codemode runtime is a compact C JavaScript subset interpreter, not
  QuickJS/WASM; advanced JavaScript features and the external `models.*` APIs
  are limited. MCP exposure and nested codemode calls are implemented, but the
  full discovery namespace metadata and demotion of non-declarable schemas are
  simplified.
- Microsoft Bedrock, Google Vertex, Azure-native, and Mistral-native wire APIs
  are not separately implemented; cloud payloads can target supported APIs
  through `models.json`. The generated built-in catalog currently contains the
  1422 Pi 1.12.0 models that target the four implemented wire APIs; models
  exclusive to unsupported wire APIs are omitted until those providers exist.
- The built-in `llama.cpp` extension (including the `llama` slash/RPC command)
  is not implemented; `get_commands` exposes the built-in `mcp` command only.
- In-process TypeScript extension loading is not supported; built-in extension
  flags and resource discovery are tracked, while custom extensions are
  recorded rather than executed as JavaScript modules.
- The interactive session picker and cross-project fork prompts are simplified.
- TUI markdown/syntax highlighting and chord HTTP/plugin surfaces are compact
  implementations focused on core behavior.
