#!/usr/bin/env python3
import json
import os
import re
import signal
import stat
import struct
import subprocess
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

def capture(args, steps, duration, cwd, env, cols=100, rows=32, strip=True, background=None):
    pid, fd = pty.fork()
    if pid == 0:
        os.chdir(cwd)
        os.execvpe(binary, [binary] + args, env)
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))
    data = bytearray()
    start = time.time()
    index = 0
    responded = False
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
                if background and not responded and b'\x1b]11;?' in bytes(data):
                    response = ('\x1b]11;rgb:ffff/ffff/ffff\x07' if background == 'light'
                                else '\x1b]11;rgb:0000/0000/0000\x07')
                    try:
                        os.write(fd, response.encode())
                    except OSError:
                        pass
                    responded = True
    finally:
        # Close the PTY master before waiting so a child that is blocked
        # writing its terminal restore sequence gets EIO instead of keeping
        # the test parent in waitpid forever with a full output buffer.
        try:
            os.close(fd)
        except OSError:
            pass
        for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGKILL):
            try:
                os.killpg(pid, sig)
            except OSError:
                pass
            if sig != signal.SIGKILL:
                time.sleep(0.08)
        deadline = time.time() + 5.0
        while time.time() < deadline:
            try:
                waited, _ = os.waitpid(pid, os.WNOHANG)
            except OSError:
                break
            if waited == pid:
                break
            time.sleep(0.02)
    text = bytes(data).decode('utf-8', 'replace')
    if not strip:
        return text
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

# Use a short, fully resolved temp root. On macOS temporary directories live
# under the `/var` -> `/private/var` symlink and are long enough to push the
# missing-cwd menu labels past the 100-column test viewport. The process cwd is
# canonical (getcwd returns `/private/...`), so expectations must use the
# resolved path as well.
temp_dir = '/tmp' if os.path.isdir('/tmp') else None
with tempfile.TemporaryDirectory(prefix='pi-tui-e2e-', dir=temp_dir) as temp:
    root = Path(temp).resolve()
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

    def run(name, steps, duration=2.0, args=None, strip=True, settings=None, agent=None,
            background=None):
        agent_dir = agent if agent is not None else root / ('agent-' + name)
        agent_dir.mkdir(exist_ok=True)
        if settings is not None:
            (agent_dir / 'settings.json').write_text(json.dumps(settings))
        env = dict(base_env)
        env['PI_CODING_AGENT_DIR'] = str(agent_dir)
        return capture(args or ['--no-session'], steps, duration, str(work), env, strip=strip,
                       background=background)

    def create_session(agent_dir, cwd, session_id, name, command):
        cwd.mkdir(parents=True, exist_ok=True)
        env = dict(base_env)
        env['PI_CODING_AGENT_DIR'] = str(agent_dir)
        env['OPENAI_API_KEY'] = 'sk-test'
        request = {'id': 'b', 'type': 'bash', 'command': command}
        subprocess.run(
            [binary, '--mode', 'rpc', '--offline', '--session-id', session_id, '--name', name],
            cwd=str(cwd), env=env, input=json.dumps(request) + '\n',
            text=True, capture_output=True, timeout=30,
        )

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

    (work / 'packages').mkdir()
    (work / 'packages' / 'readme.md').write_text('package docs\n')
    (work / 'package.json').write_text('{}\n')
    (work / 'ignored').mkdir()
    (work / 'ignored' / 'package-secret.md').write_text('secret\n')
    (work / '.gitignore').write_text('ignored/\n')

    text = run('file-autocomplete', [(0.8, '@pack')], duration=2.0)
    check('@file suggestions', 'packages/' in text and 'package.json' in text, text[-2500:])
    check('@file suggestions exclude ignored', 'package-secret' not in text, text[-2500:])
    check('@file suggestion descriptions', 'packages/readme.md' not in text, text[-2500:])

    text = run('file-autocomplete-ignored', [(0.8, '@secret')], duration=2.0)
    check('@file ignored query', 'package-secret' not in text, text[-2500:])

    text = run('file-autocomplete-enter', [(0.8, '@pack'), (1.1, '\r')], duration=2.0)
    check('@file enter accepts selection', '@packages/' in text, text[-2000:])

    text = run('file-autocomplete-deep', [(0.8, '@pack'), (1.1, '\t'), (1.5, 're'),
                                         (1.9, '\t')], duration=2.6)
    check('@file directory continuation', '@packages/readme.md' in text, text[-2000:])

    text = run('file-autocomplete-navigate', [(0.8, '@pack'), (1.1, '\x1b[B'),
                                             (1.4, '\t')], duration=2.2)
    check('@file arrow navigation', '@package.json ' in text, text[-2000:])

    text = run('file-autocomplete-quoted-deep',
               [(0.8, '@"pack'), (1.1, '\t'), (1.5, 're'), (1.9, '\t')],
               duration=2.7)
    check('@file quoted directory continuation',
          '@"packages/readme.md"' in text and '@""' not in text, text[-2500:])

    (work / 'quoted').mkdir()
    (work / 'quoted' / 'space file.txt').write_text('quoted\n')
    text = run('file-autocomplete-quoted-space',
               [(0.8, '@quoted/sp'), (1.1, '\t')], duration=2.0)
    check('@file quoted path with spaces', '@"quoted/space file.txt"' in text, text[-2000:])


    search_steps = [(0.8, '!echo SEARCHME\r'), (1.5, '\x06'), (1.8, 'SEARCHME')]
    text = run('transcript-search', search_steps, duration=2.5)
    check('transcript search panel', 'Search transcript' in text and '> SEARCHME' in text, text[-2500:])
    check('transcript search matches', '1/2' in text and '$ echo SEARCHME' in text, text[-2500:])

    text = run('transcript-search-next',
               search_steps + [(2.1, '\r')], duration=2.8)
    check('transcript search next', '2/2' in text, text[-2500:])

    text = run('transcript-search-highlight', search_steps, duration=2.5, strip=False)
    check('transcript search inline highlight',
          '\x1b[1;7mSEARCHME\x1b[22;27m' in text and
          '\x1b[4mSEARCHME\x1b[24m' in text, repr(text[-2000:]))

    text = run('transcript-search-kitty',
               [(0.8, '!echo SEARCHME\r'), (1.5, '\x1b[102;6u'), (1.8, 'SEARCHME')],
               duration=2.5)
    check('ctrl+shift+f search', 'Search transcript' in text and '1/2' in text, text[-2500:])

    light_border = '38;2;61;142;179'
    text = run('theme-live-query', [], duration=1.6, strip=False, background='light')
    check('live terminal background query applies system theme', light_border in text,
          text[:2000])
    text = run('theme-setting', [], duration=1.5, strip=False, settings={'theme': 'light'})
    check('theme setting applies', light_border in text, text[:2000])

    text = run('theme-flag', [], duration=1.5,
               args=['--no-session', '--use-theme', 'light'],
               strip=False, settings={'theme': 'dark'})
    check('--use-theme overrides setting', light_border in text, text[:2000])

    text = run('theme-switch', [(0.8, '/settings\r'), (1.3, 'Theme'),
                                (1.8, '\x1b[B'), (2.1, '\r')],
               duration=2.8, strip=False)
    check('theme switch at runtime', light_border in text, text[-4000:])
    saved = json.loads((root / 'agent-theme-switch' / 'settings.json').read_text())
    check('theme switch persists', saved.get('theme') == 'light', str(saved))

    custom_agent = root / 'agent-custom-theme'
    (custom_agent / 'themes').mkdir(parents=True)
    custom_theme = {
        'name': 'custom',
        'appearance': 'light',
        'colors': {
            'text': '#112233',
            'muted': '#445566',
            'accent': '#ff00ff',
            'border': '#123456',
            'success': '#00ff00',
            'error': '#ff0000',
            'warning': '#ffff00',
            'userMessageBg': '#0000ff',
            'mdHeading': '#ffff00',
            'mdLink': '#0000ff',
            'mdCode': '#ff00ff',
            'mdCodeBlock': '#00ff00',
        },
    }
    (custom_agent / 'themes' / 'custom.json').write_text(json.dumps(custom_theme))
    custom_border = '38;2;18;52;86'
    text = run('custom-theme', [], duration=1.5, strip=False, agent=custom_agent,
               settings={'theme': 'custom'})
    check('custom theme setting loads', custom_border in text, text[:2000])

    text = run('custom-theme-cycle',
               [(0.8, '/settings\r'), (1.3, 'Theme'), (1.8, '\x1b[B'), (2.1, '\r')],
               duration=2.8, strip=False, agent=custom_agent,
               settings={'theme': 'light/dark'})
    check('custom theme enters settings cycle', custom_border in text, text[-4000:])
    saved = json.loads((custom_agent / 'settings.json').read_text())
    check('custom theme cycle persists', saved.get('theme') == 'custom', str(saved))

    scoped_settings = {'enabledModels': ['openai/gpt-4o', 'openai/gpt-4o-mini']}
    text = run('scoped-models-menu', [(0.8, '/scoped-models\r')], duration=2.0,
               settings=scoped_settings)
    check('scoped models menu', 'Model Configuration' in text and '2/39 models enabled' in text,
          text[-3000:])
    check('scoped models exact ids', '✓ gpt-4o ' in text and '✓ gpt-4o-mini ' in text and
          '✓ gpt-4o-2024-08-06' not in text, text[-3000:])

    text = run('scoped-models-save', [(0.8, '/scoped-models\r'), (1.3, 'gpt-4.1'),
                                      (1.7, '\r'), (2.0, '\x13')],
               duration=2.6, settings=scoped_settings)
    check('scoped models save', 'Model selection saved to settings.' in text, text[-2000:])
    saved = json.loads((root / 'agent-scoped-models-save' / 'settings.json').read_text())
    enabled = saved.get('enabledModels', [])
    check('scoped models persisted', len(enabled) == 3 and 'openai/gpt-4.1' in enabled, str(saved))

    text = run('scoped-models-all', [(0.8, '/scoped-models\r'), (1.3, '\x01'),
                                     (1.6, '\x13')],
               duration=2.3, settings=scoped_settings)
    saved = json.loads((root / 'agent-scoped-models-all' / 'settings.json').read_text())
    check('scoped models enable all removes setting', 'enabledModels' not in saved, str(saved))

    text = run('scoped-models-cycle', [(0.8, '/scoped-models\r'), (1.3, '\x1b'),
                                       (1.6, '\x10')],
               duration=2.2, settings=scoped_settings)
    check('ctrl+p respects scoped models', 'gpt-4o-mini' in text[-800:] and
          'gpt-4o-2024' not in text[-800:], text[-1200:])


    text = run('scoped-models-reorder', [(0.8, '/scoped-models\r'), (1.3, '\x1b[1;3B'),
                                        (1.7, '\x13')],
               duration=2.4, settings=scoped_settings)
    saved = json.loads((root / 'agent-scoped-models-reorder' / 'settings.json').read_text())
    check('scoped models reorder persists',
          saved.get('enabledModels') == ['openai/gpt-4o-mini', 'openai/gpt-4o'], str(saved))

    text = run('scoped-models-startup-order', [], duration=1.6,
               settings={'enabledModels': ['openai/gpt-4o-mini', 'openai/gpt-4o']})
    check('scoped models startup order', 'gpt-4o-mini' in text[-1500:] and
          'gpt-4o-2024' not in text[-1500:], text[-1500:])

    text = run('scoped-models-clear-all', [(0.8, '/scoped-models\r'), (1.3, '\x18'),
                                           (1.7, '\x13')],
               duration=2.4, settings=scoped_settings)
    check('scoped models clear all', '0/39 models enabled' in text, text[-2500:])
    saved = json.loads((root / 'agent-scoped-models-clear-all' / 'settings.json').read_text())
    check('scoped models clear all persists empty list', saved.get('enabledModels') == [], str(saved))

    text = run('scoped-models-toggle-provider',
               [(0.8, '/scoped-models\r'), (1.3, '\x10')], duration=2.1,
               settings={'enabledModels': ['openai/gpt-4o']})
    check('scoped models toggle provider', 'All available models enabled' in text[-2500:],
          text[-2500:])

    unavailable_settings = {'enabledModels': ['openai/gpt-4o', 'openai/missing-model']}
    text = run('scoped-models-unavailable',
               [(0.8, '/scoped-models\r'), (1.5, '\x13')], duration=2.4,
               settings=unavailable_settings)
    check('scoped models unavailable item',
          'missing-model' in text and 'unavailable' in text and
          '1/39 models enabled' in text and '1 unavailable' in text, text[-3000:])
    saved = json.loads((root / 'agent-scoped-models-unavailable' / 'settings.json').read_text())
    check('scoped models unavailable persists',
          saved.get('enabledModels') == ['openai/gpt-4o', 'openai/missing-model'], str(saved))

    kb_scoped_agent = root / 'agent-scoped-models-keybinding'
    kb_scoped_agent.mkdir()
    (kb_scoped_agent / 'keybindings.json').write_text(json.dumps({
        'app.models.clearAll': 'ctrl+y',
    }))
    text = run('scoped-models-keybinding-suppress',
               [(0.8, '/scoped-models\r'), (1.3, '\x18')], duration=2.0,
               agent=kb_scoped_agent, settings=scoped_settings)
    check('scoped models keybinding suppress default',
          '0/39 models enabled' not in text, text[-2000:])
    text = run('scoped-models-keybinding-custom',
               [(0.8, '/scoped-models\r'), (1.3, '\x19')], duration=2.0,
               agent=kb_scoped_agent, settings=scoped_settings)
    check('scoped models keybinding custom clear',
          '0/39 models enabled' in text, text[-2000:])

    tree_agent = root / 'agent-tree'
    tree_agent.mkdir()
    create_session(tree_agent, work, 'tree-session', 'Tree Session', 'printf tree')
    tree_file = next(p for p in tree_agent.rglob('*.jsonl')
                     if '"id":"tree-session"' in p.read_text(errors='replace'))
    tree_lines = tree_file.read_text(errors='replace').splitlines()
    tree_target = json.loads(tree_lines[-1]).get('id')
    with tree_file.open('a') as handle:
        handle.write(json.dumps({'type': 'message',
                                 'message': {'role': 'user', 'content': 'CHILD_TOKEN',
                                             'timestamp': 1767225600000},
                                 'id': 'tree-child-1', 'parentId': tree_target,
                                 'timestamp': '2026-01-01T00:00:00.000Z'}) + '\n')
        handle.write(json.dumps({'type': 'label', 'id': 'tree-label-1',
                                 'parentId': tree_target, 'targetId': tree_target,
                                 'label': 'important',
                                 'timestamp': '2026-01-01T00:00:00.000Z'}) + '\n')
    tree_args = ['--session', str(tree_file)]
    text = run('tree-selector-default', [(0.8, '/tree\r')], duration=2.0,
               args=tree_args, agent=tree_agent)
    check('tree selector default filter',
          'Tree filter' in text and '[all]' not in text and 'model:' not in text,
          text[-4000:])
    text = run('tree-selector-all', [(0.8, '/tree\r'), (1.3, '\x01')], duration=2.2,
               args=tree_args, agent=tree_agent)
    check('tree selector all filter',
          'Tree filter [all]' in text and 'model:' in text and 'name:' in text,
          text[-4000:])
    text = run('tree-selector-cycle', [(0.8, '/tree\r'), (1.3, '\x0f')], duration=2.2,
               args=tree_args, agent=tree_agent)
    check('tree selector filter cycle', 'Tree filter [no-tools]' in text, text[-3000:])
    text = run('tree-selector-labeled', [(0.8, '/tree\r'), (1.3, '\x0c')], duration=2.2,
               args=tree_args, agent=tree_agent)
    check('tree selector labeled filter',
          'Tree filter [labeled]' in text and '[important]' in text, text[-4000:])
    text = run('tree-selector-setting', [(0.8, '/tree\r')], duration=2.0,
               args=tree_args, agent=tree_agent, settings={'treeFilterMode': 'all'})
    check('tree selector setting filter',
          'Tree filter [all]' in text and 'model:' in text, text[-4000:])

    text = run('tree-selector-fold', [(0.8, '/tree\r'), (1.4, '\x1b[1;3D')], duration=2.2,
               args=tree_args, agent=tree_agent, settings={})
    check('tree selector fold hides children', '1 folded' in text[-3000:],
          text[-3000:])
    text = run('tree-selector-unfold',
               [(0.8, '/tree\r'), (1.3, '\x1b[1;3D'), (1.8, '\x1b[1;3C')],
               duration=2.6, args=tree_args, agent=tree_agent, settings={})
    unfold_pos = text.rfind('CHILD_TOKEN')
    check('tree selector unfold shows children',
          unfold_pos >= 0 and 'folded' not in text[unfold_pos:],
          text[-2500:])
    text = run('tree-selector-label-timestamp',
               [(0.8, '/tree\r'), (1.3, '\x1b[116;2u')], duration=2.2,
               args=tree_args, agent=tree_agent, settings={})
    check('tree selector label timestamp',
          '2026-01-01T00:00:00.000Z' in text[-2500:], text[-3000:])

    tree_kb_agent = root / 'agent-tree-keybinding'
    tree_kb_agent.mkdir()
    (tree_kb_agent / 'keybindings.json').write_text(json.dumps({
        'app.tree.filter.all': 'ctrl+y',
    }))
    tree_kb_file = tree_agent.rglob('*.jsonl')
    tree_kb_session = next(tree_kb_file)
    text = run('tree-selector-keybinding-suppress',
               [(0.8, '/tree\r'), (1.3, '\x01')], duration=2.1,
               args=['--session', str(tree_kb_session)], agent=tree_kb_agent)
    check('tree selector keybinding suppress default',
          'Tree filter [all]' not in text, text[-3000:])
    text = run('tree-selector-keybinding-custom',
               [(0.8, '/tree\r'), (1.3, '\x19')], duration=2.1,
               args=['--session', str(tree_kb_session)], agent=tree_kb_agent)
    check('tree selector keybinding custom all',
          'Tree filter [all]' in text and 'model:' in text, text[-4000:])
    text = run('tree-selector-label-edit',
               [(0.8, '/tree\r'), (1.3, '\x1b[108;2u'), (1.6, '\x7f' * 9),
                (2.0, 'newname'), (2.4, '\r')],
               duration=3.1, args=tree_args, agent=tree_agent, settings={})
    check('tree selector label edit',
          'Edit Label' in text and '[newname]' in text[-3000:], text[-4000:])
    check('tree selector label persists',
          '"label":"newname"' in tree_file.read_text(errors='replace'),
          tree_file.read_text(errors='replace')[-400:])
    cross_agent = root / 'agent-cross-project'
    cross_agent.mkdir()
    other_project = root / 'other-project'
    missing_project = root / 'missing-project'
    create_session(cross_agent, other_project, 'other-project', 'Other Project',
                   'printf cross-project-output')
    create_session(cross_agent, missing_project, 'missing-project', 'Missing Project',
                   'printf missing-project-output')
    (other_project / '.pi').mkdir()
    (other_project / '.pi' / 'settings.json').write_text(json.dumps({'theme': 'light'}))
    (missing_project / 'marker.txt').write_text('remove me\n')
    missing_cwd = str(missing_project)
    for child in sorted(missing_project.rglob('*'), reverse=True):
        child.unlink() if child.is_file() else child.rmdir()
    missing_project.rmdir()

    text = run('cross-project-picker',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.7, '\x1b[B'), (2.1, '\r'),
                (2.8, '/session\r')],
               duration=3.5, agent=cross_agent)
    check('session picker current scope', 'Resume Session (Current Folder)' in text and
          'No sessions in current folder. Press Tab to view all.' in text, text[-4000:])
    check('session picker all scope', 'Resume Session (All)' in text and 'Other Project' in text,
          text[-4000:])
    check('cross-project resume cwd', f'Directory: {other_project}' in text and
          'Resumed session.' in text, text[-4000:])

    text = run('cross-project-settings',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.7, '\x1b[B'), (2.1, '\r')],
               duration=2.8, args=['--no-session', '--approve'],
               strip=False, agent=cross_agent)
    check('cross-project settings apply', light_border in text, text[-4000:])

    text = run('cross-project-mouse-wheel',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.7, '\x1b[<65;10;10M'),
                (2.1, '\r'), (2.8, '/session\r')],
               duration=3.5, agent=cross_agent)
    check('mouse wheel moves picker selection', f'Directory: {other_project}' in text,
          text[-4000:])

    text = run('missing-cwd-continue',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.7, '\r'),
                (2.7, '\r'), (3.4, '/session\r')],
               duration=4.1, agent=cross_agent)
    check('missing cwd prompt', 'Session working directory does not exist' in text and
          f'Continue in {work} (asks again next time)' in text and
          f'Fork into {work} (new session ID, original kept)' in text, text[-5000:])
    check('missing cwd continue', f'Resumed session in {work}' in text and
          f'Directory: {work}' in text, text[-5000:])
    check('missing cwd path reported', missing_cwd in text, text[-5000:])

    before_sessions = {path: path.read_text(errors='replace')
                       for path in cross_agent.rglob('*.jsonl')}
    text = run('missing-cwd-fork',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.7, '\r'),
                (2.7, '\x1b[B'), (3.0, '\r')],
               duration=3.7, agent=cross_agent)
    check('missing cwd fork', 'Forked into new session' in text and
          f'in {work}' in text, text[-4000:])
    fork_headers = []
    for path in cross_agent.rglob('*.jsonl'):
        if path in before_sessions and path.read_text(errors='replace') == before_sessions[path]:
            continue
        first = path.read_text(errors='replace').splitlines()[0] if path.exists() else ''
        fork_headers.append(first)
    check('missing cwd fork creates project session', any(
        '"parentSession"' in first and f'"cwd":"{work}"' in first for first in fork_headers),
        str(fork_headers))

    picker_agent = root / 'agent-picker'
    picker_agent.mkdir()
    picker_a = root / 'picker-a'
    picker_b = root / 'picker-b'
    create_session(picker_agent, picker_a, 'picker-alpha', 'Alpha', 'printf alpha')
    create_session(picker_agent, picker_b, 'picker-beta', 'Beta', 'printf beta')
    unnamed_env = dict(base_env)
    unnamed_env['PI_CODING_AGENT_DIR'] = str(picker_agent)
    subprocess.run(
        [binary, '--mode', 'rpc', '--offline', '--session-id', 'picker-unnamed'],
        cwd=str(picker_a), env=unnamed_env,
        input=json.dumps({'id': 'u', 'type': 'bash', 'command': 'printf unnamed'}) + '\n',
        text=True, capture_output=True, timeout=30,
    )

    text = run('session-picker-options',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.6, '\x10'), (2.0, '\x0e'),
                (2.4, '\x13'), (2.8, '\x13')],
               duration=3.4, agent=picker_agent)
    check('session picker path toggle',
          'Path: off' in text and 'Path: on' in text, text[-5000:])
    check('session picker named filter',
          'Name: All' in text and 'Name: Named' in text, text[-5000:])
    check('session picker sort cycle',
          'Sort: Threaded' in text and 'Sort: Recent' in text and
          'Sort: Relevance (type to search)' in text, text[-5000:])

    kb_picker_agent = root / 'agent-picker-keybinding'
    kb_picker_agent.mkdir()
    create_session(kb_picker_agent, picker_a, 'kb-alpha', 'Alpha', 'printf alpha')
    (kb_picker_agent / 'keybindings.json').write_text(json.dumps({
        'app.session.togglePath': 'ctrl+y',
    }))
    text = run('session-picker-keybinding-suppress',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.6, '\x10')], duration=2.1,
               agent=kb_picker_agent)
    check('session picker keybinding suppress default',
          'Path: off' in text and 'Path: on' not in text, text[-2500:])
    text = run('session-picker-keybinding-custom',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.6, '\x19')], duration=2.1,
               agent=kb_picker_agent)
    check('session picker keybinding custom path', 'Path: on' in text, text[-2500:])
    text = run('session-picker-delete-noninvasive',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.6, '\x1b[127;5u')], duration=2.1,
               agent=kb_picker_agent)
    check('session picker delete noninvasive',
          'Delete Session?' in text and 'Delete session file:' in text, text[-2500:])
    text = run('session-picker-delete-noninvasive-query',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.6, 'Alpha'), (1.9, '\x1b[127;5u')],
               duration=2.4, agent=kb_picker_agent)
    check('session picker delete noninvasive ignores query',
          'Delete Session?' not in text, text[-2500:])


    text = run('session-picker-named-only',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.6, '\x0e'), (1.9, 'picker-a'),
                (2.5, '\r'), (3.2, '/session\r')],
               duration=3.9, agent=picker_agent)
    check('session named-only filters unnamed',
          'Session ID: picker-alpha' in text and 'Name: Alpha' in text, text[-4000:])

    text = run('session-picker-search-secondary',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.7, 'picker-b'), (2.4, '\r'),
                (3.1, '/session\r')],
               duration=3.8, agent=picker_agent)
    check('session search matches cwd',
          'Session ID: picker-beta' in text and f'Directory: {picker_b}' in text,
          text[-4000:])

    text = run('session-picker-rename',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.7, 'Alpha'), (2.2, '\x12'),
                (2.6, '2'), (3.0, '\r')],
               duration=3.7, agent=picker_agent)
    check('session rename prompt', 'Rename Session' in text, text[-3000:])
    check('session rename notice', 'Session renamed.' in text, text[-3000:])
    picker_sessions = '\n'.join(p.read_text(errors='replace')
                                for p in picker_agent.rglob('*.jsonl'))
    check('session rename persists', '"name":"Alpha2"' in picker_sessions, picker_sessions[-500:])

    text = run('session-picker-delete-cancel',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.7, 'Beta'), (2.2, '\x04'),
                (2.6, '\x1b')],
               duration=3.3, agent=picker_agent)
    check('session delete cancel',
          'Delete Session?' in text and 'Session deleted.' not in text, text[-3000:])

    beta_files = [p for p in picker_agent.rglob('*.jsonl')
                  if '"id":"picker-beta"' in p.read_text(errors='replace')]
    check('session delete fixture', len(beta_files) == 1, str(beta_files))
    text = run('session-picker-delete',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.7, 'Beta'), (2.2, '\x04'),
                (2.6, '\r')],
               duration=3.3, agent=picker_agent)
    check('session delete confirm',
          'Delete Session?' in text and 'Delete session file:' in text, text[-3000:])
    check('session delete notice', 'Session deleted.' in text, text[-3000:])
    check('session delete removes file', all(not p.exists() for p in beta_files), str(beta_files))

    relevance_agent = root / 'agent-picker-relevance'
    relevance_agent.mkdir()
    create_session(relevance_agent, picker_a, 'picker-beta-old', 'Beta', 'printf beta-old')
    create_session(relevance_agent, picker_a, 'picker-beta-new', 'Beta test', 'printf beta-new')
    text = run('session-picker-relevance',
               [(0.8, '/resume\r'), (1.3, '\t'), (1.6, '\x13'), (1.9, '\x13'),
                (2.3, 'beta'), (2.9, '\r'), (3.6, '/session\r')],
               duration=4.2, agent=relevance_agent)
    check('session relevance sort',
          'Session ID: picker-beta-old' in text and 'Name: Beta' in text, text[-4000:])

    auth_agent = root / 'agent-auth'
    auth_agent.mkdir()
    text = run('auth-login',
               [(0.8, '/login\r'), (1.3, 'anthropic'), (1.8, '\r'),
                (2.2, 'sk-ant-test'), (2.6, '\r'), (3.3, '/model\r'),
                (3.8, 'haiku')],
               duration=4.5, agent=auth_agent)
    check('auth provider selector',
          'Select provider to configure:' in text and 'Anthropic' in text, text[-6000:])
    check('auth key prompt', 'Sign in to Anthropic' in text, text[-5000:])
    check('auth login notice',
          'Saved API key for Anthropic. Credentials saved to' in text, text[-5000:])
    auth_data = json.loads((auth_agent / 'auth.json').read_text())
    check('auth login persists',
          auth_data.get('anthropic', {}).get('type') == 'api_key' and
          auth_data.get('anthropic', {}).get('key') == 'sk-ant-test', str(auth_data))
    auth_mode = stat.S_IMODE((auth_agent / 'auth.json').stat().st_mode)
    check('auth file mode', auth_mode == 0o600, oct(auth_mode))
    check('auth login enables models', 'claude-haiku-4-5' in text, text[-5000:])

    direct_agent = root / 'agent-auth-direct'
    direct_agent.mkdir()
    text = run('auth-login-direct',
               [(0.8, '/login anthropic\r'), (1.4, 'sk-ant-direct'), (1.8, '\r')],
               duration=2.7, agent=direct_agent)
    check('auth direct provider prompt', 'Sign in to Anthropic' in text, text[-3000:])
    direct_data = json.loads((direct_agent / 'auth.json').read_text())
    check('auth direct login persists',
          direct_data.get('anthropic', {}).get('key') == 'sk-ant-direct', str(direct_data))

    text = run('auth-unknown-provider', [(0.8, '/login bogus\r')], duration=1.6,
               agent=root / 'agent-auth-unknown')
    check('auth unknown provider', 'Unknown provider "bogus".' in text, text[-2000:])

    text = run('auth-logout',
               [(0.8, '/logout\r'), (1.4, '\r'), (2.2, '/logout\r')],
               duration=3.0, agent=auth_agent)
    check('auth logout selector', 'Select provider to logout:' in text, text[-5000:])
    check('auth logout notice',
          'Removed stored API key for Anthropic.' in text, text[-5000:])
    auth_data = json.loads((auth_agent / 'auth.json').read_text())
    check('auth logout removes credential', 'anthropic' not in auth_data, str(auth_data))
    check('auth logout empty notice',
          'No stored credentials. Use /login first.' in text, text[-5000:])

    text = run('thinking-save-default',
               [(0.8, '/thinking\r'), (1.3, '\x1b[B'), (1.7, '\x13')],
               duration=2.5)
    check('thinking save notice', 'Saved default thinking level: high' in text, text[-3000:])
    saved = json.loads((root / 'agent-thinking-save-default' / 'settings.json').read_text())
    check('thinking save persists default', saved.get('defaultThinkingLevel') == 'high', str(saved))

    kb_agent = root / 'agent-thinking-keybinding'
    kb_agent.mkdir()
    (kb_agent / 'keybindings.json').write_text(json.dumps({'app.thinking.save': 'ctrl+y'}))
    text = run('thinking-save-keybinding',
               [(0.8, '/thinking\r'), (1.3, '\x1b[B'), (1.7, '\x19')],
               duration=2.5, agent=kb_agent)
    saved = json.loads((kb_agent / 'settings.json').read_text())
    check('thinking save custom keybinding', saved.get('defaultThinkingLevel') == 'high', str(saved))

    suppressed_agent = root / 'agent-thinking-save-suppressed'
    suppressed_agent.mkdir()
    (suppressed_agent / 'keybindings.json').write_text(json.dumps({'app.thinking.save': 'ctrl+y'}))
    text = run('thinking-save-suppressed',
               [(0.8, '/thinking\r'), (1.3, '\x1b[B'), (1.7, '\x13')],
               duration=2.4, agent=suppressed_agent, settings={'defaultThinkingLevel': 'medium'})
    saved = json.loads((suppressed_agent / 'settings.json').read_text())
    check('thinking save overridden default suppressed',
          saved.get('defaultThinkingLevel') == 'medium', str(saved))

    override_agent = root / 'agent-thinking-override'
    override_agent.mkdir()
    (override_agent / 'settings.json').write_text(json.dumps({
        'modelThinkingLevels': {'openai/gpt-6.2-sol': 'high'},
    }))
    text = run('thinking-override-startup', [(0.8, '/thinking\r')], duration=2.2,
               agent=override_agent)
    check('thinking override applies at startup', '✓ high' in text, text[-3000:])

    text = run('model-thinking-settings',
               [(0.8, '/settings\r'), (1.3, 'per model'), (1.8, '\r'),
                (2.3, '\r')],
               duration=3.0)
    check('model thinking overlay title',
          'Default thinking level per model' in text and
          'Thinking level for openai/gpt-6.2-sol: low' in text, text[-4000:])
    check('model thinking applies to active model', 'gpt-6.2-sol • low' in text, text[-4000:])
    saved = json.loads((root / 'agent-model-thinking-settings' / 'settings.json').read_text())
    check('model thinking setting persists',
          saved.get('modelThinkingLevels', {}).get('openai/gpt-6.2-sol') == 'low', str(saved))

    clear_agent = root / 'agent-model-thinking-clear'
    clear_agent.mkdir()
    (clear_agent / 'settings.json').write_text(json.dumps({
        'modelThinkingLevels': {'openai/gpt-6.2-sol': 'high'},
    }))
    text = run('model-thinking-clear',
               [(0.8, '/settings\r'), (1.3, 'per model'), (1.8, '\r'),
                (2.4, '\r'), (2.8, '\r'), (3.2, '\r')],
               duration=3.9, agent=clear_agent)
    saved = json.loads((clear_agent / 'settings.json').read_text())
    check('model thinking override clears',
          'openai/gpt-6.2-sol' not in saved.get('modelThinkingLevels', {}), str(saved))

    switch_agent = root / 'agent-thinking-switch'
    switch_agent.mkdir()
    (switch_agent / 'settings.json').write_text(json.dumps({
        'defaultThinkingLevel': 'low',
        'modelThinkingLevels': {'openai/gpt-6.1-sol': 'high'},
    }))
    text = run('thinking-model-switch',
               [(0.8, '/model openai/gpt-6.1-sol\r'), (1.6, '/model openai/gpt-6.2-sol\r')],
               duration=2.6, agent=switch_agent)
    check('thinking per-model switch', 'gpt-6.1-sol • high' in text, text[-4000:])
    check('thinking default switch', 'gpt-6.2-sol • low' in text, text[-4000:])

    text = run('terminal-protocols', [(0.8, '/quit\r')], duration=1.5, strip=False)
    check('kitty keyboard enables', '\x1b[>7u' in text, text[:2000])
    check('mouse tracking enables', '\x1b[?1000h' in text and '\x1b[?1006h' in text, text[:2000])
    check('terminal protocols restore', '\x1b[<u' in text and '\x1b[?1006l' in text and
          '\x1b[?1000l' in text, text[-2000:])

    keybinding_agent = root / 'agent-keybindings'
    keybinding_agent.mkdir()
    (keybinding_agent / 'keybindings.json').write_text(json.dumps({
        '$schema': 'https://pi.dev/schemas/keybindings.schema.json',
        'app.tools.expand': ['ctrl+y', 'super+s'],
        'app.session.resume': 'ctrl+r',
    }))
    text = run('keybindings-custom',
               [(0.8, '\x19'), (1.3, '\x1b[115;9u'), (1.8, '\x12')],
               duration=2.4, agent=keybinding_agent)
    check('custom keybinding', 'Tool output: expanded' in text, text[-3000:])
    check('super keybinding', 'Tool output: collapsed' in text, text[-3000:])
    check('session action keybinding', 'Resume Session (Current Folder)' in text, text[-3000:])

    text = run('keybindings-suppress', [(0.8, '\x0f')], duration=1.5, agent=keybinding_agent)
    check('keybinding suppresses default', 'Tool output: expanded' not in text, text[-1500:])

    editor_agent = root / 'agent-editor-keybindings'
    editor_agent.mkdir()
    (editor_agent / 'keybindings.json').write_text(json.dumps({
        'tui.editor.cursorLeft': 'ctrl+y',
        'tui.editor.deleteWordForward': 'ctrl+n',
    }))
    text = run('editor-custom-left',
               [(0.8, 'abc'), (1.1, '\x19'), (1.4, 'X')], duration=1.9,
               agent=editor_agent)
    check('editor custom cursor left', text.rstrip().endswith('abXc'), text[-1500:])
    text = run('editor-suppress-left',
               [(0.8, 'abc'), (1.1, '\x1b[D'), (1.4, 'X')], duration=1.9,
               agent=editor_agent)
    check('editor default left suppressed', text.rstrip().endswith('abcX'), text[-1500:])
    text = run('editor-word-left',
               [(0.8, 'foo bar'), (1.1, '\x1b[1;3D'), (1.4, 'X')], duration=2.0,
               agent=editor_agent)
    check('editor word left default', text.rstrip().endswith('foo Xbar'), text[-1500:])
    text = run('editor-delete-word-forward-custom',
               [(0.8, 'foo bar'), (1.1, '\x01'), (1.4, '\x0e'), (1.7, 'X')],
               duration=2.2, agent=editor_agent)
    check('editor custom delete word forward', text.rstrip().endswith('X bar'), text[-1500:])

if failures:
    sys.exit(1)
print('tui e2e tests passed')
