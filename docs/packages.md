# Package Guide

The repository mirrors Pi's package boundaries using C libraries under
`packages/` with public headers under `include/<package>/`. Each library has a
clean ownership boundary and links only the packages it needs. Implementations
and private headers sit directly in `packages/<package>/`.

| C library | Header | Source | Role |
| --- | --- | --- | --- |
| `pi_base` | `base/*` | `packages/base/` | Ordered JSON, buffers/strings, paths, filesystem, processes, HTTP via `curl`, base64, UUID, time |
| `pi_schema` | `schema/pi_schema.h` | `packages/schema/` | JSON Schema validation and error reporting |
| `pi_telemetry` | `telemetry/pi_telemetry.h` | `packages/telemetry/` | In-memory spans, traces, events, links, metrics, renderer |
| `pi_ai` | `ai/pi_ai.h` | `packages/ai/` | Model catalog, auth, unified request/response conversion, streaming and non-streaming providers |
| `pi_agent` | `agent/pi_agent.h` | `packages/agent/` | Conversational agent loop, tools, queues, retries, events |
| `pi_mcp` | `mcp/pi_mcp.h` | `packages/mcp/` | MCP JSON-RPC client, transports, tools/resources/prompts, config |
| `pi_tui` | `tui/*` | `packages/tui/` | Terminal control, differential screen, keys, components, markdown, fuzzy matching |
| `pi_codemode` | `codemode/pi_codemode.h` | `packages/codemode/` | JavaScript script runner for tool orchestration |
| `pi_durable` | `durable/pi_durable.h` | `packages/durable/` | Durable conversations, entries, tasks, submissions, documents, compaction |
| `pi_env` | `env/pi_env.h` | `packages/env/` | Remote environment protocol, daemon, local/remote execution environments |
| `pi_chord` | `chord/pi_chord.h` | `packages/chord/` | Document store, transactions, object host, facets and references |
| `pi_evals` | `evals/pi_evals.h` | `packages/evals/` | Case/variant eval runner and lift reports |
| `pi_coding_agent` | internal header | `packages/coding-agent/` | CLI, sessions, tools, settings, resources, providers, modes, subcommands |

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

The former `pith` C API is removed so there is one implementation and one
public namespace. The `pith` executable remains as a command alias only.

`include/win32/` holds build-only MSVC POSIX shims. It is not part of the
public package API and is not installed.

## Design rules

- C11 with explicit ownership; no hidden global state in libraries.
- Ordered JSON (`pi_json`) is the shared wire and storage representation.
- All public APIs use `pi_` prefixes and package-prefixed types.
- Network access uses the `curl` CLI where TLS stacks are not linked directly.
- Comments are kept minimal; headers and code document behavior directly.
- Tests cover each package independently plus multi-process CLI/provider flows.
