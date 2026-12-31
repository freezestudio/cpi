# Pi Alignment Notes

Reference: `earendil-works/pi` **1.12.0** (`packages/` only;
`earendil-works/pi-chat` is intentionally excluded).

## Package coverage

| Pi package | Status in this repository |
| --- | --- |
| `@earendil-works/pi-schema` | JSON Schema validator with drafts 7/2020-12 keywords, `$ref`, formats, and JSON Pointer errors |
| `@earendil-works/pi-telemetry` | Spans/traces/events/links/metrics store, query helpers, renderer |
| `@earendil-works/pi-ai` | Generated Pi 1.12.0 built-in model catalog (1422 models for the four implemented wire APIs) + `models.json`, auth resolution, OpenAI completions/responses, Anthropic messages, Google generative AI, streaming SSE and JSON parsing, tool calls, reasoning/thinking, images, cost calculation, compat/thinking-map/input-limit metadata |
| `@earendil-works/pi-agent-core` | Agent loop, streaming deltas, tool execution, steering/follow-up queues, queue modes, retries, abort, finalized messages |
| `@earendil-works/pi-mcp` | JSON-RPC MCP client over stdio and streamable HTTP, initialize/list/call tools, resources, prompts, config editing |
| `@earendil-works/pi-tui` | Raw terminal, alternate screen, differential screen flush, key parsing, input/editor/select/scroll/loader components, themes, markdown, syntax highlighting, fuzzy matcher |
| `@earendil-works/pi-codemode` | JavaScript subset sandbox with injected `tools`, arrow functions, array callbacks (`map`/`filter`/`reduce`/`forEach`/`find`), optional chaining, spread/rest and object shorthand, text/image/console output, `store`/`load`, `Promise.allSettled`, discovery helpers, output/time limits |
| `@earendil-works/pi-durable` | Append-only JSONL commits, conversations/forks, entries, submissions with request IDs, tasks with checkpoints/attempts, documents, usage totals, compaction, observers |
| `@earendil-works/pi-env` | Framed protocol, `pi-env` daemon, sync line, local and remote environments, file operations, listFiles, exec streaming, SSH connection helper |
| `@earendil-works/chord` | JSON document store with pointer operations, transactions/conflicts/watchers, typed object host with factories/methods/refs, facets/reload |
| `@earendil-works/pi-evals` | Suite runner with cases/variants/repetitions, scoring, lift, JSON report |
| `@earendil-works/pi-coding-agent` | CLI, settings/trust, sessions JSONL v3, context/resources/skills/templates, tools, providers, print/JSON/RPC/interactive modes, Pi-style fullscreen TUI with selectors, autocomplete and slash commands, async RPC prompt/steer/abort handling, MCP tools and resource tools, tool_search loading, package/auth/MCP subcommands |

## CLI alignment highlights

- Argument parsing covers Pi 1.12 options, short aliases (`-nt`, `-nbt`,
  `-xt`, `-ne`, `-ns`, `-np`, `-nc`, `-na`, etc.), validation rules, and
  session-option conflicts.
- `@file` text/image processing, trimmed piped stdin, first-message
  concatenation, and additional print-mode messages are implemented.
- Help and version output match Pi's CLI surface; `--export` prints
  `Exported to: ...` and defaults to `pi-session-<basename>.html`.
- `--list-models` shows credentialed models in Pi's provider/model/context/
  max-out/thinking/images table, with login guidance when none are available
  and `No models matching "..."` for empty filters.
- Model selection supports `provider/id`, fuzzy matching, `:thinking` suffixes,
  `--thinking`, custom `models.json`, `PITH_BASE_URL`, and auth resolution from
  environment, `auth.json`, and `models.json`. Resumed sessions restore the
  latest recorded model and thinking level. `--models`, `enabledModels`, and
  tool/file glob patterns support minimatch-style `*`, `?`, `**`, character
  classes, brace lists/ranges, and escaping.
- `pi auth` matches Pi's help, validation, check JSON fields
  (`status`/`provider`/`reason`/`authType`/`credentials`), ready/credential
  output, logout messages, and provider error reporting.
- `pi install`, `remove`, `uninstall`, `update`, `list`, and `config` match Pi's
  subcommand help text and accept the `--approve`, `--no-approve`, and
  `--extension` package flags. Main help lists the supported Qwen and Xiaomi
  provider environment variables and bearer-token auth example.
- `pi list` reports user and project package sections; `pi mcp` matches Pi's
  add/remove/list messages, JSON report shape, and project-scope handling.
- Session files are JSONL v3 with complete entry types, initial
  model/thinking entries, tree reconstruction, compaction-aware context
  building, context edits, branch summaries, custom messages, labels,
  model/thinking changes, usage entries, migration of v1/v2, forking/cloning,
  discovery by path/ID/prefix, and HTML export.
- System messages match Pi's section order and text (`preamble`, `tools`,
  `rules`, `docs`, `skills`, `model`, `cwd`), tool snippets/guidelines, PHP-style
  tool order, exact built-in tool descriptions/schemas, `constrainedSampling`,
  XML-escaped skills with YAML block-scalar frontmatter support, and package
  docs paths (`PI_PACKAGE_DIR` or the repository root).
- JSON and RPC events emit Pi-shaped system messages (structured `sections` and
  `toolsAdded`), user content blocks, assistant usage/response metadata/
  duration/thinking level, tool-result duration, `tool_execution_update`
  progress for bash, structured tool results, and queue/thinking events.
- RPC mode implements the documented command set, JSONL framing, response
  correlation, parse errors, and streaming session events. Prompts run on a
  worker thread so steering, follow-up, abort, queue clearing, and state reads
  are handled while streaming; queue updates are emitted as the queue changes.
  Available-model/thinking-level responses are credential- and model-aware,
  thinking levels clamp like Pi, model cycling uses available/scoped models,
  and session entry/name/message synchronization matches Pi's response shapes.
  `get_state` always returns a model object (Pi's `unknown` placeholder when
  none is selected), `set_thinking_level` accepts and clamps arbitrary levels,
  `get_last_assistant_text` omits missing text, invalid queue modes are
  no-ops, `get_commands` includes the built-in `mcp` command, and RPC bash
  executions update both session entries and agent message state.
  Context token estimates follow Pi's per-message rules (image blocks count as
  4800 characters, `excludeFromContext` is respected, and the last assistant
  usage anchors trailing-message estimates).
- `get_commands` reports skill/prompt source metadata (`source`, `scope`,
  `origin`, `baseDir`) alongside built-in extension commands.
- Cross-project `--session` prompts to fork into the current directory like Pi;
  session lookup errors and cancellation messages match Pi.
- Built-in tools implement Pi's truncation limits (2000 lines / 50KB), tail
  truncation for bash with temp-file saving, exact unique edit replacements
  against original content, `.gitignore`-aware grep/find, ls formatting, image
  reads, codemode, and `tool_search`.
- MCP servers configured in `mcp.json` (global and trusted project files, with
  project overrides for `enabled`/`exposure`/`toolExposure`) are connected at
  startup. Exposures are `codemode` (default, nested calls included), `deferred`
  (`tool_search`), `direct` (`mcp__server__tool`), and `hidden`; codemode and
  tool_search auto-enable when needed (with `autoEnableCodemode` control).
  Resource-capable servers expose `list_mcp_resources`,
  `list_mcp_resource_templates`, and `read_mcp_resource`.
- `tool_search` adds matching deferred built-in and MCP tools to the current
  agent turn and records loaded tools on the session branch for later prompts.
- Skills discover `<agent-dir>/skills`, trusted `.pi/skills`, `~/.agents/skills`,
  and trusted project `.agents/skills` in addition to configured paths.
- Interactive mode follows Pi's fullscreen TUI: Pi logo/wordmark, compact and
  Ctrl+O-expanded startup help, warnings, Pi-style markdown/tool/bash message
  rendering, bordered editor with embedded working spinner, `/` command
  autocomplete, and footer stats. Selectors cover models, thinking levels,
  sessions, forks, the full session tree with filters, and the 35-item settings
  menu. Prompts run
  on a worker thread with streaming updates, Esc aborts the provider stream,
  Enter steers, Alt+Enter queues follow-ups, and common Pi shortcuts, bash
  `!`/`!!` input, external editor, suspend and initial `@file`/message prompts
  are supported.
- The editor has Pi-style `@file` completion with recursive, ignore-aware
  discovery, directory-first filename scoring, scoped/home/absolute paths,
  arrow/page navigation, Tab/Enter acceptance, and quoted-path continuation:
  `@"...` triggers completion and accepted directories keep the cursor inside
  the closing quote so typing continues the same quoted path. Paths with
  spaces/quotes are inserted as `@"..."`. Transcript search is bound
  to Ctrl+F and Ctrl+Shift+F, reports match counts, previews the selected match,
  scrolls the transcript while moving through results, and highlights every
  visible occurrence inline with the current match line styled separately.
- Interactive `/login [provider]` opens a searchable provider selector or
  prompts for an API key, persists credentials to `<agent-dir>/auth.json`, and
  refreshes the active provider key. `/logout` lists and removes stored
  credentials with the same messages as `pi auth logout`.
- The Theme setting and `--use-theme` apply built-in `system`, `light`, and
  `dark` palettes (including `light/dark`-style pairs), and Theme changes in
  `/settings` rebuild the transcript and persist immediately. At startup the
  terminal is queried with OSC 11 for its background color; `system` and
  `light/dark` pairs choose light or dark from that report, then fall back to
  `COLORFGBG` when no reply arrives. Late or unsolicited OSC replies are
  consumed silently by the key parser.
- `/scoped-models` exposes the Pi model-cycling scope as an interactive menu
  with enable/disable toggles, search, Ctrl+A enable-all, Ctrl+X clear-all,
  Ctrl+P provider toggle, Alt+Up/Down reordering, and Ctrl+S persistence
  through the configurable `app.models.*` actions. Enabled model order is
  preserved for startup selection, Ctrl+P cycling, and RPC `cycle_model`.
  Configured IDs that are not currently available are shown as unavailable
  and retained on save. The `enabledModels` setting is read at startup, saved
  provider/model IDs use exact matching, and enabling all available models
  removes the setting.
- The `/resume` picker supports Current Folder/All scopes on Tab, cwd display
  in All scope, name-or-first-message labels, and Pi's missing-cwd Continue /
  Fork / Cancel flow. Resuming a session from another project rebinds the
  runtime cwd and refreshes settings, resources, tools, MCP, session state,
  and UI-cached settings before applying the session.
- The `/resume` picker offers threaded (parentSession), recent, and relevance
  sorting, named-only filtering, a session path toggle, in-place rename,
  and confirmation-guarded delete. Search covers the displayed label and
  secondary text rather than the internal stored-path field.
- Fullscreen mode enables Kitty keyboard protocol flags 7 and SGR mouse
  tracking. The parser consumes key releases and protocol responses, handles
  alternate/Unicode/modified keys (including Shift+Tab, Shift+Enter, Super and
  modified navigation keys), and supports wheel scrolling plus overlay
  selection/activation by click.
- `<agent-dir>/keybindings.json` loads Pi action IDs as strings or arrays,
  supports disabling with empty arrays, gives custom bindings precedence over
  defaults, and reloads with `/reload`. App, transcript, model/thinking save,
  session new/tree/fork/resume, `/resume` picker sort/path/named-filter/
  rename/delete/deleteNoninvasive, `/tree` filter modes (default/no-tools/
  user-only/labeled-only/all and cycle forward/backward, initialized from
  `treeFilterMode`), tree folding/unfolding, label editing and label-timestamp
  toggling (`app.tree.foldOrUp`, `unfoldOrDown`, `editLabel`,
  `toggleLabelTimestamp`), `/scoped-models` actions, and editor actions
  (`tui.editor.*` cursor/word/line movement, character/word/line deletion,
  and `tui.input.newLine`/`submit`) are supported, including Kitty Super
  bindings. Overriding an editor action suppresses its previous default key.
- `/thinking` saves the highlighted level to `defaultThinkingLevel` with
  Ctrl+S (`app.thinking.save`), and `/settings` exposes a searchable per-model
  thinking-level override catalog backed by `modelThinkingLevels`. Overrides
  apply immediately to the active model and persist for future sessions.
  Model switches pick the target model's override, then an explicit
  `defaultThinkingLevel`, then the current session level, clamped to the model.
- Custom pi theme JSON files are loaded through `pi_theme_load` and mapped
  onto the interactive TUI's semantic palette. Discovered custom names are
  included in the `/settings` Theme cycle, and `--use-theme` can select a
  custom theme or a paired light/dark theme.

## Known differences

- The codemode runtime is a compact C JavaScript subset interpreter, not
  QuickJS/WASM; advanced JavaScript features and the external `models.*` APIs
  are limited. Optional chaining (`?.`), spread/rest syntax, object shorthand,
  nullish coalescing (`??`), array callbacks, and `for...of` are supported,
  while first-class arrow/function values, destructuring, classes, and full
  async semantics remain limited. MCP exposure, nested codemode calls, schema
  normalization, and demotion of non-declarable MCP schemas to codemode
  exposure are implemented, while full discovery namespace metadata remains
  simplified.
- Microsoft Bedrock, Google Vertex, Azure-native, and Mistral-native wire APIs
  are not separately implemented; cloud payloads can target supported APIs
  through `models.json`. The generated built-in catalog currently contains the
  1422 Pi 1.12.0 models that target the four implemented wire APIs; models
  exclusive to unsupported wire APIs are omitted until those providers exist.
- The built-in `llama.cpp` extension (including the `llama` slash/RPC command)
  is not implemented; `get_commands` exposes the built-in `mcp` command only.
- Interactive `/login` implements the API-key flow only; browser OAuth/account
  sign-in remains unavailable, matching the CLI limitation.
- In-process TypeScript extension loading is not supported; built-in extension
  flags and resource discovery are tracked, while custom extensions are
  recorded rather than executed as JavaScript modules.
- Inline image rendering is not implemented in the TUI. Extension
  widgets/dialogs and `--tui-mode regular` (fullscreen alternate screen is
  always used) remain limited. Some
  metadata-only settings (transport and TUI/fullscreen layout options) are
  persisted but do not alter C behavior yet.
- Transcript search is line-based and previews the active line; all visible
  occurrences are highlighted inline. Custom theme hex/HSL colors retain
  their exact RGB values in truecolor terminals while still carrying the
  nearest 256-color index for other terminals.
- Model-scope and glob
  matching supports a minimatch-style subset (`*`, `?`, `**`, character
  classes, brace lists, numeric/alpha ranges, escaping, case-insensitive
  matching, and nested extglob forms `@(...)`, `?(...)`, `+(...)`, `*(...)`,
  and `!(...)`). Leading `!` prefixes negate the whole pattern (with `!!`
  toggling back), while `!(...)` at the start is always treated as an extglob
  group.
- TUI markdown rendering covers headings, lists, tables, blockquotes, code
  fences, links, emphasis/strikethrough and common language syntax coloring,
  but it is not full `marked`/highlight.js grammar parity; chord HTTP/plugin
  surfaces remain compact.
- TUI key handling enables bracketed paste, Kitty keyboard flags 7, SGR mouse
  tracking, and configurable app/transcript/session/editor action keybindings.
  Editor undo/yank/jump and page-navigation actions remain hardcoded. Tree horizontal panning and label
  timestamps in the copy output remain simplified. Mouse drag text selection/copy is not implemented (wheel
  scrolling and overlay clicks are). Shift+Enter/Shift+Tab and Ctrl+Shift+P
  still work through legacy sequences where Kitty reporting is unavailable.
