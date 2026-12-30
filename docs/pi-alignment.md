# Pi alignment

The reference used for this comparison is Pi **1.12.0** (the local installation under
`@earendil-works/pi-coding-agent`) and its `docs/cli.md`, `docs/session-format.md`,
and session-manager source. The C project intentionally retains its public C API
and direct `tool` command. The first CLI alignment phase covers positional-prompt
provider execution, `mode` parsing, session-option validation, and working-directory
selection. Full streaming tool calls, complete JSON/RPC protocols, context projection,
MCP/plugins, and the TUI remain outside this phase.

## Implemented alignment

| Area | Pi behavior | C implementation |
| --- | --- | --- |
| Prompt arguments | The first positional message is combined with `@file` and trimmed redirected stdin; later positional messages are separate print-mode prompts | Implemented with raw text `@file` content and join-only initial text; later messages run sequentially and only the final response is printed. Image inputs and Pi's `<file name="...">` wrapping are not implemented |
| One-shot output | `--print` runs non-interactive agent mode | Implemented; a positional prompt without a provider exits with a configuration error. The public C API retains its legacy placeholder for compatibility |
| Output modes | `--mode text`, `--mode json`, and `--mode rpc` are parsed by Pi | `text` and `json` are accepted with the C CLI's simplified output; `rpc` reports that it is unavailable |
| Directory resolution | Relative agent/session directories are anchored to the invocation cwd; `~`, `~/`, and dot segments are normalized | Resolved before `--cwd` or a restored session changes cwd |
| Session continuation | `--continue` resumes the newest session for the current directory | Implemented; selects by descending file mtime, filters custom directories by header cwd, creates a session if none exists, and keeps the target directory |
| Session selection | `--resume`, `--session`, `--session-id`, `--name` | `--resume` falls back to newest-session continuation because the picker is unavailable; restored sessions use their recorded `cwd`. ID lookup searches local sessions first, then default-storage project directories globally; missing IDs and malformed explicit files are errors, while a missing explicit path creates a session at that path |
| Forking | `--fork` copies all stored non-header entries into the target directory | Implemented in stored order, including abandoned branches, with `parentSession` metadata and target-`cwd` handling |
| Storage | Append-only JSONL v3 entries linked by `id`/`parentId` | Implemented with active-branch reconstruction, escaped JSON strings, session headers, and `session_info` entries |
| Agent context | Typed user/assistant messages and system prompts | Implemented for persisted sessions and restored turns |
| Tool invocation | Direct built-in tools with selection and permission restrictions | Existing behavior preserved; CLI selection cannot bypass disabled config permissions |

The default session directory follows Pi's `--<cwd-path>--` naming convention and
session files use `<timestamp>_<session-id>.jsonl`. The implementation uses ordered
JSON objects rather than parsing JSON with substring searches.

## Remaining differences

- No interactive Pi TUI, session picker, or tree navigation.
- No streaming provider responses or automatic tool-call loop.
- No compaction, context edits, branch summaries, or complete Pi context projection.
- MCP/plugin behavior is only partial; `--mode json` is accepted but is not Pi's
  complete RPC/event protocol, and `--mode rpc` is unavailable.
- Some Pi compatibility flags (approval, offline, `--no-mcp`, and context-file
  controls) are accepted as no-ops.
- Text `@file` content is substituted raw instead of being wrapped in Pi's
  `<file name="...">...</file>` form. Image `@file` inputs and complete context
  projection are not implemented; later ordinary positional messages are supported
  as separate prompts.
- The interactive cross-project session fork/missing-cwd prompts are not implemented.

These limitations are explicit rather than silently presenting the C core as a
complete Pi replacement.
