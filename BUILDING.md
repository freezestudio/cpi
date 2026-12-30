# Building

## Requirements

- C11 compiler (GCC 7+ or Clang 3.3+)
- CMake 3.16+
- `curl` executable on `PATH` for provider HTTP requests
- Python 3 (optional, for CLI and provider end-to-end tests)

No libcurl or OpenSSL development headers are required.

## Quick build

```bash
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/pi --version
```

Artifacts:

- `build/pi` — main CLI
- `build/pith` — compatibility alias with identical behavior
- `build/pi-env` — remote execution environment daemon (`pi-env serve --token <hex>`, `pi-env paths`)

## Build options

| Option | Default | Meaning |
| --- | --- | --- |
| `PI_BUILD_TESTS` | `ON` (when `BUILD_TESTING`) | Build and register tests |
| `PI_ENABLE_SANITIZERS` | `OFF` | Enable ASan/UBSan in Debug builds |
| `PI_WARNINGS_AS_ERRORS` | `OFF` | Treat warnings as errors |

### Debug build with sanitizers

```bash
cmake -S . -B build-debug \
  -DCMAKE_BUILD_TYPE=Debug \
  -DPI_ENABLE_SANITIZERS=ON
cmake --build build-debug --parallel
ctest --test-dir build-debug --output-on-failure
```

### Warnings-as-errors build

```bash
cmake -S . -B build-werror \
  -DCMAKE_BUILD_TYPE=Release \
  -DPI_WARNINGS_AS_ERRORS=ON
cmake --build build-werror --parallel
```

## Install

```bash
cmake --install build --prefix /usr/local
```

This installs `pi`, `pith`, and `pi-env` binaries. Public headers can be
included from `include/` directly or installed manually.
