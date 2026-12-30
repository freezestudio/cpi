# Changelog

## v1.12.0 — C monorepo reorganization and Pi alignment

### Architecture

- Reorganized the project into Pi-aligned C packages under `packages/` with
  public headers under `include/pi/`.
- Added independent CMake static libraries for base, schema, telemetry, ai,
  agent, mcp, tui, codemode, durable, env, chord, evals, and coding-agent.
- Kept `pi` and `pith` executables and added the `pi-env` daemon executable.
- Removed legacy flat sources and headers; all documentation and comments are
  in English.

### Packages

- **base**: extended ordered JSON API, dynamic buffers, string lists, paths,
  filesystem, process execution, curl-based HTTP with streaming, base64, UUIDv7,
  time and UTF-8 utilities.
- **schema**: JSON Schema validator with references, formats, combinators,
  object/array/string/number keywords, and JSON Pointer error paths.
- **telemetry**: spans, events, links, trace queries, metrics aggregation, and
  trace rendering.
- **ai**: built-in model catalog and `models.json` loading, auth resolution,
  OpenAI-compatible completions, OpenAI Responses, Anthropic Messages, Google
  Generative AI, SSE streaming, tool calls, usage and cost calculation.
- **agent**: streaming agent loop with tool execution, queues, retries, abort,
  finalized messages, and event emission.
- **mcp**: stdio and streamable HTTP MCP JSON-RPC client, tools/resources/prompts,
  config loading/editing.
- **tui**: terminal raw mode, differential screen renderer, key parser, themes,
  input/editor/select/scroll/loader components, markdown, syntax highlighting,
  and fuzzy matching.
- **codemode**: JavaScript subset sandbox with injected tools, outputs, store,
  Promise helpers, discovery helpers, limits.
- **durable**: append-only JSONL conversation/task/submission/document runtime
  with forks, compaction, usage totals, and observers.
- **env**: framed protocol, sync line, local/remote environments, file and
  directory operations, listFiles, streaming exec, SSH helper.
- **chord**: document store with JSON pointer operations, transactions with
  version conflicts, watchers, typed object host, facets and reload.
- **evals**: case/variant runner with repetition, scoring, lift, JSON reports.
- **coding-agent**: full CLI with settings/trust, sessions, tools, resources,
  print/JSON/RPC/interactive modes, MCP integration, and package/auth/MCP
  subcommands.

### Testing

- Added C tests for every package plus Python CLI and mock-provider end-to-end
  tests covering print, JSON, RPC, tool loops, codemode, sessions, fork,
  export, compaction, package/auth/MCP commands, and Anthropic/OpenAI flows.
- Verified Release, Debug ASan/UBSan, and warnings-as-errors builds.

### Follow-up improvements

- Async RPC prompt execution with steering/follow-up queueing, abort, queue
  clearing, queue_update/thinking_level_changed events, and state reads during
  active runs.
- MCP resource tools (`list_mcp_resources`, `list_mcp_resource_templates`,
  `read_mcp_resource`) and client resource/template support.
- `tool_search` loads matched tools into the active turn and persists loaded
  tool names in session custom entries.
- Codemode arrow functions and array callback methods (`map`, `filter`,
  `reduce`, `forEach`, `find`, `some`, `every`).
- Expanded built-in model catalog and stricter model lookup for unknown
  built-in provider models; `--models` scope selection and model thinking-level
  settings/clamping.
- Additional auth check metadata, OpenAI Responses parsing tests, and broader
  MCP/HTTP/concurrency test coverage.

### Architecture cleanup

- Removed the legacy `pith` C API, `compat/` sources, `include/pith/` headers,
  and the `pith-core` target. The `pith` executable remains as a CLI alias.
- Removed empty per-package `include` directories. Public headers use the
  single `include/pi/` tree; package-private headers stay beside their sources.
- Installed all static libraries with a CMake package export (`pi::` targets
  and `pi-config.cmake`).
