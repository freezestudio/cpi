#!/usr/bin/env python3
import os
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
    result = run(["--list-models", "claude"], env)
    check("list models empty", result.returncode == 0 and "No models available." in result.stdout, result.stdout + result.stderr)
    result = run(["--list-models", "claude"], {**env, "ANTHROPIC_API_KEY": "sk-test"})
    check("list models", result.returncode == 0 and "provider" in result.stdout and "claude-sonnet-4-5" in result.stdout and "anthropic" in result.stdout, result.stdout + result.stderr)
    result = run(["--list-models", "sonnet"], {**env, "OPENAI_API_KEY": "sk-test"})
    check("list models no match", result.returncode == 0 and 'No models matching "sonnet"' in result.stdout, result.stdout + result.stderr)

    result = run(["mcp", "add", "demo", "--", "python3", str(root / "nonexistent.py")], env)
    check("mcp add", result.returncode == 0 and (agent / "mcp.json").exists(), result.stderr)
    result = run(["mcp", "remove", "demo"], env)
    check("mcp remove", result.returncode == 0, result.stderr)

    result = run(["install", "npm:@scope/pkg"], env)
    listed = run(["list"], env)
    check("package install", result.returncode == 0 and "User packages:" in listed.stdout and "  npm:@scope/pkg" in listed.stdout, listed.stderr)
    result = run(["remove", "npm:@scope/pkg"], env)
    check("package remove", result.returncode == 0, result.stderr)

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
