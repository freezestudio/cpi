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
        run([""], {}, 1, expect_err="No provider configured; use --provider NAME")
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

        # Redirected stdin is trimmed, file text and the first ordinary message
        # form the initial prompt, and later ordinary messages are separate
        # prompts. Pi prints only the last assistant response in print mode.
        with tempfile.TemporaryDirectory(prefix="pith-input-test-") as root:
            root_path = Path(root)
            (root_path / "input.txt").write_text("file", encoding="utf-8")
            unused_session_dir = root_path / "unused-sessions"
            before = len(requests_seen)
            proc = run(
                ["--provider", "openai", "--model", "test-model",
                 "--no-session", "--session-dir", str(unused_session_dir),
                 "@input.txt", "first", "second"],
                openai_env, 0, expect_out="mock response: second",
                cwd=str(root_path), input_text="  stdin \n",
            )
            if proc.stdout != "mock response: second\n":
                failures.append("multiple prompts did not print only the final response: %r" % proc.stdout)
            if len(requests_seen) != before + 2:
                failures.append("multiple prompts did not make two provider requests")
            else:
                first_messages = requests_seen[before][1].get("messages", [])
                second_messages = requests_seen[before + 1][1].get("messages", [])
                first_user = next(
                    (m.get("content", "") for m in reversed(first_messages)
                     if m.get("role") == "user"), ""
                )
                second_user = next(
                    (m.get("content", "") for m in reversed(second_messages)
                     if m.get("role") == "user"), ""
                )
                if first_user != "stdinfilefirst":
                    failures.append("stdin/file/first-message prompt mismatch: %r" % first_user)
                if second_user != "second":
                    failures.append("second ordinary message was not a separate prompt: %r" % second_user)
            if unused_session_dir.exists():
                failures.append("--no-session created a session directory")

        # Whitespace-only redirected stdin is absent, rather than an empty turn.
        before = len(requests_seen)
        run(
            ["--provider", "openai", "--model", "test-model", "--no-session",
             "hello"],
            openai_env, 0, expect_out="mock response: hello",
            input_text=" \n\t ",
        )
        if len(requests_seen) != before + 1:
            failures.append("whitespace-only stdin caused an extra provider request")
        else:
            messages = requests_seen[-1][1].get("messages", [])
            user = next((m.get("content", "") for m in reversed(messages)
                         if m.get("role") == "user"), "")
            if user != "hello":
                failures.append("whitespace-only stdin was not trimmed away: %r" % user)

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

                # A bare .jsonl argument is a path, not an ID looked up in
                # --session-dir. Pi resolves it against the invocation cwd.
                launch = Path(session_dir) / "launch"
                launch.mkdir()
                run(
                    session_args + ["--session", source_path.name, "not loaded"],
                    openai_env, 0, expect_out="mock response: not loaded",
                    cwd=str(launch),
                )
                explicit_path = launch / source_path.name
                if not explicit_path.exists():
                    failures.append("missing bare .jsonl path was not created at invocation cwd")
                else:
                    messages = requests_seen[-1][1].get("messages", [])
                    contents = [m.get("content") for m in messages]
                    if "first" in contents or "second" in contents:
                        failures.append("bare .jsonl path incorrectly fell back to session-dir lookup")
                run(
                    session_args + ["--fork", str(source_path),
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
                openai_env, 0, expect_out="mock response: stdinfrom-a",
                cwd=str(project_b), input_text="stdin",
            )
            # An explicit session wins over continuation/resume flags, as in Pi.
            # Otherwise these combinations could select a different project's
            # newest session and read @relative.txt from project-b.
            run(
                cwd_args + ["--session", str(source_path), "--continue", "@relative.txt"],
                openai_env, 0, expect_out="mock response: from-a", cwd=str(project_b),
            )
            run(
                cwd_args + ["--session", str(source_path), "--resume", "@relative.txt"],
                openai_env, 0, expect_out="mock response: from-a", cwd=str(project_b),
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

        # Relative agent/session directories stay anchored to the invocation
        # cwd, even when --cwd or a restored session changes the process cwd.
        with tempfile.TemporaryDirectory(prefix="pith-relative-dir-test-") as root:
            root_path = Path(root)
            launch = root_path / "launch"
            target = root_path / "target"
            launch.mkdir()
            target.mkdir()
            (target / "relative.txt").write_text("file", encoding="utf-8")
            relative_args = [
                "--provider", "openai", "--model", "test-model",
                "--session-dir", "sessions",
            ]
            run(
                relative_args + ["--cwd", "../target", "--session-id",
                                 "relative_cwd", "create"],
                openai_env, 0, expect_out="mock response: create", cwd=str(launch),
            )
            relative_files = list((launch / "sessions").glob("*.jsonl"))
            if len(relative_files) != 1:
                failures.append("relative --session-dir was not anchored at invocation cwd")
            else:
                # The restored session uses target's cwd; stdin, @file, and the
                # ordinary prompt are joined without an added newline.
                run(
                    relative_args + ["--cwd", "../target", "--session",
                                     "relative_cwd", "@relative.txt", "prompt"],
                    openai_env, 0, expect_out="mock response: infileprompt",
                    cwd=str(launch), input_text="in",
                )

            run(
                ["--provider", "openai", "--model", "test-model",
                 "--agent-dir", "agent", "--cwd", "../target",
                 "--session-id", "agent_cwd", "agent prompt"],
                openai_env, 0, expect_out="mock response: agent prompt", cwd=str(launch),
            )
            agent_files = list((launch / "agent").rglob("*.jsonl"))
            if len(agent_files) != 1:
                failures.append("relative --agent-dir was not anchored at invocation cwd")
            if (target / "agent").exists():
                failures.append("--agent-dir was incorrectly resolved after --cwd")

        # Settings-file session directories are also anchored to the invocation
        # cwd, rather than to --cwd or a restored session's recorded cwd.
        with tempfile.TemporaryDirectory(prefix="pith-config-dir-test-") as root:
            root_path = Path(root)
            launch = root_path / "launch"
            target = root_path / "target"
            launch.mkdir()
            target.mkdir()
            settings = root_path / "settings.json"
            settings.write_text(json.dumps({
                "provider": "openai",
                "model": "test-model",
                "session_dir": "configured-sessions",
            }), encoding="utf-8")
            run(
                ["--config", str(settings), "--cwd", "../target", "--session-id",
                 "configured_cwd", "configured prompt"],
                openai_env, 0, expect_out="mock response: configured prompt",
                cwd=str(launch),
            )
            configured_files = list((launch / "configured-sessions").glob("*.jsonl"))
            if len(configured_files) != 1:
                failures.append("settings session_dir was not loaded or anchored at invocation cwd")
            if (target / "configured-sessions").exists():
                failures.append("settings session_dir was incorrectly resolved after --cwd")

        # --continue chooses by mtime, then filters custom-directory sessions by
        # the target cwd. The lexicographically newest file is not necessarily
        # the newest session, and another project's newer file must be ignored.
        with tempfile.TemporaryDirectory(prefix="pith-recent-test-") as root:
            root_path = Path(root)
            project_a = root_path / "project-a"
            project_b = root_path / "project-b"
            recent_session_dir = root_path / "sessions"
            project_a.mkdir()
            project_b.mkdir()
            recent_args = [
                "--provider", "openai", "--model", "test-model",
                "--session-dir", str(recent_session_dir),
            ]
            for session_id, prompt, project in (
                ("old", "old prompt", project_a),
                ("new", "new prompt", project_a),
                ("other", "other prompt", project_b),
            ):
                run(
                    recent_args + ["--session-id", session_id, prompt],
                    openai_env, 0, expect_out="mock response: " + prompt,
                    cwd=str(project),
                )

            def path_for_id(session_id):
                for path in recent_session_dir.glob("*.jsonl"):
                    header = json.loads(path.read_text(encoding="utf-8").splitlines()[0])
                    if header.get("id") == session_id:
                        return path
                return None

            old_path = path_for_id("old")
            new_path = path_for_id("new")
            other_path = path_for_id("other")
            if old_path is None or new_path is None or other_path is None:
                failures.append("could not locate sessions for recent-selection test")
            else:
                os.utime(old_path, (300, 300))
                os.utime(new_path, (200, 200))
                os.utime(other_path, (400, 400))
                proc = run(
                    recent_args + ["--continue", "continued"],
                    openai_env, 0, expect_out="mock response: continued",
                    cwd=str(project_a),
                )
                if proc.returncode == 0:
                    messages = requests_seen[-1][1].get("messages", [])
                    contents = [m.get("content") for m in messages]
                    if ("old prompt" not in contents or "new prompt" in contents or
                            "other prompt" in contents):
                        failures.append("--continue did not select newest matching cwd session: %r" % contents)

        # An exact session ID wins over a newer session whose ID is only a
        # prefix match, matching Pi's lookup order.
        with tempfile.TemporaryDirectory(prefix="pith-exact-id-test-") as root:
            root_path = Path(root)
            project = root_path / "project"
            exact_session_dir = root_path / "sessions"
            project.mkdir()
            exact_args = [
                "--provider", "openai", "--model", "test-model",
                "--session-dir", str(exact_session_dir),
            ]
            for session_id, prompt in (("abc", "exact prompt"),
                                       ("abc-def", "prefix prompt")):
                run(
                    exact_args + ["--session-id", session_id, prompt],
                    openai_env, 0, expect_out="mock response: " + prompt,
                    cwd=str(project),
                )

            def exact_path_for_id(session_id):
                for path in exact_session_dir.glob("*.jsonl"):
                    header = json.loads(path.read_text(encoding="utf-8").splitlines()[0])
                    if header.get("id") == session_id:
                        return path
                return None

            exact_path = exact_path_for_id("abc")
            prefix_path = exact_path_for_id("abc-def")
            if exact_path is None or prefix_path is None:
                failures.append("could not locate sessions for exact-ID test")
            else:
                os.utime(exact_path, (100, 100))
                os.utime(prefix_path, (200, 200))
                before = len(requests_seen)
                run(
                    exact_args + ["--session", "abc", "lookup"],
                    openai_env, 0, expect_out="mock response: lookup",
                    cwd=str(project),
                )
                if len(requests_seen) != before + 1:
                    failures.append("exact-ID lookup did not make one provider request")
                else:
                    messages = requests_seen[-1][1].get("messages", [])
                    contents = [m.get("content") for m in messages]
                    if "exact prompt" not in contents or "prefix prompt" in contents:
                        failures.append("exact ID did not beat newer prefix match: %r" % contents)

        # Explicit session paths distinguish missing IDs, new paths, empty
        # files, and malformed nonempty files. Missing IDs never fall back to a
        # new session; malformed files are rejected without modification.
        with tempfile.TemporaryDirectory(prefix="pith-explicit-test-") as root:
            root_path = Path(root)
            launch = root_path / "launch"
            launch.mkdir()
            explicit_args = [
                "--provider", "openai", "--model", "test-model",
                "--session-dir", str(root_path / "explicit-sessions"),
            ]
            before = len(requests_seen)
            run(
                explicit_args + ["--session", "missing-id", "prompt"],
                openai_env, 1, expect_err="No session found matching 'missing-id'",
                cwd=str(launch),
            )
            if len(requests_seen) != before:
                failures.append("missing explicit session ID reached the provider")
            run(
                explicit_args + ["--fork", "missing-id", "fork prompt"],
                openai_env, 1, expect_err="No session found matching 'missing-id'",
                cwd=str(launch),
            )
            if len(requests_seen) != before:
                failures.append("missing fork source reached the provider")

            empty_path = launch / "empty.jsonl"
            empty_path.write_text("", encoding="utf-8")
            run(
                explicit_args + ["--session", "empty.jsonl", "empty prompt"],
                openai_env, 0, expect_out="mock response: empty prompt",
                cwd=str(launch),
            )
            if not empty_path.exists():
                failures.append("empty explicit session file was not initialized")
            else:
                header = json.loads(empty_path.read_text(encoding="utf-8").splitlines()[0])
                if header.get("type") != "session" or not header.get("id"):
                    failures.append("empty explicit session file has no valid header: %r" % header)

            malformed_path = launch / "bad.jsonl"
            malformed_path.write_text("not a session\n", encoding="utf-8")
            original = malformed_path.read_bytes()
            before = len(requests_seen)
            run(
                explicit_args + ["--session", "bad.jsonl", "bad prompt"],
                openai_env, 1, expect_err="not a valid session",
                cwd=str(launch),
            )
            if malformed_path.read_bytes() != original:
                failures.append("malformed explicit session file was modified")
            if len(requests_seen) != before:
                failures.append("malformed explicit session reached the provider")

        # Tilde expansion applies to session directories, explicit session
        # paths, agent directories, and --cwd. Dot segments are normalized
        # without requiring the final path to exist.
        with tempfile.TemporaryDirectory(prefix="pith-path-test-") as root:
            root_path = Path(root)
            launch = root_path / "launch"
            home = root_path / "home"
            launch.mkdir()
            home.mkdir()
            home_env = dict(openai_env)
            home_env["HOME"] = str(home)
            run(
                ["--provider", "openai", "--model", "test-model",
                 "--session-dir", "~/sessions", "--session", "~/new.jsonl",
                 "tilde prompt"],
                home_env, 0, expect_out="mock response: tilde prompt",
                cwd=str(launch),
            )
            if not (home / "new.jsonl").exists():
                failures.append("~/ explicit session path was not expanded")
            # An explicit session path is written directly, but Pi does not
            # eagerly create an unrelated custom --session-dir. The directory
            # is created lazily when a session file is actually written there.
            if (home / "sessions").exists():
                failures.append("custom ~/ session directory was created eagerly")
            run(
                ["--provider", "openai", "--model", "test-model",
                 "--agent-dir", "~/agent", "--cwd", "~",
                 "--session-id", "home_cwd", "home prompt"],
                home_env, 0, expect_out="mock response: home prompt",
                cwd=str(launch),
            )
            agent_files = list((home / "agent").rglob("*.jsonl"))
            if len(agent_files) != 1:
                failures.append("~/ agent directory or --cwd expansion failed")
            else:
                header = json.loads(agent_files[0].read_text(encoding="utf-8").splitlines()[0])
                if header.get("cwd") != str(home):
                    failures.append("--cwd ~ did not select the home directory: %r" % header)
            run(
                ["--provider", "openai", "--model", "test-model",
                 "--session-dir", str(root_path / "dot-sessions"),
                 "--session", "../normalized/../normalized.jsonl", "dot prompt"],
                openai_env, 0, expect_out="mock response: dot prompt",
                cwd=str(launch),
            )
            if not (root_path / "normalized.jsonl").exists():
                failures.append("explicit session path dot segments were not normalized")

        # With default storage, an ID not present in the target project is
        # searched across immediate project directories. Exact IDs beat prefix
        # matches globally, even when the prefix session has a newer file mtime.
        with tempfile.TemporaryDirectory(prefix="pith-global-test-") as root:
            root_path = Path(root)
            agent_dir = root_path / "agent"
            project_a = root_path / "project-a"
            project_b = root_path / "project-b"
            target = root_path / "target"
            for project in (project_a, project_b, target):
                project.mkdir()
            global_args = [
                "--provider", "openai", "--model", "test-model",
                "--agent-dir", str(agent_dir),
            ]
            for session_id, prompt, project in (
                ("global", "exact global prompt", project_a),
                ("global-extra", "prefix global prompt", project_b),
            ):
                run(
                    global_args + ["--session-id", session_id, prompt],
                    openai_env, 0, expect_out="mock response: " + prompt,
                    cwd=str(project),
                )

            def global_path_for_id(session_id):
                for path in agent_dir.rglob("*.jsonl"):
                    header = json.loads(path.read_text(encoding="utf-8").splitlines()[0])
                    if header.get("id") == session_id:
                        return path
                return None

            exact_path = global_path_for_id("global")
            prefix_path = global_path_for_id("global-extra")
            if exact_path is None or prefix_path is None:
                failures.append("could not locate global sessions")
            else:
                os.utime(exact_path, (100, 100))
                os.utime(prefix_path, (200, 200))
                run(
                    global_args + ["--fork", "global", "--session-id",
                                   "forked_global", "fork prompt"],
                    openai_env, 0, expect_out="mock response: fork prompt",
                    cwd=str(target),
                )
                fork_path = None
                for path in (agent_dir / "sessions").rglob("*.jsonl"):
                    header = json.loads(path.read_text(encoding="utf-8").splitlines()[0])
                    if header.get("id") == "forked_global":
                        fork_path = path
                        break
                if fork_path is None:
                    failures.append("global fork did not create a target session")
                else:
                    header = json.loads(fork_path.read_text(encoding="utf-8").splitlines()[0])
                    if header.get("parentSession") != str(exact_path):
                        failures.append("global exact ID did not beat newer prefix match: %r" % header)
                    messages = requests_seen[-1][1].get("messages", [])
                    contents = [m.get("content") for m in messages]
                    if "exact global prompt" not in contents or "prefix global prompt" in contents:
                        failures.append("global fork restored the wrong source session: %r" % contents)
                run(
                    global_args + ["--session", "global", "prompt"],
                    openai_env, 0, expect_out="mock response: prompt",
                    cwd=str(project_a),
                )
                # A local prefix match wins before the global exact-ID search.
                run(
                    global_args + ["--session", "global", "prompt"],
                    openai_env, 0, expect_out="mock response: prompt",
                    cwd=str(project_b),
                )
                local_messages = requests_seen[-1][1].get("messages", [])
                local_contents = [m.get("content") for m in local_messages]
                if "prefix global prompt" not in local_contents:
                    failures.append("local prefix did not precede global exact lookup: %r" % local_contents)
                before = len(requests_seen)
                run(
                    global_args + ["--session", "global", "prompt"],
                    openai_env, 1,
                    expect_err="interactive fork confirmation is unavailable",
                    cwd=str(target),
                )
                if len(requests_seen) != before:
                    failures.append("cross-project explicit session reached the provider")

        # Anthropic-compatible endpoint from the local mock server.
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
