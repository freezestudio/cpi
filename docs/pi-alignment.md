# Pi Alignment Notes

Reference: `earendil-works/pi` **1.12.0** (`packages/` only;
`earendil-works/pi-chat` is intentionally excluded).

## Package coverage

| Pi package | Status in this repository |
| --- | --- |
| `@earendil-works/pi-schema` | JSON Schema validator with drafts 7/2020-12 keywords, `$ref`, formats, and JSON Pointer errors |
| `@earendil-works/pi-telemetry` | Spans/traces/events/links/metrics store, query helpers, renderer |
| `@earendil-works/pi-ai` | Built-in model catalog + `models.json`, auth resolution, OpenAI completions/responses, Anthropic messages, Google generative AI, streaming SSE and JSON parsing, tool calls, reasoning/thinking, images, cost calculation |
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
- Model selection supports `provider/id`, fuzzy matching, `:thinking` suffixes,
  `--thinking`, custom `models.json`, `PITH_BASE_URL`, and auth resolution from
  environment, `auth.json`, and `models.json`.
- Session files are JSONL v3 with complete entry types, tree reconstruction,
  compaction-aware context building, context edits, branch summaries, custom
  messages, labels, model/thinking changes, usage entries, migration of v1/v2,
  forking/cloning, discovery by path/ID/prefix, and HTML export.
- JSON mode emits session headers and complete agent/tool/compaction events.
- RPC mode implements the documented command set, JSONL framing, response
  correlation, parse errors, and streaming session events. Prompts run on a
  worker thread so steering, follow-up, abort, queue clearing, and state reads
  are handled while streaming; queue updates are emitted as the queue changes.
- Built-in tools implement Pi's truncation limits (2000 lines / 50KB), tail
  truncation for bash with temp-file saving, exact unique edit replacements
  against original content, `.gitignore`-aware grep/find, ls formatting, image
  reads, codemode, and `tool_search`.
- MCP servers configured in `mcp.json` are connected at startup and exposed as
  `mcp__server__tool` with selection/exclusion filtering. Resource-capable
  servers expose `list_mcp_resources`, `list_mcp_resource_templates`, and
  `read_mcp_resource`.
- `tool_search` adds matching deferred tools to the current agent turn and
  records loaded tools on the session branch for later prompts.
- Interactive mode provides a minimal fullscreen terminal view with editor,
  transcript, status, slash commands, and prompt execution.

## Known differences

- The codemode runtime is a compact C JavaScript subset interpreter, not
  QuickJS/WASM; advanced JavaScript features and the external `models.*` APIs
  are limited.
- Microsoft Bedrock, Google Vertex, Azure-native, and Mistral-native wire APIs
  are not separately implemented; cloud payloads can target supported APIs
  through `models.json`.
- In-process TypeScript extension loading is not supported; built-in extension
  flags and resource discovery are tracked, while custom extensions are
  recorded rather than executed as JavaScript modules.
- The interactive session picker and cross-project fork prompts are simplified.
- TUI markdown/syntax highlighting and chord HTTP/plugin surfaces are compact
  implementations focused on core behavior.
