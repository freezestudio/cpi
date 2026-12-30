#!/usr/bin/env python3
"""End-to-end provider test against a local mock HTTP server.

No external network access is required: the mock server listens on 127.0.0.1
and the pith CLI talks to it through the curl command line tool.
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
from pathlib import Path
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

requests_seen = []


class Handler(BaseHTTPRequestHandler):
    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(length)
        try:
            payload = json.loads(body.decode("utf-8"))
        except Exception:
            payload = {}
        requests_seen.append(
            (
                self.path,
                payload,
                self.headers.get("Authorization"),
                self.headers.get("x-api-key"),
            )
        )

        if self.path == "/v1/chat/completions":
            messages = payload.get("messages", [])
            last_user = next(
                (
                    m.get("content", "")
                    for m in reversed(messages)
                    if m.get("role") == "user"
                ),
                "",
            )
            response = {
                "id": "mock",
                "choices": [
                    {
                        "message": {
                            "role": "assistant",
                            "content": "mock response: " + last_user,
                        }
                    }
                ],
                "usage": {"prompt_tokens": 3, "completion_tokens": 4},
            }
        elif self.path == "/v1/messages":
            response = {
                "content": [{"type": "text", "text": "anthropic mock"}],
                "usage": {"input_tokens": 2, "completion_tokens": 1},
            }
        else:
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return

        data = json.dumps(response).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, *args):
        pass


def main():
    if len(sys.argv) != 2:
        print("usage: test_provider_e2e.py /path/to/pith", file=sys.stderr)
        return 2
    pith = os.path.abspath(sys.argv[1])
    if shutil.which("curl") is None:
        print("SKIP: curl command not found")
        return 0

    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    port = server.server_address[1]
    threading.Thread(target=server.serve_forever, daemon=True).start()
    base_url = "http://127.0.0.1:%d/v1" % port

    failures = []

    def run(args, env_extra, expect_code, expect_out=None, expect_err=None, cwd=None,
            input_text=None):
        env = os.environ.copy()
        for key in ("OPENAI_API_KEY", "ANTHROPIC_API_KEY", "PITH_API_KEY"):
            env.pop(key, None)
        env.update(env_extra)
        proc = subprocess.run(
            [pith] + args,
            env=env,
            capture_output=True,
            text=True,
            timeout=30,
            cwd=cwd,
            input=input_text,
        )
        if proc.returncode != expect_code:
            failures.append(
                "%s: expected status %d, got %d\nstdout=%r stderr=%r"
                % (args, expect_code, proc.returncode, proc.stdout, proc.stderr)
            )
        if expect_out is not None and expect_out not in proc.stdout:
            failures.append(
                "%s: missing %r in stdout %r" % (args, expect_out, proc.stdout)
            )
        if expect_err is not None and expect_err not in proc.stderr:
            failures.append(
                "%s: missing %r in stderr %r" % (args, expect_err, proc.stderr)
            )
        return proc

    openai_env = {"OPENAI_API_KEY": "test-key", "PITH_BASE_URL": base_url}
    try:
        run(
            ["--provider", "openai", "--model", "test-model", "hello"],
            openai_env,
            0,
            expect_out="mock response: hello",
        )
        if not requests_seen:
            failures.append("no request reached the mock server")
        else:
            path, payload, auth, _ = requests_seen[-1]
            if path != "/v1/chat/completions":
                failures.append("unexpected path %r" % path)
            if payload.get("model") != "test-model":
                failures.append("request model mismatch: %r" % payload.get("model"))
            roles = [m.get("role") for m in payload.get("messages", [])]
            if roles != ["system", "user"]:
                failures.append("unexpected message roles: %r" % roles)
            if auth != "Bearer test-key":
                failures.append("unexpected Authorization header: %r" % auth)

        proc = run(
            ["--provider", "openai", "--model", "test-model", "--print-json", "hi"],
            openai_env,
            0,
        )
        try:
            obj = json.loads(proc.stdout)
            if obj.get("text") != "mock response: hi":
                failures.append("print-json text mismatch: %r" % obj.get("text"))
        except Exception as exc:
            failures.append("print-json output is not JSON: %s" % exc)

        # --print is Pi's one-shot agent mode: the positional text is the
        # prompt, and the provider response is printed before exiting.
        before = len(requests_seen)
        run(
            ["--provider", "openai", "--model", "test-model", "--print", "hello"],
            openai_env,
            0,
            expect_out="mock response: hello",
        )
        if len(requests_seen) != before + 1:
            failures.append("--print did not run the provider-backed agent")

        run(
            ["--provider", "openai", "--model", "test-model", "--mode", "text", "hello"],
            openai_env,
            0,
            expect_out="mock response: hello",
        )
        proc = run(
            ["--provider", "openai", "--model", "test-model", "--mode", "json", "json hello"],
            openai_env,
            0,
        )
        try:
            obj = json.loads(proc.stdout)
            if obj.get("text") != "mock response: json hello":
                failures.append("mode json text mismatch: %r" % obj.get("text"))
        except Exception as exc:
            failures.append("mode json output is not JSON: %s" % exc)
        run(
            ["--provider", "openai", "--model", "test-model", "--mode", "rpc", "hello"],
            openai_env,
            1,
            expect_err="RPC mode is not implemented",
        )

        # A positional prompt is a model request, not a local placeholder.
        # Without a provider it must fail and tell the user how to configure one.
        run(["hello"], {}, 1, expect_err="No provider configured; use --provider NAME")
        run(["--mode", "text", "hello"], {}, 1,
            expect_err="No provider configured; use --provider NAME")
        run(["--print", "hello"], {}, 1,
            expect_err="No provider configured; use --provider NAME")
        run(["--print"], {}, 1,
            expect_err="No provider configured; use --provider NAME",
            input_text="stdin prompt")
        run(["--mode", "json", "hello"], {}, 1,
            expect_err="No provider configured; use --provider NAME")

        # CLI provider/model and session-option validation happens before any
        # provider request or legacy placeholder fallback.
        run(["--provider", "openai", "hello"], {}, 1,
            expect_err="--provider requires --model")
        run(["--session-id", "bad/id", "hello"], {}, 1,
            expect_err="Session id must be non-empty")
        run(["--fork", "source", "--continue", "hello"], {}, 1,
            expect_err="--fork cannot be combined with --continue")
        run(["--session-id", "valid_id", "--session", "source", "hello"], {}, 1,
            expect_err="--session-id cannot be combined with --session")

        # A configured provider without an API key must fail with a diagnostic.
        run(
            ["--provider", "openai", "--model", "test-model", "hello"],
            {"PITH_BASE_URL": base_url},
            1,
            expect_err="Agent run failed",
        )

        # Session persistence and Pi-style continuation/fork behavior.
        with tempfile.TemporaryDirectory(prefix="pith-session-test-") as session_dir:
            session_args = [
                "--provider", "openai", "--model", "test-model",
                "--session-dir", session_dir,
            ]
            run(
                session_args + ["--session-id", "parent_id", "first"],
                openai_env, 0, expect_out="mock response: first",
            )
            source_files = sorted(Path(session_dir).glob("*.jsonl"))
            if len(source_files) != 1:
                failures.append("expected one persisted session, got %d" % len(source_files))
            else:
                source_path = source_files[0]
                lines = source_path.read_text(encoding="utf-8").splitlines()
                header = json.loads(lines[0])
                if header.get("version") != 3 or header.get("id") != "parent_id":
                    failures.append("session header is not JSONL v3: %r" % header)
                roles = [json.loads(line)["message"]["role"]
                         for line in lines[1:]]
                if roles != ["user", "assistant"]:
                    failures.append("unexpected stored roles: %r" % roles)

                run(
                    session_args + ["--continue", "second"],
                    openai_env, 0, expect_out="mock response: second",
                )
                restored = requests_seen[-1][1].get("messages", [])
                restored_roles = [m.get("role") for m in restored]
                if restored_roles != ["system", "user", "assistant", "user"]:
                    failures.append("continue did not restore active messages: %r" % restored_roles)

                # An ID containing an underscore must still resolve by filename.
                run(
                    session_args + ["--session", "parent_id", "again"],
                    openai_env, 0, expect_out="mock response: again",
                )

                # A bare filename is resolved inside --session-dir, as Pi does.
                run(
                    session_args + ["--fork", source_path.name,
                                    "--session-id", "fork_id", "forked"],
                    openai_env, 0, expect_out="mock response: forked",
                )
                all_files = list(Path(session_dir).glob("*.jsonl"))
                if len(all_files) != 2:
                    failures.append("fork did not create a second session file")
                else:
                    fork_headers = []
                    for path in all_files:
                        with path.open(encoding="utf-8") as fp:
                            fork_headers.append(json.loads(fp.readline()))
                    if not any(h.get("id") == "fork_id" and
                               h.get("parentSession") for h in fork_headers):
                        failures.append("fork header/parentSession missing: %r" % fork_headers)

        # A restored session uses its recorded cwd, while a fork uses the
        # target cwd. This also verifies that @file is read after that switch.
        with tempfile.TemporaryDirectory(prefix="pith-cwd-test-") as root:
            root_path = Path(root)
            project_a = root_path / "project-a"
            project_b = root_path / "project-b"
            cwd_session_dir = root_path / "sessions"
            project_a.mkdir()
            project_b.mkdir()
            (project_a / "relative.txt").write_text("from-a", encoding="utf-8")
            (project_b / "relative.txt").write_text("from-b", encoding="utf-8")
            cwd_args = [
                "--provider", "openai", "--model", "test-model",
                "--session-dir", str(cwd_session_dir),
            ]
            run(
                cwd_args + ["--session-id", "cwd_parent", "first"],
                openai_env, 0, expect_out="mock response: first", cwd=str(project_a),
            )
            source_path = next(
                path for path in cwd_session_dir.glob("*.jsonl")
                if json.loads(path.read_text(encoding="utf-8").splitlines()[0]).get("id")
                == "cwd_parent"
            )
            run(
                cwd_args + ["--session", str(source_path), "@relative.txt"],
                openai_env, 0, expect_out="mock response: stdin\nfrom-a",
                cwd=str(project_b), input_text="stdin",
            )
            run(
                cwd_args + ["--fork", str(source_path), "--session-id", "cwd_fork",
                            "@relative.txt"],
                openai_env, 0, expect_out="mock response: from-b", cwd=str(project_b),
            )
            fork_path = next(
                path for path in cwd_session_dir.glob("*.jsonl")
                if json.loads(path.read_text(encoding="utf-8").splitlines()[0]).get("id")
                == "cwd_fork"
            )
            fork_header = json.loads(fork_path.read_text(encoding="utf-8").splitlines()[0])
            if fork_header.get("cwd") != str(project_b):
                failures.append("fork did not use the target cwd: %r" % fork_header)

        # Anthropic-compatible endpoint and x-api-key header.
        run(
            ["--provider", "anthropic", "--model", "claude-test", "hello"],
            {"ANTHROPIC_API_KEY": "test-key", "PITH_BASE_URL": base_url},
            0,
            expect_out="anthropic mock",
        )
        if requests_seen:
            _, _, _, api_key = requests_seen[-1]
            if api_key != "test-key":
                failures.append("unexpected x-api-key header: %r" % api_key)
    finally:
        server.shutdown()
        server.server_close()

    if failures:
        for failure in failures:
            print("FAIL: %s" % failure, file=sys.stderr)
        return 1
    print("All provider e2e tests passed!")
    return 0


if __name__ == "__main__":
    sys.exit(main())
