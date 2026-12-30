# Pith-C: Pure C Implementation of Pith

## Overview

Pith-C is a pure C implementation of the pi agent harness, with the [earendil-works/pi](https://github.com/earendil-works/pi) CLI/session behavior used as a compatibility reference. This project demonstrates how to port a complex application to pure C while maintaining functionality and portability.

## Project Structure

```
.
├── README.md                    # Project documentation
├── BUILDING.md                  # Build instructions
├── CONTRIBUTING.md              # Contribution guidelines
├── CHANGES.md                   # Change log
├── NOTICE                       # License information
├── CMakeLists.txt               # Build configuration
├── .gitignore                   # Git ignore file
│
├── docs/                        # Documentation
│   ├── api.md                   # API reference
│   └── cli.md                   # CLI reference
│
├── include/pith/                # Public headers
│   ├── base/json.h              # Ordered JSON API
│   ├── pith.h                   # Main header
│   ├── pith_error.h             # Error handling
│   ├── pith_tool.h              # Tool system
│   ├── pith_mcp.h               # MCP support
│   ├── pith_provider.h          # LLM provider integration
│   ├── pith_platform.h          # Platform abstraction
│   └── pith_config.h            # Public configuration API
│
├── src/                         # Source code
│   ├── base/json.c              # Ordered JSON implementation
│   ├── main.c                   # Entry point
│   ├── cli/main.c               # CLI commands
│   └── lib/                     # Core library
│       ├── pith.c               # Core implementation
│       ├── pith_session.c       # Session management
│       ├── pith_agent.c         # Agent loop
│       ├── pith_tool.c          # Tool system
│       ├── pith_config.c        # Configuration
│       ├── pith_platform.c      # Platform layer
│       ├── pith_mcp.c           # MCP support
│       ├── pith_plugin.c        # Plugin system
│       ├── pith_provider.c      # Provider HTTP + chat completions/tools
│       └── pith_fuzzy.c         # Fuzzy matching
│
├── tests/                       # Unit and CLI tests
│   ├── test_json.c
│   ├── test_session.c
│   ├── test_agent.c
│   ├── test_tool.c
│   ├── test_mcp.c
│   ├── test_provider.c          # Offline provider unit tests
│   ├── test_provider_e2e.py     # Local mock server end-to-end test
│   ├── test_fuzzy.c
│   ├── test_config.c
│   └── test_cli.cmake
│
└── scripts/                     # Build and test scripts
    ├── build.sh                 # Build script
    └── test.sh                  # Test script
```

## Key Features

### 1. Pure C Implementation
- C11 standard compliance
- No C++ dependencies
- Portable across platforms

### 2. Cross-Platform Support
- Linux (GCC 7+, Clang 3.3+)
- macOS (Clang 3.3+)
- Windows (MSVC 2017+)

### 3. Core Functionality
- Built-in tool execution (read, write, edit, bash, grep, find, ls)
- Bash captures at most 16 MiB and displays a bounded tail (2000 lines/50 KiB)
- Provider-backed agent execution supports OpenAI-compatible and Anthropic chat completions via the `curl` command (POSIX), including a non-streaming automatic tool-call loop with selected built-in tools; API keys come from the environment
- Session management (append-only JSONL v3 trees, active-branch restore, forks)
- Pi-style CLI options (`--print`, `--continue`, `--session`, `--fork`, and related flags)
- Agent loop with state management, restored conversation turns, and toolCall/toolResult persistence
- Fuzzy matching and filtering aligned with pi's `fuzzy.ts`
- MCP support (stdio; HTTP requires libcurl)
- Plugin system with signature verification
- Configuration management

### 4. Error Handling
- Comprehensive error codes
- Error context with file and line information
- Thread-safe operations

### 5. Testing
- Unit tests for all modules
- CI/CD integration support
- Debug and release builds

## Building

### Quick Build

```bash
# Configure
cmake -S . -B build

# Build
cmake --build build -j

# Test
ctest --test-dir build

# Run
./build/pith --version
```

### Platform-Specific

**Linux:**
```bash
sudo apt-get install cmake gcc libcurl4-openssl-dev pkg-config
cmake -S . -B build
cmake --build build
```

**macOS:**
```bash
brew install cmake curl openssl pkg-config
cmake -S . -B build
cmake --build build
```

**Windows:**
```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

## API Overview

### Core Types

```c
typedef struct pith_session pith_session_t;
typedef struct pith_agent pith_agent_t;
typedef struct pith_tool_result pith_tool_result_t;
typedef struct pith_mcp_server pith_mcp_server_t;
typedef struct pith_config pith_config_t;
```

### Key Functions

```c
// Initialize
int pith_init(void);
void pith_shutdown(void);

// Session
pith_session_t *pith_session_new(const char *id, const char *title);
void pith_session_free(pith_session_t *session);
int pith_session_append(pith_session_t *session, const char *content);

// Agent
pith_agent_t *pith_agent_new(pith_session_t *session);
int pith_agent_run(pith_agent_t *agent, const char *prompt);
int pith_agent_get_response(const pith_agent_t *agent, char *output, size_t output_size, size_t *token_count);

// Tools
pith_tool_result_t *pith_tool_execute(pith_tool_type_t tool_type, const char *args);

// MCP
pith_mcp_server_t *pith_mcp_server_create(void);
int pith_mcp_server_add_tool(pith_mcp_server_t *server, const char *name, const char *description, const char *parameters);
```

## Design Principles

### 1. Simplicity
- Minimal dependencies
- Clear, readable code
- Well-documented API

### 2. Portability
- Abstract platform-specific code
- Standard C library functions
- Portable file and string operations

### 3. Extensibility
- Plugin system for extensions
- MCP for external integrations
- Modular architecture

### 4. Safety
- Error checking on all operations
- Memory management helpers
- Thread-safe primitives

## Comparison with Original pith

| Feature | Original pith (C++) | Pith-C (C) |
|---------|---------------------|------------|
| Language | C++26 | C11 |
| Platform | Linux, macOS, Windows | Linux, macOS, Windows |
| Session Format | JSONL v3 | JSONL v3 ✅ |
| Agent Loop | Multi-turn | Multi-turn ✅ |
| Tools | 7 built-in | 7 built-in ✅ |
| MCP | stdio, HTTP | stdio, HTTP ✅ |
| Plugins | Hot-reload | Hot-reload ✅ |
| TUI | Full | Not implemented |
| Providers | Multiple | OpenAI, Anthropic, OpenAI-compatible (chat completions) ✅ |
| Sandbox | AppContainer | Not implemented |

## Limitations

This is a partial port focused on demonstrating C porting principles:

1. **TUI**: Not implemented
2. **Providers**: Non-streaming chat completions with tool calling are implemented for OpenAI-compatible and Anthropic endpoints. Streaming, extended thinking/reasoning replay, and the provider-driven TUI loop are not implemented. HTTP uses the `curl` CLI on POSIX (Windows transport reports an error).
3. **Sandboxing**: Not implemented
4. **Image processing**: Not implemented
5. **Full MCP**: Transport implementations are placeholders

## Future Work

### Phase 1: Core Functionality ✅
- [x] Basic C implementation
- [x] Session management
- [x] Agent loop
- [x] Tool system
- [x] CLI interface
- [x] Testing framework

### Phase 2: Advanced Features
- [x] Basic provider integration (OpenAI-compatible, Anthropic, custom endpoints)
- [x] Non-streaming tool calling and automatic tool-call loop
- [ ] Full provider integration (streaming)
- [ ] Image processing
- [ ] Complete sandbox implementation
- [ ] Advanced tool capabilities

### Phase 3: User Experience
- [ ] TUI implementation
- [ ] Better error messages
- [ ] Interactive mode improvements
- [ ] Documentation improvements

## Resources

- [Original pith repository](https://github.com/freezestudio/pith)
- [C11 Standard](https://en.cppreference.com/w/c/standard)
- [CMake Guide](https://cmake.org/documentation/)
- [libcurl Documentation](https://curl.se/libcurl/)

## License

MIT License. See [NOTICE](NOTICE) for original pith MIT declaration.

---

**Created**: 2024
**Author**: Freezestudio
**Version**: 0.1.0
