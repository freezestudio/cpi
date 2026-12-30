# Pith-C CLI reference

The root build produces `pith`. The C core supports direct built-in tool execution, configuration/tool-selection options, provider-backed agent execution for positional prompts (including a non-streaming tool-call loop), and Pi-style JSONL v3 session persistence. MCP command execution, streaming responses, and the interactive TUI remain placeholders. A positional prompt without a configured provider exits with a configuration diagnostic; the public C API and the no-argument placeholder REPL retain their legacy behavior.

## Usage

```text
pith [options] [prompt]
pith [options] tool NAME [JSON_ARGS]
```

`tool` accepts `read`, `write`, `edit`, `bash`, `grep`, `find`, and `ls`, subject to the active tool selection. Arguments are normally a JSON object, for example:

```sh
pith tool read '{"path":"README.md"}'
pith tool bash '{"command":"printf hello","timeout":5}'
pith --cwd /tmp tool ls '{}'
```

Legacy raw-string arguments remain available for applicable tools. Direct tool commands return `0` on success, `1` on an error/disabled tool, and `2` on timeout. `--print-json` emits a JSON object containing `status`, `output`, `error`, and `duration_ms`.

## Options

| Option | Meaning |
| --- | --- |
| `-h`, `--help` | Show help |
| `-v`, `-V`, `--version` | Show `pith-c version 1.0.0` |
| `-p`, `--print` | Run the supplied positional prompt once and print the provider response; without a provider, report the missing configuration |
| `-m NAME`, `--model NAME` | Set the configuration model |
| `-P NAME`, `--provider NAME` | Set the configuration provider; when supplied on the CLI, `--model` is required |
| `-a` | Approval compatibility option; currently a no-op |
| `--agent-dir DIR` | Set the configuration agent directory |
| `--cwd DIR` | Change the working directory for this invocation |
| `-t LIST`, `--tools LIST` | Select tools; see the selection rules below |
| `-e LIST`, `-xt LIST`, `--exclude-tools LIST` | Exclude tools/patterns |
| `-n NAME`, `--name NAME` | Set the session name |
| `-nt`, `--no-tools` | Disable all built-in tools |
| `-nbt`, `--no-builtin-tools` | Disable built-in tools; MCP is unaffected |
| `-j`, `--print-json` | Use JSON output for supported results |
| `-d`, `--debug` | Enable debug logging |
| `-C PATH`, `--config PATH` | Load a specified configuration file |
| `-F PATH`, `--config-file PATH` | Alias for `--config` |
| `-c`, `--continue` | Resume the newest session for the current directory; create one if none exists |
| `-r`, `--resume` | Resume a session in its recorded working directory; the interactive picker is unavailable, so this C CLI falls back to the newest session |
| `--session PATH_OR_ID` | Load a session by path or ID and use its recorded working directory; path-like arguments, including bare `.jsonl` names, resolve against the invocation cwd. Missing IDs are errors; a missing explicit path creates a new session there |
| `--session-id ID` | Open the current directory's existing session with this ID, or create it otherwise; IDs start/end with an alphanumeric character and may contain letters, numbers, `.`, `_`, and `-` |
| `--fork SOURCE` | Copy all stored non-header entries, including abandoned branches, into a new session in the target working directory |
| `--session-dir DIR` | Select the session storage directory |
| `--api-key KEY` | Set the provider API key for this invocation |
| `--no-session` | Keep the conversation only in memory and do not create a session directory |
| `--system-prompt TEXT` | Set the agent system prompt |
| `--append-system-prompt TEXT` | Append a system-prompt section |
| `--mode text` | Accept Pi's text mode; the interactive TUI is still unavailable |
| `--mode json` | Emit the C CLI's JSON result, not Pi's complete JSONL event stream |
| `--mode rpc` | Rejected because the C core does not implement RPC |
| `--no-mcp`, `--no-context-files`, `--approve`, `--no-approve`, `--offline` | Accepted for CLI compatibility; the corresponding features are not fully implemented |

The multi-character aliases `-nt`, `-nbt`, and `-xt` are normalized to their long options. `-xt` still requires a list argument. The old short `-c` cwd spelling is not retained because Pi assigns it to `--continue`; use `--cwd` for that setting.

Relative `--agent-dir` and `--session-dir` values, including values from the environment or settings file, are resolved against the invocation cwd before `--cwd` or a restored session changes the process cwd. `~`, `~/`, and `.`/`..` path segments are normalized without requiring the target to exist. The settings file supports `agent_dir`, `cwd`, and `session_dir` string fields; `session_dir` is preserved by config load/save round trips.

Session-option constraints match the Pi CLI: `--fork` cannot be combined with `--session`, `--continue`, `--resume`, or `--no-session`; `--session-id` cannot be combined with `--session`, `--continue`, or `--resume`. An explicit `--session` takes precedence over `--continue` and `--resume`, matching Pi. These checks happen before provider execution. Direct `tool` commands remain separate from positional-prompt provider execution.

## Sessions and Pi compatibility

Sessions are append-only JSONL files with a v3 session header and `id`/`parentId` entry links. The active branch is reconstructed from the stored leaf; messages are stored as typed user/assistant/toolResult entries, assistant tool calls use `toolCall` content blocks, and tool results store `toolCallId`, `toolName`, `isError`, and text blocks. Session files default to `~/.pi/agent/sessions/--<cwd-path>--/`, using Pi's path sanitization and `<timestamp>_<session-id>.jsonl` names.

The CLI supports positional prompts, `--print`, `--continue`, `--resume`, `--session`, `--session-id`, `--fork`, `--name`, `--session-dir`, and `--no-session`. New sessions are saved after agent turns; continued sessions restore the active conversation before the next request. Forking copies every stored non-header entry in file order and records `parentSession` in the fork header. The first ordinary positional argument is combined with file/stdin content as the initial prompt; each later ordinary argument is run as a separate prompt, with only the final response printed in text print mode.

Working-directory behavior follows Pi's session rules: `--continue` selects the newest matching session by file mtime, filtering custom session directories by the target cwd's header entry; `--resume`, `--session`, and an existing `--session-id` use the session's recorded `cwd`. Exact session IDs take priority over prefix matches. `--session` and `--fork` search local sessions first and then, for default storage, immediate project directories under the agent directory's `sessions` directory. A missing ID is an error; a nonexistent explicit path is opened as a new session at that path, and a nonempty malformed explicit file is rejected without modification. A fork uses the target invocation's working directory and records that directory in its header. `@file` and redirected stdin are processed after this selection, so relative paths resolve in the selected working directory. Redirected stdin is trimmed; trimmed stdin, text `@file` content, and the first ordinary prompt are concatenated without an inserted newline or other delimiter. `--no-session` does not create the selected session directory. The interactive resume picker and cross-project fork confirmation are not implemented.

This is not yet a complete Pi implementation: there is no interactive TUI/session picker, streaming event loop, compaction/context-edit projection, full MCP transport, or Pi RPC/event protocol. The remaining differences are listed in [Pi alignment](pi-alignment.md).

## Provider-backed agent execution

A positional prompt is always a model request in this CLI. It is sent to the configured provider when `provider` and `model` are set (via `--provider`/`--model` or a settings file). With `--print`, the provider response is printed once and the process exits. Without a configured provider, the command exits with `No provider configured; use --provider NAME` instead of printing a local placeholder or echoing the prompt. Direct `tool` commands do not use this provider path.

```sh
export OPENAI_API_KEY=...
pith --provider openai --model gpt-4o "hello"
pith --provider anthropic --model claude-sonnet-4-5 "hello"
# OpenAI-compatible endpoint or local mock:
PITH_BASE_URL=http://127.0.0.1:8080/v1 pith --provider myapi --model mymodel "hello"
pith --provider openai --model test-model --print-json "hello"
```

API keys are read from `OPENAI_API_KEY`, `ANTHROPIC_API_KEY`, or `PITH_API_KEY`. `PITH_BASE_URL` overrides the default endpoint. The agent sends the default system prompt, conversation turns, and enabled built-in tool definitions, executes returned tool calls (persisting `toolCall`/`toolResult` session messages), and repeats until a final text response. Responses are non-streaming. Without an API key the command fails with a diagnostic instead of silently using the placeholder response.

## Tool selection

The built-in defaults are `read`, `write`, `edit`, and `bash`. Selection is applied in this order: settings-file `defaultTools`, CLI `--tools`, CLI exclusions, configuration permission masks, and finally `--no-tools`/`--no-builtin-tools`.

- A plain CLI list such as `--tools read,grep` replaces the selection.
- `*` wildcards are supported in plain CLI names and exclusion patterns.
- A signed-only CLI list such as `--tools +grep,-bash` modifies the inherited selection. Signed entries require exact built-in names.
- Plain and signed entries cannot be mixed in one CLI `--tools` list.
- An empty `--tools` value clears the selection. Unknown signed names are ignored.
- Exclusion lists use names/patterns, not signed operations.

The configuration permission fields (`tool_execution`, `read_only_mode`, `allow_write`, `allow_edit`, `allow_bash`, `allow_grep`, `allow_find`, and `allow_ls`) can only restrict tools; CLI selections cannot bypass them.

### `defaultTools` in the settings file

`defaultTools` uses upstream-style exact names rather than CLI wildcard matching:

```json
{
  "defaultTools": ["read", "+grep"]
}
```

Plain entries replace the defaults; signed-only entries modify the inherited selection. An empty array or a non-array value produces an empty selection. Non-string array entries and unknown signed names are ignored. Settings files may mix plain and signed entries.

## Dependencies and limitations

`grep` requires `rg` on `PATH`; `find` requires `fd` on `PATH`. They are runtime dependencies, not portable guarantees. Bash uses `/bin/bash`, then `bash` on `PATH`, then `sh` on POSIX systems. Provider HTTP POSTs use the `curl` command line tool on POSIX systems (arguments are passed via `exec`, not a shell); the Windows transport currently reports an error. libcurl/OpenSSL headers are not required for provider requests.
