# Pi in C — Summary

This repository is a pure C11 reimplementation of the
[earendil-works/pi](https://github.com/earendil-works/pi) monorepo packages
(excluding the separate `pi-chat` repository), aligned with Pi 1.12.0.

## Structure

- `include/` — public headers grouped by package
- `include/win32/` — build-only MSVC POSIX shim headers
- `packages/base` — ordered JSON, buffers, paths, processes, HTTP, utilities
- `packages/schema` — JSON Schema validation
- `packages/telemetry` — spans, traces, metrics, rendering
- `packages/ai` — unified LLM API, model catalog, auth, providers, streaming
- `packages/agent` — agent loop, tool calls, queues, retries, events
- `packages/mcp` — MCP client, transports, tools/resources/prompts, config
- `packages/tui` — terminal control, differential rendering, components, fuzzy search
- `packages/codemode` — JavaScript script sandbox for tool orchestration
- `packages/durable` — durable conversations, tasks, submissions, documents
- `packages/env` — remote environment protocol, daemon, local/remote clients
- `packages/chord` — document store, transactions, object host, facets
- `packages/evals` — eval suite runner and JSON reports
- `packages/coding-agent` — `pi` CLI, sessions, tools, resources, modes, subcommands
- `tests/` — C unit tests, CLI tests, end-to-end mock provider tests
- `docs/` — CLI, API, package, and alignment documentation

## Highlights

- Ordered JSON with deep copy/equality and JSON file helpers.
- JSONL v3 sessions with tree entries, compaction, context edits, branch
  summaries, fork/clone, migration, discovery, and HTML export.
- OpenAI-compatible completions, OpenAI Responses, Anthropic Messages, and
  Google Generative AI provider support with SSE parsing and tool calls.
- Built-in tools: read, write, edit, bash, powershell, grep, find, ls,
  codemode, tool_search with Pi-compatible limits and selection rules.
- Print, JSON event-stream, RPC JSONL, and interactive terminal modes.
- MCP stdio/HTTP client integrated as `mcp__server__tool` tools.
- Package, auth, and MCP subcommands plus direct tool execution.
- All documentation and source comments are in English.
