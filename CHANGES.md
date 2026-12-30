# Changes

This document tracks changes made during the C port of pith.

## v0.4.0 (Provider tool-call loop and fuzzy matching alignment)

### New Features

- **Automatic tool-call loop**: Provider responses can return tool calls.
  OpenAI-compatible responses (`choices[0].message.tool_calls`) and Anthropic
  `tool_use` blocks are parsed (including mixed text + tool calls and token
  usage), enabled built-in tools are executed, and `role: "tool"` or
  `tool_result` results are sent back until the model returns a final text
  response.
- **Provider tool definitions**: Requests send the selected built-in tools as
  OpenAI functions or Anthropic tools (`input_schema`). Anthropic system
  messages are converted to the top-level `system` field. Pi-style
  assistant/toolResult messages are converted to each provider's wire format.
- **Tool-call session persistence**: Assistant `toolCall` blocks and
  `toolResult` entries (`toolCallId`, `toolName`, `content`, `isError`) are
  persisted as JSONL v3 messages, included in forks, and restored into provider
  conversations on `--continue`/`--resume`/`--session`.
- **CLI tool selection in agent mode**: The existing `--tools`,
  `--exclude-tools`, `--no-tools`, settings, and permission masks now restrict
  which tools are advertised and executable by the provider loop.
- **Fuzzy matching**: Rewrote the fuzzy matcher to match pi's `fuzzy.ts`
  behavior exactly: greedy and anchor-based alignment, swapped alpha-numeric
  queries with the +5 penalty, exact-match bonus, word-boundary scoring, and
  tokenized filtering with stable score ordering.

### Testing

- Added `test_fuzzy` ported from pi's fuzzy matcher tests.
- Added offline provider tests for OpenAI/Anthropic tool request conversion,
  tool-call parsing, mixed content, and usage.
- Extended the local mock-server end-to-end test with OpenAI and Anthropic
  tool-call loops, session persistence/restoration, and `--no-tools`.
- All 10 tests pass in Release, Debug with ASan/UBSan, and warnings-as-errors
  builds.

## v0.3.0 (Pi CLI and JSONL v3 alignment)

### New Features

- **Pi-style CLI options**: Added positional prompts, argument-less `--print`,
  `--continue`, `--resume`, `--session`, `--session-id`, `--fork`, `--name`,
  `--session-dir`, `--no-session`, system-prompt options, and API-key handling.
- **JSONL v3 sessions**: Added escaped ordered-JSON entries with `id`/`parentId`
  links, active-branch reconstruction, session headers, `session_info`, typed
  messages, save/load, and fork support.
- **Session restoration**: Agent runs restore the active conversation before a
  new turn and save new sessions after provider execution.
- **Persistence tests**: Added round-trip coverage for escaping, save/load, and
  forks; provider-backed CLI tests now exercise `--print` as one-shot mode.
- **Session selection audit**: Explicit `--session` now takes precedence over
  `--continue` and `--resume`, matching Pi 1.12.0. `--continue` selects by
  descending file mtime and, for a custom session directory, filters by the
  session header's cwd. End-to-end tests cover these combinations and
  restored-session cwd handling.
- **CLI boundary handling**: Relative agent/session directories are anchored to
  the invocation cwd before `--cwd` or a restored session changes cwd. Settings-file
  `session_dir` values are now loaded and saved as well. Redirected stdin is trimmed;
  text `@file` content and the first ordinary prompt are concatenated without
  inserting an extra newline, while later ordinary arguments run as separate prompts.
  Path-like session arguments (including bare `.jsonl` names) resolve against the
  invocation cwd, exact IDs take priority over prefix matches, and `--no-session`
  does not create a session directory. Forks continue to use the target cwd.
- **Session lookup and path boundaries**: Default-storage ID lookup now searches
  project session directories globally after local lookup, with exact IDs ahead of
  prefixes. `~`, `~/`, and dot segments are normalized for CLI paths. Explicit
  session paths distinguish missing IDs, new paths, empty files, and malformed
  nonempty files without modifying rejected files. Forking copies the complete
  stored non-header history, including abandoned branches.

### Compatibility notes

Direct tool commands and configuration permission masks remain intact. The
interactive TUI, streaming tool calls, full MCP, and Pi RPC/event mode remain
incomplete. See `docs/pi-alignment.md` for the comparison with Pi 1.12.0.

## v0.2.0 (Provider integration)

### New Features

- **Provider integration**: New `pith_provider` module (`include/pith/pith_provider.h`,
  `src/lib/pith_provider.c`) supporting OpenAI-compatible and Anthropic chat
  completions plus custom endpoints via `PITH_BASE_URL`.
- **HTTP without libcurl headers**: Requests are POSTed by invoking the `curl`
  command with fork/exec and pipes (no shell), so API keys and request bodies
  are passed as arguments rather than through a shell. POSIX only for now;
  the Windows transport reports an error.
- **Real agent responses**: `pith_agent_run` sends the system prompt and
  conversation turns to the attached provider and stores the completion and
  token usage. Without a provider, the legacy placeholder response remains.
- **Multi-turn agent**: A completed agent accepts follow-up turns.
- **CLI agent execution**: A positional prompt runs the provider-backed agent
  when `provider` and `model` are configured; without a configured provider, it
  exits with a configuration diagnostic. Direct `tool` commands and the public C
  API's legacy placeholder remain available.

### Configuration

- API keys: `OPENAI_API_KEY`, `ANTHROPIC_API_KEY`, or `PITH_API_KEY`.
- Custom endpoint: `PITH_BASE_URL` (also useful for local mock servers).

### Testing

- Offline unit tests for provider creation, request building, response
  parsing, usage tokens, error bodies, and missing API keys.
- End-to-end test against a local Python mock HTTP server covering the CLI,
  agent, curl transport, JSON output, and Anthropic headers.
- Release with warnings-as-errors, Debug with ASan/UBSan, and JSON-only builds
  all pass (9/9, 9/9, and 1/1 tests respectively).

## v0.1.0 (Initial Release)

### New Features

- **Pure C Implementation**: Complete port from C++ to C11
- **Cross-Platform**: Support for Linux, macOS, and Windows
- **Session Management**: Full session support with JSONL v3 format
- **Agent Loop**: Multi-turn conversation with state management
- **Built-in Tools**: read, write, edit, bash, grep, find, ls
- **MCP Support**: Model Context Protocol integration
- **Plugin System**: Hot-reloadable plugins with signature verification
- **Configuration**: Settings and trust management
- **CLI**: Comprehensive command-line interface

### Core Components

- `pith.c`: Core library initialization and utilities
- `pith_session.c`: Session management and storage
- `pith_agent.c`: Agent loop and conversation handling
- `pith_tool.c`: Tool execution and management
- `pith_config.c`: Configuration loading and saving
- `pith_platform.c`: Platform abstraction layer
- `pith_mcp.c`: MCP server and transport
- `pith_plugin.c`: Plugin system

### API

- Full C API with `pith_` prefix
- Thread-safe where applicable
- Comprehensive error handling
- Logging support

### Testing

- Unit tests for all modules
- Session tests
- Agent tests
- Tool tests
- MCP tests

### Documentation

- API reference
- CLI reference
- Building guide
- Contributing guide
- Examples

## Implementation Status

### Completed ✅

- [x] Core library (pith.h)
- [x] Session management
- [x] Agent loop
- [x] Tool system
- [x] MCP support
- [x] Plugin system
- [x] Configuration
- [x] Platform abstraction
- [x] CLI interface
- [x] Unit tests

### TODO

- [ ] Full bash execution
- [ ] Complete MCP transport implementation
- [ ] Plugin hot-reload
- [ ] TUI interface
- [x] Basic provider integration (OpenAI-compatible, Anthropic, custom endpoints)
- [ ] Advanced tool capabilities
- [ ] Performance optimization
- [ ] Benchmark suite

### Platform Support

- [x] Linux (GCC 7+)
- [x] macOS (Clang 3.3+)
- [x] Windows (MSVC 2017+)
- [ ] Cross-compilation tools

### Missing Features (from Original pith)

- [ ] TUI interface
- [ ] Streaming/tool-calling provider support
- [ ] Image input processing
- [ ] Advanced sandboxing
- [ ] Full MCP HTTP transport
- [ ] Plugin signature verification

## Build History

### Build v0.1.0

```bash
cmake -S . -B build
cmake --build build -j
```

## Notes

This C port maintains compatibility with the original pith's design goals:
- Simplicity and portability
- Clean separation of concerns
- Extensibility through plugins and MCP
- Session persistence and management

The implementation uses C11 as the baseline standard with C23 features where available.
