# Pi in C

A pure C11 implementation of the Pi agent toolkit, aligned with
[earendil-works/pi](https://github.com/earendil-works/pi) **1.12.0**. The project
reorganizes Pi's packages into a flat set of independent C libraries with a
shared build and one command-line executable.

The external `earendil-works/pi-chat` repository is intentionally out of scope.
Every other package in the Pi monorepo is represented under `packages/`.

## Packages

| Directory | Pi package | Contents |
| --- | --- | --- |
| `packages/base` | shared foundation | Ordered JSON, dynamic strings, paths, filesystem, process execution, HTTP (through the `curl` executable), base64, UUID, time |
| `packages/schema` | `@earendil-works/pi-schema` | JSON Schema 2020-12 / draft-7 validation with JSON Pointer error paths and format checks |
| `packages/telemetry` | `@earendil-works/pi-telemetry` | Spans, events, links, trace queries, metrics, and trace rendering |
| `packages/ai` | `@earendil-works/pi-ai` | Pi 1.12.0 generated model catalog (supported wire APIs), auth resolution, OpenAI-compatible completions, OpenAI Responses, Anthropic Messages, Google Generative AI, SSE and JSON parsing, tool calls, usage and cost |
| `packages/agent` | `@earendil-works/pi-agent-core` | Agent loop, streaming events, tool execution, steering and follow-up queues, retries |
| `packages/mcp` | `@earendil-works/pi-mcp` | Model Context Protocol JSON-RPC client over stdio and streamable HTTP, tools/resources/prompts, configuration |
| `packages/tui` | `@earendil-works/pi-tui` | Terminal control, differential screen rendering, key parsing, fuzzy matching, input/editor/select/scroll components, themes, markdown and syntax highlighting |
| `packages/codemode` | `@earendil-works/pi-codemode` | Sandboxed-style JavaScript subset runtime with `tools.*`, `Promise.allSettled`, `console`, `text`, `image`, `store`/`load`, output limits |
| `packages/durable` | `@earendil-works/pi-durable` | Durable JSONL sessions: conversations, forks, entries, submissions, tasks, documents, compaction, usage totals, observers |
| `packages/env` | `@earendil-works/pi-env` | Framed remote execution protocol, daemon (`pi-env serve`), local and remote execution environments (stat, files, listFiles, exec) |
| `packages/chord` | `@earendil-works/chord` | JSON document store with transactions and watchers, pointer operations, typed object host, facets, reloads, methods and references |
| `packages/evals` | `@earendil-works/pi-evals` | Case/variant eval runner with repetition, scoring, lift and JSON reports |
| `packages/coding-agent` | `@earendil-works/pi-coding-agent` | `pi` CLI: settings, resources, JSONL v3 sessions, tools, print/JSON/RPC modes, Pi-style fullscreen interactive TUI, providers, MCP tools, subcommands |

## Architecture

```text
.
├── CMakeLists.txt
├── include/
│   ├── base/            # json.h, pi_compat.h, pi_util.h, pi_http.h, pi_process.h
│   ├── schema/          # pi_schema.h
│   ├── telemetry/       # pi_telemetry.h
│   ├── ai/              # pi_ai.h
│   ├── agent/           # pi_agent.h
│   ├── mcp/             # pi_mcp.h
│   ├── tui/             # pi_tui.h, pi_fuzzy.h
│   ├── codemode/        # pi_codemode.h
│   ├── durable/         # pi_durable.h
│   ├── env/             # pi_env.h
│   ├── chord/           # pi_chord.h
│   ├── evals/           # pi_evals.h
│   ├── coding_agent/    # public-facing CLI integration
│   └── win32/           # MSVC POSIX shim headers (build-only)
├── packages/
│   ├── base/            # implementation and package-private headers
│   ├── schema/
│   ├── telemetry/
│   ├── ai/
│   ├── agent/
│   ├── mcp/
│   ├── tui/
│   ├── codemode/
│   ├── durable/
│   ├── env/
│   ├── chord/
│   ├── evals/
│   └── coding-agent/
├── tests/               # C unit tests and Python CLI/provider tests
└── docs/                # CLI, API, package and Pi alignment documentation
```

Each package compiles to its own `pi_<name>` static library. `pi_coding_agent`
links the libraries and is consumed by the `pi` executable; `pith` is built from
the same entry point as a command-name alias. The `pi-env` executable
implements the remote environment daemon and path helper.

All public headers live in the single `include/<package>/` tree; implementations
and package-private headers live directly under `packages/<package>/`. The
MSVC POSIX shims under `include/win32/` are build-only and are not installed.
See [architecture notes](docs/architecture.md) for the layout rationale.

## Build and test

Requirements: CMake 3.16+, a C11 compiler, and `curl` on `PATH` for provider
HTTP requests. Python 3 is only needed for the optional CLI and provider
end-to-end tests.

```bash
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/pi --version
```

Debug build with AddressSanitizer and UndefinedBehaviorSanitizer:

```bash
cmake -S . -B build-debug \
  -DCMAKE_BUILD_TYPE=Debug \
  -DPI_ENABLE_SANITIZERS=ON
cmake --build build-debug --parallel
ctest --test-dir build-debug --output-on-failure
```

## Quick examples

```bash
# One-shot prompt with an API key in the environment
export OPENAI_API_KEY=...
./build/pi -p --model gpt-4o "Summarize this repository"

# OpenAI-compatible mock or local endpoint
PITH_BASE_URL=http://127.0.0.1:8080/v1 \
  ./build/pi --provider myapi --model mymodel "hello"

# Structured event stream
./build/pi --mode json "Inspect this repository"

# Long-lived RPC process
./build/pi --mode rpc --no-session

# Direct built-in tool execution
./build/pi tool read '{"path":"README.md"}'
./build/pi tool bash '{"command":"printf hello"}'

# Sessions
./build/pi --continue
./build/pi --session <path-or-id>
./build/pi --fork <path-or-id>

# Subcommands
./build/pi --list-models sonnet
./build/pi install npm:@scope/package
./build/pi auth check --provider openai --json
./build/pi mcp add demo -- python3 mcp_server.py
./build/pi --export session.jsonl session.html
```

## Documentation

- [Build guide](BUILDING.md)
- [CLI reference](docs/cli.md)
- [Package guide](docs/packages.md)
- [Architecture notes](docs/architecture.md)
- [C API reference](docs/api.md)
- [Pi alignment notes](docs/pi-alignment.md)
- [Contributing guide](CONTRIBUTING.md)

See [NOTICE](NOTICE) for license information.
