# Package Guide

The repository mirrors Pi's package boundaries using C libraries under
`packages/` with public headers under `include/pi/`. Each library has a clean
ownership boundary and links only the packages it needs.

| C library | Header | Source | Role |
| --- | --- | --- | --- |
| `pi_base` | `pi/base/*` | `packages/base/src/` | Ordered JSON, buffers/strings, paths, filesystem, processes, HTTP via `curl`, base64, UUID, time |
| `pi_schema` | `pi/schema/pi_schema.h` | `packages/schema/src/` | JSON Schema validation and error reporting |
| `pi_telemetry` | `pi/telemetry/pi_telemetry.h` | `packages/telemetry/src/` | In-memory spans, traces, events, links, metrics, renderer |
| `pi_ai` | `pi/ai/pi_ai.h` | `packages/ai/src/` | Model catalog, auth, unified request/response conversion, streaming and non-streaming providers |
| `pi_agent` | `pi/agent/pi_agent.h` | `packages/agent/src/` | Conversational agent loop, tools, queues, retries, events |
| `pi_mcp` | `pi/mcp/pi_mcp.h` | `packages/mcp/src/` | MCP JSON-RPC client, transports, tools/resources/prompts, config |
| `pi_tui` | `pi/tui/*` | `packages/tui/src/` | Terminal control, differential screen, keys, components, markdown, fuzzy matching |
| `pi_codemode` | `pi/codemode/pi_codemode.h` | `packages/codemode/src/` | JavaScript script runner for tool orchestration |
| `pi_durable` | `pi/durable/pi_durable.h` | `packages/durable/src/` | Durable conversations, entries, tasks, submissions, documents, compaction |
| `pi_env` | `pi/env/pi_env.h` | `packages/env/src/` | Remote environment protocol, daemon, local/remote execution environments |
| `pi_chord` | `pi/chord/pi_chord.h` | `packages/chord/src/` | Document store, transactions, object host, facets and references |
| `pi_evals` | `pi/evals/pi_evals.h` | `packages/evals/src/` | Case/variant eval runner and lift reports |
| `pi_coding_agent` | internal header | `packages/coding-agent/src/` | CLI, sessions, tools, settings, resources, providers, modes, subcommands |

## Layering

```text
pi_base
  ├── pi_schema
  ├── pi_telemetry
  ├── pi_mcp
  ├── pi_durable
  ├── pi_env
  ├── pi_chord
  ├── pi_evals
  ├── pi_tui ── pi_codemode
  └── pi_ai
        └── pi_agent
              └── pi_coding_agent ── pi pi, pith, pi-env
```

`pi_coding_agent` integrates all packages behind the `pi` command. The `pith`
executable is a compatibility alias sharing the same entry point.

Legacy `pith_*` headers under `include/pith/` and the `pith-core` target are
kept as a source-compatible bridge for earlier C callers; new code should use
the `pi/*` APIs.

## Design rules

- C11 with explicit ownership; no hidden global state in libraries.
- Ordered JSON (`pi_json`) is the shared wire and storage representation.
- All public APIs use `pi_` prefixes and package-prefixed types.
- Network access uses the `curl` CLI where TLS stacks are not linked directly.
- Comments are kept minimal; headers and code document behavior directly.
- Tests cover each package independently plus multi-process CLI/provider flows.
