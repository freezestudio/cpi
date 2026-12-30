# CPI / Pith-C

Pure C implementation of the pi agent harness, together with an ordered JSON library. The project uses a **flat, single-root layout**: there is no nested `pith-c/` source directory.

## Components

- `pith_base_json`: ordered JSON parsing, serialization, and object/array operations (`include/pith/base/json.h`, `src/base/json.c`).
- `pith-core`: Agent, JSONL v3 session, configuration, tool, platform, MCP, plugin, LLM provider (including non-streaming tool-call loop), and fuzzy matching modules (`src/lib/`).
- `pith`: command-line executable (`src/main.c`, `src/cli/main.c`).

Both components are built by the same top-level CMake project.

## Directory structure

```text
.
├── CMakeLists.txt
├── include/pith/
│   ├── base/json.h       # JSON public API
│   └── pith*.h           # Pith-C public API
├── src/
│   ├── base/json.c       # JSON implementation
│   ├── lib/              # Core library modules
│   ├── cli/main.c        # CLI implementation
│   └── main.c            # Program entry point
├── tests/                # JSON, Pith-C, and provider tests
├── docs/                 # API and CLI documentation
├── scripts/              # Build and test helpers
├── cmake/                # CMake package template
└── README.md
```

## Build and test

Requirements: CMake 3.16+ and a C11 compiler.

```bash
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/pith --version
```

Provider-backed agent execution (positional prompt) uses the `curl` command and
environment API keys; no libcurl headers are required. Enabled built-in tools
are advertised to OpenAI-compatible and Anthropic endpoints, tool calls are
executed automatically, and assistant `toolCall` / `toolResult` messages are
persisted in JSONL v3 sessions. A positional prompt without
a configured provider reports the missing configuration instead of using the legacy
local placeholder. The CLI supports Pi-style
`--print`, `--continue`, `--resume`, `--session`, `--fork`, and JSONL v3
session persistence:

```bash
export OPENAI_API_KEY=...
./build/pith --provider openai --model gpt-4o "hello"
# OpenAI-compatible endpoint or a local mock server:
PITH_BASE_URL=http://127.0.0.1:8080/v1 \
  ./build/pith --provider myapi --model mymodel "hello"
```

Build only the JSON component:

```bash
cmake -S . -B build-json -DCPI_BUILD_PITH_C=OFF
cmake --build build-json --parallel
ctest --test-dir build-json --output-on-failure
```

Debug build with AddressSanitizer and UndefinedBehaviorSanitizer:

```bash
cmake -S . -B build-debug \
  -DCMAKE_BUILD_TYPE=Debug \
  -DPITH_ENABLE_SANITIZERS=ON
cmake --build build-debug --parallel
ctest --test-dir build-debug --output-on-failure
```

## Documentation

- [Build guide](BUILDING.md)
- [API reference](docs/api.md)
- [CLI reference](docs/cli.md)
- [Pi alignment and remaining differences](docs/pi-alignment.md)
- [Contributing guide](CONTRIBUTING.md)
- [Refactoring summary](REFACTORING_SUMMARY.md)

See [NOTICE](NOTICE) for license information.
