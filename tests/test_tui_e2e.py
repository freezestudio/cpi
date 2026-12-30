#!/usr/bin/env python3
import os
import re
import signal
import struct
import sys
import tempfile
import time
from pathlib import Path

binary = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.abspath('./build/pi')
failures = 0

def check(name, condition, detail=''):
    global failures
    if not condition:
        failures += 1
        print(f'FAIL: {name}: {detail}', file=sys.stderr)

def capture(args, steps, duration, cwd, env, cols=100, rows=32):
    pid, fd = pty.fork()
    if pid == 0:
        os.chdir(cwd)
        os.execvpe(binary, [binary] + args, env)
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))
    data = bytearray()
    start = time.time()
    index = 0
    end = start + duration
    try:
        while time.time() < end:
            now = time.time() - start
            while index < len(steps) and now >= steps[index][0]:
                try:
                    os.write(fd, steps[index][1].encode())
                except OSError:
                    pass
                index += 1
            import select
            ready, _, _ = select.select([fd], [], [], 0.05)
            if ready:
                try:
                    chunk = os.read(fd, 65536)
                except OSError:
                    break
                if not chunk:
                    break
                data.extend(chunk)
    finally:
        for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGKILL):
            try:
                os.killpg(pid, sig)
            except OSError:
                pass
            if sig != signal.SIGKILL:
                time.sleep(0.08)
        try:
            os.waitpid(pid, 0)
        except OSError:
            pass
    text = bytes(data).decode('utf-8', 'replace')
    text = re.sub(r'\x1b\][^\x07]*(?:\x07|\x1b\\)', '', text)
    text = re.sub(r'\x1b\[[0-9;?]*[A-Za-z]', '', text)
    return text

try:
    import pty
    import fcntl
    import termios
    test_pid, test_fd = pty.fork()
    if test_pid == 0:
        os.execv('/bin/sh', ['/bin/sh', '-c', 'exit 0'])
    fcntl.ioctl(test_fd, termios.TIOCSWINSZ, struct.pack('HHHH', 24, 80, 0, 0))
    os.close(test_fd)
    try:
        os.waitpid(test_pid, 0)
    except OSError:
        pass
except Exception as error:
    print(f'tui e2e skipped: pty unavailable ({error})')
    sys.exit(0)

with tempfile.TemporaryDirectory(prefix='pi-tui-e2e-') as temp:
    root = Path(temp)
    work = root / 'work'
    work.mkdir()
    base_env = os.environ.copy()
    for key in list(base_env):
        if key.startswith('PI_') or key.endswith('_API_KEY'):
            base_env.pop(key)
    base_env.update({
        'HOME': str(root / 'home'),
        'PI_OFFLINE': '1',
        'TERM': 'xterm-256color',
        'COLORTERM': 'truecolor',
        'LANG': 'en_US.UTF-8',
        'OPENAI_API_KEY': 'sk-test',
    })
    (root / 'home').mkdir()

    def run(name, steps, duration=2.0, args=None):
        agent = root / ('agent-' + name)
        agent.mkdir(exist_ok=True)
        env = dict(base_env)
        env['PI_CODING_AGENT_DIR'] = str(agent)
        return capture(args or ['--no-session'], steps, duration, str(work), env)

    text = run('startup', [])
    check('startup logo', 'v1.12.0' in text and 'ctrl+o' in text, text[:1000])
    check('startup hints', 'Pi can explain its own features' in text and '0.0%/' in text, text[:1500])
    check('startup footer model', 'gpt-6.2-sol' in text and '(openai)' not in text, text[-1500:])

    text = run('slash', [(0.8, '/')])
    check('slash menu', 'Open settings menu' in text and 'Select model (opens selector UI)' in text and '(1/25)' in text, text[-2500:])

    text = run('expand', [(0.8, '\x0f')])
    check('ctrl+o help', 'escape to interrupt' in text and 'Tool output: expanded' in text, text[-2500:])

    text = run('settings', [(0.8, '/settings\r')])
    check('settings menu', 'Auto-compact' in text and '(1/35)' in text and 'Type to search' in text, text[-2500:])

    text = run('model', [(0.8, '\x0c')])
    check('model selector', 'Only showing models from configured providers' in text and 'Model Name: GPT-6.2 Sol' in text and '(1/39)' in text, text[-3500:])

    text = run('tabmodel', [(0.8, '/mo'), (1.2, '\t'), (1.6, 'gpt-4o'), (2.1, '\r')], duration=2.8)
    check('slash model command', 'gpt-4o' in text and '0.0%/128k (auto)' in text, text[-2000:])

    text = run('think', [(0.8, '\x1b[Z')])
    check('shift+tab thinking', 'gpt-6.2-sol' in text and 'high' in text, text[-1500:])

    text = run('bash', [(0.8, '!echo hi\r')])
    check('bash mode', '$ echo hi' in text and 'hi' in text, text[-2000:])

    text = run('session', [(0.8, '/session\r')])
    check('session info', 'Session ID:' in text and 'Messages: 0' in text and 'Model: gpt-6.2-sol' in text, text[-2500:])

if failures:
    sys.exit(1)
print('tui e2e tests passed')
