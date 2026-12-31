# Changelog

## Unreleased

### Interactive provider authentication

- `/login [provider]` now opens a searchable provider selector or prompts
  directly for the named provider's API key. Successful logins save an
  `api_key` entry to `<agent-dir>/auth.json` with mode 0600, refresh the
  active model provider's key, and report the saved path.
- `/logout` lists stored credentials and removes the selected provider (or a
  provider passed as an argument), with the same messages as `pi auth logout`.
  An empty logout explains that no stored credentials exist.
- Added PTY coverage for selector and direct login, unknown providers, file
  permissions, model availability after login, logout removal, and the empty
  logout state.

### Thinking level persistence

- `/thinking` now supports `Ctrl+S` through the configurable
  `app.thinking.save` action, saving the highlighted level as
  `defaultThinkingLevel`. The model picker save uses `app.models.save`.
- `/settings` → "Default thinking level per model" opens a searchable model
  catalog showing each model's current override. Enter cycles through the
  model's supported levels and "default", persists `modelThinkingLevels`, and
  applies the selected override immediately when that model is active.
- Model switches now choose the target model's `modelThinkingLevels` entry,
  then an explicit `defaultThinkingLevel`, then the current session level,
  clamping the result to the target model. This applies to interactive model
  selection/cycling and RPC `set_model`/`cycle_model`.
- Fixed a startup use-after-free while reading `modelThinkingLevels` from
  merged settings.
- Added PTY coverage for default thinking save, custom and suppressed
  keybindings, per-model override cycling and clearing, model-switch
  precedence, persistence, and RPC switch state.

### Scoped model selector alignment

- `/scoped-models` now preserves the configured/enabled model order for the
  selector, startup model choice, interactive Ctrl+P cycling, and RPC
  `cycle_model`. Reordering enabled entries with `app.models.reorderUp` /
  `app.models.reorderDown` (Alt+Up/Down by default) is persisted on Ctrl+S.
- Added the upstream `app.models.enableAll`, `app.models.clearAll`,
  `app.models.toggleProvider` actions and Ctrl+X clear-all / Ctrl+P provider
  toggle behavior. Filtered enable-all/clear-all affect matching rows only.
- Configured enabled model IDs that are not currently available are listed as
  unavailable, counted in the selector note, and retained when saved. Saving
  an empty selection persists `enabledModels: []`; enabling all available
  models removes the setting.
- Added PTY and RPC coverage for reorder persistence, startup order, clear-all,
  provider toggling, unavailable IDs, and ordered model cycling.

### Quoted @file completion

- `@file` completion now triggers inside an open quoted prefix (`@"...`),
  continues directory completion with the cursor kept inside the closing
  quote, consumes an existing closing quote instead of duplicating it, and
  inserts paths containing spaces as quoted `@"..."` attachments.
- Added PTY coverage for quoted directory continuation and quoted paths with
  spaces.

### Transcript search highlighting

- Transcript search now highlights every visible match occurrence inline while
  preserving existing ANSI styling, using the Pi default search-match underline
  style and bold-inverse styling for the selected match line.
- Added a raw-output PTY test asserting both normal and current highlight
  sequences around the matched text.

### Live terminal color queries

- Startup now queries the terminal background with OSC 11 and uses the
  reported RGB to resolve `system` and `light/dark` theme pairs before falling
  back to `COLORFGBG`. The key parser silently consumes OSC replies instead of
  treating them as typed keys.
- Added TUI parser unit tests for OSC 11 `rgb:`/`#hex` responses and response
  filtering between keys, plus a PTY test that answers the startup query and
  verifies the light theme is applied.

### Truecolor custom themes

- Custom pi theme colors parsed from hex or HSL strings now keep their exact
  RGB channels alongside the 256-color index; interactive rendering uses the
  exact values when `COLORTERM` reports truecolor support.
- Updated the custom-theme PTY test to assert an exact non-palette RGB value.

### Configurable editor keybindings

- Editor cursor, word/line movement, character/word/line deletion, newline,
  and submit actions are now exposed under Pi's `tui.editor.*` and
  `tui.input.*` action IDs. Custom bindings override defaults and suppress the
  replaced default key; editor handling also gained word-left/word-right and
  delete-word-forward operations.
- Added PTY coverage for custom editor movement/deletion bindings, default-key
  suppression, and word navigation.

### Session picker keybindings

- `/resume` picker actions now use configurable Pi action IDs:
  `app.session.toggleSort`, `app.session.toggleNamedFilter`,
  `app.session.togglePath`, `app.session.rename`, `app.session.delete`, and
  `app.session.deleteNoninvasive` (Ctrl+Backspace deletes only when the query
  is empty; otherwise it edits the search query).
- Added PTY coverage for overriding/suppressing the default path key and for
  non-invasive delete behavior via Kitty Ctrl+Backspace.

### Tree selector filters

- `/tree` now flattens the full session tree instead of only the active path,
  showing branch indentation and attached labels, while still selecting the
  current leaf.
- Added configurable Pi actions `app.tree.filter.default`, `noTools`,
  `userOnly`, `labeledOnly`, `all`, `cycleForward`, and `cycleBackward`
  (Ctrl+D/T/U/L/A/O by default) and honored the `treeFilterMode` setting when
  opening the selector. Default filtering hides bookkeeping entries and
  tool-only assistant messages, while `all` shows everything.
- Hardened session tree construction against entries with an empty id, which
  previously could recurse into themselves and overflow the stack.
- Added PTY coverage for default/all filters, filter cycling, labeled-only
  filtering, the persisted setting, and keybinding overrides.

### Tree folding and label editing

- Added configurable `app.tree.foldOrUp` / `app.tree.unfoldOrDown` actions
  (Alt/Ctrl+Left/Right by default) that fold branches to hide descendants and
  unfold them again, with the folded count shown in the tree selector note.
- Added `app.tree.editLabel` (Shift+L) with an in-place label editor that
  appends a session `label` entry and reopens the tree, where an empty value
  clears the label. `app.tree.toggleLabelTimestamp` (Shift+T) shows or hides
  each label's timestamp.
- Added PTY coverage for fold/unfold state, label timestamp display, label
  editing, and label persistence in the session JSONL.

### Session picker reliability

- Session listings now sort by sub-second file modification time with
  deterministic creation-time and path tie-breakers, so sessions created in
  the same second no longer reorder across filesystems.
- Filtering sessions now ranks matches by fuzzy score in every sort mode, so
  a direct session name or message match wins over a cwd-only match when
  renaming, deleting, or resuming.
- The TUI end-to-end test now uses a short, resolved temp root, matching the
  canonical cwd reported by the process on macOS (`/private/...`).

### Codemode

- Added optional chaining (`?.` property/index/call) with short-circuiting so
  nullish bases skip argument evaluation and optional calls to null values
  return `undefined`.
- Added spread and rest syntax: array/object literal spread, call-argument
  spread, object property shorthand, and rest parameters for function and
  arrow declarations. Added the `%=` assignment operator.

### Glob matching

- Added whole-pattern leading `!` negation (including repeated `!!` prefixes)
  to `pi_glob_match` and `pi_glob_has_magic`, while `!(...)` remains an
  extglob group.
- Added extglob groups (`@(a|b)`, `?(a|b)`, `+(a|b)`, `*(a|b)`, `!(a|b)`) with
  `|` alternatives, nested groups, and pathname-segment scoping to the shared
  glob matcher and `pi_glob_has_magic`, covering model scopes, tool patterns,
  and `.gitignore`-style filters.
- Added `pi_glob_match`, `pi_glob_has_magic`, and `pi_glob_split_patterns` to
  `pi_base`. Patterns support `*`, `?`, `**`, character classes, brace lists,
  numeric/alpha ranges, and escaping, with optional case-insensitive and
  pathname modes.
- Model scopes (`--models`, `enabledModels`, interactive scope filtering) now
  use the shared glob matcher, including commas inside brace patterns. MCP tool
  patterns and grep/find/tool `.gitignore`-style globs use the same matcher,
  adding brace/class/escape support and consistent `**` path handling.

### Repository layout

- Flattened the source tree: public headers live under `include/<package>/`
  (for example `base/json.h`) and package implementations and private headers
  live directly under `packages/<package>/` without an intermediate `src/`
  level.
- Moved the MSVC POSIX shim headers from `include/compat/win32/` to
  `include/win32/`; they remain build-only and are excluded from installation.
- Updated CMake source and include paths, the installed header layout, all
  include directives, the model generation script, and documentation for the
  flat layout.

### Platform

- Added native Windows (MSVC) support. New files
  `include/base/pi_compat.h`, `include/win32/*` and
  `packages/base/pi_win32.c` provide the POSIX interfaces used by the
  sources: `CreateProcess`-based spawn/wait/pipes with timeout termination,
  SRW-lock-backed pthread primitives, CRT-backed `poll`/`dirent`/`termios`/
  `ioctl`, a portable POSIX ERE implementation, and Windows CRT wrappers.
- Windows path handling now understands drive-letter/UNC paths, normalizes to
  forward slashes internally, and uses `%TEMP%`/`%USERPROFILE%` for temp/home.
- UUID/random generation uses `BCryptGenRandom` on Windows (the `/dev/urandom`
  fallback re-seeded per call produced duplicate span IDs in the same ms and
  could exhaust telemetry render recursion, which is now depth-guarded).
- `pi` and `pi-env` switch standard streams to binary mode on Windows so JSON,
  RPC, MCP and `pi-env` sync lines are byte-exact (no CRLF translation).
- CMake no longer links `m` on MSVC; build and tests pass on Windows with
  Visual Studio 2026 / MSVC 19.52 / Ninja. See `BUILDING.md`.

## v1.12.0 — C monorepo reorganization and Pi alignment

### Architecture

- Reorganized the project into Pi-aligned C packages under `packages/` with
  public headers under `include/`.
- Added independent CMake static libraries for base, schema, telemetry, ai,
  agent, mcp, tui, codemode, durable, env, chord, evals, and coding-agent.
- Kept `pi` and `pith` executables and added the `pi-env` daemon executable.
- Removed legacy flat sources and headers; all documentation and comments are
  in English.

### Packages

- **base**: extended ordered JSON API, dynamic buffers, string lists, paths,
  filesystem, process execution, curl-based HTTP with streaming, base64, UUIDv7,
  time and UTF-8 utilities.
- **schema**: JSON Schema validator with references, formats, combinators,
  object/array/string/number keywords, and JSON Pointer error paths.
- **telemetry**: spans, events, links, trace queries, metrics aggregation, and
  trace rendering.
- **ai**: built-in model catalog and `models.json` loading, auth resolution,
  OpenAI-compatible completions, OpenAI Responses, Anthropic Messages, Google
  Generative AI, SSE streaming, tool calls, usage and cost calculation.
- **agent**: streaming agent loop with tool execution, queues, retries, abort,
  finalized messages, and event emission.
- **mcp**: stdio and streamable HTTP MCP JSON-RPC client, tools/resources/prompts,
  config loading/editing.
- **tui**: terminal raw mode, differential screen renderer, key parser, themes,
  input/editor/select/scroll/loader components, markdown, syntax highlighting,
  and fuzzy matching.
- **codemode**: JavaScript subset sandbox with injected tools, outputs, store,
  Promise helpers, discovery helpers, limits.
- **durable**: append-only JSONL conversation/task/submission/document runtime
  with forks, compaction, usage totals, and observers.
- **env**: framed protocol, sync line, local/remote environments, file and
  directory operations, listFiles, streaming exec, SSH helper.
- **chord**: document store with JSON pointer operations, transactions with
  version conflicts, watchers, typed object host, facets and reload.
- **evals**: case/variant runner with repetition, scoring, lift, JSON reports.
- **coding-agent**: full CLI with settings/trust, sessions, tools, resources,
  print/JSON/RPC/interactive modes, MCP integration, and package/auth/MCP
  subcommands.

### Testing

- Added C tests for every package plus Python CLI and mock-provider end-to-end
  tests covering print, JSON, RPC, tool loops, codemode, sessions, fork,
  export, compaction, package/auth/MCP commands, and Anthropic/OpenAI flows.
- Verified Release, Debug ASan/UBSan, and warnings-as-errors builds.

### Follow-up improvements

- Async RPC prompt execution with steering/follow-up queueing, abort, queue
  clearing, queue_update/thinking_level_changed events, and state reads during
  active runs.
- MCP resource tools (`list_mcp_resources`, `list_mcp_resource_templates`,
  `read_mcp_resource`) and client resource/template support.
- `tool_search` loads matched tools into the active turn and persists loaded
  tool names in session custom entries.
- Codemode arrow functions and array callback methods (`map`, `filter`,
  `reduce`, `forEach`, `find`, `some`, `every`).
- Expanded built-in model catalog and stricter model lookup for unknown
  built-in provider models; `--models` scope selection and model thinking-level
  settings/clamping.
- Additional auth check metadata, OpenAI Responses parsing tests, and broader
  MCP/HTTP/concurrency test coverage.

### Architecture cleanup

- Removed the legacy `pith` C API, `compat/` sources, `include/pith/` headers,
  and the `pith-core` target. The `pith` executable remains as a CLI alias.
- Removed empty per-package `include` directories. Public headers use the
  single `include/` tree; package-private headers stay beside their sources.
- Installed all static libraries with a CMake package export (`pi::` targets
  and `pi-config.cmake`).

### CLI and protocol alignment

- Matched Pi 1.12 help/version output, `--export` default naming/message, and
  auth/package/MCP CLI messages and JSON shapes.
- `--list-models` now lists credentialed models in Pi's table format, with
  login guidance and no-match messages; RPC available-model/thinking responses
  are credential- and model-aware, and thinking levels clamp.
- JSON/RPC events now emit structured system messages, content-block user
  messages, and assistant/tool duration and thinking metadata.
- New sessions record model/thinking changes; resumed sessions restore them.
- MCP exposure modes (`codemode`, `deferred`, `direct`, `hidden`), project
  config overrides, auto-enabled codemode/tool_search, nested codemode calls to
  MCP tools, and deferred MCP tool loading via `tool_search`.
- Discover `~/.agents/skills` and trusted project `.agents/skills`; added
  end-to-end MCP codemode exposure tests.

### Model catalog and protocol alignment

- Replaced the hand-maintained built-in model list with a generated catalog
  from Pi 1.12.0: 1422 models whose wire API is implemented (OpenAI
  completions/responses, Anthropic messages, Google generative AI), including
  provider, pricing, context limits, compat flags, thinking-level maps and
  input limits. Unsupported wire-API-only models remain out of the catalog.
- Added `scripts/generate_models.mjs` to regenerate the catalog from an
  installed `@earendil-works/pi-ai` package. Model JSON now carries `type`,
  `compat`, `thinkingLevelMap` and `inputLimits`, and custom `models.json`
  entries preserve `inputLimits`. Cloudflare base URL placeholders expand from
  `CLOUDFLARE_ACCOUNT_ID` / `CLOUDFLARE_GATEWAY_ID`; Qwen/Xiaomi/Meta and
  Cloudflare provider defaults were added.
- RPC `get_state` now always includes a model object (with Pi's `unknown`
  placeholder when no model is selected), thinking levels and
  `set_thinking_level` clamp against the active model and no longer reject
  arbitrary input, invalid queue modes are ignored, `get_last_assistant_text`
  omits missing text, and `get_commands` exposes the built-in `mcp` command.
- RPC `bash` results synchronize the agent message state, and context token
  estimation follows Pi's per-message chars/4 rules, image accounting,
  `excludeFromContext`, and last-assistant-usage handling.
- Package subcommands (`install`, `remove`, `uninstall`, `update`, `list`,
  `config`) now match Pi's help text and accept `--approve`/`--no-approve` and
  `--extension` flags. CLI help lists the supported Qwen and Xiaomi provider
  environment variables and the bearer-token auth example.
- Fixed macOS builds by exposing `mkdtemp` and sub-second `stat` fields,
  including test feature definitions, and made C tests independent of the
  nonexistent `/tmp/opencode` directory.

### Interactive TUI alignment

- Rebuilt interactive mode to follow Pi 1.12's terminal UI: the two-line Pi
  logo/wordmark with version and key hints, compact and Ctrl+O-expanded startup
  help, onboarding copy, no-model warning block, bordered editor with embedded
  working spinner, `/` command autocomplete, fixed-height footer (cwd, git
  branch, session name, token/cache/cost/context stats, model and thinking
  level), and conversation scrolling.
- Added Pi-style transcript rendering for user messages (message background),
  markdown with headings, lists and fenced code blocks, thinking blocks, tool
  calls/results, bash execution blocks, compaction/branch summaries, and live
  streaming deltas. Markdown wrapping, ANSI-aware width fitting, and 256-color
  fallbacks are handled in C without terminal helper dependencies.
- Added interactive selectors for models (current/default first, provider
  badges, search, Ctrl+S default), thinking levels, session resume, user-message
  fork, session tree branch switching, and Pi's full 35-item settings menu with
  search, descriptions, persisted values, and working queue-mode, double-Esc,
  startup, editor/output padding and autocomplete settings.
- Implemented Pi shortcuts and commands: Ctrl+O help expansion, Ctrl+L model
  selector, Shift+Tab thinking cycle, Ctrl+P/Ctrl+Shift+P/Alt+P model cycle,
  Ctrl+T thinking toggle, Alt+Enter/Ctrl+Q follow-up queueing, Enter-while-
  streaming steering, Alt+Up queue restore, double-Esc tree/fork action, Ctrl+C
  clear/exit pattern, Ctrl+D exit/delete, Ctrl+G external editor, Ctrl+Z
  suspend, PageUp/PageDown transcript scrolling, and slash commands including
  `/model`, `/thinking`, `/settings`, `/tree`, `/fork`, `/clone`, `/new`,
  `/resume`, `/name`, `/session`, `/compact`, `/export`, `/import`, `/copy`,
  `/reload`, `/mcp`, `/hotkeys`, `/help` and `/changelog`. Initial prompts and
  `@file` text attachments are submitted when interactive mode starts.
- Interactive prompts now run on a worker thread with streaming events queued
  to the render loop. Provider streams receive a cancellation callback so Esc
  aborts an in-flight HTTP response promptly, and tool/model/session commands
  operate against the same runtime used by print, JSON and RPC modes.
- Added an optional PTY end-to-end TUI test (`tests/test_tui_e2e.py`) and
  expanded TUI unit coverage for modified keys, Kitty CSI-u input, UTF-8 editor
  movement, Ctrl+J newline, Ctrl+O behavior and word deletion.
### Additional alignment

- Built-in tool metadata (order, descriptions, parameter schemas, snippets,
  guidelines, and `constrainedSampling`) now matches Pi, including exact system
  `docs`/`skills` sections, XML escaping, and YAML block-scalar frontmatter.
- JSON/RPC events emit live current-turn usage, bash `tool_execution_update`
  events, structured tool results, and no spurious queue updates; `get_commands`
  includes built-in MCP command metadata and skill/prompt source metadata.
- Cross-project `--session` prompts to fork a session into the current
  directory with Pi-compatible messages.
- Expanded TUI themes (markdown/syntax tokens with variable and OKHSL/OKLCH
  color resolution), markdown rendering (headings, lists, tables, blockquotes,
  links, emphasis, strikethrough, fenced code), and multi-language syntax
  highlighting.
- MCP input schemas are normalized for declaration, direct tools with
  non-declarable property names are demoted to codemode exposure, and
  `tool_search` skips non-declarable MCP tools like Pi.

### Interactive completion, transcript search, and themes

- Added `@file` autocomplete in the editor. Candidate discovery is recursive,
  follows `.gitignore`/`.ignore`/`.fdignore`, prioritizes directories and
  filename prefix/substring matches, and supports scoped, home, and absolute
  paths. Tab/Enter accepts the selection, arrows and page keys move through
  candidates, Esc dismisses, and accepted directories stay open for further
  path completion.
- Added transcript search with `Ctrl+F` and `Ctrl+Shift+F`: a search panel with
  live match count, current-line preview, result scrolling, Enter/Shift+Enter
  navigation, Ctrl+G navigation, and Escape to close.
- The `theme` setting and `--use-theme` now change the rendered interface.
  Built-in `system`, `light`, and `dark` themes plus `light/dark`-style pairs
  are resolved for the run, and changing Theme in `/settings` rebuilds the
  transcript and persists the choice.
- Added the `pi_editor_replace_range` TUI API, shared `pi_ca_collect_files`
  file collection, and PTY coverage for completion, search, and themes.

### Scoped model selection

- Added the interactive `/scoped-models` selector with enable/disable toggles,
  search, Ctrl+A enable-all, Ctrl+S persistence, and live Ctrl+P/RPC scope
  updates. The selector starts with enabled models first and reports the
  enabled/total count.
- Runtime model selection now reads the Pi `enabledModels` setting when
  `--models` is not provided. Saved and toggled model IDs use exact
  provider/model matching so `openai/gpt-4o` no longer includes
  `openai/gpt-4o-2024-*`; enable-all removes the setting.
- Added PTY and RPC tests covering the selector, persistence, exact IDs, and
  scoped model cycling.

### Cross-project session resume

- The interactive session picker now has Pi's Current Folder/All scope toggle
  on Tab, scope-aware titles and empty states, cwd display in All scope, and
  name-or-first-message labels. Session search is limited to the displayed
  name, message, and cwd instead of fuzzy matching the full session file path.
- Added runtime cwd rebinding for cross-project resume: settings, context
  resources, tool selection, model scope, MCP connections, codemode/session
  state, and UI-cached settings (including theme and skill commands) are
  refreshed for the target project before the session is applied.
- Sessions whose stored cwd no longer exists now offer Pi's Continue in
  current cwd (asks again next time), Fork into current cwd, and Cancel
  choices. Forked sessions get a new session ID and retain the original.
- Added PTY coverage for All-scope listing, cross-project cwd switching,
  project settings/theme application, missing-cwd continuation, and forking.

### Terminal keyboard and mouse protocols

- Fullscreen interactive mode now enables Kitty keyboard protocol flags 7
  (disambiguate, event types, alternate keys) and SGR mouse tracking, and
  restores both on exit/suspend/edit.
- The key parser handles CSI-u shifted keys, repeat/release events, Unicode
  codepoints, Super, modified Tab/Enter, Page/Home/End/Delete modifiers,
  Kitty flag responses, and SGR mouse press/release/wheel/motion events.
  Key releases are ignored and protocol responses are consumed silently.
- Mouse wheel scrolls the transcript or moves overlay selection; clicking an
  overlay item selects it and activates it on release. Alt+wheel uses the
  larger Pi-style step.
- Added parser and PTY coverage for Kitty sequences, SGR mouse events,
  terminal protocol enable/restore, and wheel-driven picker navigation.

### Custom theme files

- `--theme`, discovered `<agent-dir>/themes` and project theme files, and
  `--use-theme` now load pi theme JSON through `pi_theme_load` and map the
  parsed palette onto the interactive TUI's semantic colors.
- `/settings` Theme cycling includes discovered custom theme names, persists
  the selected name, and `--use-theme` can select a custom theme or a
  light/dark pair. Custom colors use the existing 256-color theme parser.
- Added PTY coverage for loading a custom theme from settings and for cycling
  to and persisting a custom theme through `/settings`.

### Configurable keybindings

- Added `<agent-dir>/keybindings.json` loading for Pi action IDs. Values may
  be a key string or an array; an empty array disables an action. Custom
  bindings take precedence over defaults, and overriding an action removes
  its default keys.
- Supported app/transcript actions include interrupt, clear, exit, suspend,
  external editor, model select/cycle, thinking cycle/toggle, tool expand,
  follow-up/dequeue/copy, page scrolling, and transcript search. Session
  actions cover new, tree, fork, and resume.
- Super-key bindings work when the terminal reports them (Kitty protocol).
  Added a default `Ctrl+X` message-copy action. Keybindings reload with
  `/reload`.
- Added PTY coverage for custom keys, Kitty Super, suppressed defaults, and a
  session action with no default binding.

### Session picker advanced operations

- The `/resume` picker now defaults to threaded order using session
  `parentSession` headers and indents forked children. `Ctrl+S` cycles
  Threaded, Recent, and Relevance; Relevance sorts matches by fuzzy score
  against the displayed name, first message, and cwd.
- `Ctrl+N` restricts the list to named sessions and `Ctrl+P` toggles session
  file path display. Search matches labels plus secondary text (first message,
  message count, and cwd, plus the path when it is shown) and does not
  descend into the stored file path detail.
- `Ctrl+R` renames the selected session by appending a `session_info` entry.
  `Ctrl+D` opens a Delete Session? confirmation, protects the active session,
  and removes the file only after confirmation.
- Added PTY coverage for path/named/sort notes, named-only filtering,
  secondary-text search, rename persistence, delete confirmation/cancel, and
  relevance ordering.
