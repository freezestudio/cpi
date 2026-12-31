# Pi C CLI Reference

The build produces `pi` (and its compatibility alias `pith`), plus `pi-env` for
the remote environment daemon. The CLI follows the Pi 1.12 command-line
interface, with a pure C implementation and a direct `tool` compatibility
command.

## Usage

```text
pi [options] [--] [@files...] [messages...]
pi install <source> [--local]
pi remove <source> [--local]
pi uninstall <source> [--local]
pi update [target] [options]
pi list [--local]
pi config [--local]
pi auth <login|logout|check|print-api-key|print-bearer-token> [options]
pi mcp <add|remove|list|login|logout> [options]
pi tool <name> [JSON_ARGS]
```

When stdin or stdout is not a terminal, or `--print` is supplied, Pi runs in
print mode. On a terminal, Pi starts the interactive terminal view unless
`--mode json` or `--mode rpc` is selected. `--mode text` keeps interactive
behavior on terminals and uses text output when redirected.

## Input and output options

| Option | Behavior |
| --- | --- |
| `-p`, `--print` | Run supplied prompts, print the final assistant text, and exit |
| `--mode text` | Select text output |
| `--mode json` | Emit a session header followed by JSONL agent events and exit |
| `--mode rpc` | Read JSONL commands on stdin and write responses and events on stdout |
| `--export <input> [output]` | Export a session JSONL file to HTML and exit; defaults to `pi-session-<basename>.html` and prints `Exported to: <path>` |
| `--list-models [search]` | List credentialed models in a column table, optionally filtered by fuzzy search on provider, ID, and label |
| `-h`, `--help` | Show help |
| `-v`, `-V`, `--version` | Show the version |

`@path` arguments attach text files as `<file name="...">...</file>` or images
as image content blocks. Piped stdin is trimmed and prepended to the first
prompt. The first ordinary message is combined with stdin and `@file` content
without an inserted separator; later messages run as additional print-mode
prompts and only the final answer is printed in text mode. In RPC mode `@file`
arguments are rejected.

## Model options

| Option | Behavior |
| --- | --- |
| `--provider <name>` | Restrict lookup to one provider; requires `--model` |
| `--model <pattern>` | Model ID or fuzzy pattern, with optional `:thinking` suffix |
| `--api-key <key>` | Per-process API key override; requires `--model` or `--models` |
| `--thinking <level>` | `off`, `minimal`, `low`, `medium`, `high`, `xhigh`, or `max` |
| `--models <patterns>` | Comma-separated model scope for provider selection |
| `--list-models [search]` | List models whose provider has configured credentials; prints login guidance when none are available or `No models matching "<search>"` when the filter misses |

Model lookup checks `models.json` additions and overrides under the agent
directory. `provider/id` syntax is accepted. Unknown providers or models can be
used with a custom `baseUrl` and `api` in `models.json`, or through
`PITH_BASE_URL` with a compatible endpoint. `PITH_BASE_URL` overrides the base
URL of a selected model.

## Session options

| Option | Behavior |
| --- | --- |
| `-c`, `--continue` | Resume the newest session for the current directory |
| `-r`, `--resume` | Resume the newest session and open the interactive session picker on a terminal |
| `--session <path\|id>` | Open a session by path or full/partial ID; path-like values resolve against the invocation cwd |
| `--session-id <id>` | Open the current directory's session with this ID or create it; IDs use letters, digits, `.`, `_`, and `-` |
| `--fork <path\|id>` | Copy all stored non-header entries into a new session in the target cwd |
| `--session-dir <dir>` | Override session storage directory |
| `--agent-dir <dir>` | Override agent config directory (default `~/.pi/agent`) |
| `--no-session` | Use an in-memory session without creating files |
| `-n`, `--name <name>` | Set the session display name |

Constraints match Pi: `--fork` cannot be combined with `--session`,
`--continue`, `--resume`, or `--no-session`; `--session-id` cannot be combined
with `--session`, `--continue`, or `--resume`. An explicit `--session` takes
precedence over continuation and resume flags. When `--session <id>` resolves
to a session from a different project, the prompt reports the stored project
directory and asks whether to fork it into the current directory; declining
prints `Aborted.` and exits successfully.

Session files are append-only JSONL v3 files stored by default at
`~/.pi/agent/sessions/--<encoded-cwd>--/<timestamp>_<session-id>.jsonl`. They
contain a session header followed by tree entries with `id`/`parentId`. New
sessions record initial `model_change` and `thinking_level_change` entries; when
resuming, the latest recorded model and thinking level are restored unless
overridden on the command line. The active branch is reconstructed from the
leaf; compaction, context edits, branch summaries, custom messages, labels,
model changes, thinking level changes, session names, and usage are supported.

## Tool options

| Option | Behavior |
| --- | --- |
| `-t`, `--tools <list>` | Replace selection with plain names/patterns, or modify defaults with only `+name`/`-name` entries |
| `-xt`, `--exclude-tools <list>` | Disable matching tools/patterns after all other selection |
| `-nbt`, `--no-builtin-tools` | Disable built-in tools |
| `-nt`, `--no-tools` | Disable all tools, including MCP |
| `--no-mcp` | Disable built-in MCP support for this run |

Default enabled tools are `read`, `bash`, `edit`, and `write`. `grep`, `find`,
`ls`, `powershell`, `codemode`, and `tool_search` are available by selection.
Plain `--tools` names reset the selection; mixing plain names with `+`/`-`
entries is an error. Settings `defaultTools` supports plain replacement lists
and signed modifications inherited from user settings.

## Resource options

| Option | Behavior |
| --- | --- |
| `-e`, `--extension <path>` | Load an extension file/directory or `builtin:<name>` (repeatable) |
| `-ne`, `--no-extensions` | Disable discovered, configured, and built-in extensions; explicit `-e` paths still load |
| `--skill <path>` | Load a skill file/directory (repeatable) |
| `-ns`, `--no-skills` | Disable discovered/configured skills; explicit `--skill` still loads |
| `--prompt-template <path>` | Load a prompt template file/directory (repeatable) |
| `-np`, `--no-prompt-templates` | Disable discovered templates; explicit paths still load |
| `--theme <path>` | Load a theme path |
| `--use-theme <name[/name]>` | Select an initial theme |
| `--no-themes` | Disable discovered/configured themes |
| `-nc`, `--no-context-files` | Disable `AGENTS.md`/`CLAUDE.md` discovery |

Built-in extensions are `builtin:mcp`, `builtin:codemode`, and
`builtin:tool-search`. Settings entries can disable them with `-builtin:<name>`.

## Prompt and process options

| Option | Behavior |
| --- | --- |
| `--system-prompt <text\|path>` | Replace the default system prompt |
| `--append-system-prompt <text\|path>` | Append to the system prompt (repeatable) |
| `--tui-mode <fullscreen\|regular>` | Select terminal UI mode |
| `--verbose` | Show startup diagnostics |
| `-a`, `--approve` | Trust project-local configuration and resources for this process |
| `-na`, `--no-approve` | Ignore project-local configuration and resources |
| `--offline` | Disable automatic network activity (`PI_OFFLINE=1`) |
| `-d`, `--debug` | Enable debug diagnostics |
| `--cwd <dir>` | Set the working directory for this invocation |
| `-C`, `--config <path>` | Load an explicit settings file |
| `-F`, `--config-file <path>` | Alias for `--config` |

## Output modes

## Interactive TUI

On a terminal, `pi` opens a fullscreen Pi-style TUI with the logo/version header,
onboarding help (`Ctrl+O` expands it), transcript, editor, and footer. Typing
`/` opens command autocomplete; `!command` runs bash in the transcript, and
`!!command` excludes the result from model context. `Ctrl+L` opens the model
selector, `Ctrl+P`/`Alt+P` cycle models, `Shift+Tab` cycles thinking levels,
`Ctrl+T` toggles thinking blocks, and `Ctrl+G` / `Ctrl+Z` invoke the external
editor / suspend. While a request streams, the working spinner is embedded in
the editor border; `Esc` aborts, `Enter` queues steering, `Alt+Enter` queues a
follow-up, and `Alt+Up` restores queued messages to the editor.

Typing `@` completes workspace paths using recursive, `.gitignore`-aware file
discovery; Tab/Enter inserts the selection, and directories remain open for
further completion. `Ctrl+F` or `Ctrl+Shift+F` opens transcript search with
live result counts and a preview of the active match. `Enter`/`Shift+Enter`
navigate results and `Esc` closes the panel.

The Theme setting supports `system`, `light`, `dark`, and `light/dark` pairs.
The terminal appearance is taken from `COLORFGBG` when available, and
`--use-theme` overrides the initial theme without changing saved settings.
Changing Theme in `/settings` applies immediately and is persisted. Custom
pi theme JSON files discovered from `<agent-dir>/themes`, trusted project
themes, `--theme <path>`, or the `themes` setting appear in the Theme cycle
and can be selected by name with `--use-theme`.

Slash commands include `/settings` (35 Pi-aligned settings), `/model`,
`/thinking`, `/scoped-models`, `/tree`, `/fork`, `/clone`, `/new`, `/resume`,
`/name`, `/session`, `/compact`, `/export`, `/import`, `/copy`, `/reload`,
`/mcp`, `/login`, `/logout`, `/hotkeys`, `/help`, and `/changelog`. Session
pickers are searchable with the keyboard; `Esc` cancels a dialog and `Ctrl+C`
clears the editor before a second press exits. Settings changed in the menu
are persisted to `settings.json` where applicable.

`/scoped-models` toggles which available models are used by Ctrl+P and RPC
cycling. Its changes are session-only until saved with `Ctrl+S`; `Ctrl+A`
enables all available models. The same scope can be configured through the
`enabledModels` setting (or explicitly with `--models`), with saved
provider/model IDs matched exactly.

`/thinking` highlights the current level; `Ctrl+S` saves the highlighted level
as `defaultThinkingLevel`. `/settings` → "Default thinking level per model"
opens a searchable model catalog showing each model's override. Enter cycles
through the model's supported levels and "default" (removes the override),
persisting `modelThinkingLevels` and applying the choice immediately when that
model is active. When switching models, the target model's
`modelThinkingLevels` entry takes priority, then an explicit
`defaultThinkingLevel`, then the current session level; the result is clamped
to the target model. The same precedence applies to interactive selection and
RPC model cycling.

`/login [provider]` opens a searchable provider list, or prompts directly for
the given provider, and saves the API key to `<agent-dir>/auth.json` with mode
0600. Browser OAuth account sign-in is not available in this build. `/logout`
lists stored credentials (or removes a provider passed as an argument) and
prints the same confirmation as `pi auth logout`.

The `/resume` picker opens in the current folder; `Tab` switches to all
projects and shows each session's cwd. `Ctrl+S` cycles Threaded (parent/child
order), Recent (modification time), and Relevance (fuzzy score, applied while
searching). `Ctrl+N` shows named sessions only, `Ctrl+P` toggles the session
file path, `Ctrl+R` renames the selected session, and `Ctrl+D` asks for
confirmation before deleting it; the active session cannot be deleted.
Searching matches the displayed name, first message, message count, and cwd
(and the file path when it is shown). Selecting a cross-project session reloads
settings, context resources, tools, and MCP connections for that project. If
the stored cwd no longer exists, the picker offers Continue in the current
directory (asks again next time), Fork into the current directory with a new
session ID, or Cancel.

Fullscreen mode enables Kitty keyboard reporting when supported and SGR mouse
tracking. Modified keys such as Shift+Enter/Shift+Tab and Ctrl+Shift+P report
distinctly. The mouse wheel scrolls the transcript or moves overlay
selection; clicking an overlay item selects it and activates it on release.
Alt+wheel scrolls faster. Hold Shift while dragging to use native terminal
text selection.

Create `<agent-dir>/keybindings.json` to remap application shortcuts. Each
entry maps a Pi action ID to a key string or an array of key strings; an empty
array disables that action. A custom binding replaces the action's default
keys. The supported IDs are `app.interrupt`, `app.clear`, `app.exit`,
`app.suspend`, `app.editor.external`, `app.model.select`,
`app.model.cycleForward`, `app.model.cycleBackward`, `app.models.save`,
`app.thinking.cycle`, `app.thinking.save`, `app.thinking.toggle`,
`app.tools.expand`, `app.message.followUp`,
`app.message.dequeue`, `app.message.copy`, `tui.altScreen.pageUp`,
`tui.altScreen.pageDown`, `tui.altScreen.search`, `app.session.new`,
`app.session.tree`, `app.session.fork`, and `app.session.resume`.

Key syntax is `modifier+key` with `ctrl`, `alt`, `shift`, and `super`
modifiers; named keys include `escape`, `enter`, `tab`, `space`, `backspace`,
`delete`, `insert`, `home`, `end`, `pageUp`, `pageDown`, and the arrow keys.
Super bindings require a terminal using the Kitty keyboard protocol.

**JSON mode** emits one compact JSON object per line. The first record is the
session header. Subsequent records include `agent_start`, `turn_start`,
`message_start`, `message_update`, `message_end`, `tool_execution_start`,
`tool_execution_end`, `turn_end`, `agent_end`, `agent_settled`,
`auto_retry_start`, `auto_retry_end`, `compaction_start`, and `compaction_end`.
`message_update` records carry `usage` and `assistantMessageEvent` deltas.
System messages use empty `content` plus structured `sections` and `toolsAdded`;
user messages carry content blocks; assistant messages include usage, stop
reason, raw stop reason, response metadata, `durationMs`, and `thinkingLevel`;
tool results include `durationMs`.

**RPC mode** reads one JSON command per line and returns `response` records
correlated by optional `id`, while streaming session events on stdout. Prompts
run asynchronously so `steer`, `follow_up`, `abort`, `clear_queue`, and state
queries are accepted while a run is active; steering/follow-up commands during
streaming require `streamingBehavior` on `prompt` or their dedicated commands.
Supported commands include:

- Prompting: `prompt`, `steer`, `follow_up`, `abort`, `clear_queue`
- Session: `new_session`, `switch_session`, `clone`, `fork`,
  `get_fork_messages`, `get_entries`, `get_tree`, `set_session_name`,
  `get_state`, `get_messages`, `get_session_stats`, `get_last_assistant_text`,
  `get_commands`
- Models and reasoning: `set_model`, `cycle_model`,
  `get_available_models` (credentialed models only), `set_thinking_level`
  (clamped to model-supported levels with no-op when unchanged),
  `cycle_thinking_level`, `get_available_thinking_levels`
- Queue and compaction: `set_steering_mode`, `set_follow_up_mode`,
  `compact`, `set_auto_compaction`, `set_auto_retry`, `abort_retry`
- Shell: `bash`, `abort_bash`
- Export: `export_html`

Malformed JSON produces a `parse` error response. Unknown commands return a
failed response with an error message.

## Subcommands

Package management:

```bash
pi install npm:@scope/package
pi install ./local-package --local
pi remove <source> [--local]
pi list [--local]
pi config [--local]
pi update [--extensions|--models|--all]
```

Credential management:

```bash
pi auth login openai --api-key
pi auth logout openai
pi auth check --provider openai [--json] [--credentials]
pi auth print-api-key --provider openai
pi auth print-bearer-token --provider openai [--min-expiry 30m]
```

`pi auth` and `pi auth --help` print the full command help. `auth check` prints
`ready`, `not_ready`, or `invalid` with exit status `0`, `1`, or `2`; `--json`
emits `status`, `provider`, and `reason` or `authType`, with `credentials`
included when `--credentials` is passed. `auth logout` and `auth print-api-key`
report unknown providers, unstored credentials, and missing keys with Pi-style
messages. Credentials are stored in `<agent-dir>/auth.json` with mode 0600.
`pi install|remove|list` report user and project packages from `settings.json`.
Package subcommands accept Pi's `-a`/`--approve` and `-na`/`--no-approve`
trust flags, and `update` accepts `--extension <source>`; their `--help`
output matches Pi 1.12.0.

MCP management:

```bash
pi mcp add demo -- python3 server.py
pi mcp add remote --url https://example.com/mcp --header "Authorization: Bearer x"
pi mcp list [--json]
pi mcp remove demo
pi mcp login|logout demo
```

Server definitions are stored in `<agent-dir>/mcp.json`, or `.pi/mcp.json` with
`--local`. `mcp add`/`remove` print scope and path messages; `mcp list` reports
state, tool count/names, exposure, scope, resources, and errors, or the JSON
`{ "servers": [...], "errors": [...] }` shape with `--json`. `mcp` project
entries without `command`/`url` override only `enabled`, `exposure`, and
`toolExposure` of a global server. During agent runs, enabled stdio and HTTP
servers are initialized at startup. MCP tool exposure defaults to `codemode`
(callable from codemode scripts via `tools.mcp.<server>.<tool>` or
`tools.mcp__<server>__<tool>`, not declared directly, with `codemode`
auto-enabled when needed unless `autoEnableCodemode` is false); `deferred`
tools are reached through `tool_search`; `direct` tools are declared as
`mcp__<server>__<tool>`; `hidden` tools are unreachable. `toolExposure`
overrides individual tools. Resource-capable servers expose the MCP resource
tools when resources are present.

Direct tool compatibility:

```bash
pi tool read '{"path":"README.md"}'
pi tool bash '{"command":"printf hello","timeout":5}'
pi tool write '{"path":"out.txt","content":"hello"}'
```

`tool` accepts JSON objects or legacy raw strings for applicable tools. It
returns exit code `0` on success and `1` on error or disabled tools.
