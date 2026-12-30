# Architecture Notes

## Layout decisions

The repository follows Pi's package boundaries while keeping a small, predictable
C build:

- `include/pi/<package>/` is the single public header tree.
- `packages/<package>/src/` owns all implementation files for one library.
- Private headers, such as `packages/coding-agent/src/coding_agent.h`, stay next
  to the sources that consume them.
- `tests/` contains package unit tests and CLI/provider end-to-end tests.
- `scripts/` and `docs/` are kept out of the build graph.

### Why no per-package include directories

The packages currently expose only public APIs and no separately installed
private headers. Keeping empty or duplicated `packages/*/include` directories
adds no value. The single `include/pi/` tree matches the CMake target layout:
each library exports the same include directory and consumers include
`pi/<package>/<header>.h`.

If a package later needs private headers, they belong in
`packages/<package>/src/` (for example `internal.h`), not in a second public
include tree.

### Why no root `src/` or `compat/` directory

An earlier compatibility layer kept the obsolete `pith_*` API under
`compat/src/` and `include/pith/`. That duplicated code, headers, and build
targets for an API superseded by the Pi-aligned `pi/*` packages. Removing it
eliminates ambiguity about which implementation is canonical.

Implementation code lives only in `packages/*/src/`. There is no root `src/`
because every source file belongs to a package library; the CLI entry point is
part of `packages/coding-agent/src/`.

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
`include/pi/`.
