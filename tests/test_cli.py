#!/usr/bin/env python3
import os
import json
import subprocess
import sys
import tempfile
from pathlib import Path

binary = sys.argv[1]
failures = 0

def run(args, env=None, input_text=None, cwd=None):
    merged = os.environ.copy()
    merged.update(env or {})
    return subprocess.run([binary] + args, env=merged, input=input_text, text=True,
                          capture_output=True, cwd=cwd, timeout=30)

def check(name, condition, detail=""):
    global failures
    if not condition:
        failures += 1
        print(f"FAIL: {name}: {detail}", file=sys.stderr)

with tempfile.TemporaryDirectory(prefix="pi-cli-") as temp:
    root = Path(temp)
    agent = root / "agent"
    agent.mkdir()
    env = {"PI_CODING_AGENT_DIR": str(agent)}
    input_file = root / "input.txt"
    input_file.write_text("alpha\n")
    config = root / "config.json"
    config.write_text('{"defaultTools":"read"}\n')

    result = run(["tool", "read", str(input_file)], env)
    check("direct read", result.returncode == 0 and "alpha" in result.stdout, result.stderr)

    result = run(["--tools=", "tool", "read", str(input_file)], env)
    check("empty tools", result.returncode == 1 and "Tool is disabled: read" in result.stderr, result.stderr)

    result = run(["--tools", "+unknown", "tool", "read", str(input_file)], env)
    check("signed unknown", result.returncode == 0 and "alpha" in result.stdout, result.stderr)

    result = run(["--tools", "read,+grep", "tool", "read", str(input_file)], env)
    check("mixed list", result.returncode == 1 and "Invalid tool selection list" in result.stderr, result.stderr)

    result = run(["-nt", "tool", "read", str(input_file)], env)
    check("no tools", result.returncode == 1 and "Tool is disabled: read" in result.stderr, result.stderr)

    result = run(["-nbt", "tool", "read", str(input_file)], env)
    check("no builtin tools", result.returncode == 1 and "Tool is disabled: read" in result.stderr, result.stderr)

    result = run(["-xt", "read", "tool", "read", str(input_file)], env)
    check("exclude tools", result.returncode == 1 and "Tool is disabled: read" in result.stderr, result.stderr)

    result = run(["--mode", "text", "tool", "read", str(input_file)], env)
    check("text mode", result.returncode == 0 and "alpha" in result.stdout, result.stderr)

    result = run(["--mode", "yaml", "tool", "read", str(input_file)], env)
    check("invalid mode", result.returncode == 1 and "Invalid mode" in result.stderr, result.stderr)

    result = run(["--fork", "source", "--continue", "tool", "read", str(input_file)], env)
    check("fork conflict", result.returncode == 1 and "--fork cannot be combined with --continue" in result.stderr, result.stderr)

    result = run(["--session-id", "valid_id", "--session", "source", "tool", "read", str(input_file)], env)
    check("session id conflict", result.returncode == 1 and "--session-id cannot be combined with --session" in result.stderr, result.stderr)

    result = run(["--session-id", "bad/id", "tool", "read", str(input_file)], env)
    check("invalid session id", result.returncode == 1 and "Session id must be non-empty" in result.stderr, result.stderr)

    result = run(["-C", str(config), "tool", "read", str(input_file)], env)
    check("non-array defaultTools", result.returncode == 1 and "Tool is disabled: read" in result.stderr, result.stderr)

    config.write_text('{"defaultTools":[1,"read"]}\n')
    result = run(["-C", str(config), "tool", "read", str(input_file)], env)
    check("mixed defaultTools", result.returncode == 0 and "alpha" in result.stdout, result.stderr)

    config.write_text('{"defaultTools":["r*"]}\n')
    result = run(["-C", str(config), "tool", "read", str(input_file)], env)
    check("exact defaultTools name", result.returncode == 1 and "Tool is disabled: read" in result.stderr, result.stderr)

    config.write_text('{"defaultTools":["+r*"]}\n')
    result = run(["-C", str(config), "tool", "read", str(input_file)], env)
    check("signed wildcard defaultTools", result.returncode == 0 and "alpha" in result.stdout, result.stderr)

    config.write_text('{"defaultTools":[]}\n')
    result = run(["-C", str(config), "tool", "read", str(input_file)], env)
    check("empty defaultTools", result.returncode == 1 and "Tool is disabled: read" in result.stderr, result.stderr)

    result = run(["--version"], env)
    check("version", result.returncode == 0 and "1.12.0" in result.stdout, result.stderr)
    result = run(["--help"], env)
    check("help", result.returncode == 0 and "--mode" in result.stdout, result.stderr)
    check("help auth example and env vars", "print-bearer-token" in result.stdout and "QWEN_TOKEN_PLAN_TEAM_API_KEY" in result.stdout and "XIAOMI_API_KEY" in result.stdout, result.stdout)
    result = run(["--list-models", "claude"], env)
    check("list models empty", result.returncode == 0 and "No models available." in result.stdout, result.stdout + result.stderr)
    result = run(["--list-models", "claude"], {**env, "ANTHROPIC_API_KEY": "sk-test"})
    check("list models", result.returncode == 0 and "provider" in result.stdout and "claude-sonnet-4-6" in result.stdout and "anthropic" in result.stdout, result.stdout + result.stderr)
    result = run(["--list-models", "sonnet"], {**env, "OPENAI_API_KEY": "sk-test"})
    check("list models no match", result.returncode == 0 and 'No models matching "sonnet"' in result.stdout, result.stdout + result.stderr)

    scoped_agent = root / "scoped-agent"
    scoped_agent.mkdir()
    (scoped_agent / "settings.json").write_text(json.dumps({
        "enabledModels": ["openai/gpt-4o", "openai/gpt-4o-mini"],
    }))
    scoped_env = {**env, "PI_CODING_AGENT_DIR": str(scoped_agent),
                  "OPENAI_API_KEY": "sk-test", "PI_OFFLINE": "1"}
    commands = [
        {"id": "state1", "type": "get_state"},
        {"id": "cycle1", "type": "cycle_model"},
        {"id": "state2", "type": "get_state"},
        {"id": "cycle2", "type": "cycle_model"},
        {"id": "state3", "type": "get_state"},
    ]
    result = run(["--mode", "rpc", "--no-session", "--offline"], scoped_env,
                 input_text="\n".join(json.dumps(command) for command in commands) + "\n")
    scoped_records = [json.loads(line) for line in result.stdout.splitlines() if line.strip()]
    scoped_state = {
        record.get("id"): record.get("data", {}).get("model", {}).get("id")
        for record in scoped_records if record.get("type") == "response"
    }
    check("enabledModels loads exact scope",
          [scoped_state.get("state1"), scoped_state.get("state2"), scoped_state.get("state3")] ==
          ["gpt-4o", "gpt-4o-mini", "gpt-4o"], str(scoped_state))

    thinking_agent = root / "thinking-agent"
    thinking_agent.mkdir()
    (thinking_agent / "settings.json").write_text(json.dumps({
        "defaultThinkingLevel": "low",
        "modelThinkingLevels": {"openai/gpt-6.1-sol": "high"},
    }))
    thinking_env = {**env, "PI_CODING_AGENT_DIR": str(thinking_agent),
                    "OPENAI_API_KEY": "sk-test", "PI_OFFLINE": "1"}
    thinking_commands = [
        {"id": "state1", "type": "get_state"},
        {"id": "model1", "type": "set_model", "provider": "openai", "modelId": "gpt-6.1-sol"},
        {"id": "state2", "type": "get_state"},
        {"id": "model2", "type": "set_model", "provider": "openai", "modelId": "gpt-6.2-sol"},
        {"id": "state3", "type": "get_state"},
    ]
    result = run(["--mode", "rpc", "--no-session", "--offline"], thinking_env,
                 input_text="\n".join(json.dumps(command) for command in thinking_commands) + "\n")
    thinking_records = [json.loads(line) for line in result.stdout.splitlines() if line.strip()]
    thinking_states = {
        record.get("id"): record.get("data", {})
        for record in thinking_records if record.get("type") == "response"
    }
    check("rpc thinking default fallback",
          thinking_states.get("state1", {}).get("thinkingLevel") == "low",
          str(thinking_states.get("state1")))
    check("rpc thinking per-model switch",
          thinking_states.get("state2", {}).get("thinkingLevel") == "high",
          str(thinking_states.get("state2")))
    check("rpc thinking switch default",
          thinking_states.get("state3", {}).get("thinkingLevel") == "low",
          str(thinking_states.get("state3")))

    glob_agent = root / "glob-agent"
    glob_agent.mkdir()
    (glob_agent / "settings.json").write_text(json.dumps({
        "enabledModels": ["openai/gpt-{4o,4o-mini}", "openai/gpt-@(4o)-mini"],
    }))
    glob_env = {**env, "PI_CODING_AGENT_DIR": str(glob_agent),
                "OPENAI_API_KEY": "sk-test", "PI_OFFLINE": "1"}
    result = run(["--mode", "rpc", "--no-session", "--offline"], glob_env,
                 input_text="\n".join(json.dumps(command) for command in commands) + "\n")
    glob_records = [json.loads(line) for line in result.stdout.splitlines() if line.strip()]
    glob_state = {
        record.get("id"): record.get("data", {}).get("model", {}).get("id")
        for record in glob_records if record.get("type") == "response"
    }
    check("enabledModels supports glob braces, classes, and extglob",
          [glob_state.get("state1"), glob_state.get("state2"), glob_state.get("state3")] ==
          ["gpt-4o", "gpt-4o-mini", "gpt-4o"], str(glob_state))

    ordered_agent = root / "ordered-agent"
    ordered_agent.mkdir()
    (ordered_agent / "settings.json").write_text(json.dumps({
        "enabledModels": ["openai/gpt-4o-mini", "openai/gpt-4o"],
    }))
    ordered_env = {**env, "PI_CODING_AGENT_DIR": str(ordered_agent),
                   "OPENAI_API_KEY": "sk-test", "PI_OFFLINE": "1"}
    result = run(["--mode", "rpc", "--no-session", "--offline"], ordered_env,
                 input_text="\n".join(json.dumps(command) for command in commands) + "\n")
    ordered_records = [json.loads(line) for line in result.stdout.splitlines() if line.strip()]
    ordered_state = {
        record.get("id"): record.get("data", {}).get("model", {}).get("id")
        for record in ordered_records if record.get("type") == "response"
    }
    check("enabledModels preserves configured order",
          [ordered_state.get("state1"), ordered_state.get("state2"), ordered_state.get("state3")] ==
          ["gpt-4o-mini", "gpt-4o", "gpt-4o-mini"], str(ordered_state))

    result = run(["--mode", "rpc", "--no-session", "--offline",
                  "--models", "openai/gpt-4[o]-*"], {**env, "OPENAI_API_KEY": "sk-test"},
                 input_text=json.dumps({"id": "state", "type": "get_state"}) + "\n")
    glob_records = [json.loads(line) for line in result.stdout.splitlines() if line.strip()]
    glob_model = next((record.get("data", {}).get("model", {}).get("id")
                       for record in glob_records
                       if record.get("type") == "response" and record.get("id") == "state"), None)
    check("--models glob selects matching model",
          result.returncode == 0 and isinstance(glob_model, str) and glob_model.startswith("gpt-4o"),
          str(glob_model) + " " + result.stdout + result.stderr)

    result = run(["mcp", "add", "demo", "--", "python3", str(root / "nonexistent.py")], env)
    check("mcp add", result.returncode == 0 and (agent / "mcp.json").exists(), result.stderr)
    result = run(["mcp", "remove", "demo"], env)
    check("mcp remove", result.returncode == 0, result.stderr)

    result = run(["install", "npm:@scope/pkg"], env)
    listed = run(["list"], env)
    check("package install", result.returncode == 0 and "User packages:" in listed.stdout and "  npm:@scope/pkg" in listed.stdout, listed.stderr)
    result = run(["install", "--approve", "npm:@scope/flag-pkg"], env)
    check("package approve flag", result.returncode == 0 and "Installed npm:@scope/flag-pkg" in result.stdout, result.stdout + result.stderr)
    result = run(["remove", "--no-approve", "npm:@scope/flag-pkg"], env)
    check("package remove approve flag", result.returncode == 0 and "Removed npm:@scope/flag-pkg" in result.stdout, result.stdout + result.stderr)
    result = run(["remove", "npm:@scope/pkg"], env)
    check("package remove", result.returncode == 0, result.stderr)
    for command, expected in (("install", "Install a package and add it to settings."),
                              ("remove", "Alias: pi uninstall <source> [-l]"),
                              ("update", "Refresh model catalogs only"),
                              ("list", "List installed packages from user and project settings."),
                              ("config", "Open the resource configuration TUI")):
        result = run([command, "--help"], env)
        check(f"{command} help", result.returncode == 0 and expected in result.stdout, result.stdout + result.stderr)

    rpc_commands = [
        {"id": "state", "type": "get_state"},
        {"id": "levels", "type": "get_available_thinking_levels"},
        {"id": "think-high", "type": "set_thinking_level", "level": "high"},
        {"id": "state2", "type": "get_state"},
        {"id": "think-bogus", "type": "set_thinking_level", "level": "bogus"},
        {"id": "last-text", "type": "get_last_assistant_text"},
        {"id": "commands", "type": "get_commands"},
        {"id": "steer-bogus", "type": "set_steering_mode", "mode": "bogus"},
        {"id": "state3", "type": "get_state"},
        {"id": "bash", "type": "bash", "command": "printf rpc-conformance"},
        {"id": "state4", "type": "get_state"},
        {"id": "stats", "type": "get_session_stats"},
    ]
    result = run(["--mode", "rpc", "--no-session", "--offline"], env,
                 input_text="\n".join(json.dumps(command) for command in rpc_commands) + "\n")
    records = []
    for line in result.stdout.splitlines():
        try:
            records.append(json.loads(line))
        except Exception:
            pass
    responses = {record.get("id"): record for record in records if record.get("type") == "response"}
    state = responses.get("state", {}).get("data", {})
    check("rpc unknown model state", state.get("model", {}).get("name") == "unknown" and state["model"].get("provider") == "unknown" and state["model"].get("input") == [], str(state))
    check("rpc no-model thinking levels", responses.get("levels", {}).get("data", {}).get("levels") == ["off"], str(responses.get("levels")))
    check("rpc clamp thinking without model", responses.get("think-high", {}).get("success") is True and responses.get("state2", {}).get("data", {}).get("thinkingLevel") == "off", str(responses.get("think-high")) + str(responses.get("state2")))
    check("rpc accept arbitrary thinking level", responses.get("think-bogus", {}).get("success") is True, str(responses.get("think-bogus")))
    check("rpc missing assistant text omitted", responses.get("last-text", {}).get("success") is True and responses["last-text"].get("data") == {}, str(responses.get("last-text")))
    commands = responses.get("commands", {}).get("data", {}).get("commands", [])
    check("rpc builtin mcp command", any(command.get("name") == "mcp" and command.get("source") == "extension" and command.get("sourceInfo", {}).get("path") == "builtin:mcp" for command in commands), str(commands))
    check("rpc invalid queue mode ignored", responses.get("steer-bogus", {}).get("success") is True and responses.get("state3", {}).get("data", {}).get("steeringMode") == "one-at-a-time", str(responses.get("steer-bogus")) + str(responses.get("state3")))
    check("rpc bash syncs state", responses.get("bash", {}).get("success") is True and responses.get("state4", {}).get("data", {}).get("messageCount") == 1, str(responses.get("state4")))
    stats = responses.get("stats", {}).get("data", {})
    check("rpc bash stats", stats.get("totalMessages") == 1 and stats.get("userMessages") == 0 and stats.get("contextUsage") is None, str(stats))
    result = run(["--mode", "rpc", "--no-session", "--offline", "--no-mcp"], env,
                 input_text=json.dumps({"id": "c", "type": "get_commands"}) + "\n")
    records = [json.loads(line) for line in result.stdout.splitlines() if line.strip()]
    commands = next((record.get("data", {}).get("commands", []) for record in records if record.get("id") == "c"), [])
    check("rpc no-mcp commands", not any(command.get("name") == "mcp" for command in commands), str(commands))
    result = run(["--mode", "rpc", "--no-session", "--offline", "--no-extensions"], env,
                 input_text=json.dumps({"id": "c", "type": "get_commands"}) + "\n")
    records = [json.loads(line) for line in result.stdout.splitlines() if line.strip()]
    commands = next((record.get("data", {}).get("commands", []) for record in records if record.get("id") == "c"), [])
    check("rpc no-extension commands", not any(command.get("name") == "mcp" for command in commands), str(commands))
    result = run(["auth", "login", "openai", "--api-key"], env, input_text="sk-test\n")
    check("auth login", result.returncode == 0 and (agent / "auth.json").exists(), result.stderr)
    result = run(["auth", "check", "--provider", "openai"], env)
    check("auth check", result.returncode == 0 and result.stdout.strip() == "ready", result.stderr)
    result = run(["auth", "check", "--provider", "openai", "--json", "--credentials"], env)
    check("auth check json", result.returncode == 0 and '"status":"ready"' in result.stdout and '"credentials":"sk-test"' in result.stdout and '"authType":"api_key"' in result.stdout, result.stdout + result.stderr)
    result = run(["auth", "--help"], env)
    check("auth help", result.returncode == 0 and "print-bearer-token" in result.stdout, result.stderr)
    result = run(["auth", "print-api-key", "--provider", "openai"], env)
    check("auth key", result.returncode == 0 and result.stdout.strip() == "sk-test", result.stderr)
    result = run(["auth", "logout", "openai"], env)
    check("auth logout", result.returncode == 0, result.stderr)
    result = run(["auth", "check", "--provider", "openai"], env)
    check("auth check after logout", result.returncode == 1 and result.stdout.strip() == "not_ready", result.stderr)

if failures:
    sys.exit(1)
print("cli tests passed")
