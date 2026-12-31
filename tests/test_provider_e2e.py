#!/usr/bin/env python3
import json
import os
import subprocess
import sys
import tempfile
import threading
import time
import select
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

binary = os.path.abspath(sys.argv[1])
requests_seen = []
failures = 0


def check(name, condition, detail=""):
    global failures
    if not condition:
        failures += 1
        print(f"FAIL: {name}: {detail}", file=sys.stderr)


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(length)
        try:
            payload = json.loads(body)
        except Exception:
            payload = {}
        requests_seen.append((self.path, payload, dict(self.headers)))
        messages = payload.get("messages", [])
        last = messages[-1] if messages else {}
        text = last.get("content", "")
        if isinstance(text, list):
            text = " ".join(b.get("text", "") for b in text if isinstance(b, dict))
        if text == "slow":
            time.sleep(0.6)

        if self.path.endswith("/messages"):
            tool_result = None
            last_user = ""
            for message in messages:
                content = message.get("content", "")
                if isinstance(content, str):
                    if message.get("role") == "user":
                        last_user = content
                    continue
                for block in content if isinstance(content, list) else []:
                    if block.get("type") == "tool_result":
                        raw = block.get("content", "")
                        if isinstance(raw, list):
                            tool_result = " ".join(x.get("text", "") for x in raw if isinstance(x, dict))
                        else:
                            tool_result = raw
                    elif block.get("type") == "text" and message.get("role") == "user":
                        last_user = block.get("text", "")
            if tool_result is not None:
                response = {"id": "a2", "type": "message", "role": "assistant", "model": payload.get("model", "x"),
                            "content": [{"type": "text", "text": "anthropic tool: " + str(tool_result)}],
                            "stop_reason": "end_turn", "usage": {"input_tokens": 6, "output_tokens": 7}}
            elif isinstance(last_user, str) and last_user.startswith("tool:") and payload.get("tools"):
                tool_name = last_user.split(":", 1)[1] or "bash"
                args = {"command": "printf anth-tool"} if tool_name == "bash" else {}
                response = {"id": "a1", "type": "message", "role": "assistant", "model": payload.get("model", "x"),
                            "content": [{"type": "text", "text": "calling"},
                                        {"type": "tool_use", "id": "toolu_1", "name": tool_name, "input": args}],
                            "stop_reason": "tool_use", "usage": {"input_tokens": 3, "output_tokens": 2}}
            else:
                response = {"id": "a0", "type": "message", "role": "assistant", "model": payload.get("model", "x"),
                            "content": [{"type": "text", "text": "anthropic mock: " + str(last_user)}],
                            "stop_reason": "end_turn", "usage": {"input_tokens": 2, "output_tokens": 1}}
        else:
            if last.get("role") == "tool":
                response = {"id": "c2", "model": "m",
                            "choices": [{"message": {"role": "assistant", "content": "tool result: " + str(last.get("content", ""))},
                                         "finish_reason": "stop"}],
                            "usage": {"prompt_tokens": 5, "completion_tokens": 6}}
            elif isinstance(text, str) and text.startswith("tool:") and payload.get("tools"):
                tool_name = text.split(":", 1)[1] or "bash"
                args = {"command": "printf tool-ok"} if tool_name == "bash" else {}
                if tool_name == "codemode":
                    args = {"code": "const a = await tools.bash({command:'printf code-ok'}); return a.output;"}
                elif tool_name == "mcp-codemode":
                    tool_name = "codemode"
                    args = {"code": "const r = await tools.mcp.demo.echo({text:'hello'}); return r;"}
                elif tool_name == "write":
                    args = {"path": "written.txt", "content": "written"}
                response = {"id": "c1", "model": "m",
                            "choices": [{"message": {"role": "assistant", "content": None, "tool_calls": [
                                {"id": "call_1", "type": "function", "function": {"name": tool_name, "arguments": json.dumps(args)}}]},
                                "finish_reason": "tool_calls"}],
                            "usage": {"prompt_tokens": 4, "completion_tokens": 2}}
            elif "Summarize the following conversation" in str(text):
                response = {"id": "c3", "model": "m",
                            "choices": [{"message": {"role": "assistant", "content": "SUMMARY"}, "finish_reason": "stop"}],
                            "usage": {"prompt_tokens": 2, "completion_tokens": 2}}
            else:
                response = {"id": "c0", "model": "m",
                            "choices": [{"message": {"role": "assistant", "content": "openai mock: " + str(text)},
                                         "finish_reason": "stop"}],
                            "usage": {"prompt_tokens": 3, "completion_tokens": 4}}
        data = json.dumps(response).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)


def run(args, env=None, input_text=None, cwd=None):
    merged = os.environ.copy()
    merged.update(env or {})
    return subprocess.run([binary] + args, env=merged, input=input_text, text=True,
                          capture_output=True, cwd=cwd, timeout=30)


server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
port = server.server_address[1]
thread = threading.Thread(target=server.serve_forever, daemon=True)
thread.start()
with tempfile.TemporaryDirectory(prefix="pi-e2e-") as temp:
    root = Path(temp)
    agent = root / "agent"
    agent.mkdir()
    env = {"PI_CODING_AGENT_DIR": str(agent), "PITH_BASE_URL": f"http://127.0.0.1:{port}/v1"}
    base = ["--provider", "myapi", "--model", "mymodel", "--no-session"]

    result = run(base + ["hello"], env)
    check("print openai", result.returncode == 0 and "openai mock: hello" in result.stdout, result.stdout + result.stderr)

    result = run(base + ["tool:bash"], env)
    check("openai tool loop", result.returncode == 0 and "tool result: tool-ok" in result.stdout, result.stdout + result.stderr)

    result = run(base + ["tool:write"], env, cwd=root)
    check("openai write tool", result.returncode == 0 and (root / "written.txt").exists(), result.stdout + result.stderr)

    result = run(["--tools", "+codemode"] + base + ["tool:codemode"], env)
    check("openai codemode", result.returncode == 0 and "code-ok" in result.stdout, result.stdout + result.stderr)

    (root / "input.txt").write_text("FILE\n")
    result = run(base + ["@input.txt", "MSG"], env, input_text="STDIN\n", cwd=root)
    check("stdin and @file", result.returncode == 0 and "STDIN<file name=" in result.stdout and "MSG" in result.stdout, result.stdout + result.stderr)

    result = run(base + ["one", "two"], env)
    check("multiple prompts", result.returncode == 0 and "openai mock: two" in result.stdout and "one" not in result.stdout, result.stdout + result.stderr)

    result = run(["--mode", "json"] + base + ["tool:bash"], env)
    events = []
    for line in result.stdout.splitlines():
        try:
            events.append(json.loads(line))
        except Exception:
            pass
    types = [e.get("type") for e in events]
    check("json events", result.returncode == 0 and events and events[0].get("type") == "session" and "agent_start" in types and "turn_start" in types and "message_update" in types and "tool_execution_start" in types and "agent_settled" in types, str(types))
    check("json event ordering", types.index("agent_start") < types.index("turn_start") < types.index("message_start"), str(types))
    system_starts = [e for e in events if e.get("type") == "message_start" and e.get("message", {}).get("role") == "system"]
    check("json system message", len(system_starts) == 1 and "sections" in system_starts[0]["message"], str(system_starts[:1]))
    user_starts = [e for e in events if e.get("type") == "message_start" and e.get("message", {}).get("role") == "user"]
    check("json user content blocks", user_starts and isinstance(user_starts[0]["message"].get("content"), list), str(user_starts[:1]))
    assistant_ends = [e for e in events if e.get("type") == "message_end" and e.get("message", {}).get("role") == "assistant"]
    check("json assistant metadata", assistant_ends and "durationMs" in assistant_ends[-1]["message"] and assistant_ends[-1]["message"].get("thinkingLevel") in ("off", "medium"), str(assistant_ends[-1:]))
    sections = system_starts[0]["message"].get("sections", {}) if system_starts else {}
    check("json system sections aligned", "Pi documentation" in sections.get("docs", "") and
          "- read: Read file contents" in sections.get("tools", "") and
          "- bash: Execute bash commands (ls, grep, find, etc.)" in sections.get("tools", ""),
          str(list(sections)))
    tools_added = system_starts[0]["message"].get("toolsAdded", []) if system_starts else []
    read_tool = next((t for t in tools_added if t.get("name") == "read"), {})
    check("json tool metadata aligned", [t.get("name") for t in tools_added] == ["read", "bash", "edit", "write"] and
          read_tool.get("constrainedSampling", {}).get("strict") == "prefer" and
          "Read the contents of a file." in read_tool.get("description", ""), str(tools_added[:1]))
    check("json bash tool updates", any(e.get("type") == "tool_execution_update" and e.get("toolName") == "bash" for e in events), str(types))
    tool_ends = [e for e in events if e.get("type") == "tool_execution_end" and e.get("toolName") == "bash"]
    check("json tool structured content", tool_ends and "structuredContent" in tool_ends[-1].get("result", {}), str(tool_ends[-1:]))

    # Anthropic model with base URL override via models.json
    models = {"providers": {"myanth": {"baseUrl": f"http://127.0.0.1:{port}", "api": "anthropic-messages", "apiKey": "k",
                                        "models": [{"id": "claude-mock", "name": "Claude Mock"}]}}}
    (agent / "models.json").write_text(json.dumps(models))
    result = run(["--provider", "myanth", "--model", "claude-mock", "--no-session", "hello"], env)
    check("anthropic print", result.returncode == 0 and "anthropic mock: hello" in result.stdout, result.stdout + result.stderr)
    result = run(["--provider", "myanth", "--model", "claude-mock", "--no-session", "tool:bash"], env)
    check("anthropic tool loop", result.returncode == 0 and "anthropic tool: anth-tool" in result.stdout, result.stdout + result.stderr)

    # Sessions: continue, session id, fork, export
    sess_env = {"PI_CODING_AGENT_DIR": str(agent), "PITH_BASE_URL": env["PITH_BASE_URL"]}
    result = run(["--provider", "myapi", "--model", "mymodel", "first"], sess_env, cwd=root)
    check("session create", result.returncode == 0, result.stderr)
    result = run(["--continue", "--provider", "myapi", "--model", "mymodel", "second"], sess_env, cwd=root)
    check("session continue", result.returncode == 0, result.stderr)
    files = list(agent.rglob("*.jsonl"))
    check("session file exists", len(files) == 1, str(files))
    if files:
        lines = [json.loads(line) for line in files[0].read_text().splitlines() if line.strip()]
        check("session v3 entries", lines[0].get("type") == "session" and lines[0].get("version") == 3 and sum(1 for e in lines if e.get("type") == "message") >= 5, str(len(lines)))
        check("session model and thinking entries", any(e.get("type") == "model_change" for e in lines) and any(e.get("type") == "thinking_level_change" for e in lines), str([e.get("type") for e in lines[:5]]))
        result = run(["--export", str(files[0]), str(root / "session.html")], sess_env)
        check("export html", result.returncode == 0 and (root / "session.html").exists() and "openai mock" in (root / "session.html").read_text(), result.stderr)
    result = run(["--session-id", "myid", "--provider", "myapi", "--model", "mymodel", "third"], sess_env, cwd=root)
    result = run(["--session", "myid", "--provider", "myapi", "--model", "mymodel", "fourth"], sess_env, cwd=root)
    check("session id lookup", result.returncode == 0 and "openai mock: fourth" in result.stdout, result.stdout + result.stderr)
    result = run(["--fork", "myid", "--provider", "myapi", "--model", "mymodel", "forked"], sess_env, cwd=root)
    check("fork session", result.returncode == 0 and len(list(agent.rglob("*.jsonl"))) >= 2, result.stderr)

    # RPC mode
    commands = "\n".join([
        json.dumps({"id": "1", "type": "get_state"}),
        json.dumps({"id": "2", "type": "get_available_models"}),
        json.dumps({"id": "3", "type": "set_session_name", "name": "rpc"}),
        json.dumps({"id": "4", "type": "get_entries"}),
        json.dumps({"id": "5", "type": "bash", "command": "printf rpc-bash"}),
        json.dumps({"id": "6", "type": "get_session_stats"}),
        json.dumps({"id": "7", "type": "get_commands"}),
        json.dumps({"id": "8", "type": "get_state"}),
        "not json",
    ]) + "\n"
    result = run(["--mode", "rpc", "--no-session", "--provider", "myapi", "--model", "mymodel"], env, input_text=commands)
    records = []
    for line in result.stdout.splitlines():
        try:
            records.append(json.loads(line))
        except Exception:
            pass
    responses = {r.get("id"): r for r in records if r.get("type") == "response"}
    check("rpc state", responses.get("1", {}).get("success") is True and responses["1"]["data"]["sessionId"], str(responses.get("1")))
    available_models = responses.get("2", {}).get("data", {}).get("models", [])
    check("rpc models", responses.get("2", {}).get("success") is True and len(available_models) >= 1 and any(m.get("id") == "claude-mock" for m in available_models), str(responses.get("2")))
    check("rpc name", responses.get("3", {}).get("success") is True, str(responses.get("3")))
    check("rpc entries", responses.get("4", {}).get("success") is True and "entries" in responses["4"]["data"], str(responses.get("4")))
    check("rpc bash", responses.get("5", {}).get("success") is True and responses["5"]["data"]["output"] == "rpc-bash", str(responses.get("5")))
    check("rpc stats", responses.get("6", {}).get("success") is True and "contextUsage" in responses["6"]["data"], str(responses.get("6")))
    expected_tokens = (len("printf rpc-bash") + len("rpc-bash") + 3) // 4
    stats = responses.get("6", {}).get("data", {})
    check("rpc stats tokens", stats.get("totalMessages") == 1 and stats.get("contextUsage", {}).get("tokens") == expected_tokens, str(stats))
    check("rpc commands", responses.get("7", {}).get("success") is True, str(responses.get("7")))
    check("rpc state message count", responses.get("8", {}).get("data", {}).get("messageCount") == 1, str(responses.get("8")))
    rpc_commands = responses.get("7", {}).get("data", {}).get("commands", [])
    mcp_cmd = next((c for c in rpc_commands if c.get("name") == "mcp"), {})
    check("rpc command metadata", mcp_cmd.get("source") == "extension" and
          mcp_cmd.get("sourceInfo", {}).get("path") == "builtin:mcp" and
          mcp_cmd.get("sourceInfo", {}).get("source") == "builtin", str(rpc_commands[:2]))
    check("rpc parse error", any(r.get("command") == "parse" and r.get("success") is False for r in records), str(records[-1] if records else ""))

    result = run(["--mode", "rpc", "--no-session", "--provider", "myapi", "--model", "mymodel"], env,
                 input_text=json.dumps({"id": "p", "type": "prompt", "message": "hello"}) + "\n")
    rpc_types = []
    for line in result.stdout.splitlines():
        try:
            rpc_types.append(json.loads(line).get("type"))
        except Exception:
            pass
    check("rpc prompt events", "response" in rpc_types and "agent_start" in rpc_types and "message_end" in rpc_types and "agent_settled" in rpc_types, str(rpc_types))

    result = run(["--mode", "rpc", "--no-session", "--provider", "myapi", "--model", "mymodel"], env,
                 input_text=json.dumps({"id": "c", "type": "compact"}) + "\n")
    comp = None
    for line in result.stdout.splitlines():
        try:
            obj = json.loads(line)
            if obj.get("type") == "response" and obj.get("command") == "compact":
                comp = obj
        except Exception:
            pass
    check("rpc compact", comp is not None and comp.get("success") is True and "summary" in comp.get("data", {}), str(comp))

    # Async RPC: steer while a prompt is streaming
    proc = subprocess.Popen(
        [binary, "--mode", "rpc", "--no-session", "--provider", "myapi", "--model", "mymodel"],
        env={**os.environ, **env}, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
    )
    assert proc.stdin is not None and proc.stdout is not None
    proc.stdin.write(json.dumps({"id": "p", "type": "prompt", "message": "slow"}).encode() + b"\n")
    proc.stdin.flush()
    time.sleep(0.15)
    proc.stdin.write(json.dumps({"id": "s", "type": "get_state"}).encode() + b"\n")
    proc.stdin.write(json.dumps({"id": "t", "type": "steer", "message": "steer-async"}).encode() + b"\n")
    proc.stdin.flush()
    pending = [b""]
    async_records = []
    async_lock = threading.Lock()
    reader_done = threading.Event()

    def read_rpc_async():
        # A reader thread works on POSIX pipes and Windows anonymous pipes
        # alike (select.select() is not supported for pipes on Windows).
        try:
            while True:
                chunk = os.read(proc.stdout.fileno(), 65536)
                if not chunk:
                    break
                with async_lock:
                    pending[0] += chunk
                    while b"\n" in pending[0]:
                        raw_line, pending[0] = pending[0].split(b"\n", 1)
                        if not raw_line.strip():
                            continue
                        try:
                            record = json.loads(raw_line)
                        except Exception:
                            continue
                        async_records.append(record)
        except OSError:
            pass
        finally:
            reader_done.set()

    reader = threading.Thread(target=read_rpc_async, daemon=True)
    reader.start()
    deadline = time.time() + 10
    settled = False
    while time.time() < deadline and not settled:
        with async_lock:
            settled = any(r.get("type") == "agent_settled" for r in async_records)
        if not settled:
            if reader_done.is_set():
                break
            time.sleep(0.02)
    reader.join(timeout=2)
    async_responses = {r.get("id"): r for r in async_records if r.get("type") == "response"}
    check("rpc async state streaming", async_responses.get("s", {}).get("success") is True and
          async_responses.get("s", {}).get("data", {}).get("isStreaming") is True,
          str(async_responses.get("s")))
    check("rpc async steer", async_responses.get("t", {}).get("success") is True and
          async_responses.get("t", {}).get("data", {}).get("disposition") == "queued",
          str(async_responses.get("t")))
    check("rpc async queue update", any(r.get("type") == "queue_update" and "steer-async" in r.get("steering", []) for r in async_records),
          str([r for r in async_records if r.get("type") == "queue_update"][:2]))
    check("rpc async settled", settled, str([r.get("type") for r in async_records][-10:]))
    def user_text(message):
        content = message.get("content")
        if isinstance(content, str):
            return content
        if isinstance(content, list):
            return " ".join(b.get("text", "") for b in content if isinstance(b, dict))
        return ""
    steer_delivered = any(r.get("type") == "message_end" and r.get("message", {}).get("role") == "user" and
                          user_text(r.get("message", {})) == "steer-async" for r in async_records)
    check("rpc async steer delivered", steer_delivered, str([r.get("type") for r in async_records][-10:]))
    if proc.stdin:
        proc.stdin.close()
    proc.wait(timeout=5)
    if proc.stderr:
        proc.stderr.close()
    if proc.stdout:
        proc.stdout.close()

    # MCP tool exposure: default codemode exposure is reachable from codemode scripts.
    mcp_config = {"mcpServers": {"demo": {"command": sys.executable, "args": [str(Path(__file__).with_name("mcp_mock_server.py"))]}}}
    (agent / "mcp.json").write_text(json.dumps(mcp_config))
    result = run(["--mode", "json", "--no-session", "--provider", "myapi", "--model", "mymodel", "tool:mcp-codemode"], sess_env)
    mcp_events = []
    for line in result.stdout.splitlines():
        try:
            mcp_events.append(json.loads(line))
        except Exception:
            pass
    tool_ends = [e for e in mcp_events if e.get("type") == "tool_execution_end" and e.get("toolName") == "codemode"]
    tool_text = ""
    if tool_ends:
        content = tool_ends[-1].get("result", {}).get("content", [])
        tool_text = " ".join(b.get("text", "") for b in content if isinstance(b, dict))
    check("mcp codemode exposure", result.returncode == 0 and "ECHO:hello" in tool_text, tool_text + result.stderr)
    system_msgs = [e for e in mcp_events if e.get("type") == "message_start" and e.get("message", {}).get("role") == "system"]
    tools_section = system_msgs[0]["message"].get("sections", {}).get("tools", "") if system_msgs else ""
    check("mcp auto enables codemode", "- codemode:" in tools_section and "mcp__demo__echo" not in tools_section, tools_section)

server.shutdown()
if failures:
    sys.exit(1)
print("provider e2e tests passed")
