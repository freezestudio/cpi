# Contributing

## Guidelines

- Use C11 and keep code warning-free under the configured CMake flags.
- Keep comments minimal and in English; code should explain itself.
- Keep public headers under `include/pi/<package>/` and implementations under
  `packages/<package>/src/`.
- Respect ownership conventions: public functions document ownership by name
  (`_new`, `_free`, `_copy`, `_get`), and callers free owned results.
- Add unit tests for new package behavior and extend the Python CLI/provider
  tests for user-visible changes.
- Avoid introducing external C dependencies. Provider HTTP uses the `curl`
  executable.

## Development workflow

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DPI_ENABLE_SANITIZERS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Run an individual test:

```bash
ctest --test-dir build -R cli --output-on-failure
python3 tests/test_provider_e2e.py ./build/pi
```

## Submitting changes

- Keep changes scoped and consistent with existing naming (`pi_*`).
- Update `docs/cli.md`, `docs/api.md`, or `docs/pi-alignment.md` when behavior
  or alignment notes change.
- Verify Release, sanitizer, and warnings-as-errors builds before submitting.
