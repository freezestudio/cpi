# Architecture Notes

## Layout decisions

The repository follows Pi's package boundaries while keeping a small, predictable
C build:

- `include/<package>/` is the single public header tree, for example
  `include/base/json.h`.
- `packages/<package>/` owns all implementation files for one library. There is
  no `src/` level below the package.
- Private headers, such as `packages/coding-agent/coding_agent.h`, stay next to
  the sources that consume them.
- `include/win32/` contains the MSVC POSIX shim headers. It is added to the
  include path only for MSVC and is excluded from installation.
- `tests/` contains package unit tests and CLI/provider end-to-end tests.
- `scripts/` and `docs/` are kept out of the build graph.

### Why the include tree is flat

Each package's public headers live directly under `include/<package>/`. The
package directory (`base`, `agent`, `tui`, ...) groups related headers, and the
header names retain the `pi_` API prefix. Consumers write
`#include "base/json.h"` instead of `#include "base/json.h"`. Removing the
extra `pi/` level keeps the repository, include directives, and installed
header tree aligned with the package directories.

### Why no per-package include directories

The packages expose only public APIs and no separately installed private
headers. Keeping empty or duplicated `packages/*/include` directories adds no
value. The single `include/<package>/` tree matches the CMake target layout:
each library exports the same include directory and consumers include
`<package>/<header>.h`.

If a package later needs private headers, they belong directly under
`packages/<package>/` (for example `internal.h`), not in a second public include
tree.

### Why no root `src/` or `compat/` directory

An earlier compatibility layer kept the obsolete `pith_*` API under
`compat/src/` and `include/pith/`. That duplicated code, headers, and build
targets for an API superseded by the Pi-aligned packages. Removing it
eliminates ambiguity about which implementation is canonical.

Implementation code lives only under `packages/<package>/`. There is no root
`src/` because every source file belongs to a package library; the CLI entry
point is part of `packages/coding-agent/`. The MSVC shim headers are the one
platform-specific exception, kept under `include/win32/` so they can shadow
POSIX system headers when that directory is added to the compiler include path.

### Command compatibility

`pi` is the primary executable. `pith` is built from the same entry point as a
command-name alias so existing scripts invoking `pith` continue to work without
carrying a second library implementation. The legacy `tool` subcommand is also
kept as a direct-tool convenience.

### Build and installation

Each package compiles to a `pi_<package>` static library. The top-level
`CMakeLists.txt` defines dependencies, builds `pi`, `pith`, and `pi-env`, and
exports all libraries through `pi::` CMake targets together with
`lib/cmake/pi/pi-config.cmake`. Public headers install under
`include/<package>/`; `include/win32/` is not installed.
