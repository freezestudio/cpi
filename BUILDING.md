# Building

## Requirements

- C11 compiler (GCC 7+ or Clang 3.3+); on Windows: MSVC (Visual Studio 2022+)
- CMake 3.16+
- `curl` executable on `PATH` for provider HTTP requests
- Python 3 (optional, for CLI and provider end-to-end tests)
- On Windows: `bash.exe` (Git for Windows) on `PATH` for the `bash` tool

No libcurl or OpenSSL development headers are required.

## Windows (MSVC)

Use a "x64 Native Tools Command Prompt for VS" (or run `vcvars64.bat` first).
The Visual Studio CMake/Ninja install can be put on `PATH` for convenience:

```bat
set PATH=%ProgramFiles%\Microsoft Visual Studio\18\Professional\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%ProgramFiles%\Microsoft Visual Studio\18\Professional\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
build\pi.exe --version
```

Notes:

- `curl.exe` (shipped with Windows 10+) and `bash.exe` from Git for Windows
  must be on `PATH` for provider HTTP requests and the `bash` tool.  The
  `pi.exe` binary itself has no POSIX runtime dependency.
- A small compatibility layer supplies the POSIX interfaces used by the
  sources: `include/pi/base/pi_compat.h`, the shim headers under
  `include/compat/win32/`, and `packages/base/src/pi_win32.c` (Win32
  `CreateProcess` pipes/timeouts, SRW-lock-backed pthread subset, CRT
  `poll`/`dirent`/`termios` shims, and an ERE engine).  `CMakeLists.txt`
  force-includes `pi_compat.h` on MSVC and skips the `m` library.
- The interactive TUI uses Windows console virtual-terminal input/output;
  Windows 10 1809+ or Windows Terminal is recommended.
- The `tui-e2e` ctest needs `pty` and is skipped on Windows; the remaining
  C unit tests, `cli` and `provider-e2e` run natively.

## Quick build

```bash
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/pi --version
```

Artifacts:

- `build/pi` — main CLI
- `build/pith` — command alias for the same CLI binary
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
