#!/usr/bin/env python3
"""
Scripted versions of the 'To try in the app' list in docs/hitlist.md - the editor runs on its ANSI backend in a pty
and the screen (text + colours) is read back. The editor logic is the one the SDL app runs; what is NOT covered is the
SDL backend itself (its key decoding, its drawing) - those items stay hand checks.

    python3 scripts/handtests/checks.py --exe cmake-build-debug/goatedit            # all (~2.5 min)
    python3 scripts/handtests/checks.py --exe cmake-build-debug/goatedit cmake goto_line
    python3 scripts/handtests/checks.py --list

Each check runs in its own sandbox <tmp>/goatedit-handtests/<name>: its own HOME and XDG dirs (so the user's config,
session and shell history are never read or written) with the work folder inside that HOME (a project root must be
below $HOME). Every check prints what it saw, so a failure can be read without re-running it.
"""
import argparse
import base64
import json
import platform
import re
import shutil
import tempfile
import os
import subprocess
import sys
import time
import traceback

sys.dont_write_bytecode = True        # no __pycache__ in the repo
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from goatpty import (Goat, fresh_dir, ESC, ENTER, BACKSPACE, DOWN, UP, RIGHT, END, HOME, PGDN, SHIFT_DOWN, SHIFT_END,
                     ctrl, alt)

F8, SHIFT_F8, CTRL_F8 = b'\x1b[19~', b'\x1b[19;2~', b'\x1b[19;5~'
SANDBOX_ROOT = os.path.join(tempfile.gettempdir(), 'goatedit-handtests')
CHECKS = []


def check(hitlist):
    def wrap(fn):
        fn.hitlist = hitlist
        CHECKS.append(fn)
        return fn
    return wrap


class Skip(Exception):
    pass


class Notes(list):
    def __call__(self, ok, what):
        self.append(('PASS' if ok else 'FAIL', what))
        return ok

    def info(self, what):
        self.append(('info', what))

    def skip(self, why):
        self.append(('SKIP', why))
        raise Skip()

    @property
    def ok(self):
        return all(s != 'FAIL' for s, _ in self)

    @property
    def skipped(self):
        return any(s == 'SKIP' for s, _ in self)


def sandbox(name):
    sb = fresh_dir(os.path.join(SANDBOX_ROOT, name))
    # Inside the sandbox's HOME: a project root must be below $HOME, and a cwd outside it is moved to $HOME
    work = os.path.join(sb, 'home', 'work')
    os.makedirs(work)
    return sb, work


def trust_claude(sb, folder):
    """Claude Code's own record that it was trusted in 'folder' (the sandbox HOME's ~/.claude.json) - the editor won't
    start the Editor Agent anywhere else: its trust dialog would be answered by the editor's Enter"""
    write(os.path.join(sb, 'home', '.claude.json'),
          '{"projects": {"%s": {"hasTrustDialogAccepted": true}}}\n' % os.path.realpath(folder))


def write(path, data, mode='w', encoding='utf-8'):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if 'b' in mode:
        with open(path, mode) as f:
            f.write(data)
    else:
        with open(path, mode, encoding=encoding) as f:
            f.write(data)


def user_config(sb, text):
    write(os.path.join(sb, 'home', '.config', 'goatedit', 'config.yml'), text)


def git(work, *args):
    env = dict(os.environ, GIT_AUTHOR_NAME='t', GIT_AUTHOR_EMAIL='t@t', GIT_COMMITTER_NAME='t',
               GIT_COMMITTER_EMAIL='t@t', HOME=work)
    return subprocess.run(['git', '-C', work, *args], capture_output=True, env=env)


def modified(g):
    parts = g.status_line().split('|')
    return len(parts) > 2 and parts[2].strip().startswith('*')


# ---------------------------------------------------------------------------------------------------------------
@check('#39 Undo clears the *')
def undo_star(n):
    sb, work = sandbox('undo_star')
    write(os.path.join(work, 'a.txt'), 'hello\nworld\n')
    # Autosave (default 1000 ms) would write the undone text to disk - the * then goes, correctly. Off here.
    user_config(sb, 'main:\n  autosave_timeout_ms: 0\n')
    n.info('autosave off (autosave_timeout_ms: 0) - with autosave on, edit/save/undo is autosaved ~1 s later and the * goes')
    g = Goat(sb, ['a.txt'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        n(not modified(g), f'fresh file: no * ({g.status_line().strip()[:70]})')
        # mistype, undo
        g.send(END, 0.2)
        g.type('x', wait=0.3)
        n(modified(g), 'after typing: *')
        g.send(ctrl('z'), 0.3)
        g.pump(1.5)
        n(not modified(g), f'mistype + undo: * gone after a pause ({g.status_line().strip()[:60]})')
        # a char + backspace
        g.type('y', wait=0.2)
        g.send(BACKSPACE, 0.3)
        g.pump(1.5)
        n(not modified(g), 'char + backspace: * gone after a pause')
        # edit, save, undo: * stays
        g.type('z', wait=0.2)
        g.quick('.s', 0.8)
        n(not modified(g), 'after .s: no *')
        with open(os.path.join(work, 'a.txt')) as f:
            n(f.read().startswith('helloz'), 'saved to disk')
        g.send(alt('e'), 0.3)
        g.send(ctrl('z'), 0.3)
        g.pump(1.5)
        n(modified(g), f'edit, save, undo: * stays ({g.status_line().strip()[:60]})')
        with open(os.path.join(work, 'a.txt')) as f:
            n(f.read().startswith('helloz'), 'and the disk still has the saved edit')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#58 Ctrl+S saves (the Linux keymaps)')
def save_key(n):
    sb, work = sandbox('save_key')
    path = os.path.join(work, 'a.txt')
    write(path, 'hello\n')
    user_config(sb, 'main:\n  autosave_timeout_ms: 0\n')
    g = Goat(sb, ['a.txt'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        g.send(END, 0.2)
        g.type('x', wait=0.3)
        n(modified(g), 'after typing: *')
        g.send(ctrl('s'), 0.8)
        n(not modified(g), f'Ctrl+S in the editor: no * ({g.status_line().strip()[:60]})')
        with open(path) as f:
            n(f.read().startswith('hellox'), 'saved to disk')
        # From the terminal panel: still the active buffer
        g.send(alt('e'), 0.3)
        g.type('y', wait=0.3)
        g.send(alt('t'), 0.5)
        g.send(ctrl('s'), 0.8)
        with open(path) as f:
            n(f.read().startswith('helloxy'), 'Ctrl+S with the terminal focused saves the active buffer')
        # Changed on disk: asks, as '.s' does
        time.sleep(1.1)
        write(path, 'other\n')
        g.send(alt('e'), 1.5)
        g.type('z', wait=0.3)
        g.send(ctrl('s'), 0.8)
        n(g.wait_text('changed on disk', 2.0), 'changed on disk: asks first')
        g.send(ESC, 0.5)
        with open(path) as f:
            n(f.read() == 'other\n', 'Cancel leaves the file as the other program wrote it')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#52 Build messages: F8 / Shift+F8 / the list after a build in the terminal')
def build_messages(n):
    if shutil.which('cc') is None:
        n.skip('no cc')
    sb, work = sandbox('build_messages')
    write(os.path.join(work, 'notes.txt'), 'notes\n')
    # The warning in a function of its own: clang leaves out 'unused variable' in a function with errors
    write(os.path.join(work, 'bad.c'), 'int h(void) {\n    int unused;\n    return 0;\n}\n'
                                       'int f(int a) {\n    return a + nope;\n}\nint g(void) { return 1 }\n')
    g = Goat(sb, ['notes.txt'], cwd=work)
    try:
        g.ready()
        g.send(alt('t'), 0.5)
        # GCC also warns that f() (its return an error) ends without one - not this check's warning
        g.type('cc -Wall -Wno-return-type -c bad.c', wait=0.2)
        g.send(ENTER, 0.3)
        # GCC quotes it 'nope' in typographic quotes, clang in plain ones
        n(g.wait_text('nope', 8), 'the compiler ran in the terminal')
        n(g.wait_text('build: 2 errors, 1 warning', 4), 'when it ends: "build: 2 errors, 1 warning" on the status line')

        def step(key, line, what):
            g.send(key, 0.6)
            said = g.status_line().strip()
            # The place: the status message hides the line number while it shows - wait it out
            g.wait_for(lambda g: 'l: ' in g.status_line(), 6)
            n(what in said and g.cursor_line() == line,
              f'{what!r} at line {line} (status "{said[:80]}", then {g.status_line().strip()[-40:]})')

        step(F8, 6, 'error 1/3')         # the first error, not the warning printed before it
        step(F8, 8, 'error 2/3')
        step(F8, 2, 'warning 3/3')       # the warning after the errors
        step(SHIFT_F8, 8, 'error 2/3')
        g.send(CTRL_F8, 0.8)
        listed = g.wait_text('error    bad.c:6:', 3)
        rows = [r for r, t in enumerate(g.screen.lines()) if 'bad.c:' in t and ('error  ' in t or 'warning  ' in t)]
        texts = [g.screen.text(r) for r in rows]
        n(listed and len(rows) == 3 and 'warning' in texts[-1], f'Ctrl+F8: the list - errors, then the warning ({len(rows)} rows)')
        g.send(ESC, 0.4)
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#52 Build messages: trun\'s test failures - F8 to a failed assert')
def build_messages_trun(n):
    header = next((d for d in ('/usr/local/include', '/usr/include', '/opt/homebrew/include')
                   if os.path.exists(os.path.join(d, 'testinterface.h'))), None)
    if shutil.which('trun') is None or header is None or shutil.which('c++') is None:
        n.skip('no trun (or its testinterface.h, or c++)')
    sb, work = sandbox('build_messages_trun')
    write(os.path.join(work, 'notes.txt'), 'notes\n')
    write(os.path.join(work, 'src', 'test_demo.cpp'),
          '#include <testinterface.h>\nextern "C" {\n'
          'int test_demo(ITesting *t) { return kTR_Pass; }\n'
          'int test_demo_ok(ITesting *t) { TR_ASSERT(t, 1 == 1); return kTR_Pass; }\n'
          'int test_demo_assert(ITesting *t) {\n    int a = 1;\n    TR_ASSERT(t, a == 2);\n    return kTR_Pass;\n}\n'
          'int test_demo_error(ITesting *t) {\n    t->Error(__LINE__, __FILE__, "bad %d", 42);\n    return kTR_Fail;\n}\n'
          '}\n')
    lib = 'libdemo.dylib' if platform.system() == 'Darwin' else 'libdemo.so'
    built = subprocess.run(['c++', '-std=c++17', '-shared', '-fPIC', '-I', header, '-o', lib, 'src/test_demo.cpp'],
                           cwd=work, capture_output=True, text=True)
    if built.returncode != 0:
        n.skip(f'the test library didn\'t build: {built.stderr[:200]}')
    g = Goat(sb, ['notes.txt'], cwd=work)
    try:
        g.ready()
        g.send(alt('t'), 0.5)
        g.type(f'trun --sequential ./{lib}', wait=0.2)
        g.send(ENTER, 0.3)
        n(g.wait_text('Tests Failed', 8), 'trun ran in the terminal')
        n(g.wait_text('build: 2 errors, 0 warnings', 4), 'when it ends: "build: 2 errors, 0 warnings" (each failure once, the summary is a repeat)')
        g.send(F8, 0.6)
        said = g.status_line().strip()
        g.wait_for(lambda g: 'l: ' in g.status_line(), 6)
        n('error 1/2: test_demo_assert: a == 2' in said and g.cursor_line() == 7,
          f'F8: the failed assert, at its line (status "{said[:80]}", line {g.cursor_line()})')
        g.send(F8, 0.6)
        said = g.status_line().strip()
        g.wait_for(lambda g: 'l: ' in g.status_line(), 6)
        n('error 2/2: test_demo_error: bad 42' in said and g.cursor_line() == 11, f'F8: the Error() (status "{said[:80]}")')
        g.send(CTRL_F8, 0.8)
        n(g.wait_text('test_demo.cpp:7', 3), 'Ctrl+F8: the list')
        g.send(ESC, 0.4)
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#53 Terminal tabs: new / switch / close in the lower panel, kept across a restart')
def terminal_tabs(n):
    sb, work = sandbox('terminal_tabs')
    write(os.path.join(work, 'a.txt'), 'x\n')
    new_tab, close_tab = b'\x1b[116;6u', b'\x1b[119;6u'     # Ctrl+Shift+T / W (kitty CSI u)

    def tab_row(g):
        return [l for l in g.screen.lines() if 'Shell | Shell 2' in l]

    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('t'), 0.5)
        n(not tab_row(g), 'one terminal: no tab row')
        g.type('echo first-tab', wait=0.2)
        g.send(ENTER, 0.8)
        g.send(new_tab, 1.5)
        n(g.wait_for(lambda g: tab_row(g), 3), f'Ctrl+Shift+T: a second tab, the row shows: {tab_row(g)}')
        g.type('echo second-tab', wait=0.2)
        g.send(ENTER, 0.8)
        n(g.wait_text('second-tab', 2) and g.screen.find('first-tab') is None, 'the new one is shown, and focused (typing went there)')
        g.send(alt('1'), 0.8)
        n(g.wait_text('first-tab', 2) and g.screen.find('second-tab') is None, 'Alt+1: the first tab again')
        g.send(alt('2'), 0.8)
        n(g.wait_text('second-tab', 2), 'Alt+2: the second')
        n(g.quit(), 'quits')
    finally:
        g.kill()
    sessions = [os.path.join(dp, f) for dp, _, fs in os.walk(os.path.join(work, '.goatedit')) for f in fs if f.endswith('.yml')]
    text = ''.join(open(f).read() for f in sessions)
    n('Shell 2' in text and 'activeTab: 1' in text, f'the session has both tabs, the second shown ({sessions})')

    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        n(g.wait_for(lambda g: tab_row(g), 3), 'restarted: both tabs are back')
        g.send(alt('t'), 0.5)
        g.type('sleep 30', wait=0.2)
        g.send(ENTER, 1.0)
        g.send(close_tab, 1.0)
        n(g.wait_text('A job is running', 2), 'Ctrl+Shift+W with a job running: asks')
        g.send(b'k', 0.8)
        n(tab_row(g), 'Keep it: still two tabs')
        g.send(close_tab, 1.0)
        g.wait_text('A job is running', 2)
        g.send(b'c', 1.5)
        n(g.wait_for(lambda g: not tab_row(g), 3), 'Close: one tab left, no row')
        g.send(close_tab, 0.8)
        n(g.wait_text('The last terminal stays', 2), 'the last one stays')
        g.type('echo still-here', wait=0.2)
        g.send(ENTER, 0.8)
        n(g.wait_text('still-here', 2), 'and still works')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#53 step 4 Configured tabs: panel.tabs, a section that inherits terminal, the promote target')
def agent_tab(n):
    sb, work = sandbox('agent_tab')
    write(os.path.join(work, 'p.sh'), 'echo promoted-$((40+2))\n')
    # A bootstrap's output isn't shown (the prompt comes after it) - what it ran is seen by the files it touches
    user_config(sb, 'panel:\n'
                    '  tabs:\n'
                    '    - name: Shell\n'
                    '    - name: Agent\n'
                    '      config: agent_test\n'
                    'agent_test:\n'
                    '  inherit: terminal\n'
                    '  bootstrap: [ "touch agent-ran" ]\n'
                    '  promote_target: yes\n')
    # A project config never runs a command - in any section
    write(os.path.join(work, '.goatedit', 'config.yml'), 'agent_test:\n  bootstrap: [ "touch project-ran" ]\n')

    def tab_row(g):
        return [l for l in g.screen.lines() if 'Shell | Agent' in l]

    # The folder alone - a project (#23): its config is read, its session written
    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        n(g.wait_for(lambda g: tab_row(g), 3), f'two configured tabs: {tab_row(g)}')
        n(g.wait_for(lambda g: os.path.exists(os.path.join(work, 'agent-ran')), 3), "the Agent tab's own bootstrap ran")
        n(not os.path.exists(os.path.join(work, 'project-ran')), "the project config's bootstrap did not")
        g.send(alt('t'), 0.5)
        g.type('.o p.sh', wait=0.2)
        g.send(ENTER, 1.0)
        g.send(alt('t'), 0.5)
        g.send(alt('2'), 0.8)
        g.type('echo in-$((3*3))-agent', wait=0.2)
        g.send(ENTER, 0.8)
        n(g.wait_text('in-9-agent', 2), 'Alt+2: the Agent tab')
        g.send(alt('1'), 0.8)
        n(g.wait_for(lambda g: g.screen.find('in-9-agent') is None, 2), 'Alt+1: the Shell tab')
        g.send(alt('e'), 0.5)
        g.send(ctrl('enter'), 0.3)
        n(g.wait_text('promoted-42', 4) and g.screen.find('in-9-agent') is not None,
          'Cmd/Ctrl+Enter from the editor: runs in the Agent tab (promote_target), which is shown')
        n(g.quit(), 'quits')
    finally:
        g.kill()
    sessions = [os.path.join(dp, f) for dp, _, fs in os.walk(os.path.join(work, '.goatedit')) for f in fs if f.startswith('session')]
    text = ''.join(open(f).read() for f in sessions)
    n('config: agent_test' in text, f"the session keeps the tab's section ({sessions})")


@check('#77 Landscape: the right panel (panel_right) beside the editor, Alt+T between the panels, homes kept in portrait')
def right_panel(n):
    sb, work = sandbox('right_panel')
    write(os.path.join(work, 'p.sh'), 'echo promoted-$((40+2))\n')
    config = ('main:\n'
              '  layout: {layout}\n'
              'panel:\n'
              '  tabs:\n'
              '    - name: Shell\n'
              'panel_right:\n'
              '  tabs:\n'
              '    - name: Agent\n'
              '      config: agent_test\n'
              'agent_test:\n'
              '  inherit: terminal\n'
              '  promote_target: yes\n')
    user_config(sb, config.format(layout='landscape'))

    def status_row(g):
        return next((r for r in range(g.rows) if 'GoatEdit v' in g.screen.text(r)), -1)

    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        # From the tree: the bottom panel (the one focused last - none yet)
        g.send(alt('t'), 0.5)
        g.type('echo bottom-$((2*3))', wait=0.2)
        g.send(ENTER, 0.8)
        g.send(alt('t'), 0.5)
        g.type('echo right-$((4*4))', wait=0.2)
        g.send(ENTER, 0.8)
        n(g.wait_text('bottom-6', 2) and g.wait_text('right-16', 2), 'both panels shown at once, Alt+T went from one to the other')
        bottom, right, row = g.screen.find('bottom-6'), g.screen.find('right-16'), status_row(g)
        n(right is not None and right[1] >= g.cols // 2 and right[0] < row,
          f'the right panel is on the right, above the status line (at {right}, status row {row})')
        n(bottom is not None and bottom[0] > row and bottom[1] < 10, f'the bottom panel below it (at {bottom})')
        # Out to the editor and back: Alt+T goes to the panel focused last (the right one)
        g.send(alt('e'), 0.4)
        g.send(alt('t'), 0.5)
        g.type('echo again-$((5*5))', wait=0.2)
        g.send(ENTER, 0.8)
        again = g.screen.find('again-25')
        n(again is not None and again[1] >= g.cols // 2, f'Alt+T from the editor: the panel focused last ({again})')
        # Promote: the right panel's target
        g.send(alt('t'), 0.5)
        g.type('.o p.sh', wait=0.2)
        g.send(ENTER, 1.0)
        g.send(alt('e'), 0.4)
        g.send(ctrl('enter'), 0.3)
        n(g.wait_text('promoted-42', 4) and g.screen.find('promoted-42')[1] >= g.cols // 2,
          'Cmd/Ctrl+Enter from the editor: runs in the right panel (promote_target)')
        n(g.quit(), 'quits')
    finally:
        g.kill()
    sessions = [os.path.join(dp, f) for dp, _, fs in os.walk(os.path.join(work, '.goatedit')) for f in fs if f.startswith('session')]
    text = ''.join(open(f).read() for f in sessions)
    n('home: right' in text and 'split.panel_right' in text, f'the session keeps the tab\'s home and the right divide ({sessions})')

    # Portrait: the same session - the Agent tab joins the bottom panel, still homed right
    user_config(sb, config.format(layout='portrait'))
    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        n(g.wait_for(lambda g: any('Shell | Agent' in l for l in g.screen.lines()), 3), 'portrait: both tabs in the bottom panel')
        n(g.quit(), 'quits')
    finally:
        g.kill()
    text = ''.join(open(f).read() for f in sessions)
    n('home: right' in text, 'still homed right after a portrait run')

    # Landscape again: back on the right
    user_config(sb, config.format(layout='landscape'))
    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        n(g.wait_for(lambda g: not any('Shell | Agent' in l for l in g.screen.lines()), 3), 'landscape again: the Agent tab is back on the right')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#77 Layout while running: .layout portrait / landscape keeps the shells, .panel move')
def right_panel_live(n):
    sb, work = sandbox('right_panel_live')
    user_config(sb, 'main:\n'
                    '  layout: landscape\n'
                    'panel:\n'
                    '  tabs:\n'
                    '    - name: Shell\n'
                    'panel_right:\n'
                    '  tabs:\n'
                    '    - name: Agent\n')

    def tab_row(g):
        return [l for l in g.screen.lines() if 'Shell | Agent' in l]

    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('t'), 0.4)
        g.send(alt('t'), 0.4)
        g.type('echo kept-$((7*6))', wait=0.2)
        g.send(ENTER, 0.8)
        kept = g.screen.find('kept-42') if g.wait_text('kept-42', 2) else None
        n(kept is not None and kept[1] >= g.cols // 2, f'typed in the right panel ({kept})')
        g.type('.layout portrait', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_for(lambda g: tab_row(g), 3), f'.layout portrait: the Agent tab joins the bottom panel ({tab_row(g)})')
        g.send(alt('t'), 0.4)
        g.send(alt('2'), 0.8)
        n(g.wait_text('kept-42', 2), 'its shell lived on - the output is still there')
        g.type('.layout landscape', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_for(lambda g: not tab_row(g), 3), '.layout landscape: back on the right')
        kept = g.screen.find('kept-42')
        n(kept is not None and kept[1] >= g.cols // 2, f'with its output ({kept})')
        # The bottom panel was used last (.layout was typed there): Alt+T goes there, again to the right
        g.send(alt('e'), 0.3)
        g.send(alt('t'), 0.4)
        g.send(alt('t'), 0.4)
        g.type('.panel move', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_for(lambda g: tab_row(g), 3), '.panel move from the right panel: the tab moves to the bottom, the right panel goes')
        n(g.quit(), 'quits')
    finally:
        g.kill()
    sessions = [os.path.join(dp, f) for dp, _, fs in os.walk(os.path.join(work, '.goatedit')) for f in fs if f.startswith('session')]
    text = ''.join(open(f).read() for f in sessions)
    n('home: right' not in text and 'Agent' in text, 'the move is kept: the Agent tab is homed at the bottom now')


@check('#77 main.layout: auto - the window\'s shape decides, while it is resized')
def right_panel_auto(n):
    sb, work = sandbox('right_panel_auto')
    user_config(sb, 'main:\n'
                    '  layout: auto\n'
                    'panel_right:\n'
                    '  tabs:\n'
                    '    - name: Agent\n')

    def tab_row(g):
        return [l for l in g.screen.lines() if 'Shell | Agent' in l]

    # 160x40 cells is 2:1 - landscape
    g = Goat(sb, ['.'], cwd=work, skip_user_config=False, rows=40, cols=160)
    try:
        g.ready()
        g.send(alt('t'), 0.4)
        g.send(alt('t'), 0.4)
        g.type('echo auto-$((6*7))', wait=0.2)
        g.send(ENTER, 0.8)
        found = g.screen.find('auto-42') if g.wait_text('auto-42', 2) else None
        n(found is not None and found[1] >= g.cols // 2, f'a wide window starts landscape ({found})')
        # 90x45 is 1:1 - portrait
        g.resize(45, 90, 1.5)
        n(g.wait_for(lambda g: tab_row(g), 3), f'made narrow: portrait, the Agent tab in the bottom panel ({tab_row(g)})')
        g.resize(40, 160, 1.5)
        n(g.wait_for(lambda g: not tab_row(g) and 'GoatEdit v' in g.status_line(), 3), 'wide again: landscape')
        found = g.screen.find('auto-42')
        n(found is not None and found[1] >= g.cols // 2, f'the agent\'s shell lived through it ({found})')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#78 Agent integration: main.ai_integration none (default) / claude, never from a project config; .agent')
def agent_integration(n):
    sb, work = sandbox('agent_integration')

    def agent_lines(g):
        g.send(alt('t'), 0.4)
        g.type('.agent', wait=0.2)
        g.send(ENTER, 1.0)
        g.wait_text('Agent: ', 2)
        return '\n'.join(g.screen.lines())

    # Default: none - and a project config naming one is not used
    write(os.path.join(work, '.goatedit', 'config.yml'), 'main:\n  ai_integration: claude\n')
    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        text = agent_lines(g)
        n('Agent: none' in text, 'default (and a project config saying claude): none')
        n('Question agent' not in text, 'none: nothing that would be started')
        n(g.quit(), 'quits')
    finally:
        g.kill()

    # The user config picks claude: the commands for this project, nothing started
    user_config(sb, 'main:\n  ai_integration: claude\n')
    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        text = agent_lines(g)
        n('Agent: claude' in text, 'user config: claude')
        n('claude --permission-mode dontAsk' in text, 'the question agent is read-only (dontAsk, answers only)')
        n('-work' in text and 'projects' in text, "its transcript folder, named after the project's path")
        n(g.quit(), 'quits')
    finally:
        g.kill()

    # A name there is none of: a start-up notice, none
    user_config(sb, 'main:\n  ai_integration: hal9000\n')
    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        n(g.wait_text("no agent 'hal9000'", 3), 'an unknown name: a notice in the terminal')
        n('Agent: none' in agent_lines(g), 'and none')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#78 Editor Agent: .agent start - its own tab at the bottom, fixed name, banner, not saved')
def editor_agent(n):
    sb, work = sandbox('editor_agent')
    args_file = os.path.join(sb, 'fake-claude-args')
    # A fake 'claude' - first on a PATH that can't reach the real one (agent calls cost money); sh, so no login
    # profile reorders the PATH. It goes full screen and clears it, as the real one does
    fake_bin = os.path.join(sb, 'bin')
    write(os.path.join(fake_bin, 'claude'), '#!/bin/sh\nprintf \'\\033[?1049h\\033[2J\\033[H\'\n'
                                            f'echo "$*" >> \'{args_file}\'\n'
                                            'echo "fake-claude: $*"\nexec cat\n')
    os.chmod(os.path.join(fake_bin, 'claude'), 0o755)
    env = {'PATH': fake_bin + ':/usr/bin:/bin'}
    user_config(sb, "main:\n  ai_integration: claude\nterminal:\n  shell: /bin/sh\n")
    trust_claude(sb, work)

    def tab_row(g):
        return next((l for l in g.screen.lines() if 'Editor Agent' in l and '|' in l), '')

    g = Goat(sb, ['.'], cwd=work, skip_user_config=False, env=env)
    try:
        g.ready()
        g.send(alt('t'), 0.4)
        g.type('.agent start', wait=0.2)
        g.send(ENTER, 1.5)
        n(g.wait_text('fake-claude: --permission-mode dontAsk', 4), 'the agent runs read-only (dontAsk), in its own tab')
        n(g.wait_text("GoatEdit's own agent", 2), 'the banner says whose it is - above the agent, which cleared its screen')
        n('Shell | Editor Agent' in tab_row(g), f'a tab named Editor Agent next to the shell ({tab_row(g)!r})')
        # Back to the shell tab: the editor's answer landed there, not in the agent's input
        g.send(alt('1'), 0.5)
        n(g.wait_text('Editor Agent started', 2), "'.agent start' answered in the shell, not in the agent's tab")
        g.type('.agent start', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_text('fake-claude', 2), 'a second .agent start shows the running one')
        n(tab_row(g).count('Editor Agent') == 1, 'still one Editor Agent tab')
        g.send(alt('1'), 0.5)
        n(g.wait_text('runs already', 2), '... and says so')

        # '.agent model': for this session - the running one is started over, in a new conversation
        def agent_args():
            return open(args_file).read().splitlines() if os.path.exists(args_file) else []
        n(len(agent_args()) == 1 and '--model' not in agent_args()[0], f"first the agent's own model ({agent_args()})")
        g.type('.agent model', wait=0.2)
        g.send(ENTER, 0.8)
        n(g.wait_text("Editor Agent's model: the agent's default", 2), '.agent model: which it is')
        g.type('.agent model --print', wait=0.2)
        g.send(ENTER, 0.8)
        n(g.wait_text("is not a model's name", 2), 'an option is not a model')
        g.type('.agent model sonnet', wait=0.2)
        g.send(ENTER, 0.5)
        n(g.wait_for(lambda g: len(agent_args()) == 2, 6), 'started over')
        args = agent_args()
        session = lambda line: line.split('--session-id ')[1].split()[0]
        n(args[-1].endswith('--model sonnet'), f'... with --model sonnet ({args[-1]!r})')
        n(session(args[0]) != session(args[-1]), '... in a new conversation')
        n(tab_row(g).count('Editor Agent') == 1, f'still one Editor Agent tab ({tab_row(g)!r})')
        n(g.wait_text('Editor Agent\'s model: sonnet (this session) - started over', 2), '... said in the shell, which keeps the focus')
        g.type('.agent model sonnet', wait=0.2)
        g.send(ENTER, 0.8)
        n(g.wait_text('it runs with it already', 2) and len(agent_args()) == 2, 'the same again: nothing happens')
        g.type('.agent model default', wait=0.2)
        g.send(ENTER, 0.5)
        n(g.wait_for(lambda g: len(agent_args()) == 3, 6) and '--model' not in agent_args()[-1], f'default: without it again ({agent_args()[-1]!r})')
        n(g.quit(), 'quits')
    finally:
        g.kill()
    sessions = [os.path.join(dp, f) for dp, _, fs in os.walk(os.path.join(work, '.goatedit')) for f in fs if f.startswith('session')]
    text = ''.join(open(f).read() for f in sessions)
    n('Editor Agent' not in text and 'view: editor_agent' not in text, f'the Editor Agent is not in the session ({sessions})')


@check('#82 A shell that ends: the panel says so, Enter starts a new one')
def shell_ended(n):
    sb, work = sandbox('shell_ended')
    fake_bin = os.path.join(sb, 'bin')
    write(os.path.join(fake_bin, 'claude'), '#!/bin/sh\necho "fake-claude: $*"\nexec cat\n')
    os.chmod(os.path.join(fake_bin, 'claude'), 0o755)
    env = {'PATH': fake_bin + ':/usr/bin:/bin'}
    user_config(sb, "main:\n  ai_integration: claude\nterminal:\n  shell: /bin/sh\n  bootstrap: [ \"echo boot-$((1+1))\" ]\n")
    trust_claude(sb, work)
    ended, again = 'the shell ended', 'Enter starts a new one'

    def is_last(g, text):
        rows = [l.strip() for l in g.screen.lines() if l.strip()]
        return bool(rows) and text in rows[-1]

    g = Goat(sb, ['.'], cwd=work, skip_user_config=False, env=env)
    try:
        g.ready()
        g.send(alt('t'), 0.5)
        g.type('exit', wait=0.2)
        g.send(ENTER, 0.5)
        n(g.wait_text(ended, 4) and g.wait_text(again, 1), 'exit: the panel says the shell ended, and how to get one')
        # A dot-command is the editor's, shell or not; a Ctrl chord and Tab have nowhere to go
        g.type('.agent model', wait=0.2)
        g.send(ENTER, 0.8)
        n(g.wait_text("Editor Agent's model", 2), 'a dot-command still runs')
        g.send(b'\x1b[119;5u', 0.3)
        g.send(b'\t', 0.3)
        # What is typed is kept, not run, by the Enter that starts the new shell
        g.type('echo kept-$((40+2))', wait=0.2)
        g.send(ENTER, 2.0)
        n(g.wait_text('boot-2', 3), 'Enter: a new shell, its bootstrap run')
        n(not g.screen.find('kept-42'), '... the typed line not run by it')
        g.send(ENTER, 1.0)
        n(g.wait_text('kept-42', 3), '... the next Enter runs it')
        # A full-screen program goes down with its shell: the screen and the keyboard are the panel's again
        g.type("printf '\\033[?1049h\\033[?1000h\\033[?25l'; kill -9 $$", wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_for(lambda g: is_last(g, ended), 4), 'killed in full screen: said on the normal screen')
        g.send(ENTER, 2.0)
        g.type('echo back-$((40+3))', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_text('back-43', 3), '... and a new one works')
        # readline had the line
        g.type('exi', wait=0.2)
        g.send(b'\x1b[117;5u', 0.4)
        g.type('exit', wait=0.4)
        g.send(ENTER, 1.0)
        n(g.wait_for(lambda g: is_last(g, ended), 4), 'exit typed in readline: said')
        g.send(ENTER, 2.0)
        g.type('echo fine-$((40+4))', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_text('fine-44', 3), '... and the line is the editor\'s again')

        # The Editor Agent's: not by Enter (its conversation is over) - '.agent start' replaces it
        g.type('.agent start', wait=0.2)
        g.send(ENTER, 2.0)
        n(g.wait_text('fake-claude', 3), 'the Editor Agent runs')
        g.send(b'\x03', 0.8)
        g.type('exit', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_text(ended, 4) and g.wait_text("'.agent start'", 1), 'its shell ended: it names .agent start')
        g.send(ENTER, 1.0)
        n(not g.screen.find(again), '... Enter starts nothing')
        g.send(alt('1'), 0.5)
        g.type('.agent start', wait=0.2)
        g.send(ENTER, 2.5)
        n(g.wait_for(lambda g: g.screen.find('fake-claude') and not g.screen.find(ended), 4), '.agent start: a new one, not the dead tab')
        g.send(alt('e'), 0.4)     # Esc in its tab is the agent's
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#78 step 2 .ask: consent, the agent started, the prompt typed in once it settles, the answer opened')
def editor_agent_ask(n):
    sb, work = sandbox('editor_agent_ask')
    # A fake 'claude' (agent calls cost money): reads pastes (?2004), and for a line naming its answer file writes it -
    # as the real one is asked to. It notes its arguments where the check can read them.
    fake_bin = os.path.join(sb, 'bin')
    args_file = os.path.join(sb, 'fake-claude-args')
    write(os.path.join(fake_bin, 'claude'), '#!/bin/sh\n'
          f'echo "$*" > \'{args_file}\'\n'
          'echo "fake-claude: $*"\n'
          'printf \'\\033[?2004h> \'\n'
          'while IFS= read -r line; do\n'
          '  case "$line" in\n'
          '    *"to the file "*)\n'
          '      f=$(printf "%s" "$line" | sed -e "s/.*to the file //" -e "s/ - create or replace.*//")\n'
          '      printf "# Fake answer\\n\\nforty-two\\n" > "$f"\n'
          '      echo "fake-claude wrote it"\n'
          '      printf "> ";;\n'
          '  esac\n'
          'done\n')
    os.chmod(os.path.join(fake_bin, 'claude'), 0o755)
    env = {'PATH': fake_bin + ':/usr/bin:/bin'}
    user_config(sb, "main:\n  ai_integration: claude\n  ai_settle_ms: 500\nterminal:\n  shell: /bin/sh\n")
    qa = os.path.join(work, '.goatedit', 'agent_qa')

    def qa_files(prefix):
        return sorted(f for f in os.listdir(qa) if f.startswith(prefix)) if os.path.isdir(qa) else []

    g = Goat(sb, ['.'], cwd=work, skip_user_config=False, env=env)
    try:
        g.ready()
        g.send(alt('t'), 0.4)
        # A folder Claude hasn't been trusted in: refused - its trust dialog would get the editor's Enter
        g.type('.ask what is this', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_text("isn't trusted", 3), "an untrusted folder: refused, no modal")
        n(not os.path.exists(args_file), '... and nothing started')
        trust_claude(sb, work)
        # Declined: nothing written, nothing started
        g.type('.ask what is this', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_text('To the Editor Agent', 3), 'a consent modal')
        n(g.wait_text('it is started first', 1), '... saying the agent is started first')
        g.send(b'c', 0.8)
        n(g.wait_text('Not asked', 2), 'Cancel: not asked')
        n(qa_files('q_') == [] and not os.path.exists(args_file), 'nothing written, no agent started')

        g.type('.ask why is the sky blue', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_text('To the Editor Agent', 3), 'the modal again')
        text = '\n'.join(g.screen.lines())
        n('why is the sky blue' in text and 'no other file' in text, 'it shows the prompt, word for word')
        g.send(b's', 0.5)
        n(g.wait_text('forty-two', 12), 'the answer is opened')
        n(g.wait_text('EA: idle', 4), f"the status line: EA: idle ({[l for l in g.screen.lines() if 'EA:' in l]})")
        qs, ans = qa_files('q_'), qa_files('a_')
        n(len(qs) == 1 and len(ans) == 1 and qs[0][2:] == ans[0][2:], f'one q_/a_ pair with one id ({qs}, {ans})')
        qtext = open(os.path.join(qa, qs[0])).read() if qs else ''
        args = open(args_file).read() if os.path.exists(args_file) else ''
        n('# Question\n\nwhy is the sky blue' in qtext, 'the question file holds the question')
        session = next((l.split(': ', 1)[1] for l in qtext.splitlines() if l.startswith('session: ')), '?')
        n(f'--session-id {session}' in args, f'the agent runs in the conversation the question names ({session})')
        n('--permission-mode dontAsk' in args and '/.goatedit/agent_qa/a_*' in args, f'read-only, answers only ({args.strip()})')
        n(g.quit(), 'quits')
    finally:
        g.kill()


def fake_answering_claude(sb):
    """A fake 'claude' (agent calls cost money): reads pastes (?2004), and for a line naming its answer file writes it"""
    fake_bin = os.path.join(sb, 'bin')
    write(os.path.join(fake_bin, 'claude'), '#!/bin/sh\n'
          'echo "fake-claude: $*"\n'
          'printf \'\\033[?2004h> \'\n'
          'while IFS= read -r line; do\n'
          '  case "$line" in\n'
          '    *"to the file "*)\n'
          '      f=$(printf "%s" "$line" | sed -e "s/.*to the file //" -e "s/ - create or replace.*//")\n'
          '      printf "# Fake answer\\n\\nforty-two\\n" > "$f"\n'
          '      echo "fake-claude wrote it"\n'
          '      printf "> ";;\n'
          '  esac\n'
          'done\n')
    os.chmod(os.path.join(fake_bin, 'claude'), 0o755)
    return {'PATH': fake_bin + ':/usr/bin:/bin'}


@check('#78 step 3 .ask <template>: the tools run first, their output in the prompt you OK; list, a failing tool')
def editor_agent_template(n):
    sb, work = sandbox('editor_agent_template')
    env = fake_answering_claude(sb)
    user_config(sb, "main:\n  ai_integration: claude\n  autosave_timeout_ms: 0\n  ai_settle_ms: 500\nterminal:\n  shell: /bin/sh\n")
    trust_claude(sb, work)
    # A repository with a reason on record: the commit names #42
    write(os.path.join(work, 'hello.c'), 'int main() {\n    return 0;\n}\n')
    git(work, 'init', '-q', '-b', 'main')
    git(work, 'add', 'hello.c')
    git(work, 'commit', '-q', '-m', '#42 hello: the smallest program that builds\n\nKept as the build smoke test.')
    # A user template whose tool fails, and a user tool that shadows nothing
    user_dir = os.path.join(sb, 'home', '.config', 'goatedit')
    write(os.path.join(user_dir, 'tools', 'broken.py'), 'import sys\nprint("it broke", file=sys.stderr)\nsys.exit(3)\n')
    write(os.path.join(user_dir, 'questions', 'broken.md'), '---\nname: broken\ntools:\n  out: broken.py\n---\n{tool:out}\n')
    qa = os.path.join(work, '.goatedit', 'agent_qa')

    def qa_files(prefix):
        return sorted(f for f in os.listdir(qa) if f.startswith(prefix)) if os.path.isdir(qa) else []

    g = Goat(sb, ['hello.c'], cwd=work, skip_user_config=False, env=env)
    try:
        g.ready()
        g.send(alt('t'), 0.4)
        g.type('.ask list', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_text('Why is this line here?', 3), '.ask list: why')
        n(g.wait_text('.ask structure [git revision', 1), '... structure, with what its argument is')
        n(g.wait_text('broken', 1), "... and the user's own")

        # The failing tool: a notice, no modal, nothing written
        g.type('.ask broken', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_text('broken.py failed (exit 3): it broke', 4), 'a failing tool: what it said, nothing asked')
        n(qa_files('q_') == [], '... nothing written')

        # More words than the template takes: a free question, no tools
        g.type('.ask why is the sky blue', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_text('To the Editor Agent', 3), "'.ask why is the sky blue': the free-text modal")
        n('why is the sky blue' in '\n'.join(g.screen.lines()), '... with the question as typed')
        g.send(b'c', 0.8)

        # With unsaved changes the consent says the files are read as saved
        g.send(alt('e'), 0.4)
        g.type('x', wait=0.4)
        g.send(alt('t'), 0.4)
        g.type('.ask why', wait=0.2)
        g.send(ENTER, 0.5)
        n(g.wait_text('Read as last saved - unsaved: hello.c', 6), 'unsaved changes: said in the consent')
        g.send(b'c', 0.8)
        g.send(alt('e'), 0.4)
        g.send(b'\x7f', 0.4)
        g.send(alt('t'), 0.4)

        # 'why' on line 1 of hello.c: the chain gathered, shown in the modal, sent, answered
        g.type('.ask why', wait=0.2)
        g.send(ENTER, 0.5)
        n(g.wait_text('To the Editor Agent', 6), "'.ask why': the modal, once the tool has run")
        text = '\n'.join(g.screen.lines())
        n('Why is line 1 of `hello.c` here?' in text, 'the prompt names the caret\'s file and line')
        n('#42 hello: the smallest program' in text, "the tool's output is in it - the commit and its #N")
        # Send / Cancel above the prompt, under the header - a prompt taller than the screen can't hide them
        lines = g.screen.lines()
        row = lambda needle: next((i for i, l in enumerate(lines) if needle in l), -1)
        n(0 <= row('Kept with its answer') < row('[S]end') < row('Why is line 1'),
          f"header, then Send / Cancel, then the prompt (rows {row('Kept with its answer')}, {row('[S]end')}, {row('Why is line 1')})")
        n('─' in lines[row('[S]end') + 1], 'a rule between the choices and the prompt')
        g.send(b's', 0.1)
        # While it answers the status line moves: the dot sweeping, the seconds
        deadline, seen = time.time() + 12, ''      # the agent is started first
        while time.time() < deadline and not seen:
            seen = next((l for l in g.screen.lines() if 'EA:' in l and '●' in l and 'answering' in l), '')
            g.pump(0.1)
        n(seen != '', f'EA: answering, with the indicator ({seen.strip()[-40:]!r})')
        n(g.wait_text('forty-two', 12), 'the answer is opened')
        qs = qa_files('q_')
        qtext = open(os.path.join(qa, qs[0])).read() if qs else ''
        n('template: why\nargs: hello.c:1\n' in qtext, f'the question file says which template, about what ({qs})')
        n('Kept as the build smoke test.' in qtext, '... and holds the prompt as sent, the chain included')

        # 'structure': the change in the work tree against the branch point - the scan is the editor's own --dump
        write(os.path.join(work, 'hello.c'), 'struct Greeter { int times; };\nint main() {\n    return 0;\n}\n')
        g.send(alt('t'), 0.4)
        g.type('.ask structure', wait=0.2)
        g.send(ENTER, 0.5)
        n(g.wait_text('To the Editor Agent', 8), "'.ask structure': the modal")
        text = '\n'.join(g.screen.lines())
        n('type-diff' in text and 'the work tree' in text, 'the type-diff against the branch point is in the prompt')
        n('types +1 -0' in text, f"... and it saw the new struct ({[l for l in g.screen.lines() if 'types' in l]})")
        g.send(b'c', 0.8)
        # An untracked file is named, not scanned - it may be no part of the change
        write(os.path.join(work, 'reference.h'), 'struct Borrowed { int times; };\n')
        g.type('.ask structure', wait=0.2)
        g.send(ENTER, 0.5)
        n(g.wait_text('To the Editor Agent', 8), "'.ask structure' with an untracked file: the modal")
        text = '\n'.join(g.screen.lines())
        n('not scanned: 1 untracked' in text and 'reference.h' in text, '... names it')
        n('types +1 -0' in text and 'Borrowed' not in text, '... and leaves its types out')
        n('Read as last saved' not in text, 'nothing unsaved: not a word about it')
        g.send(b'c', 0.8)
        # A type name where a revision goes: said plainly, not a traceback
        g.type('.ask structure Greeter', wait=0.2)
        g.send(ENTER, 0.5)
        n(g.wait_text("'Greeter' is not a git revision", 6), "'.ask structure Greeter': not a git revision, said plainly")
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#78 step 3 the tools: why.py finds where a copied line came from; typediff.py scans what the build names')
def agent_tools(n):
    sb, work = sandbox('agent_tools')
    tools = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'Assets', 'Resources', 'Tools')

    def tool(name, *args):
        run = subprocess.run([sys.executable, os.path.join(tools, name), *args], capture_output=True, text=True, cwd=work)
        return run.stdout + run.stderr

    def commit(message, *paths):
        git(work, 'add', *paths)
        git(work, 'commit', '-q', '-m', message)

    line = 'int scaled = value * kSubPixelOne;'
    write(os.path.join(work, 'CMakeLists.txt'), 'add_executable(app old.c)\n')
    write(os.path.join(work, 'notes.md'), f'Plan: `{line}`\n')
    git(work, 'init', '-q', '-b', 'main')
    commit('plan', 'CMakeLists.txt', 'notes.md')
    write(os.path.join(work, 'old.c'), f'{line}\n')
    commit('the first draft\n\nFour bits are enough.', 'old.c')
    write(os.path.join(work, 'copy.c'), f'{line}\nreturn;\nint unrelated_and_new_here = 1;\n')
    commit('a copy of it', 'copy.c')
    out = tool('why.py', 'copy.c:1')
    n('a copy of it' in out, 'why: the blamed commit')
    n('origin  the same text was first committed in' in out and 'the first draft' in out and '| Four bits are enough.' in out,
      'why: where the text was first committed, and why - not the .md that quotes it')
    n('there in old.c' in out, '... in which file')
    n('origin' not in tool('why.py', 'copy.c:2'), 'a short line: not searched')
    n('origin  this commit' in tool('why.py', 'copy.c:3'), "a line that is new in its commit: said so")
    for i in range(21):
        write(os.path.join(work, 'many', f'm{i}.c'), f'{line}\n')
    commit('everywhere', 'many')
    n('origin  not searched: the same line is in 23 files' in tool('why.py', 'copy.c:1'), 'a line in many files: not searched')

    # Untracked: named in a tracked build file (root, its own folder, a variable), the header next to one, a comment only, none
    write(os.path.join(work, 'CMakeLists.txt'), 'add_executable(app old.c src/panel.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/var.cpp)\n'
                                                '# src/commented.cpp is not built\nadd_subdirectory(sub)\n')
    write(os.path.join(work, 'sub', 'CMakeLists.txt'), 'add_library(sub inner.cpp)\n')
    git(work, 'add', 'sub/CMakeLists.txt')
    for path in ('src/panel.cpp', 'src/panel.h', 'src/var.cpp', 'src/commented.cpp', 'sub/inner.cpp', 'inner.cpp', 'ref/panel.cpp'):
        write(os.path.join(work, path), 'struct S_' + path.replace('/', '_').replace('.', '_') + ' { int x; };\n')
    out = tool('typediff.py', '--goatedit', Goat.EXE, 'HEAD')
    for path in ('src/panel.cpp', 'src/panel.h', 'src/var.cpp', 'sub/inner.cpp'):
        n('S_' + path.replace('/', '_').replace('.', '_') in out, f'scanned: {path}')
    for path in ('src/commented.cpp', 'inner.cpp', 'ref/panel.cpp'):
        n(re.search(r'S_' + path.replace('/', '_').replace('.', '_') + r'\b', out) is None, f'not scanned: {path}')
    n('untracked but named in a build file' in out and 'not scanned: 3 untracked' in out, f'and says which is which\n{out[:900]}')


# --- The real agent: opt-in only (--real-agent), never in the default run - each question costs the user's tokens ---
REAL_AGENT = {'enabled': False, 'model': ''}
# Automated questions to the real agent: at most this many per hour, over all runs (the user's rule, 2026-11-24)
REAL_AGENT_PER_HOUR = 25
REAL_AGENT_LEDGER = os.path.expanduser('~/.cache/goatedit-handtests/real-agent-ledger')


def real_agent_budget():
    """Questions left this hour - the ledger holds one time per question sent, over all runs"""
    now = time.time()
    try:
        with open(REAL_AGENT_LEDGER) as f:
            times = [float(l) for l in f if l.strip()]
    except OSError:
        times = []
    return REAL_AGENT_PER_HOUR - sum(1 for t in times if now - t < 3600)


def real_agent_spend():
    os.makedirs(os.path.dirname(REAL_AGENT_LEDGER), exist_ok=True)
    with open(REAL_AGENT_LEDGER, 'a') as f:
        f.write(f'{time.time()}\n')


def real_trusted(folder):
    """The user's own Claude Code has been trusted in 'folder' (either spelling of the path)"""
    try:
        with open(os.path.expanduser('~/.claude.json')) as f:
            projects = json.load(f).get('projects', {})
    except (OSError, ValueError):
        return False
    return any(projects.get(p, {}).get('hasTrustDialogAccepted') for p in {folder, os.path.realpath(folder)})


@check('#78 step 2 .ask with the REAL agent (--real-agent): two questions, what each cost - opt-in, 25/hour')
def real_agent_ask(n):
    if not REAL_AGENT['enabled']:
        n.skip('the real agent only with --real-agent (each question costs tokens)')
    questions = ['What does hello.c print? Answer in one line.',
                 'Which function in hello.c runs first? Answer in one line.']
    left = real_agent_budget()
    if left < len(questions):
        n.skip(f'the hour\'s budget is spent: {left} of {REAL_AGENT_PER_HOUR} left ({REAL_AGENT_LEDGER})')
    real = shutil.which('claude') or shutil.which('claude', path=os.path.expanduser('~/.local/bin'))
    if real is None:
        n.skip('no claude installed (or its link dangles - see below)')
    if os.path.realpath(real).startswith(os.path.realpath(tempfile.gettempdir())):
        n.skip(f'{real} points into a temp folder ({os.path.realpath(real)}) - an earlier check re-linked it; '
               f'point it back at ~/.local/share/claude/versions/<version>')
    # The same path every run (the sandbox is wiped, not moved), so the user trusts it once
    sb, work = sandbox('real_agent_ask')
    if not real_trusted(work):
        n.skip(f"Claude Code isn't trusted in {work} - run 'claude' there once, accept, quit; then again")
    write(os.path.join(work, 'hello.c'), '#include <stdio.h>\nint main(void) {\n    printf("hello, goat\\n");\n    return 0;\n}\n')
    # The real claude with the user's HOME (their login and its trust record); the editor's HOME stays the sandbox's,
    # with the user's transcripts linked in so the editor can read what each question cost
    # The sandbox's XDG_* must not reach it: with XDG_DATA_HOME in the sandbox, its self-installer put a copy there and
    # re-linked the user's ~/.local/bin/claude to it - dangling once the sandbox was wiped. The user's own XDG settings
    # (or none), and no auto-update from a check.
    fake_bin = os.path.join(sb, 'bin')
    xdg = ''.join(f"{k}='{os.environ[k]}' " if k in os.environ else f'-u {k} '
                  for k in ('XDG_CONFIG_HOME', 'XDG_STATE_HOME', 'XDG_DATA_HOME', 'XDG_CACHE_HOME'))
    write(os.path.join(fake_bin, 'claude'),
          f'#!/bin/sh\nexec env {xdg}HOME=\'{os.path.expanduser("~")}\' DISABLE_AUTOUPDATER=1 \'{real}\' "$@"\n')
    os.chmod(os.path.join(fake_bin, 'claude'), 0o755)
    os.symlink(os.path.expanduser('~/.claude'), os.path.join(sb, 'home', '.claude'))
    trust_claude(sb, work)
    model = f"\n  ai_model: {REAL_AGENT['model']}" if REAL_AGENT['model'] else ''
    user_config(sb, f"main:\n  ai_integration: claude{model}\nterminal:\n  shell: /bin/sh\n")
    qa = os.path.join(work, '.goatedit', 'agent_qa')
    env = {'PATH': fake_bin + ':/usr/bin:/bin'}

    g = Goat(sb, ['.'], cwd=work, skip_user_config=False, env=env)
    try:
        g.ready()
        g.send(alt('t'), 0.4)
        for i, question in enumerate(questions):
            g.type('.ask ' + question, wait=0.2)
            g.send(ENTER, 1.0)
            if not n(g.wait_text('To the Editor Agent', 3), f'question {i + 1}: the consent modal'):
                break
            real_agent_spend()
            g.send(b's', 0.5)
            # Stop on anything unexpected: no answer within two minutes is reported, not retried
            seen = []

            def answered(g):
                ea = g.status_line().strip()
                ea = ea[ea.rfind('EA:'):] if 'EA:' in ea else '(no EA)'
                if not seen or seen[-1] != ea:
                    seen.append(ea)
                return len([f for f in os.listdir(qa) if f.startswith('a_')]) > i if os.path.isdir(qa) else False
            if not n(g.wait_for(answered, 120), f'question {i + 1}: answered within 2 minutes (status: {" -> ".join(seen)})'):
                # What the agent's tab shows - its own tab, brought to the front
                g.type('.agent start', wait=0.2)
                g.send(ENTER, 1.5)
                print('--- the screen, the agent tab in front:\n' + '\n'.join(l.rstrip() for l in g.screen.lines()))
                break
            n(g.wait_text('Answered - a_', 30), f'question {i + 1}: opened')
            # The cost follows in the same message - read it once the screen has it all, not mid-redraw
            g.wait_text('cached, out', 3)
            status = next((l for l in g.screen.lines() if 'Answered - ' in l), '').strip()
            n('cached' in status, f'question {i + 1}: what it cost: {status}')
            g.send(alt('t'), 0.4)
        n(g.quit(10), 'quits')
    finally:
        g.kill()
    for name in sorted(os.listdir(qa)) if os.path.isdir(qa) else []:
        print(f'--- {name}\n' + open(os.path.join(qa, name)).read())


@check('#53 step 5 Messages tab: the build list kept open in the lower panel')
def messages_tab(n):
    if shutil.which('cc') is None:
        n.skip('no cc')
    sb, work = sandbox('messages_tab')
    write(os.path.join(work, 'notes.txt'), 'notes\n')
    write(os.path.join(work, 'bad.c'), 'int h(void) {\n    int unused;\n    return 0;\n}\n'
                                       'int f(int a) {\n    return a + nope;\n}\nint g(void) { return 1 }\n')
    user_config(sb, 'panel:\n  tabs:\n    - name: Shell\n    - view: messages\n')
    close_tab = b'\x1b[119;6u'     # Ctrl+Shift+W

    def tab_row(g):
        return next((l.strip() for l in g.screen.lines() if l.strip().startswith('Shell | Messages')), None)

    g = Goat(sb, ['notes.txt'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        n(g.wait_for(lambda g: tab_row(g) == 'Shell | Messages', 3), f'a Shell and a Messages tab: {tab_row(g)!r}')
        g.send(alt('t'), 0.5)
        g.type('cc -Wall -Wno-return-type -c bad.c', wait=0.2)
        g.send(ENTER, 0.3)
        n(g.wait_text('build: 2 errors, 1 warning', 8), 'the build ran and ended')
        n(g.wait_for(lambda g: tab_row(g) == 'Shell | Messages (3)', 2), f'the label counts: {tab_row(g)!r}')
        g.send(alt('e'), 0.5)
        g.send(CTRL_F8, 0.8)
        listed = g.wait_text('error    bad.c:6:', 3)
        rows = [t for t in g.screen.lines() if 'bad.c:' in t and ('error  ' in t or 'warning  ' in t)]
        n(listed and len(rows) == 3 and 'warning' in rows[-1],
          f'Ctrl+F8: the Messages tab - errors, then the warning ({len(rows)} rows)')
        n(g.screen.find('Filter:') is None, 'not the modal')
        n(code_under(g, 'error    bad.c:6:', 'return a + nope;'), 'the code it points at on the line under it')
        g.send(DOWN, 0.3)
        g.send(ENTER, 0.6)
        said = g.status_line().strip()
        g.wait_for(lambda g: 'l: ' in g.status_line(), 6)
        # The keys went to the tab - it has the focus
        n('error 2/3' in said and g.cursor_line() == 8,
          f'Down, Enter: the second error, in the editor ("{said[:60]}", line {g.cursor_line()})')
        g.send(F8, 0.6)
        g.wait_for(lambda g: 'l: ' in g.status_line(), 6)
        n(g.cursor_line() == 2, f'F8 goes on from there: the warning (line {g.cursor_line()})')
        g.send(CTRL_F8, 0.8)
        g.send(close_tab, 0.8)
        n(g.wait_for(lambda g: tab_row(g) is None, 2), 'Ctrl+Shift+W in the Messages tab closes it')
        n(g.screen.find('notes') is not None, "and not the editor's file")
        g.send(alt('e'), 0.5)
        g.send(CTRL_F8, 0.8)
        n(g.wait_text('Filter:', 2), 'no Messages tab: Ctrl+F8 shows the list as a modal')
        n(code_under(g, 'error    bad.c:6:', 'return a + nope;'), 'the modal has the code under each message too')
        g.send(ESC, 0.4)
        n(g.quit(), 'quits')
    finally:
        g.kill()


def code_under(g, row_text, code):
    """True when the row after the one holding 'row_text' holds 'code' - a build message's source line"""
    r = g.screen.find(row_text)
    return (r is not None) and (r[0] + 1 < g.rows) and (code in g.screen.text(r[0] + 1))


def gutter_colour(g, line):
    """fg of line 'line''s number in the editor's gutter, None when it isn't shown"""
    for r, num, _ in g.editor_rows():
        if num == line:
            t = g.screen.text(r)
            return g.screen.colour_of(r, str(line), t.find('│'))
    return None


@check('#16 Text encodings')
def latin1(n):
    sb, work = sandbox('latin1')
    git(work, 'init', '-q')
    write(os.path.join(work, 'l1.txt'), 'Räksmörgås\nåäö ÅÄÖ\nplain line\n'.encode('cp1252'), 'wb')
    git(work, 'add', '.')
    git(work, 'commit', '-qm', 'x')
    g = Goat(sb, ['l1.txt'], cwd=work)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        n(g.screen.find('Räksmörgås') is not None and g.screen.find('åäö ÅÄÖ') is not None, 'å/ä/ö shown right')
        n('cp1252' in g.status_line(), f'status line says cp1252 ({g.status_line().strip()[:70]})')
        g.send(DOWN, 0.1)
        g.send(DOWN, 0.1)
        g.send(END, 0.1)
        g.type(' edited', wait=0.3)
        g.quick('.s', 1.0)
        n(g.quit(), 'quits')
    finally:
        g.kill()
    diff = git(work, 'diff', '-U0', '--no-color').stdout.decode('latin-1')
    changed = [l for l in diff.splitlines() if l[:1] in '+-' and not l.startswith(('+++', '---'))]
    n(changed == ['-plain line', '+plain line edited'], f'git diff shows only the edit: {changed}')
    with open(os.path.join(work, 'l1.txt'), 'rb') as f:
        data = f.read()
    n(data.startswith('Räksmörgås\nåäö ÅÄÖ\n'.encode('cp1252')), 'still cp1252 bytes on disk')


@check('#83 Trailing white space: untouched lines saved as read, an edited line trimmed in the file')
def trailing_whitespace(n):
    sb, work = sandbox('trailing_whitespace')
    user_config(sb, 'main:\n  autosave_timeout_ms: 0\n')
    path = os.path.join(work, 'a.c')
    write(path, b'keep  \nedit\nmore\t\n', 'wb')

    def read():
        with open(path, 'rb') as f:
            return f.read()

    g = Goat(sb, ['a.c'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        g.send(DOWN, 0.1)
        g.send(END, 0.1)
        g.type('ed  ', wait=0.3)
        g.send(ctrl('s'), 0.8)
        n(read() == b'keep  \nedited\nmore\t\n', f'Ctrl+S: the other lines as read, the edited one trimmed ({read()!r})')
        g.type('x', wait=0.3)
        g.send(ctrl('s'), 0.8)
        n(read() == b'keep  \nedited  x\nmore\t\n', f'typing on: the space before the next word kept ({read()!r})')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#85 A file changed on disk: a bar over the text - merged apart from your edits, a conflict until ended, a silent reload for a while')
def disk_change_bar(n):
    sb, work = sandbox('disk_change_bar')
    user_config(sb, 'main:\n  autosave_timeout_ms: 0\n')
    path = os.path.join(work, 'a.txt')
    stamp = [time.time()]

    def rewrite(text):
        # Another program, later by the clock - the same second and size would look unchanged
        write(path, text)
        stamp[0] += 2
        os.utime(path, (stamp[0], stamp[0]))

    rewrite('one\ntwo\nthree\n')
    # The folder as the project: its monitor sees the rewrite
    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.quick('.o a.txt', 1.0)
        n(not g.screen.find('changed on disk'), 'nothing to say: no bar')
        g.send(alt('e'), 0.5)
        g.send(END, 0.1)
        g.type('!', wait=0.3)
        # Way C (#85): their change apart from mine is merged in - said calmly
        rewrite('one\nTWO\nthree\n')
        n(g.wait_text("Merged 'a.txt'", 6.0), 'unsaved edits + their change apart from them: merged, said')
        n(g.screen.find('line 2 theirs'), 'with their lines')
        n(g.screen.find('TWO') and g.screen.find('one!'), 'both changes in the buffer')
        # Both change line 1: a conflict, mine kept there
        rewrite('ONE\nTWO\nthree\n')
        n(g.wait_text('you both changed line 1', 6.0), 'both changed the same line: the bar says where')
        n(g.screen.find('.take theirs') and g.screen.find('.s!'), 'and what to do')
        n(any(name.endswith('[!]') for name in tree_names(g)), f'the tree marks the file ({tree_names(g)})')
        g.quick('.take theirs', 1.0)
        n(g.wait_for(lambda g: not g.screen.find('both changed'), 3.0), '.take theirs: the bar goes')
        n(g.screen.find('ONE') and not g.screen.find('one!'), 'and line 1 is theirs')
        # Again, and keep mine
        g.send(alt('e'), 0.5)
        g.send(UP, 0.1)
        g.send(UP, 0.1)
        g.send(END, 0.1)
        g.type('?', wait=0.3)
        rewrite('ONE.\nTWO\nthree\n')
        n(g.wait_text('you both changed line 1', 6.0), 'a conflict again')
        g.quick('.s!', 1.0)
        n(g.wait_for(lambda g: not g.screen.find('both changed'), 3.0), '.s! keeps mine: the bar goes')
        with open(path) as f:
            n(f.read().startswith('ONE?'), 'and the file has my edit')
        # No unsaved edits: reloaded, and said - for a while
        rewrite('ONE?\nTWO2\nthree\nfour\n')
        n(g.wait_text("Reloaded 'a.txt'", 6.0), 'a silent reload of the shown file: said')
        n(g.screen.find('lines 2-4 changed'), 'with the lines that changed')
        n(g.wait_for(lambda g: not g.screen.find('Reloaded'), 8.0), 'and gone after a few seconds')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#81 Line endings: kept on save, a mixed file asks, .line_endings converts')
def line_endings(n):
    sb, work = sandbox('line_endings')
    user_config(sb, 'main:\n  autosave_timeout_ms: 0\n  line_endings: unix\n')
    crlf = os.path.join(work, 'crlf.txt')
    mixed = os.path.join(work, 'mixed.txt')
    write(crlf, b'one\r\ntwo\r\n', 'wb')
    write(mixed, b'unix\nwindows\r\nunix\n', 'wb')

    def read(path):
        with open(path, 'rb') as f:
            return f.read()

    g = Goat(sb, ['crlf.txt'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        n('CRLF' in g.status_line(), f'a CRLF file: the status line says CRLF ({g.status_line().strip()[:70]})')
        g.send(END, 0.1)
        g.send(ENTER, 0.1)
        g.type('added', wait=0.3)
        g.quick('.s', 1.0)
        n(read(crlf) == b'one\r\nadded\r\ntwo\r\n', f'Enter in it: the new line is CRLF too ({read(crlf)!r})')
        n(g.quit(), 'quits')
    finally:
        g.kill()

    g = Goat(sb, ['mixed.txt'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        n('Mixed' in g.status_line(), f'a mixed file: the status line says Mixed ({g.status_line().strip()[:70]})')
        g.send(END, 0.1)
        g.type('!', wait=0.3)
        g.quick('.s', 1.0)
        n(g.wait_text('both unix and windows line endings', 2.0), 'its save asks first')
        g.send(ESC, 0.5)
        n(read(mixed) == b'unix\nwindows\r\nunix\n', 'Esc (Cancel): not saved')
        g.quick('.s', 1.0)
        n(g.wait_text('both unix and windows line endings', 2.0), 'asked again after Cancel')
        g.type('k', wait=1.0)
        n(read(mixed) == b'unix!\nwindows\r\nunix\n', f'Keep: each line as it was ({read(mixed)!r})')
        g.send(alt('e'), 0.3)
        g.type('?', wait=0.3)
        g.quick('.s', 1.0)
        n(g.screen.find('both unix and windows') is None, 'Keep is not asked again for this buffer')
        n(read(mixed) == b'unix!?\nwindows\r\nunix\n', 'saved, still mixed')
        g.quick('.line_endings', 0.8)
        n(g.wait_text('Line endings: mixed', 2.0), "'.line_endings' says mixed")
        g.quick('.line_endings windows', 0.8)
        g.quick('.s', 1.0)
        n(read(mixed) == b'unix!?\r\nwindows\r\nunix\r\n', f"'.line_endings windows' + '.s': all CRLF ({read(mixed)!r})")
        n('CRLF' in g.status_line(), 'the status line says CRLF')
        n(g.quit(), 'quits')
    finally:
        g.kill()

    # 'All unix' converts
    write(mixed, b'unix\nwindows\r\nunix\n', 'wb')
    g = Goat(sb, ['mixed.txt'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        g.send(END, 0.1)
        g.type('!', wait=0.3)
        g.quick('.s', 1.0)
        n(g.wait_text('both unix and windows line endings', 2.0), 'a new buffer asks again')
        g.type('a', wait=1.0)
        n(read(mixed) == b'unix!\nwindows\nunix\n', f'All unix: converted ({read(mixed)!r})')
        n('Mixed' not in g.status_line() and 'CRLF' not in g.status_line(), 'the status line says nothing more')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#42 #43 Go to line')
def goto_line(n):
    sb, work = sandbox('goto_line')
    write(os.path.join(work, 'many.txt'), ''.join(f'    line {i}\n' for i in range(1, 201)))
    g = Goat(sb, ['many.txt'], cwd=work)
    try:
        g.ready()
        g.send(alt('e'), 0.5)

        def on_42(how):
            rows = [r for r in g.editor_rows() if r[1] == 42]
            n(g.cursor_line() == 42, f'{how}: status l: 42 (got {g.cursor_line()})')
            n(bool(rows) and rows[0][2].endswith('line 42'), f'{how}: gutter 42 is the line "line 42"')
            m = re.search(r'c\((\d+):(\d+)\)', g.status_line())
            n(bool(m) and m.group(2) == '5', f'{how}: on the first non-blank, column 5 ({g.status_line().split("id:")[-1].strip()})')

        g.send(ESC, 0.3)
        g.type('g', wait=0.2)
        n('.g' in g.status_line(), f'Esc g types ".g " ({g.status_line().strip()[:60]})')
        g.type('42', wait=0.1)
        g.send(ENTER, 0.6)
        on_42('Esc g 42 Enter')
        g.send(ctrl('['), 0.6)
        n(g.cursor_line() == 1, f'Ctrl+[ comes back (l: {g.cursor_line()})')

        g.quick('.g 42', 0.6)
        g.send(alt('e'), 0.3)
        on_42('.g 42 in quick mode')
        g.send(ctrl('['), 0.6)
        n(g.cursor_line() == 1, f'Ctrl+[ comes back again (l: {g.cursor_line()})')

        # in the terminal: a '.'-line names a command
        g.send(alt('t'), 0.4)
        g.type('.g 42', wait=0.1)
        g.send(ENTER, 0.8)
        g.send(alt('e'), 0.4)
        n(g.cursor_line() == 42, f'.g 42 typed in the terminal: l: 42 (got {g.cursor_line()})')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('open-bugs #29 Theme that can\'t load')
def missing_theme(n):
    sb, work = sandbox('missing_theme')
    user_config(sb, 'main:\n  theme: nosuch.theme.yml\n')
    write(os.path.join(work, 'a.txt'), 'x\n')
    g = Goat(sb, ['a.txt'], cwd=work, skip_user_config=False)
    try:
        n(g.ready(), 'starts (status line + prompt drawn)')
        err = g.stderr()
        hit = [l for l in err.splitlines() if 'theme' in l.lower()]
        n(any('no such theme file' in l and 'default.theme.yml' in l for l in hit),
          f'stderr says "no such theme file - using default.theme.yml": {hit[:2]}')
        n(g.screen.find('goatedit: theme nosuch.theme.yml: no such theme file') is not None,
          'the terminal panel says it too (#50)')
        lines = [l.rstrip() for l in g.screen.lines() if l.strip()]
        n(lines[-1].endswith('$'), f'the prompt is below it, the last line: {lines[-1:]}')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#51 Console output above the shell prompt')
def prompt_above(n):
    sb, work = sandbox('prompt_above')
    write(os.path.join(work, 'a.txt'), 'x\n')
    # A coloured PS1 where the system's bashrc leaves it (Ubuntu's sets its own) - the prompt is read off the screen
    g = Goat(sb, ['a.txt'], cwd=work, env={'PS1': r'\[\e[32m\]bash\$\[\e[0m\] '})
    try:
        n(g.ready(), 'start-up: the banner, then the prompt below it - no key pressed')
        lines = [l.rstrip() for l in g.screen.lines() if l.strip()]
        prompt = lines[-1] if lines else ''
        n.info(f'the prompt: {prompt!r}')
        g.send(alt('t'), 0.5)
        g.type('echo hal', wait=0.5)
        g.send(alt('e'), 0.5)
        g.quick('.ll', 1.0)
        lines = [l.rstrip() for l in g.screen.lines() if l.strip()]
        n(any('built-in' in l for l in lines), 'the .ll output is in the terminal')
        n(lines and lines[-1] == prompt + ' echo hal', f'the half-typed line stays below it: {lines[-1:]}')
        g.send(alt('t'), 0.5)
        g.type('f', wait=0.3)
        g.send(ENTER, 1.0)
        lines = [l.rstrip() for l in g.screen.lines() if l.strip()]
        n(lines[-2:] == ['half', prompt], f'finished and run: {lines[-3:]}')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#57 A dot-command typed at the prompt: the command, its output below, the next prompt')
def dot_at_prompt(n):
    for shell in ('bash', 'zsh'):
        exe = shutil.which(shell)
        if exe is None:
            n.info(f'{shell}: not installed - skipped')
            continue
        sb, work = sandbox(f'dot_at_prompt_{shell}')
        write(os.path.join(work, 'a.txt'), 'x\n')
        write(os.path.join(sb, 'home', '.zshrc'), "PROMPT='zsh%% '\n")
        g = Goat(sb, ['a.txt'], cwd=work, env={'SHELL': exe, 'PS1': r'\[\e[32m\]bash\$\[\e[0m\] '})
        try:
            g.ready()
            lines = [l.rstrip() for l in g.screen.lines() if l.strip()]
            prompt = lines[-1] if lines else ''
            n.info(f'{shell}: the prompt {prompt!r}')
            g.send(alt('t'), 0.5)
            for _ in range(2):
                g.type('.theme bogus', wait=0.3)
                g.send(ENTER, 1.0)
            # The panel shows the bottom: the end of the first output, the second command, its output, the prompt
            lines = [l.rstrip() for l in g.screen.lines()]
            at = [i for i, l in enumerate(lines) if l == prompt + ' .theme bogus']
            n(len(at) >= 1, f'{shell}: the command stays on its prompt line')
            if at:
                i = at[-1]
                # Or the panel's top row (the status line above it) when the second output fills the panel
                n(lines[i - 1].strip().startswith('--force') or 'GoatEdit v' in lines[i - 1],
                  f'{shell}: right below the last output (or at the panel\'s top): {lines[i - 1:i + 1]}')
                rest = lines[i + 1:]
                while rest and not rest[-1].strip():
                    rest.pop()
                n(rest and rest[0].startswith('use: .theme list') and all(l.strip() for l in rest)
                  and rest[-1] == prompt, f'{shell}: the output below it, then the prompt - no blank rows: {rest}')
            n(g.quit(), f'{shell}: quits')
        finally:
            g.kill()


def bg_at(g, needle):
    """The background behind the first cell of 'needle' on screen, or None"""
    pos = g.screen.find(needle)
    if pos is None:
        return None
    r, c = pos
    return g.screen.cells[r][c][2]


@check('#19 Theme list and use, live')
def theme_use(n):
    sb, work = sandbox('theme_use')
    themes = os.path.join(sb, 'home', '.config', 'goatedit', 'themes')
    write(os.path.join(themes, 'test-red.theme.yml'), 'name: "Test Red"\nauthor: "checks"\nlicense: "MIT"\ncolorfile: "test-red.colors.json"\n')
    write(os.path.join(themes, 'test-red.colors.json'),
          '{ "colors": { "globals": { "background": "rgb(80,0,0)", "foreground": "rgb(220,220,220)" },'
          ' "content": { "regular": "rgb(220,220,220)" } } }')
    user_config(sb, '# my settings\nmain:\n  tabsize: 4\n')
    write(os.path.join(work, 'a.txt'), 'hello theme\n')
    g = Goat(sb, ['a.txt'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        before = bg_at(g, 'hello theme')
        g.quick('.theme list', 1.0)
        n(g.screen.find('Test Red') is not None and g.screen.find('* default theme') is not None,
          '.theme list: the user theme and the shipped default, the current one marked')
        g.quick('.theme use test red', 1.0)
        n(g.wait_text("Using 'Test Red'", 3), '.theme use test red: switched')
        after = bg_at(g, 'hello theme')
        n(after == '500000', f'the editor\'s background follows at once ({before} -> {after}, want 500000)')
        prompt = [l for l in g.screen.lines() if l.rstrip().endswith('$')]
        n(prompt and bg_at(g, prompt[-1].strip()) == '500000', 'and the terminal\'s')
        with open(os.path.join(sb, 'home', '.config', 'goatedit', 'config.yml')) as f:
            text = f.read()
        n('theme: test-red.theme.yml' in text and '# my settings' in text, f'saved in the user config, comments kept: {text!r}')
        n(g.quit(), 'quits')
    finally:
        g.kill()
    g = Goat(sb, ['a.txt'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        n(bg_at(g, 'hello theme') == '500000', 'started again: still the chosen theme')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#59 .theme use at a level: a project\'s own theme wins there, --user asks')
def theme_project(n):
    sb, work = sandbox('theme_project')
    themes = os.path.join(sb, 'home', '.config', 'goatedit', 'themes')
    write(os.path.join(themes, 'test-red.theme.yml'), 'name: "Test Red"\nauthor: "checks"\nlicense: "MIT"\ncolorfile: "test-red.colors.json"\n')
    write(os.path.join(themes, 'test-red.colors.json'),
          '{ "colors": { "globals": { "background": "rgb(80,0,0)", "foreground": "rgb(220,220,220)" },'
          ' "content": { "regular": "rgb(220,220,220)" } } }')
    user_config(sb, '# my settings\nmain:\n  tabsize: 4\n')
    project = os.path.join(work, '.goatedit', 'config.yml')
    write(project, '# project settings\nmain:\n  theme: test-red.theme.yml\n')
    user = os.path.join(sb, 'home', '.config', 'goatedit', 'config.yml')

    def read(path):
        with open(path) as f:
            return f.read()

    def prompt_bg(g):
        prompt = [l for l in g.screen.lines() if l.rstrip().endswith('$')]
        return bg_at(g, prompt[-1].strip()) if prompt else None

    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        n(prompt_bg(g) == '500000', f'the project\'s theme at start ({prompt_bg(g)})')
        g.quick('.theme list', 1.0)
        n(g.wait_text("from this project's config", 2), '.theme list: main.theme comes from the project config')
        g.quick('.theme use default', 1.0)
        n(g.wait_text('sets its own theme', 2), '.theme use (user): asks - the project sets its own')
        g.send(b'k', 1.0)
        n(g.wait_text('that one stays here', 2), 'Keep: says the project keeps its theme here')
        n('theme: default.theme.yml' in read(user) and '# my settings' in read(user), f'saved in the user config: {read(user)!r}')
        n('theme: test-red.theme.yml' in read(project), 'the project config untouched')
        n(prompt_bg(g) == '500000', 'still the project\'s theme here')
        g.quick('.theme use default', 1.0)
        n(g.wait_text('sets its own theme', 2), 'asks again')
        g.send(b'r', 1.0)
        n(g.wait_text("Using 'default", 2), 'Remove: switched')
        n('theme:' not in read(project) and '# project settings' in read(project),
          f'main.theme taken out of the project config, its comment kept: {read(project)!r}')
        n(prompt_bg(g) not in (None, '500000'), f'the theme follows at once ({prompt_bg(g)})')
        g.quick('.theme list', 1.0)
        n(g.wait_text('from your user config', 2), '.theme list: now from the user config')
        g.quick('.theme use --project test red', 1.0)
        n(g.wait_text("Using 'Test Red'", 2) and not g.screen.find('sets its own theme'), '--project: no question, switched')
        n('theme: test-red.theme.yml' in read(project), 'written to the project config')
        n(prompt_bg(g) == '500000', 'red again')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#20 The generated themes match their sources')
def themes_gen(n):
    script = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'gen-themes.py')
    r = subprocess.run([sys.executable, script, '--exe', Goat.EXE, '--check'], capture_output=True, text=True)
    n(r.returncode == 0, f'Assets/Resources/Themes is what scripts/gen-themes.py writes: {(r.stdout + r.stderr).strip()}')


@check('#20 Dark 2026 (from VS Code)')
def vscode_theme(n):
    sb, work = sandbox('vscode_theme')
    write(os.path.join(work, 'a.txt'), 'hello vscode\n')
    g = Goat(sb, ['a.txt'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.quick('.theme list', 1.0)
        n(g.screen.find('Dark 2026 (from VS Code)') is not None, '.theme list shows it (shipped)')
        g.quick('.theme use vscode-dark-2026', 1.0)
        n(g.wait_text("Using 'Dark 2026 (from VS Code)'", 3), 'switched to it')
        n(bg_at(g, 'hello vscode') == '121314', f"the editor's background is the theme's ({bg_at(g, 'hello vscode')}, want 121314)")
        g.send(alt('t'), 0.4)
        g.type("printf '\\033[31mREDTEXT\\033[0m\\n'", wait=0.2)
        g.send(ENTER, 1.0)
        pos = None
        for r in range(g.rows):
            line = g.screen.text(r)
            if line.strip() == 'REDTEXT':
                pos = (r, line.find('REDTEXT'))
        fg = g.screen.cells[pos[0]][pos[1]][1] if pos else None
        n(fg == 'cd3131', f"the terminal's red is VS Code's ({fg}, want cd3131)")
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#29 Quick mode without ] / [')
def quick_bracket(n):
    sb, work = sandbox('quick_bracket')
    write(os.path.join(work, 'a.txt'), 'x\n')
    g = Goat(sb, ['a.txt'], cwd=work)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        before = g.view()
        g.send(ESC, 0.3)
        g.type(']', wait=0.4)
        g.send(ESC, 0.4)
        n(g.view() == before, f'Esc, ] : no view switch ({before} -> {g.view()})')
        g.send(ESC + b']', 0.5)
        n(g.view() != before, f'Alt+] still cycles ({before} -> {g.view()})')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#10 Languages as data: json, .ll')
def json_ll(n):
    sb, work = sandbox('json_ll')
    write(os.path.join(work, 'a.json'), '{\n  "name": "goat",\n  "count": 42,\n  "ok": true,\n  "none": null\n}\n')
    g = Goat(sb, ['a.json'], cwd=work)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        r = g.screen.find('"name"')
        if n(r is not None, 'json file shown'):
            row = r[0]
            key, val = g.screen.colour_of(row, '"name"'), g.screen.colour_of(row, '"goat"')
            rc = g.screen.find('42')[0]
            num = g.screen.colour_of(rc, '42')
            rt = g.screen.find('true')[0]
            kw = g.screen.colour_of(rt, 'true')
            brace = g.screen.colour_of(g.screen.find('{')[0], '{', g.screen.find('{')[1])
            n.info(f'colours: key {key}, string {val}, number {num}, true {kw}, brace {brace}')
            n(len({key, val, num, kw}) >= 3 and None not in (key, val, num, kw), 'json is highlighted (key/string/number/true coloured, at least 3 colours)')
        g.quick('.ll json', 1.0)
        text = '\n'.join(g.screen.lines())
        has_json = 'json' in text
        has_path = '.yml' in text
        n(has_json and has_path, 'the .ll output lists json with a .yml path')
        lines = [l for l in g.screen.lines() if '.yml' in l][:4]
        n.info('ll: ' + ' / '.join(l.strip()[:90] for l in lines))
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#10 Languages as data: tabsize')
def tabsize(n):
    def tab_col(cfg):
        sb, work = sandbox('tabsize_' + ('8' if cfg else 'default'))
        if cfg:
            user_config(sb, cfg)
        write(os.path.join(work, 'a.json'), '{\n\t"t": 1\n}\n')
        write(os.path.join(work, 'b.cpp'), 'int f() {\n\treturn 1;\n}\n')
        g = Goat(sb, ['a.json', 'b.cpp'], cwd=work, skip_user_config=False)
        cols = {}
        try:
            g.ready()
            g.send(alt('e'), 0.5)
            for _ in range(2):
                name = g.status_line().split('|')[2].strip() if g.status_line().count('|') > 2 else '?'
                for needle, key in (('"t"', 'json'), ('return', 'cpp')):
                    r = g.screen.find(needle)
                    if r:
                        r1 = g.screen.find('{') if key == 'json' else g.screen.find('int f')
                        cols[key] = r[1] - r1[1]
                g.send(ESC + b'\\', 0.6)       # next buffer
            g.quit()
        finally:
            g.kill()
        return cols

    plain = tab_col(None)
    eight = tab_col('languages:\n  default:\n    tabsize: 8\n')
    n.info(f'tab width (column of the tabbed text minus line 1): default {plain}, tabsize 8 {eight}')
    n(eight.get('json') == 8, f'json: tab is 8 wide with languages.default.tabsize 8 (got {eight.get("json")})')
    n(eight.get('cpp') == 8, f'cpp: tab is 8 wide with languages.default.tabsize 8 (got {eight.get("cpp")})')
    n(plain.get('json') != 8 or plain.get('cpp') != 8, 'and not 8 without the setting (so the setting did it)')


SELECTED_BG = '474642'


def tree_cursor_row(g):
    """The project tree's cursor row: drawn inverted (bg = the default fg)"""
    for r in range(g.rows):
        runs = g.screen.runs(r, 0)
        if runs and runs[0][2] == 'd7dde8' and '│' not in runs[0][0]:
            return r, runs[0][0].strip()
    return None, None


def tree_select(g, name, limit=60):
    """Move the tree cursor onto the row named 'name' (Up first, then Down)"""
    for key in (UP, DOWN):
        for _ in range(limit):
            _, text = tree_cursor_row(g)
            if text and text.lstrip('+-').rstrip('/').strip() == name:
                return True
            before = text
            g.send(key, 0.12)
            if tree_cursor_row(g)[1] == before:
                break
    return False


def selected_rows(g):
    return [r for r in range(g.rows) if any(bg == SELECTED_BG for _, _, bg in g.screen.runs(r, 0))]


def sgr_mouse(kind, col, row):
    """An SGR mouse report (gansi asks for ?1000/?1002/?1006) - col/row 0-based screen cells"""
    code = {'press': 0, 'move': 32, 'release': 0}[kind]
    return f'\x1b[<{code};{col + 1};{row + 1}{"m" if kind == "release" else "M"}'.encode()


def tree_names(g):
    """The names in the project tree (the text left of the divider, above the status line), '+' / '-' and '/' dropped"""
    names = []
    for line in g.screen.lines():
        if 'GoatEdit v' in line:
            break
        if '│' in line:
            name = line.split('│')[0].strip().lstrip('+-').rstrip('/').strip()
            if name:
                names.append(name)
    return names


@check('open-bugs #45 A file saved with .sa in an ignored folder, then moved by the shell to another ignored folder')
def ignored_move(n):
    sb, work = sandbox('ignored_move')
    git(work, 'init', '-q')
    write(os.path.join(work, '.gitignore'), 'private/\ndocs/seeding/\n')
    write(os.path.join(work, 'private', 'notes.txt'), 'private notes\n')
    write(os.path.join(work, 'docs', 'seeding', 'profiles.md'), 'profiles\n')
    write(os.path.join(work, 'docs', 'spec.md'), 'spec\n')

    g = Goat(sb, ['.'], cwd=work)
    try:
        g.ready()
        g.send(alt('p'), 0.5)
        for folder in ('docs', 'seeding', 'private'):
            n(tree_select(g, folder), f'tree: {folder}/ found')
            g.send(ENTER, 0.6)
        names = [name.split()[0] for name in tree_names(g)]
        n('profiles.md' in names and 'notes.txt' in names, f'both expanded {names}')
        g.send(alt('t'), 0.4)
        g.type('.o docs/seeding/profiles.md', wait=0.1)
        g.send(ENTER, 1.0)
        g.type('.sa scratch.txt', wait=0.1)
        g.send(ENTER, 1.0)
        n(g.wait_for(lambda g: any(name.startswith('scratch.txt') for name in tree_names(g)), 3), f'.sa: scratch.txt in the tree {tree_names(g)}')
        g.type('mv docs/seeding/scratch.txt private', wait=0.1)
        g.send(ENTER, 0.3)
        def moved(g):
            names = [name.split()[0] for name in tree_names(g)]
            return names.count('scratch.txt') == 1 and names.index('scratch.txt') > names.index('private')
        n(g.wait_for(moved, 4), f'mv: scratch.txt only under private/ {tree_names(g)}')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('open-bugs #40 #41 An ignored folder listed in the tree is kept current (also after a restart); .o finds a file in it')
def ignored_folders(n):
    sb, work = sandbox('ignored_folders')
    git(work, 'init', '-q')
    write(os.path.join(work, '.gitignore'), '/private/\n/out/\n')
    write(os.path.join(work, 'private', 'notes.txt'), 'private notes\n')
    write(os.path.join(work, 'out', 'old.o'), 'x\n')
    write(os.path.join(work, 'a.txt'), 'file a\n')

    g = Goat(sb, ['.'], cwd=work)
    try:
        g.ready()
        g.send(alt('p'), 0.5)
        n(tree_select(g, 'private'), 'tree: private/ (ignored, dimmed) found')
        g.send(ENTER, 0.6)
        n(g.wait_for(lambda g: 'notes.txt' in tree_names(g), 2), 'expanded: notes.txt shows')
        g.send(alt('t'), 0.4)
        g.type('mkdir private/domain', wait=0.1)
        g.send(ENTER, 0.3)
        n(g.wait_for(lambda g: 'domain' in tree_names(g), 4), f'mkdir private/domain in the terminal: domain/ shows in the tree {tree_names(g)}')
        g.send(alt('p'), 0.4)
        n(tree_select(g, 'domain'), 'tree: domain/ selectable')
        g.send(ENTER, 0.6)
        g.send(alt('t'), 0.4)
        g.type('echo q > private/domain/qa.md', wait=0.1)
        g.send(ENTER, 0.3)
        n(g.wait_for(lambda g: 'qa.md' in tree_names(g), 4), f'a file made in the new folder (expanded) shows {tree_names(g)}')
        # Never expanded: stays as it was
        g.type('mkdir out/sub', wait=0.1)
        g.send(ENTER, 1.5)
        n('sub' not in tree_names(g), 'out/ never expanded: nothing changes in the tree')
        n(g.quit(), 'quits')
    finally:
        g.kill()

    # The session brings private/ back expanded - it is listed again, so it is watched again
    g = Goat(sb, ['.'], cwd=work)
    try:
        g.ready()
        n(g.wait_for(lambda g: 'notes.txt' in tree_names(g), 3), f'restart: private/ comes back expanded {tree_names(g)}')
        g.send(alt('t'), 0.4)
        g.type('mkdir private/later', wait=0.1)
        g.send(ENTER, 0.3)
        n(g.wait_for(lambda g: 'later' in tree_names(g), 4), f'after a restart a new folder in private/ shows {tree_names(g)}')
        # #41: '.o' of a file in a folder the tree hasn't listed - under its folder, never under 'default'
        g.type('mkdir private/later/deeper && echo deep > private/later/deeper/f.md', wait=0.1)
        g.send(ENTER, 0.8)
        g.type('.o private/later/deeper/f.md', wait=0.1)
        g.send(ENTER, 1.0)
        g.send(alt('e'), 0.5)
        n(g.wait_text('deep', 2) and 'f.md' in g.status_line(), f'.o opened it ({g.status_line().strip()[:70]})')
        names = tree_names(g)
        n('default' not in names, f'.o: no "default" node {names}')
        g.send(alt('p'), 0.4)
        for folder in ('later', 'deeper'):
            if tree_select(g, folder):
                g.send(ENTER, 0.6)
        names = tree_names(g)
        n('f.md' in names and names.index('deeper') < names.index('f.md'), f'.o: f.md in the tree under private/later/deeper {names}')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('open-bugs #42 The agent tab (config: ai_agent, a user section without output_console) never gets console output')
def console_not_agent(n):
    sb, work = sandbox('console_not_agent')
    write(os.path.join(work, 'a.txt'), 'hello\n')
    # As the docs show it - the user's own section says nothing about output_console; the shipped one does
    user_config(sb, 'main:\n'
                    '  autosave_timeout_ms: 0\n'
                    'panel:\n'
                    '  tabs:\n'
                    '    - name: Shell\n'
                    '    - name: Agent\n'
                    '      config: ai_agent\n'
                    'ai_agent:\n'
                    '  inherit: terminal\n'
                    '  promote_target: yes\n')
    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.quick('.o a.txt', 0.8)
        # 'Chat' in the agent's tab, then back to the editor
        g.send(alt('t'), 0.5)
        g.send(alt('2'), 0.8)
        g.type('echo chatting-$((6*7))', wait=0.1)
        g.send(ENTER, 0.6)
        n(g.wait_text('chatting-42', 2), 'the Agent tab is shown and used')
        g.send(alt('e'), 0.5)
        g.send(END, 0.2)
        g.type('x', wait=0.3)
        g.send(ctrl('s'), 1.0)
        with open(os.path.join(work, 'a.txt')) as f:
            n(f.read().startswith('hellox'), 'Ctrl+S saved')
        n(g.screen.find('chatting-42') is not None and "Saved 'a.txt'" in g.status_line(),
          f"the confirmation is on the status line ({g.status_line().strip()[:80]})")
        n(g.screen.find("Saved 'a.txt'") is not None and sum(t.count("Saved 'a.txt'") for t in g.screen.lines()) == 1,
          "and only there - not written into the Agent tab (#86)")
        g.send(alt('t'), 0.5)
        g.send(alt('1'), 0.8)
        n(g.screen.find("Saved 'a.txt'") is None or "Saved 'a.txt'" in g.status_line(), "nor into the Shell tab")
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#41 Drag to select in the editor')
def drag_select(n):
    sb, work = sandbox('drag_select')
    write(os.path.join(work, 'd.txt'), 'first line here\nsecond line here\nthird line here\nfourth line here\n')
    g = Goat(sb, ['d.txt'], cwd=work)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        start = g.screen.find('second line')
        end = g.screen.find('third line')
        n(start is not None and end is not None, f'the text is on screen ({start}, {end})')
        if start is None or end is None:
            return
        (r0, c0), (r1, c1) = start, end
        g.send(sgr_mouse('press', c0 + 7, r0), 0.3)
        g.send(sgr_mouse('move', c0 + 9, r0), 0.2)
        g.send(sgr_mouse('move', c1 + 5, r1), 0.2)
        g.send(sgr_mouse('release', c1 + 5, r1), 0.4)
        rows = selected_rows(g)
        n(rows == [r0, r1], f'press on "second", drag to "third": both rows selected ({rows}, want {[r0, r1]})')
        g.send(sgr_mouse('press', c0 + 2, r0), 0.2)
        g.send(sgr_mouse('release', c0 + 2, r0), 0.4)
        n(selected_rows(g) == [], f'a click drops it ({selected_rows(g)})')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('open-bugs #44 A drag in a terminal app that reports the mouse reaches the app: press, moves, release')
def terminal_app_drag(n):
    sb, work = sandbox('terminal_app_drag')
    log = os.path.join(work, 'mouse.log')
    # The app: mouse reporting on (?1002 button-event + SGR), raw, records what it reads until a release comes
    write(os.path.join(work, 'mouseapp.py'), (
        'import os, sys, termios, tty\n'
        'fd = sys.stdin.fileno()\n'
        'old = termios.tcgetattr(fd)\n'
        'tty.setraw(fd)\n'
        'sys.stdout.write("\\x1b[?1002h\\x1b[?1006hMOUSEAPP READY\\r\\n"); sys.stdout.flush()\n'
        'got = b""\n'
        'try:\n'
        '    while not got.endswith(b"m"):\n'
        '        got += os.read(fd, 64)\n'
        'finally:\n'
        '    sys.stdout.write("\\x1b[?1002l\\x1b[?1006l"); sys.stdout.flush()\n'
        '    termios.tcsetattr(fd, termios.TCSADRAIN, old)\n'
        f'open({log!r}, "wb").write(got)\n'))
    g = Goat(sb, ['.'], cwd=work)
    try:
        g.ready()
        g.send(alt('t'), 0.4)
        g.type('python3 mouseapp.py', wait=0.1)
        g.send(ENTER, 0.3)
        n(g.wait_text('MOUSEAPP READY', 4), 'the app runs, mouse reporting on')
        at = g.screen.find('MOUSEAPP READY')
        if at is None:
            return
        r, c = at
        g.send(sgr_mouse('press', c + 2, r), 0.3)
        g.send(sgr_mouse('move', c + 5, r), 0.2)
        g.send(sgr_mouse('move', c + 8, r), 0.2)
        g.send(sgr_mouse('release', c + 8, r), 0.6)
        got = open(log, 'rb').read().decode('latin-1') if os.path.exists(log) else ''
        kinds = re.findall(r'\x1b\[<(\d+);\d+;\d+([Mm])', got)
        n(kinds[:1] == [('0', 'M')] and ('32', 'M') in kinds and kinds[-1:] == [('0', 'm')],
          f'the app got the press, the moves (32) and the release: {kinds}')
        n(selected_rows(g) == [], f'no selection of ours ({selected_rows(g)})')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#95 mouse_to_app: no - the app asks for the mouse, the tab keeps it: a drag selects, nothing reaches the app; no TERM_PROGRAM')
def terminal_mouse_kept(n):
    sb, work = sandbox('terminal_mouse_kept')
    user_config(sb, 'terminal:\n  mouse_to_app: no\n')
    log = os.path.join(work, 'mouse.log')
    # Mouse reporting on, raw; prints two lines to select, records what it reads for 3 s
    write(os.path.join(work, 'mouseapp.py'), (
        'import os, sys, termios, tty, select, time\n'
        'fd = sys.stdin.fileno()\n'
        'old = termios.tcgetattr(fd)\n'
        'tty.setraw(fd)\n'
        'sys.stdout.write("\\x1b[?1002h\\x1b[?1006hfirst words here\\r\\nsecond words here\\r\\n"); sys.stdout.flush()\n'
        'got = b""\n'
        'end = time.time() + 3\n'
        'while time.time() < end:\n'
        '    if select.select([fd], [], [], 0.1)[0]:\n'
        '        got += os.read(fd, 64)\n'
        'sys.stdout.write("\\x1b[?1002l\\x1b[?1006l"); sys.stdout.flush()\n'
        'termios.tcsetattr(fd, termios.TCSADRAIN, old)\n'
        f'open({log!r}, "wb").write(got)\n'))
    # As if started from Ghostty - the tab must not pass it on
    g = Goat(sb, ['.'], cwd=work, skip_user_config=False, env={'TERM_PROGRAM': 'ghostty', 'GHOSTTY_BIN_DIR': '/x'})
    try:
        g.ready()
        g.send(alt('t'), 0.4)
        g.type('echo "tp:[$TERM_PROGRAM$GHOSTTY_BIN_DIR]"', wait=0.1)
        g.send(ENTER, 0.5)
        n(g.wait_text('tp:[]', 3), 'the editor started from Ghostty: the tab has no TERM_PROGRAM / GHOSTTY_*')
        g.type('python3 mouseapp.py', wait=0.1)
        g.send(ENTER, 0.3)
        n(g.wait_text('second words here', 4), 'the app runs, mouse reporting on')
        start = g.screen.find('first words')
        end = g.screen.find('second words')
        if (start is None) or (end is None):
            return
        (r0, c0), (r1, c1) = start, end
        g.send(sgr_mouse('press', c0 + 2, r0), 0.3)
        g.send(sgr_mouse('move', c0 + 4, r0), 0.2)
        g.send(sgr_mouse('move', c1 + 6, r1), 0.2)
        g.send(sgr_mouse('release', c1 + 6, r1), 0.4)
        rows = selected_rows(g)
        n(rows == [r0, r1], f'the drag selects both rows ({rows}, want {[r0, r1]})')
        g.wait_for(lambda g: os.path.exists(log), 5)
        got = open(log, 'rb').read() if os.path.exists(log) else b'(no log)'
        n(got == b'', f'the app got nothing ({got!r})')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#99 The line typed at the prompt wraps at the panel\'s width; Enter runs it whole')
def terminal_input_wrap(n):
    sb, work = sandbox('terminal_input_wrap')
    g = Goat(sb, ['.'], cwd=work)
    try:
        g.ready()
        g.send(alt('t'), 0.4)
        g.type('echo short', wait=0.3)
        at = g.screen.find('echo short')
        n((at is not None) and ((g.screen.y, g.screen.x) == (at[0], at[1] + len('echo short'))),
          f'a short line: the caret right after it ({(g.screen.y, g.screen.x)}, text at {at})')
        g.send(ctrl('u'), 0.1)
        for _ in range(len('echo short')):
            g.send(b'\x7f', 0.01)
        g.pump(0.3)
        line = 'echo STARTMARK' + '-' * 200 + 'ENDMARK'
        g.type(line, wait=0.3)
        end_at = g.screen.find('ENDMARK')
        n((end_at is not None) and ((g.screen.y, g.screen.x) == (end_at[0], end_at[1] + len('ENDMARK'))),
          f'a wrapped line: the caret right after its end ({(g.screen.y, g.screen.x)}, ENDMARK at {end_at})')
        rows = g.screen.lines()
        start = next((i for i, text in enumerate(rows) if 'STARTMARK' in text), None)
        end = next((i for i, text in enumerate(rows) if 'ENDMARK' in text), None)
        n((start is not None) and (end is not None) and (end > start),
          f'the start and the end are both shown, the end on a later row (rows {start}, {end})')
        g.send(ENTER, 0.5)
        n(g.wait_for(lambda g: sum(text.count('ENDMARK') for text in g.screen.lines()) >= 2, 3),
          'Enter runs it: the echo prints it')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#98 An app\'s own copy (OSC 52) reaches the clipboard whole; a tab\'s env: is set for its shell')
def terminal_app_copy(n):
    sb, work = sandbox('terminal_app_copy')
    user_config(sb, 'terminal:\n  env:\n    GOAT_TAB_ENV: from-the-tab\n')
    longpath = '/Users/goat/' + '/'.join(['folder%02d' % i for i in range(20)]) + '/file.txt'
    write(os.path.join(work, 'copyapp.py'),
          'import base64, sys\n'
          f'sys.stdout.write("\\x1b]52;c;" + base64.b64encode({longpath!r}.encode()).decode() + "\\x07COPYAPP DONE\\n")\n')

    def copied():
        found = re.findall(rb'\x1b\]52;c;([A-Za-z0-9+/=]*)(?:\x07|\x1b\\)', bytes(g.raw))
        return base64.b64decode(found[-1]).decode('utf-8') if found else None

    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('t'), 0.4)
        g.type('echo "env:[$GOAT_TAB_ENV]"', wait=0.1)
        g.send(ENTER, 0.5)
        n(g.wait_text('env:[from-the-tab]', 3), "the tab's env: is set in its shell")
        g.type('python3 copyapp.py', wait=0.1)
        g.send(ENTER, 0.3)
        n(g.wait_text('COPYAPP DONE', 3), 'the app ran')
        n(g.wait_for(lambda g: copied() == longpath, 3), f'its copy is on the clipboard, whole ({(copied() or "")[:40]}...)')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#86 A confirmation (save) on the status line, not in the terminal; gone by itself after a few seconds')
def status_confirm(n):
    sb, work = sandbox('status_confirm')
    write(os.path.join(work, 'a.txt'), 'hello\n')
    g = Goat(sb, ['a.txt'], cwd=work)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        g.send(END, 0.1)
        g.type('x', wait=0.3)
        g.quick('.s', 1.0)
        n("Saved 'a.txt'" in g.status_line(), f'the status line says it ({g.status_line().strip()[:80]})')
        n(sum(t.count("Saved 'a.txt'") for t in g.screen.lines()) == 1, 'and nothing in the terminal')
        n(g.wait_for(lambda g: "Saved 'a.txt'" not in g.status_line(), 7), 'gone after a few seconds, nothing pressed')
        g.quick('.rl', 1.0)
        n(g.wait_text("Reloaded 'a.txt'", 2) and "Reloaded 'a.txt'" in g.status_line(), '.rl: Reloaded, on the status line')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#65 View modes: Alt+H shows the hex view, Alt+R the text again; the mode comes back with the session')
def view_modes(n):
    sb, work = sandbox('view_modes')
    write(os.path.join(work, 'a.txt'), 'hello modes\n')
    hexrow = '68 65 6C 6C 6F'
    has = lambda g, text: any(text in line for line in g.screen.lines())
    # A folder: the session is the project's (a file alone opens no project, so nothing is kept)
    g = Goat(sb, ['.'], cwd=work)
    try:
        g.ready()
        g.send(alt('p'), 0.5)
        n(tree_select(g, 'a.txt'), 'tree: a.txt')
        g.send(ENTER, 0.6)
        g.send(alt('e'), 0.5)
        n(g.wait_for(lambda g: has(g, 'hello modes'), 3) and not has(g, hexrow), 'opens in the text view')
        g.send(alt('h'), 0.8)
        n(g.wait_for(lambda g: has(g, hexrow), 3) and g.view() == 'HEX', f'Alt+H: the bytes in hex ({hexrow} ..., {g.view()})')
        g.send(alt('r'), 0.8)
        n(g.wait_for(lambda g: has(g, 'hello modes') and not has(g, hexrow), 3) and g.view() == 'EDT',
          f'Alt+R: the text again ({g.view()})')
        g.send(alt('h'), 0.8)
        n(g.wait_for(lambda g: has(g, hexrow), 3), 'hex again, then quit')
        n(g.quit(), 'quits (the session is saved)')
    finally:
        g.kill()
    g = Goat(sb, ['.'], cwd=work)
    try:
        g.ready()
        n(g.wait_for(lambda g: has(g, hexrow), 4), 'restarted: a.txt is back in hex (the session kept the mode)')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check("#68 Diff view: Alt+G shows the file against HEAD side by side - an unsaved edit in it, N steps to the change, Enter opens the text there; '.diff HEAD~1' / '.diff bp' / '.diff list' / a bad revision")
def diff_view(n):
    sb, work = sandbox('diff_view')
    lines = [f'line {i}' for i in range(60)]
    write(os.path.join(work, 'a.txt'), '\n'.join(lines) + '\n')
    git(work, 'init', '-q', '-b', 'main')
    git(work, 'add', '-A')
    git(work, 'commit', '-q', '-m', 'first')
    lines[30] = 'line thirty'
    write(os.path.join(work, 'a.txt'), '\n'.join(lines) + '\n')
    git(work, 'commit', '-q', '-a', '-m', 'second')
    has = lambda g, text: any(text in line for line in g.screen.lines())
    row = lambda g, *texts: any(all(t in line for t in texts) for line in g.screen.lines())
    g = Goat(sb, ['.'], cwd=work)
    try:
        g.ready()
        g.send(alt('p'), 0.5)
        n(tree_select(g, 'a.txt'), 'tree: a.txt')
        g.send(ENTER, 0.6)
        g.send(alt('e'), 0.5)
        g.type('typed here ', wait=0.3)
        g.send(alt('g'), 1.0)
        n(g.wait_for(lambda g: g.view() == 'DIF' and has(g, 'HEAD'), 4), f'Alt+G: the diff view, against HEAD ({g.view()})')
        n(g.wait_for(lambda g: row(g, 'line 0', 'typed here line 0'), 3), '... the unsaved edit, the line as it was beside it')
        n(has(g, 'unchanged lines'), '... the rest folded')
        # (Autosave writes the edit within a second here - the right side is the buffer either way)
        g.send(b'n', 0.5)
        n(has(g, 'No change after this one'), 'N: one change only - it says so')
        g.send(ENTER, 0.8)
        n(g.wait_for(lambda g: g.view() == 'EDT', 3), f'Enter: the text view ({g.view()})')
        g.send(alt('t'), 0.4)
        g.type('.diff HEAD~1', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_for(lambda g: row(g, 'line 30', 'line thirty'), 4), ".diff HEAD~1: against the commit before - 'line 30' beside 'line thirty'")
        g.type('.diff bp', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_for(lambda g: has(g, 'branch point: main'), 4), '.diff bp: the branch point with main')
        g.type('.diff list', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_for(lambda g: has(g, 'Commit:') and has(g, 'second') and has(g, 'first'), 4),
          '.diff list: the commits that changed the file')
        g.type('fir', wait=0.4)
        n(g.wait_for(lambda g: has(g, 'first') and not has(g, '  second'), 2), '... typing filters them')
        g.send(ENTER, 1.2)
        n(g.wait_for(lambda g: row(g, 'line 30', 'line thirty'), 4), '... Enter: the diff against the one picked')
        # From quick mode in the editor (Esc, then the command): the diff view's own keys right after, no focus dance
        g.send(alt('e'), 0.4)
        g.send(alt('r'), 0.6)
        n(g.wait_for(lambda g: g.view() == 'EDT', 3), f'Alt+R: the text first ({g.view()})')
        g.send(ESC, 0.3)
        g.type('.diff HEAD~1', wait=0.3)
        g.send(ENTER, 1.0)
        n(g.wait_for(lambda g: g.view() == 'DIF', 3), f'quick mode .diff: the diff view ({g.view()})')
        # Two changes against HEAD~1 here (the typed line, autosaved, and line 30): N, N - the second says it is the last
        g.send(b'n', 0.6)
        g.send(b'n', 0.6)
        n(g.wait_for(lambda g: has(g, 'No change after this one'), 2), '... and N is the diff view\'s at once')
        g.send(alt('t'), 0.4)
        g.type('.diff nosuchrevision', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_for(lambda g: has(g, 'No diff against nosuchrevision'), 4), 'a revision git lacks: it says so')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check("#68 Diff view: a file closed while in the diff view stays closed; the next file shows in its own mode")
def diff_close(n):
    sb, work = sandbox('diff_close')
    write(os.path.join(work, 'a.txt'), 'alpha\n')
    write(os.path.join(work, 'b.txt'), 'bravo\n')
    git(work, 'init', '-q', '-b', 'main')
    git(work, 'add', '-A')
    git(work, 'commit', '-q', '-m', 'first')
    write(os.path.join(work, 'a.txt'), 'alpha changed\n')
    git(work, 'commit', '-q', '-a', '-m', 'second')      # committed: no change mark after the name in the tree
    has = lambda g, text: any(text in line for line in g.screen.lines())
    dump = lambda g, what: print(what, '\n'.join(g.screen.lines()[:6]), g.status_line(), sep='\n')
    g = Goat(sb, ['.'], cwd=work)
    try:
        g.ready()
        g.send(alt('p'), 0.5)
        n(tree_select(g, 'b.txt'), 'tree: b.txt')
        g.send(ENTER, 0.6)
        g.send(alt('p'), 0.5)
        n(tree_select(g, 'a.txt'), 'tree: a.txt')
        g.send(ENTER, 0.6)
        g.send(alt('t'), 0.4)
        g.type('.diff HEAD~1', wait=0.2)
        g.send(ENTER, 1.0)
        g.send(alt('e'), 0.4)
        n(g.wait_for(lambda g: g.view() == 'DIF' and has(g, 'alpha changed'), 4), f'a.txt in the diff view ({g.view()})')
        g.send(ctrl('w'), 1.5)
        dump(g, '--- after Ctrl+W')
        n(g.wait_for(lambda g: has(g, 'bravo'), 3) and not has(g, 'alpha'), 'Ctrl+W: a.txt closed, b.txt (open before it) in front')
        g.send(alt('e'), 0.4)
        n(g.view() == 'EDT', f'... in its own mode, the text ({g.view()})')
        g.send(alt('p'), 0.5)
        n(tree_select(g, 'a.txt'), 'tree: a.txt again')
        g.send(ENTER, 0.8)
        g.send(alt('e'), 0.4)
        n(g.wait_for(lambda g: has(g, 'alpha changed'), 3) and g.view() == 'EDT', f'opened again: the text, not the diff ({g.view()})')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check("#111 All Actions: '.ea <name>' runs an action on the editor (focus stays), a typo names the nearest; '.ea' lists them with the editor's keys, Enter runs one; a caret action with a picture in front says so")
def all_actions(n):
    import shutil
    sb, work = sandbox('all_actions')
    write(os.path.join(work, 'a.txt'), 'hello actions\n')
    fixture = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'Assets', 'testfiles', 'image_4x3_alpha.png')
    shutil.copyfile(fixture, os.path.join(work, 'pic.png'))
    hexrow = '68 65 6C 6C 6F'
    has = lambda g, text: any(text in line for line in g.screen.lines())
    g = Goat(sb, ['.'], cwd=work)
    try:
        g.ready()
        g.send(alt('p'), 0.5)
        n(tree_select(g, 'a.txt'), 'tree: a.txt')
        g.send(ENTER, 0.6)
        n(g.wait_for(lambda g: has(g, 'hello actions'), 3), 'a.txt in the text view')

        g.send(alt('t'), 0.4)
        g.type('.ea UIViewModeHex', wait=0.2)
        g.send(ENTER, 0.6)
        n(g.wait_for(lambda g: has(g, hexrow), 3), ".ea UIViewModeHex: the editor shows the bytes")
        n(g.view() == 'TRM', f'... the focus stays in the terminal ({g.view()})')
        g.type('.ea GraphFocus', wait=0.2)
        g.send(ENTER, 0.6)
        n(g.wait_text("'GraphFocus' does nothing in the hex view", 3), '.ea GraphFocus: nothing takes it there - it says so')
        g.type('.ea uiviewmodetext', wait=0.2)
        g.send(ENTER, 0.6)
        n(g.wait_for(lambda g: has(g, 'hello actions') and not has(g, hexrow), 3), '.ea in any case: the text again')
        g.type('.ea GotoBsae', wait=0.2)
        g.send(ENTER, 0.6)
        n(g.wait_text("did you mean 'GotoBase'", 3), '.ea GotoBsae: the nearest name')

        # The list, for the editor area - its keys, not the terminal's
        g.type('.ea', wait=0.2)
        g.send(ENTER, 0.8)
        # (The terminal version draws no modal caption - 'All actions - text view' is the window's)
        n(g.wait_text('Action:', 3), ".ea: the list of actions")
        n(g.wait_for(lambda g: any(('Comment line' in line) and ('Ctrl+/' in line) for line in g.screen.lines()), 2),
          "... rows with their keys (Comment line  Ctrl+/)")
        g.type('mode hex view', wait=0.4)
        n(g.wait_text('UIViewModeHex', 2), '... words in any order filter it; the status row names the action')
        g.send(ENTER, 0.8)
        n(g.wait_for(lambda g: has(g, hexrow), 3), 'Enter runs it: the hex view')
        g.type('.ea', wait=0.2)
        g.send(ENTER, 0.8)
        n(g.wait_text('UIViewModeHex', 3), 'the one used last comes first')
        g.send(ESC, 0.5)
        n(g.wait_for(lambda g: not has(g, 'All actions'), 2), 'Esc closes the list')
        g.type('.ea UIViewModeText', wait=0.2)
        g.send(ENTER, 0.6)

        # A picture in front: the caret actions have no caret to read
        g.send(alt('p'), 0.5)
        n(tree_select(g, 'pic.png'), 'tree: pic.png')
        g.send(ENTER, 0.6)
        n(g.wait_for(lambda g: g.view() == 'IMG', 3), f'pic.png in the image view ({g.view()})')
        g.send(alt('t'), 0.4)
        g.type('.ea GotoBase', wait=0.2)
        g.send(ENTER, 0.6)
        n(g.wait_text('Go to base needs the text view - the image view is in front', 3), '.ea GotoBase on a picture: it says it needs the text view')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#13 Image view: a .png opens as the image (here the ANSI summary), Text refused, Hex / Image switch, never written')
def image_view(n):
    import hashlib
    import shutil
    sb, work = sandbox('image_view')
    fixture = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'Assets', 'testfiles', 'image_4x3_alpha.png')
    picture = os.path.join(work, 'pic.png')
    shutil.copyfile(fixture, picture)
    write(os.path.join(work, 'a.txt'), 'plain text\n')
    digest = lambda: hashlib.sha256(open(picture, 'rb').read()).hexdigest()
    before = digest()
    has = lambda g, text: any(text in line for line in g.screen.lines())
    g = Goat(sb, ['.'], cwd=work)
    try:
        g.ready()
        g.send(alt('p'), 0.5)
        n(tree_select(g, 'pic.png'), 'tree: pic.png')
        g.send(ENTER, 0.6)
        g.send(alt('e'), 0.5)
        n(g.wait_for(lambda g: has(g, 'PNG 4x3') and g.view() == 'IMG', 3),
          f'opens in the image view: "PNG 4x3 ..." ({g.view()})')
        n('PNG 4x3' in g.status_line(), f'the status line says what it is ({g.status_line().strip()[:60]})')
        g.send(alt('h'), 0.8)
        n(g.wait_for(lambda g: g.view() == 'HEX', 3), f'Alt+H: hex ({g.view()})')
        n(g.wait_for(lambda g: has(g, '89 50 4E 47 0D 0A 1A 0A'), 3), "hex shows the file's own bytes (89 50 4E 47 ...)")
        g.send(RIGHT, 0.3)
        n(g.wait_for(lambda g: '0x00000001' in g.status_line(), 2), 'Right: the caret one byte on (0x00000001)')
        g.send(alt('i'), 0.8)
        n(g.wait_for(lambda g: g.view() == 'IMG', 3), f'Alt+I: the image again ({g.view()})')
        g.send(alt('r'), 0.8)
        n(g.wait_text('Not opened as text', 2) and g.view() == 'IMG', f'Alt+R: refused, stays in the image view ({g.view()})')
        g.send(alt('h'), 0.8)
        n(g.wait_for(lambda g: g.view() == 'HEX', 3), f'Alt+H after the refusal: hex ({g.view()})')
        g.send(alt('i'), 0.8)
        n(g.wait_for(lambda g: g.view() == 'IMG', 3), f'Alt+I: the image ({g.view()})')
        g.quick('.s', 0.8)
        g.send(alt('p'), 0.5)
        n(tree_select(g, 'a.txt'), 'tree: a.txt')
        g.send(ENTER, 0.6)
        g.send(alt('e'), 0.5)
        n(g.wait_for(lambda g: has(g, 'plain text') and g.view() == 'EDT', 3), f'a.txt in the text view ({g.view()})')
        g.send(alt('i'), 0.8)
        n(g.wait_text('Not an image', 2) and g.view() == 'EDT', f'Alt+I on text: refused ({g.view()})')
        n(g.quit(), 'quits')
    finally:
        g.kill()
    n(digest() == before, 'pic.png is byte for byte what it was (.s and the quit wrote nothing)')


@check('#72 Graph view: an .svg opens drawn (here the ANSI summary), Alt+R its text, Alt+I drawn again, Hex, never written')
def graph_view(n):
    import hashlib
    import shutil
    sb, work = sandbox('graph_view')
    fixture = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'Assets', 'testfiles', 'graphdiff_imageview.svg')
    picture = os.path.join(work, 'diff.svg')
    shutil.copyfile(fixture, picture)
    digest = lambda: hashlib.sha256(open(picture, 'rb').read()).hexdigest()
    before = digest()
    has = lambda g, text: any(text in line for line in g.screen.lines())
    g = Goat(sb, ['.'], cwd=work)
    try:
        g.ready()
        g.send(alt('p'), 0.5)
        n(tree_select(g, 'diff.svg'), 'tree: diff.svg')
        g.send(ENTER, 0.6)
        g.send(alt('e'), 0.5)
        n(g.wait_for(lambda g: has(g, 'graph \u00b7 19 types') and g.view() == 'GRF', 3),
          f'opens in the graph view: "graph \u00b7 19 types" ({g.view()})')
        n('graph \u00b7 19 types' in g.status_line(), f'the status line says what it is ({g.status_line().strip()[:60]})')
        g.send(alt('r'), 0.8)
        n(g.wait_for(lambda g: g.view() == 'EDT' and has(g, '<svg'), 3), f'Alt+R: its text, the XML ({g.view()})')
        g.send(alt('i'), 0.8)
        n(g.wait_for(lambda g: g.view() == 'GRF', 3), f'Alt+I: drawn again ({g.view()})')
        g.send(alt('h'), 0.8)
        n(g.wait_for(lambda g: g.view() == 'HEX' and has(g, '3C 3F 78 6D 6C'), 3), f"Alt+H: hex, the file's bytes (<?xml) ({g.view()})")
        g.send(alt('i'), 0.8)
        n(g.wait_for(lambda g: g.view() == 'GRF', 3), f'Alt+I: drawn ({g.view()})')
        n(g.quit(), 'quits')
    finally:
        g.kill()
    n(digest() == before, 'diff.svg is byte for byte what it was (nothing wrote it)')


@check('#119 .ps: per root the folder monitor and git status, the code index, the tool run - and events in an ignored folder counted as left out')
def ps(n):
    import re
    import time
    sb, work = sandbox('ps')
    write(os.path.join(work, '.gitignore'), 'bld/\n')
    write(os.path.join(work, 'a.txt'), 'one\n')
    git(work, 'init', '-q', '-b', 'main')
    git(work, 'add', '-A')
    git(work, 'commit', '-q', '-m', 'first')
    lines = lambda g: g.screen.lines()
    has = lambda g, text: any(text in line for line in lines(g))
    def left_out(g):
        for line in reversed(lines(g)):
            m = re.search(r'events? \((\d+) left out', line)
            if m:
                return int(m.group(1))
        return -1
    g = Goat(sb, ['.'], cwd=work)
    try:
        g.ready()
        g.send(alt('t'), 0.4)
        g.type('.ps', wait=0.2)
        g.send(ENTER, 0.6)
        n(g.wait_text('root           ' + os.path.realpath(work)[:40], 3) or g.wait_text('root ', 3), "'.ps': a line for the root")
        n(g.wait_text('monitor      running', 3), '... its folder monitor, running')
        n(g.wait_text('git status   ', 3) and g.wait_for(lambda g: re.search(r'git status   \d+ runs? - ', '\n'.join(lines(g))) is not None, 3),
          '... git status: its runs and what it is doing')
        n(g.wait_text('tool run       nothing runs', 3), '... the tool run: nothing runs')
        before = left_out(g)
        os.makedirs(os.path.join(work, 'bld'), exist_ok=True)
        time.sleep(1.5)
        for i in range(5):
            write(os.path.join(work, 'bld', f'o{i}.o'), 'x')
        time.sleep(1.5)
        g.type('.ps', wait=0.2)
        g.send(ENTER, 0.8)
        after = left_out(g)
        n(after > before >= 0, f'files written in the ignored bld/: counted as left out ({before} -> {after})')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#117 Commits in a graph: N / P draw the range up to each commit since the base (the recipe\'s commit:), B the commit alone, N past the last is all of it, C lists them, Backspace walks back')
def graph_commits(n):
    sb, work = sandbox('graph_commits')
    write(os.path.join(work, 'a.txt'), 'one\n')
    git(work, 'init', '-q', '-b', 'main')
    git(work, 'add', '-A')
    git(work, 'commit', '-q', '-m', 'first')
    for subject in ('second', 'third'):
        write(os.path.join(work, 'a.txt'), subject + '\n')
        git(work, 'commit', '-q', '-a', '-m', subject)
    sha = lambda rev: git(work, 'rev-parse', rev).stdout.decode().strip()
    first, second, third = sha('HEAD~2'), sha('HEAD~1'), sha('HEAD')
    user_dir = os.path.join(sb, 'home', '.config', 'goatedit')
    # A graph naming the commits it compares, as graphdiff's does; what it was run with goes to a log
    write(os.path.join(user_dir, 'tools', 'commits.py'), '''import os, subprocess, sys
args = sys.argv[1:]
out = args[args.index("-o") + 1]
head = args[args.index("--head") + 1] if "--head" in args else ""
base = [a for a in args if not a.startswith("-") and a not in (out, head)][0]
sha = lambda rev: subprocess.run(["git", "rev-parse", rev], capture_output=True, text=True).stdout.strip()
classes = "goatedit-graph base-" + sha(base) + (" head-" + sha(head) if head else "")
open(os.path.join(".goatedit", "commits.log"), "a").write(" ".join(args) + "\\n")
open(out, "w").write('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10"><g class="%s"><rect width="1" height="1"/></g></svg>' % classes)
''')
    write(os.path.join(user_dir, 'runs', 'commits.yml'), 'name: commits\ntitle: The commits\nargs: ["revision?"]\n'
          'tool: commits.py {revision} -o {output}\noutput: commits.svg\ncommit: "--head {head}"\n')
    log = os.path.join(work, '.goatedit', 'commits.log')
    last_run = lambda: open(log).read().splitlines()[-1] if os.path.exists(log) else ''
    status = lambda g: g.status_line()

    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('t'), 0.4)
        g.type('.run commits ' + first, wait=0.2)
        g.send(ENTER, 0.3)
        n(g.wait_for(lambda g: 'commits.svg' in status(g), 6), f"'.run commits <first>': the graph opens ({status(g).strip()[:60]})")
        g.send(alt('e'), 0.5)
        n(g.wait_for(lambda g: g.view() == 'GRF', 3), f'the graph view has the focus ({g.view()})')

        g.send('n', 0.3)
        n(g.wait_for(lambda g: 'up to commit 1/2' in status(g) and 'second' in status(g), 6),
          f"N from the whole range: up to the first commit since the base, 'up to commit 1/2 ... second' ({status(g).strip()[:80]})")
        n(last_run().startswith(first + ' ') and f'--head {second}' in last_run() and 'commits.upto-' + second[:10] in last_run(),
          f'... run from the base, --head <sha>, its own .upto- file ({last_run()[-70:]})')
        g.send('b', 0.3)
        n(g.wait_for(lambda g: 'commit 1/2 alone' in status(g), 6), f"B: the commit alone, 'commit 1/2 alone' ({status(g).strip()[:80]})")
        n(last_run().startswith(second + '^ ') and f'--head {second}' in last_run() and 'commits.commit-' + second[:10] in last_run(),
          f'... run with <sha>^ and --head <sha> ({last_run()[-70:]})')
        g.send('b', 0.3)
        n(g.wait_for(lambda g: 'up to commit 1/2' in status(g), 6), f"B again: up to it ({status(g).strip()[:80]})")
        g.send('n', 0.3)
        n(g.wait_for(lambda g: 'commit 2/2' in status(g) and 'third' in status(g), 6), f"N: 'commit 2/2 ... third' ({status(g).strip()[:80]})")
        g.send('n', 0.3)
        n(g.wait_for(lambda g: 'commits.svg' in status(g) and 'commit ' not in status(g).split('|', 2)[-1], 4),
          f'N past the last: all of the range again ({status(g).strip()[:80]})')
        g.send('p', 0.3)
        n(g.wait_for(lambda g: 'commit 2/2' in status(g), 6), f"P from the whole range: the last commit ({status(g).strip()[:80]})")
        g.send('p', 0.3)
        n(g.wait_for(lambda g: 'commit 1/2' in status(g), 6), f"P: the one before ({status(g).strip()[:80]})")
        runs = len(open(log).read().splitlines())
        g.send('p', 1.5)
        n(len(open(log).read().splitlines()) == runs and 'commit 1/2' in status(g),
          f'P at the first: draws nothing, stays at 1/2 ({status(g).strip()[:80]})')

        g.send('c', 0.3)
        n(g.wait_text('all of them  (2 commits)', 4), "C: the list - 'all of them  (2 commits)' first")
        n(g.wait_text('third', 2) and g.wait_text('second', 2), '... then the commits, newest first')
        g.send(UP, 0.2)
        g.send(ENTER, 0.3)
        n(g.wait_for(lambda g: 'commit 2/2' in status(g), 6), f"Up from the one drawn (second), Enter: 'third' drawn ({status(g).strip()[:80]})")
        g.send(BACKSPACE, 0.6)
        n(g.wait_for(lambda g: 'commit 1/2' in status(g), 4), f'Backspace: the commit drawn before ({status(g).strip()[:80]})')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#72 Live graph: L keeps a .run graph up to date - a source file written from outside runs it again, reloaded in place; not the active file; no loop; L stops it')
def graph_live(n):
    import time
    sb, work = sandbox('graph_live')
    user_config(sb, "main:\n  autosave_timeout_ms: 0\n")
    write(os.path.join(work, 'a.txt'), 'plain text\n')
    write(os.path.join(work, 'src', 'x.h'), 'struct X {};\n')
    user_dir = os.path.join(sb, 'home', '.config', 'goatedit')
    # An SVG as wide as the runs so far - counted under .goatedit/, which a live graph doesn't follow
    write(os.path.join(user_dir, 'tools', 'counter.py'), '''import os, sys
out = sys.argv[sys.argv.index("-o") + 1]
path = os.path.join(".goatedit", "livecount.txt")
count = int(open(path).read()) + 1 if os.path.exists(path) else 1
open(path, "w").write(str(count))
open(out, "w").write('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d 10"><rect width="1" height="1"/></svg>' % count)
''')
    write(os.path.join(user_dir, 'runs', 'counter.yml'), 'name: counter\ntitle: Runs counted\ntool: counter.py -o {output}\noutput: counter.svg\n')
    count_file = os.path.join(work, '.goatedit', 'livecount.txt')
    count = lambda: int(open(count_file).read()) if os.path.exists(count_file) else 0
    has = lambda g, text: any(text in line for line in g.screen.lines())

    def wait_count(value, seconds):
        end = time.time() + seconds
        while time.time() < end:
            if count() == value:
                return True
            time.sleep(0.2)
        return count() == value

    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('t'), 0.4)
        g.type('.run counter', wait=0.2)
        g.send(ENTER, 0.3)
        n(g.wait_for(lambda g: has(g, 'SVG 1x10'), 6), "'.run counter': the SVG drawn (SVG 1x10)")
        g.send(alt('e'), 0.5)
        n(g.wait_for(lambda g: g.view() == 'GRF', 3), f'the graph view has the focus ({g.view()})')
        g.send('l', 0.5)
        n(g.wait_text('Live:', 2), "L: 'Live: the graph runs again when the code changes'")
        n(g.wait_for(lambda g: 'live' in g.status_line(), 2), f'... the status line says live ({g.status_line().strip()[-30:]})')

        write(os.path.join(work, 'src', 'x.h'), 'struct X { int a; };\n')
        n(wait_count(2, 8), f'a source file written from outside: it runs again (run {count()})')
        n(g.wait_for(lambda g: has(g, 'SVG 2x10'), 4), '... reloaded where it is (SVG 2x10)')
        time.sleep(3.0)
        n(count() == 2, f'... and only once: its own output (.goatedit/) is no change (run {count()})')

        g.send('l', 0.5)
        n(g.wait_text('Live off', 2), 'L again: live off')
        write(os.path.join(work, 'src', 'x.h'), 'struct X { int b; };\n')
        time.sleep(3.0)
        n(count() == 2, f'... a change runs nothing (run {count()})')

        g.send('l', 0.5)
        g.send(alt('p'), 0.5)
        n(tree_select(g, 'a.txt'), 'live again; tree: a.txt')
        g.send(ENTER, 0.6)
        g.send(alt('e'), 0.5)
        n(g.wait_for(lambda g: has(g, 'plain text') and g.view() == 'EDT', 3), f'a.txt in the text view ({g.view()})')
        write(os.path.join(work, 'src', 'x.h'), 'struct X { int c; };\n')
        n(wait_count(3, 8), f'a change while a.txt is in front: it runs (run {count()})')
        time.sleep(1.0)
        n(g.view() == 'EDT' and has(g, 'plain text'), f'... a.txt stays in front - the graph is never made the active file ({g.view()})')
        n(g.quit(), 'quits')
    finally:
        g.kill()

    # Launched with a file, not the folder: no folder is watched - live says so instead of waiting for nothing
    g = Goat(sb, ['a.txt'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('t'), 0.4)
        g.type('.run counter', wait=0.2)
        g.send(ENTER, 0.3)
        n(g.wait_for(lambda g: has(g, 'SVG '), 6), "a file launch: '.run counter' draws")
        g.send(alt('e'), 0.5)
        g.send('l', 0.5)
        n(g.wait_text('no folder is watched', 2), "... L: 'Can't follow - no folder is watched'")
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#75 .run: a recipe runs its tool, the picture / report it writes opens; run again reloads it; list, failures')
def run_tool(n):
    sb, work = sandbox('run_tool')
    user_config(sb, "main:\n  autosave_timeout_ms: 0\n")
    write(os.path.join(work, 'a.txt'), 'plain text\n')
    user_dir = os.path.join(sb, 'home', '.config', 'goatedit')
    # A picture that grows a pixel each run (counted in the work folder): the open one must show the new size
    write(os.path.join(user_dir, 'tools', 'picture.py'), '''import os, struct, sys, zlib
out = sys.argv[sys.argv.index("-o") + 1]
count = int(open("count.txt").read()) + 1 if os.path.exists("count.txt") else 1
open("count.txt", "w").write(str(count))
width, height = count + 1, 2
chunk = lambda kind, data: struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
rows = b"".join(b"\\x00" + b"\\xff\\x00\\x00" * width for _ in range(height))
open(out, "wb").write(b"\\x89PNG\\r\\n\\x1a\\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
                      chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
''')
    write(os.path.join(user_dir, 'tools', 'report.py'), 'import sys\nprint("report about " + " ".join(sys.argv[1:]))\n')
    write(os.path.join(user_dir, 'tools', 'broken.py'), 'import sys\nprint("it broke", file=sys.stderr)\nsys.exit(3)\n')
    write(os.path.join(user_dir, 'runs', 'picture.yml'), 'name: picture\ntitle: A growing picture\ntool: picture.py -o {output}\noutput: picture.png\n')
    write(os.path.join(user_dir, 'runs', 'report.yml'),
          'name: report\ntitle: A report\nargs: [what]\ndefaults:\n  what: "{symbol}"\ntool: report.py {what} {file}\n'
          'output: report_{what}.txt\nstdout: true\n')
    write(os.path.join(user_dir, 'runs', 'broken.yml'), 'name: broken\ntool: broken.py\noutput: b.txt\n')
    write(os.path.join(user_dir, 'runs', 'typo.yml'), 'name: typo\ntool: report.py {nope}\noutput: t.txt\n')
    runs = os.path.join(work, '.goatedit', 'runs')
    has = lambda g, text: any(text in line for line in g.screen.lines())
    g = Goat(sb, ['a.txt'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('t'), 0.4)
        g.type('.run list', wait=0.2)
        g.send(ENTER, 1.0)
        n(g.wait_text('The classes around a type', 3), '.run list: the shipped types')
        n(g.wait_text('.run types [type]', 1), '... with how to call it')
        n(g.wait_text('{nope}', 1), '... and a recipe with a typo, named with what is wrong')

        # A report from the word under the caret (line 1 of a.txt: 'plain'); stdout is the file
        g.send(alt('e'), 0.4)
        g.send(alt('t'), 0.4)
        g.type('.run report', wait=0.2)
        g.send(ENTER, 0.3)
        n(g.wait_for(lambda g: has(g, 'report about plain a.txt'), 6), "'.run report': the report opens, about the caret's word and file")
        n(os.path.isfile(os.path.join(runs, 'report_plain.txt')), '... written in .goatedit/runs/')

        g.send(alt('t'), 0.4)
        g.type('.run picture', wait=0.2)
        g.send(ENTER, 0.3)
        # Shown in the editor; the focus stays in the terminal it was typed in
        n(g.wait_for(lambda g: has(g, 'PNG 2x2'), 6), "'.run picture': the picture in the image view")
        n(g.view() == 'TRM', f'... the focus stays where .run was typed ({g.view()})')
        g.send(alt('t'), 0.4)
        g.type('.run picture', wait=0.2)
        g.send(ENTER, 0.3)
        n(g.wait_for(lambda g: has(g, 'PNG 3x2'), 6), 'run again: the open picture is reloaded (PNG 3x2)')
        n(sum('picture.png' in line for line in g.screen.lines()[:1]) == 1, '... the same tab, not a second one')

        g.send(alt('t'), 0.4)
        g.type('.run broken', wait=0.2)
        g.send(ENTER, 0.3)
        n(g.wait_text('broken failed (exit 3): it broke', 6), 'a failing tool: what it said')
        n(g.wait_for(lambda g: any(l.startswith('  it broke') for l in g.screen.lines()), 3),
          '... and in the console, to read after the status line has moved on')
        g.type('.run nothing', wait=0.2)
        g.send(ENTER, 0.5)
        n(g.wait_text("No recipe 'nothing'", 3), 'an unknown recipe: said')
        g.type('.run report a b', wait=0.2)
        g.send(ENTER, 0.5)
        n(g.wait_text("'report' takes [what]", 3), 'a word too many: said')
        n(g.quit(), 'quits')
    finally:
        g.kill()

    # #107: from the caret in a method body the code index gives the class and the whole function name, not the word
    write(os.path.join(work, 'view.h'), 'namespace app {\n    class View {\n        void InitView();\n    };\n}\n')
    write(os.path.join(work, 'view.cpp'), '#include "view.h"\nusing namespace app;\nvoid View::InitView() {\n    int count = 1;\n}\n')
    write(os.path.join(user_dir, 'runs', 'where.yml'), 'name: where\ntool: report.py {class} {function}\noutput: where.txt\nstdout: true\n')
    # The folder, so it is indexed - a file alone is a buffer, only it in the index
    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('p'), 0.5)
        n(tree_select(g, 'view.cpp'), 'tree: view.cpp')
        g.send(ENTER, 0.6)
        g.send(alt('e'), 0.5)
        g.send(DOWN * 3, 0.3)
        g.send(alt('t'), 0.4)
        # The index is built in the background, a moment after the start (the output, once open, is the active
        # document - so one run)
        g.pump(3.0)
        g.type('.run where', wait=0.2)
        g.send(ENTER, 0.3)
        n(g.wait_for(lambda g: has(g, 'report about app::View app::View::InitView'), 6),
          "'.run where' in View::InitView's body: {class} app::View, {function} app::View::InitView")
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('Cmd/Ctrl+W closes the active file (asks when unsaved, as .cb); in the terminal Ctrl+W stays the shell\'s delete-word')
def close_file(n):
    sb, work = sandbox('close_file')
    # No autosave: it would save the edit before the second Ctrl+W, which then rightly closes at once
    user_config(sb, "main:\n  autosave_timeout_ms: 0\n")
    write(os.path.join(work, 'a.txt'), 'first file\n')
    write(os.path.join(work, 'b.txt'), 'second file\n')
    has = lambda g, text: any(text in line for line in g.screen.lines())
    tab_row = lambda g: g.screen.lines()[0]
    g = Goat(sb, ['a.txt', 'b.txt'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('e'), 0.4)
        n(g.wait_for(lambda g: 'a.txt' in tab_row(g) and 'b.txt' in tab_row(g), 3), f'two files open ({tab_row(g).strip()[:60]!r})')
        active = 'b.txt' if has(g, 'second file') else 'a.txt'
        other = 'a.txt' if active == 'b.txt' else 'b.txt'
        # Unsaved: the question, Cancel keeps it
        g.type('x', wait=0.3)
        g.send(ctrl('w'), 0.6)
        n(g.wait_text('has changes not yet saved', 3), 'unsaved: Ctrl+W asks first')
        g.send(b'c', 0.6)
        n(active in tab_row(g), f'... Cancel keeps it open ({tab_row(g).strip()[:60]!r})')
        g.send(ctrl('w'), 0.6)
        n(g.wait_text('has changes not yet saved', 3), 'Ctrl+W again: asks again')
        g.send(b'd', 0.8)
        n(g.wait_for(lambda g: active not in tab_row(g) and other in tab_row(g), 3), f'Discard: {active} closed ({tab_row(g).strip()[:60]!r})')

        # The terminal: the shell's delete-word, the open file stays
        g.send(alt('t'), 0.4)
        g.type('echo kept gone', wait=0.3)
        g.send(ctrl('w'), 0.6)
        g.send(ENTER, 0.8)
        n(g.wait_text('kept', 3) and not has(g, 'kept gone'), "in the terminal Ctrl+W deletes the word before the cursor ('echo kept gone' -> kept)")
        n(other in tab_row(g), f'... and closes no file ({tab_row(g).strip()[:60]!r})')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#47 Promote to terminal: line, selection')
def promote(n):
    sb, work = sandbox('promote')
    write(os.path.join(work, 'p.sh'), 'echo promoted-$((40+2))\necho one\necho two\necho last\n')
    g = Goat(sb, ['p.sh'], cwd=work)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        g.send(ctrl('enter'), 0.3)
        n(g.wait_text('promoted-42', 4), 'a line, no selection: runs in the terminal (promoted-42)')
        n(g.view() == 'EDT', f'focus stays in the editor ({g.view()})')
        g.send(DOWN, 0.2)
        g.send(SHIFT_DOWN, 0.2)
        g.send(SHIFT_END, 0.3)
        sel_before = selected_rows(g)
        g.send(ctrl('enter'), 0.3)
        ran = g.wait_for(lambda g: g.screen.find('one') is not None and
                         any(t.strip() == 'one' for t in g.screen.lines()) and
                         any(t.strip() == 'two' for t in g.screen.lines()), 4)
        n(ran, 'a selection of two lines: both run (output "one" and "two")')
        n(g.view() == 'EDT', f'focus stays in the editor ({g.view()})')
        sel_after = selected_rows(g)
        n(len(sel_before) == 2 and sel_after == sel_before, f'the selection stays (selected rows {sel_before} -> {sel_after})')
        # send again
        count = sum(1 for t in g.screen.lines() if t.strip() == 'two')
        g.send(ctrl('enter'), 0.3)
        again = g.wait_for(lambda g: sum(1 for t in g.screen.lines() if t.strip() == 'two') > count, 4)
        n(again, 'send again: runs again')
        n(g.quit(), 'quits')
    finally:
        g.kill()


PASTE_READER = r"""
import os, sys, termios, tty, time, select
out = sys.argv[1]
fd = sys.stdin.fileno()
old = termios.tcgetattr(fd)
tty.setraw(fd)
os.write(1, b'\x1b[?2004h')
os.write(1, b'READER-READY\r\n')
data = b''
end = time.time() + float(sys.argv[2])
while time.time() < end:
    r, _, _ = select.select([fd], [], [], 0.1)
    if r:
        data += os.read(fd, 4096)
os.write(1, b'\x1b[?2004l')
termios.tcsetattr(fd, termios.TCSADRAIN, old)
open(out, 'wb').write(data)
print('READER-DONE')
"""


@check('#47 Promote to terminal: a paste into a program (as claude gets it)')
def promote_paste(n):
    def run(cfg):
        sb, work = sandbox('promote_paste' + ('_noenter' if cfg else ''))
        if cfg:
            user_config(sb, cfg)
        write(os.path.join(work, 'reader.py'), PASTE_READER)
        write(os.path.join(work, 'prompt.md'), 'Explain this:\nline two of the prompt\n')
        out = os.path.join(work, 'got.bin')
        g = Goat(sb, ['prompt.md'], cwd=work, skip_user_config=False)
        try:
            g.ready()
            g.send(alt('t'), 0.4)
            g.type(f'python3 reader.py {out} 6', wait=0.1)
            g.send(ENTER, 0.3)
            g.wait_text('READER-READY', 5)
            g.send(alt('e'), 0.4)
            g.send(SHIFT_DOWN, 0.2)
            g.send(SHIFT_END, 0.2)
            g.send(ctrl('enter'), 0.5)
            g.wait_text('READER-DONE', 10)
            g.quit()
        finally:
            g.kill()
        try:
            return open(out, 'rb').read()
        except OSError:
            return None

    got = run(None)
    n.info(f'the program read: {got!r}')
    n(got is not None and got.startswith(b'\x1b[200~') and b'\x1b[201~' in got,
      'the selection arrives as one bracketed paste (\\e[200~ ... \\e[201~)')
    n(got is not None and b'Explain this:' in got and b'line two of the prompt' in got, 'both lines are in the paste')
    n(got is not None and got.endswith(b'\x1b[201~\r'), 'and is sent: Enter right after the paste')
    got = run('terminal:\n  promote_sends_enter: no\n')
    n.info(f'with promote_sends_enter: no, the program read: {got!r}')
    n(got is not None and got.endswith(b'\x1b[201~'), 'promote_sends_enter: no - the paste waits, no Enter')


@check('Big folder: start-up, quit, deep folders, session')
def big_folder(n):
    sb, work = sandbox('big_folder')
    nm = os.path.join(work, 'node_modules')
    t0 = time.time()
    for i in range(1500):
        d = os.path.join(nm, f'pkg{i:04d}', 'lib')
        os.makedirs(d)
        for j in range(40):
            open(os.path.join(d, f'f{j}.js'), 'w').close()
    deep = os.path.join(work, 'a', 'b', 'c', 'd', 'e', 'f')
    os.makedirs(deep)
    write(os.path.join(deep, 'deep.txt'), 'deep file\n')
    write(os.path.join(work, 'top.txt'), 'top\n')
    n.info(f'tree: 1500 packages x 40 files = 60000 files in node_modules (not ignored), a/b/c/d/e/f/deep.txt; made in {time.time() - t0:.1f}s')

    # .q! right after start-up
    g = Goat(sb, ['.'], cwd=work)
    try:
        up = g.wait_for(lambda g: 'GoatEdit v' in g.status_line(), 10)
        t_up = time.time() - g.started
        n(up, f'status line up in {t_up:.2f}s')
        g.send(ESC, 0.2)
        g.type('.q!', per_key=0.02, wait=0.0)
        t_q = time.time()
        g.send(ENTER, 0.0)
        exited = g.wait_exit(5)
        n(exited and time.time() - t_q < 1.0, f'.q! right after start-up exits at once ({time.time() - t_q:.2f}s from Enter)')
    finally:
        g.kill()

    g = Goat(sb, ['.'], cwd=work)
    try:
        g.ready(10)
        # answers at once: a view switch while the scan/index runs
        lat = []
        for key, want in ((alt('t'), 'TRM'), (alt('e'), 'EDT'), (alt('p'), 'WSP')):
            t = time.time()
            g.send(key, 0.0)
            g.wait_for(lambda g: g.view() == want, 3)
            lat.append(time.time() - t)
        n(max(lat) < 0.5, f'the window answers at once while scanning (view switches in {", ".join(f"{x * 1000:.0f}" for x in lat)} ms)')
        # deep folders open when expanded
        path_ok = True
        for name in ('a', 'b', 'c', 'd', 'e', 'f'):
            if not tree_select(g, name):
                path_ok = False
                n(False, f'tree: found folder {name}')
                break
            g.send(ENTER, 0.4)
        if path_ok:
            n(g.screen.find('deep.txt') is not None, 'folders below the fourth level open when expanded (deep.txt shows)')
            if tree_select(g, 'deep.txt'):
                g.send(ENTER, 0.6)
        g.send(alt('e'), 0.4)
        n('deep.txt' in g.status_line(), f'deep.txt opened ({g.status_line().split("|")[2].strip() if g.status_line().count("|") > 2 else "?"})')
        t_q = time.time()
        g.quick('.q!', 0.0)
        exited = g.wait_exit(5)
        n(exited, f'quits ({time.time() - t_q:.2f}s)')
    finally:
        g.kill()

    g = Goat(sb, ['.'], cwd=work)
    try:
        g.ready(10)
        g.send(alt('e'), 0.5)
        n(g.wait_text('deep file', 3), f'the session file deep in the tree reopens ({g.status_line().split("|")[2].strip() if g.status_line().count("|") > 2 else "?"})')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#23 Single-folder project')
def single_folder(n):
    sb, work = sandbox('single_folder')
    git(work, 'init', '-q')
    write(os.path.join(work, '.goatedit', 'config.yml'), 'main:\n  tabsize: 4\n')
    write(os.path.join(work, 'a.txt'), 'file a\n')
    write(os.path.join(work, 'b.txt'), 'file b\n')
    # a session: open b.txt in a project launch
    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.quick('.o b.txt', 0.8)
        g.quit()
    finally:
        g.kill()
    n.info(f'session made by "goatedit ." with b.txt open: {sorted(os.listdir(os.path.join(work, ".goatedit")))}')

    g = Goat(sb, ['a.txt', '.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        err = g.stderr()
        want = f"not a single-folder launch - project settings in '{os.path.realpath(work)}/.goatedit' not used"
        hit = [l for l in err.splitlines() if 'single-folder' in l]
        n(any(want in l for l in hit) or any("not a single-folder launch" in l and ".goatedit" in l for l in hit),
          f'goatedit a.txt . : stderr says "not a single-folder launch ..." : {hit[:1]}')
        n(g.screen.find('goatedit: not a single-folder launch') is not None,
          'the terminal panel says it too (#50 - stderr is lost through goat / a launcher)')
        g.send(alt('e'), 0.4)
        n(g.screen.find('file b') is None, 'no session restored (b.txt not open)')
        g.send(alt('t'), 0.4)
        g.type('touch made-in-terminal.txt', wait=0.1)
        g.send(ENTER, 0.3)
        n(g.wait_text('made-in-terminal.txt', 4), 'a file created in the terminal shows in the tree')
        g.quit()
    finally:
        g.kill()

    g = Goat(sb, ['.'], cwd=work, skip_user_config=False)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        hit = [l for l in g.stderr().splitlines() if 'single-folder' in l]
        n(not hit, f'goatedit . : no warning {hit[:1]}')
        n(g.wait_text('file b', 3), 'goatedit . : the session restores (b.txt open)')
        n(g.quit(), 'quits')
    finally:
        g.kill()


CMAKE_SAMPLE = """cmake_minimum_required(VERSION 3.28)
project(demo VERSION 1.0)
ADD_EXECUTABLE(app main.cpp)
add_library(lib STATIC a.cpp)
target_link_libraries(app PUBLIC lib)
find_package(Threads REQUIRED)
set(public_name x)
if(WIN32)
  foreach(item IN LISTS ITEMS)
    message(STATUS "item ${item} in ${PROJECT_NAME}")
  endforeach()
endif()
function(do_it arg)
  set(${arg}_${SUFFIX} ON)
  set(NESTED ${A_${B}})
  option(USE_X "use x" OFF)
endfunction()
target_compile_definitions(app PRIVATE $<$<CONFIG:Debug>:DBG=1>)
#[[ a block
comment over lines ]]
# plain comment
"""


@check('#11 CMake highlighting')
def cmake(n):
    sb, work = sandbox('cmake')
    write(os.path.join(work, 'CMakeLists.txt'), CMAKE_SAMPLE)
    write(os.path.join(work, 'extra.cmake'), 'add_subdirectory(sub)\nIF(UNIX)\nENDIF()\n')
    g = Goat(sb, ['CMakeLists.txt', 'extra.cmake'], cwd=work, rows=60, cols=140)   # .ll lists every language - room for all of them in the panel
    try:
        g.ready()
        g.send(alt('e'), 0.6)
        lines = g.screen.lines()

        def row_of(text):
            for r, t in enumerate(lines):
                if '│' in t and text in t:
                    return r
            return None

        def col(text, word, nth=0):
            r = row_of(text)
            if r is None:
                return None
            line = ''.join(c for c, _, _ in g.screen.cells[r])
            start = line.find('│') + 1
            pos = start
            for _ in range(nth + 1):
                pos = line.find(word, pos)
                if pos < 0:
                    return None
                pos += 1
            return g.screen.cells[r][pos - 1][1]

        blue = col('cmake_minimum_required', 'cmake_minimum_required')
        default = col('project(demo', 'demo')
        c = {
            'cmake_minimum_required': blue,
            'ADD_EXECUTABLE (upper)': col('ADD_EXECUTABLE', 'ADD_EXECUTABLE'),
            'add_library': col('add_library', 'add_library'),
            'if': col('if(WIN32)', 'if'),
            'foreach': col('foreach(item', 'foreach'),
            'function': col('function(do_it', 'function'),
            'endforeach': col('endforeach', 'endforeach'),
            'PUBLIC': col('target_link_libraries', 'PUBLIC'),
            'REQUIRED': col('find_package', 'REQUIRED'),
            'VERSION': col('cmake_minimum_required', 'VERSION'),
            'public_name (lower)': col('set(public_name', 'public_name'),
            'string': col('message(STATUS', '"item'),
            '${item} in string': col('message(STATUS', '${item}'),
            '${arg}': col('set(${arg}', '${arg}'),
            '${A_${B}} nested': col('set(NESTED', '${A_'),
            'inner ${B}': col('set(NESTED', '${B}'),
            '$<...>': col('target_compile_definitions', '$<'),
            'ON': col('set(${arg}', 'ON'),
            'OFF': col('option(USE_X', 'OFF'),
            '#[[ first line': col('#[[ a block', '#[['),
            'block comment 2nd line': col('comment over lines', 'comment'),
            '# comment': col('# plain comment', '#'),
            'default text (demo)': default,
        }
        for k, v in c.items():
            n.info(f'{k:24s} {v}')
        red = c['VERSION']
        n(blue == '6699cc', f'commands blue (cmake_minimum_required {blue})')
        n(c['ADD_EXECUTABLE (upper)'] == blue and c['add_library'] == blue, 'commands blue in any case (ADD_EXECUTABLE, add_library)')
        kw = {c['if'], c['foreach'], c['function'], c['endforeach']}
        n(len(kw) == 1 and None not in kw and blue not in kw and default not in kw, f'if/foreach/function/endforeach as keywords (one colour, not command blue): {kw}')
        n(red == 'ec5f66' and c['PUBLIC'] == red and c['REQUIRED'] == red, f'PUBLIC / REQUIRED / VERSION red ({c["PUBLIC"]}, {c["REQUIRED"]}, {red})')
        n(c['public_name (lower)'] != red, f'public_name (lower case) not red ({c["public_name (lower)"]})')
        var = c['${arg}']
        n(var not in (None, default), f'${{VAR}} coloured ({var})')
        n(c['${item} in string'] == var and c['string'] not in (var, None), f'${{VAR}} inside a string coloured as a variable ({c["${item} in string"]} vs string {c["string"]})')
        n(c['${A_${B}} nested'] == var and c['inner ${B}'] == var, f'nested ${{A_${{B}}}} coloured ({c["${A_${B}} nested"]}, inner {c["inner ${B}"]})')
        n(c['$<...>'] not in (None, default), f'$<...> coloured ({c["$<...>"]})')
        com = c['# comment']
        n(c['#[[ first line'] == com and c['block comment 2nd line'] == com, f'#[[ ]] comment over lines ({c["#[[ first line"]}, 2nd line {c["block comment 2nd line"]}, # {com})')
        n(c['ON'] not in (None, default) and c['ON'] == c['OFF'], f'ON / OFF coloured ({c["ON"]}, {c["OFF"]})')
        # the .cmake file
        g.send(ESC + b'\\', 0.8)
        r = g.screen.find('add_subdirectory')
        n(r is not None and g.screen.cells[r[0]][r[1]][1] == blue, f'a *.cmake file highlights too (add_subdirectory {g.screen.cells[r[0]][r[1]][1] if r else None})')
        r = g.screen.find('IF(UNIX)')
        n(r is not None and g.screen.cells[r[0]][r[1]][1] in kw, 'IF (upper case) as keyword in *.cmake')
        # .ll
        g.quick('.ll cmake', 1.0)
        ll = [t for t in g.screen.lines() if t.strip().startswith('cmake')]
        n(any('CMakeLists.txt' in t for t in ll), f'.ll lists cmake with CMakeLists.txt: {[t.strip()[:60] for t in ll[:1]]}')
        # Ctrl+/ comments with #
        g.send(alt('e'), 0.4)
        g.send(ESC + b'\'', 0.8)        # back to CMakeLists.txt
        g.send(ctrl('/'), 0.6)
        first = [t for r, num, t in g.editor_rows() if num == 1]
        n(bool(first) and first[0].startswith('#') and 'cmake_minimum_required' in first[0], f'Ctrl+/ comments with #: {first[:1]}')
        g.send(ctrl('/'), 0.6)
        first = [t for r, num, t in g.editor_rows() if num == 1]
        n(bool(first) and first[0].startswith('cmake_minimum_required'), f'Ctrl+/ again uncomments: {first[:1]}')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#11 Python: highlighted, ":" indents, a crash in python3 -> F8 to its line')
def python(n):
    sb, work = sandbox('python')
    write(os.path.join(work, 'game.py'), '@dataclass\nclass Player(Sprite):\n    pass\n\n'
                                        'def greet(name):\n    print(f"hi {name}", 42)  # says hi\n')
    write(os.path.join(work, 'crash.py'), 'def divide(a, b):\n    return a / b\n\nprint(divide(1, 0))\n')
    g = Goat(sb, ['game.py'], cwd=work)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        r = g.screen.find('def greet')
        if n(r is not None, 'game.py shown'):
            row = r[0]
            colours = {w: g.screen.colour_of(row, w) for w in ('def', 'greet')}
            row = g.screen.find('print(')[0]
            colours.update({w: g.screen.colour_of(row, w) for w in ('print', 'f"hi', '42', '#')})
            deco = g.screen.colour_of(g.screen.find('@dataclass')[0], '@dataclass')
            klass = g.screen.colour_of(g.screen.find('Player')[0], 'Player')
            n.info(f'colours: {colours}, decorator {deco}, class name {klass}')
            n(None not in colours.values() and len(set(colours.values())) >= 5,
              'keyword / def name / built-in / string / number / comment - at least 5 colours')
            n(deco is not None and deco != colours['def'], 'the decorator has a colour of its own')
        # A new line after 'if x:' is indented one level more
        g.send(PGDN, 0.2)
        g.send(END, 0.2)
        g.send(ENTER, 0.2)
        g.type('if x:', wait=0.2)
        g.send(ENTER, 0.2)
        g.type('y', wait=0.4)
        rows = [g.screen.text(r) for r in range(g.screen.rows)]
        line = next((t for t in rows if t.rstrip().endswith('y') and '        y' in t), None)
        n(line is not None, 'after "if x:" + Enter the next line is indented 4 more')
        # Run a script that crashes: the traceback is a build message, F8 goes to the line that failed
        g.send(alt('t'), 0.5)
        g.type('python3 crash.py', wait=0.2)
        g.send(ENTER, 0.3)
        n(g.wait_text('ZeroDivisionError', 8), 'python3 ran in the terminal')
        n(g.wait_text('build: 1 error', 4), 'when it ends: "build: 1 error" on the status line')
        g.send(F8, 0.8)
        g.wait_for(lambda g: 'l: ' in g.status_line(), 6)
        n('crash.py' in g.status_line() or 'crash.py' in ''.join(g.screen.lines()), 'F8 opened crash.py')
        n(g.cursor_line() == 2, f'F8: at line 2, "return a / b" (cursor line {g.cursor_line()})')
        plain, marked = gutter_colour(g, 1), gutter_colour(g, 2)
        n(None not in (plain, marked) and plain != marked, f'the line with the error has its number coloured ({marked} vs {plain})')
        g.send(ESC, 0.3)
        g.quick('.q!', 0.5)
    finally:
        g.kill()


@check('#89 Go: highlighted (method names, raw strings, hex floats), tabs, go.mod; a panic in go run -> F8 to its line')
def go(n):
    sb, work = sandbox('go')
    write(os.path.join(work, 'go.mod'), 'module example.com/hello\n\ngo 1.22\n')
    write(os.path.join(work, 'main.go'), 'package main\n\nimport "fmt"\n\n// Server says hi\ntype Server struct {\n'
                                        '\tname string `json:"name"`\n}\n\nfunc (s *Server) Hello(n int) string {\n'
                                        '\treturn fmt.Sprintf("hi %v", 0x1p3)\n}\n')
    write(os.path.join(work, 'crash', 'main.go'), 'package main\n\nfunc index(a []int, i int) int {\n\treturn a[i]\n}\n\n'
                                                 'func main() {\n\tprintln(index([]int{1, 2, 3}, 5))\n}\n')
    g = Goat(sb, ['main.go'], cwd=work)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        r = g.screen.find('func (s')
        if n(r is not None, 'main.go shown'):
            row = r[0]
            colours = {w: g.screen.colour_of(row, w) for w in ('func', 'Hello', 'string')}
            row = g.screen.find('Sprintf')[0]
            colours.update({w: g.screen.colour_of(row, w) for w in ('"hi', '0x1p3')})
            colours['// Server'] = g.screen.colour_of(g.screen.find('// Server')[0], '// Server')
            server = g.screen.colour_of(g.screen.find('type Server')[0], 'Server')
            tag = g.screen.colour_of(g.screen.find('`json')[0], '`json')
            n.info(f'colours: {colours}, type name {server}, tag {tag}')
            n(None not in colours.values() and len(set(colours.values())) >= 5,
              'keyword / method name / type / string / number / comment - at least 5 colours')
            n(colours['Hello'] != g.screen.colour_of(row, 'fmt'), 'the method name (after the receiver) is coloured')
            n(tag is not None and tag == colours['"hi'], 'a raw string (the struct tag) is a string')
        # A new block indents with a tab (gofmt), not spaces
        g.send(PGDN, 0.2)
        g.send(END, 0.2)
        g.send(ENTER, 0.2)
        g.type('func f() {', wait=0.2)
        g.send(ENTER, 0.2)
        g.type('x', wait=0.3)
        g.quick('.s', 0.8)
        with open(os.path.join(work, 'main.go')) as f:
            text = f.read()
        n('func f() {\n\tx' in text, f'after "{{" + Enter the new line starts with a tab: {text[-24:]!r}')
        # go.mod is its own small language
        g.quick('.ll gomod', 1.0)
        n(g.screen.find('gomod') is not None, '.ll lists gomod')
        g.send(alt('e'), 0.4)
        # A panic: the trace is a build message, F8 goes to the frame that is the program's own
        if shutil.which('go') is None:
            n.skip('no go on the PATH - the panic part needs it')
        g.send(alt('t'), 0.5)
        g.type('go run ./crash', wait=0.2)
        g.send(ENTER, 0.3)
        # A fresh GOCACHE (the sandbox HOME) builds the runtime first
        if not n(g.wait_text('index out of range', 90), 'go run panicked in the terminal'):
            n.info('screen: ' + ' / '.join(t.strip() for t in g.screen.lines() if t.strip())[-600:])
        n(g.wait_text('build: 1 error', 6), 'when it ends: "build: 1 error" on the status line')
        g.send(F8, 0.8)
        g.wait_for(lambda g: 'l: ' in g.status_line(), 6)
        n('main.go' in g.status_line() or 'crash' in ''.join(g.screen.lines()), 'F8 opened crash/main.go')
        n(g.cursor_line() == 4, f'F8: at line 4, "return a[i]" (cursor line {g.cursor_line()})')
        g.send(ESC, 0.3)
        g.quick('.q!', 0.5)
    finally:
        g.kill()


@check('#102 Java: highlighted (types, annotations, text blocks, numbers); an exception in java -> F8 to its line')
def java(n):
    sb, work = sandbox('java')
    src = os.path.join(work, 'src', 'main', 'java', 'com', 'example')
    write(os.path.join(src, 'App.java'), 'package com.example;\n\nimport com.example.store.Store;\n\n/** Says hi */\n'
                                       'public class App {\n    @Deprecated\n    static long big = 0xFFL;\n\n'
                                       '    public static void main(String[] args) {\n        String text = """\n'
                                       '            hi "there" if\n            """;\n'
                                       '        System.out.println(text + Store.read("a.txt"));\n    }\n}\n')
    write(os.path.join(src, 'store', 'Store.java'), 'package com.example.store;\n\npublic class Store {\n'
                                                     '    public static String read(String name) {\n'
                                                     '        throw new IllegalStateException("disk gone: " + name);\n'
                                                     '    }\n}\n')
    # The JDK is found through JAVA_HOME where there is one (the sandbox HOME hides a user's own JDKs)
    env = {'JAVA_HOME': os.environ['JAVA_HOME']} if os.environ.get('JAVA_HOME') else None
    g = Goat(sb, ['src/main/java/com/example/App.java'], cwd=work, env=env)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        r = g.screen.find('public class App')
        if n(r is not None, 'App.java shown'):
            row = r[0]
            colours = {w: g.screen.colour_of(row, w) for w in ('public', 'App')}
            colours['@Deprecated'] = g.screen.colour_of(g.screen.find('@Deprecated')[0], '@Deprecated')
            colours['long'] = g.screen.colour_of(g.screen.find('static long')[0], 'long')
            colours['0xFFL'] = g.screen.colour_of(g.screen.find('0xFFL')[0], '0xFFL')
            colours['"a.txt"'] = g.screen.colour_of(g.screen.find('"a.txt"')[0], '"a.txt"')
            colours['/** Says'] = g.screen.colour_of(g.screen.find('/** Says')[0], '/** Says')
            inside = g.screen.colour_of(g.screen.find('hi "there" if')[0], 'if')
            n.info(f'colours: {colours}, "if" inside the text block {inside}')
            n(None not in colours.values() and len(set(colours.values())) >= 6,
              'keyword / type name / annotation / primitive / number / string / comment - at least 6 colours')
            n(inside is not None and inside == colours['"a.txt"'], 'a keyword inside a text block is string')
        g.quick('.ll java', 1.0)
        n(g.screen.find('java.yml') is not None, '.ll lists java (java.yml)')
        g.send(alt('e'), 0.4)
        # An uncaught exception: the trace is a build message, F8 goes to the program's own frame
        if shutil.which('javac') is None:
            n.skip('no javac on the PATH - the exception part needs it')
        g.send(alt('t'), 0.5)
        g.type('javac -d out src/main/java/com/example/App.java src/main/java/com/example/store/Store.java && '
               'java -cp out com.example.App', wait=0.2)
        g.send(ENTER, 0.3)
        if not n(g.wait_text('disk gone', 60), 'java threw in the terminal'):
            n.info('screen: ' + ' / '.join(t.strip() for t in g.screen.lines() if t.strip())[-600:])
        n(g.wait_text('build: 1 error', 6), 'when it ends: "build: 1 error" on the status line')
        g.send(F8, 0.8)
        g.wait_for(lambda g: 'l: ' in g.status_line(), 6)
        n('Store.java' in g.status_line() or 'class Store' in ''.join(g.screen.lines()), 'F8 opened store/Store.java')
        n(g.cursor_line() == 5, f'F8: at line 5, the throw (cursor line {g.cursor_line()})')
        g.send(ESC, 0.3)
        g.quick('.q!', 0.5)
    finally:
        g.kill()


@check('#35 Short-file scroll window')
def short_scroll(n):
    sb, work = sandbox('short_scroll')
    g = Goat(sb, ['new.txt'], cwd=work, rows=40)
    try:
        g.ready()
        g.send(alt('e'), 0.5)
        for i in range(1, 13):
            g.type(f'line {i}', per_key=0.01, wait=0.02)
            if i < 12:
                g.send(ENTER, 0.05)
        g.pump(0.3)
        rows = g.editor_rows()
        top0 = next((num for r, num, t in rows if num is not None), None)
        n(top0 == 1, f'a dozen lines: line 1 at the top ({top0})')
        g.send(PGDN, 0.4)
        rows = g.editor_rows()
        top1 = next((num for r, num, t in rows if num is not None), None)
        n.info(f'after PageDown: top line {top1}, cursor l: {g.cursor_line()}')
        for _ in range(6):
            g.send(UP, 0.05)
        g.send(END, 0.1)
        tops = []
        for i in range(10):
            g.send(ENTER, 0.15)
            rows = g.editor_rows()
            tops.append(next((num for r, num, t in rows if num is not None), None))
        n.info(f'top line after each Enter: {tops}')
        n(all(t == 1 for t in tops), 'Enter in the middle: the top line stays (view not full yet)')
        n(g.quit(), 'quits')
    finally:
        g.kill()



def repo_root():
    return os.path.abspath(os.path.join(os.path.dirname(Goat.EXE), '..'))


@check('#40 The key reference matches the keymaps')
def keys_doc(n):
    script = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'gen-keys.py')
    r = subprocess.run([sys.executable, script, '--check'], capture_output=True, text=True)
    n(r.returncode == 0, f'docs/keys.md is what scripts/gen-keys.py writes: {(r.stdout + r.stderr).strip()}')


@check('#24 Stale assets: install.sh --user')
def install_stale(n):
    if platform.system() != 'Linux':
        n.skip('install.sh is the Linux install')
    sb, _ = sandbox('install_stale')
    home = os.path.join(sb, 'home')
    env = dict(os.environ, HOME=home)
    build = os.path.dirname(Goat.EXE)
    script = os.path.join(repo_root(), 'scripts', 'install.sh')
    r = subprocess.run([script, '--user', '--build-dir', build], env=env, capture_output=True, text=True)
    n(r.returncode == 0, f'install --user into a sandbox HOME (exit {r.returncode})')
    assets = os.path.join(home, '.local', 'share', 'goatedit')
    manifest = os.path.join(assets, 'install_manifest.txt')
    stale = os.path.join(assets, 'zz_removed_asset.yml')
    # what a previous install shipped and this build no longer has: on disk and in the manifest
    write(stale, 'x: 1\n')
    with open(manifest, 'a') as f:
        f.write('\n' + stale + '\n')
    r = subprocess.run([script, '--user', '--build-dir', build], env=env, capture_output=True, text=True)
    n(r.returncode == 0, f'install again (exit {r.returncode})')
    n(not os.path.exists(stale), 'a file the build no longer has is gone from ~/.local/share/goatedit')
    n('zz_removed_asset' not in open(manifest).read(), 'and from the manifest')
    exe = os.path.join(home, '.local', 'bin', 'goatedit')
    r = subprocess.run([exe, '--help'], env=env, capture_output=True, text=True)
    n('cmdline startup options' in (r.stdout + r.stderr), f'the installed goatedit runs (--help prints its options; exit {r.returncode})')


@check('#46 / #49 SDL backend with no display')
def sdl_no_display(n):
    if platform.system() != 'Linux':
        n.skip('Linux only (the no-display fallback is SDL2/X11)')
    sb, work = sandbox('sdl_no_display')
    env = {'HOME': os.path.join(sb, 'home'), 'PATH': '/usr/bin:/bin', 'TERM': 'xterm-256color', 'XDG_SESSION_TYPE': 'x11'}
    p = subprocess.Popen([Goat.EXE, '--backend', 'sdl', '--skip-user-config', '.'], cwd=work, env=env,
                         stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        out, _ = p.communicate(timeout=6)
        rc = p.returncode
        n(rc == 1 or (rc not in (None,) and rc > 0 and rc < 128), f'fails with a message (exit {rc}): {out.decode(errors="replace").strip()[-200:]!r}')
    except subprocess.TimeoutExpired:
        maps = open(f'/proc/{p.pid}/maps').read()
        driver = 'kmsdrm (gbm + /dev/dri render node)' if 'libgbm' in maps else 'unknown'
        n(False, f'still running after 6 s with no display - SDL picked {driver}, nothing visible')
        p.kill()
        p.communicate()
    # The way out: SIGTERM arrives as SDL_QUIT. A driver asked for by name is let through, so 'offscreen' runs the
    # editor with no display - it used to exit() past the screen's Close and crash in ~SDLFontManager (SIGSEGV).
    p = subprocess.Popen([Goat.EXE, '--backend', 'sdl', '--skip-user-config', '.'], cwd=work,
                         env=dict(env, SDL_VIDEODRIVER='offscreen'),
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(3)
    if p.poll() is not None:
        n(False, f'SDL_VIDEODRIVER=offscreen: still running after 3 s (exit {p.returncode})')
        return
    p.terminate()
    try:
        rc = p.wait(timeout=5)
    except subprocess.TimeoutExpired:
        p.kill()
        rc = p.wait()
    n(rc == 0, f'SIGTERM (SDL_QUIT): quits cleanly (exit {rc}{", SIGSEGV" if rc == -11 else ""})')


@check('#46 In the desktop session: a window')
def desktop_window(n):
    if platform.system() != 'Linux' or shutil.which('xdotool') is None:
        n.skip('needs Linux, X11 and xdotool')
    display = os.environ.get('DISPLAY') or ':0'
    # Linux opens on X11 by default (sdl.video_driver, XWayland on a Wayland desktop) - the plain run's window is
    # found with the X11 tools. On a Wayland desktop the native route is run too: X11 tools can't see that window, so it
    # must stay up and quit cleanly.
    runtime = os.environ.get('XDG_RUNTIME_DIR', '')
    wayland = bool(os.environ.get('WAYLAND_DISPLAY')) or (runtime and os.path.exists(os.path.join(runtime, 'wayland-0')))
    # The desktop may export SDL_VIDEODRIVER=wayland for every app (Budgie does) - the setting decides over it
    runs = [('default (x11)', {}, True)]
    if wayland:
        runs.append(('sdl.video_driver: wayland', {'SDL_VIDEODRIVER': 'wayland'}, False))
    sb, work = sandbox('desktop_window')
    for label, extra, look_for_window in runs:
        env = dict(os.environ, DISPLAY=display, **extra)
        args = [Goat.EXE, '--skip-user-config', '.']
        if look_for_window:
            env.pop('WAYLAND_DISPLAY', None)
        else:
            # The native route through the setting, in the sandbox HOME's user config
            user_config(sb, 'sdl:\n  video_driver: wayland\n')
            env['HOME'] = os.path.join(sb, 'home')
            env.pop('XDG_CONFIG_HOME', None)
            args = [Goat.EXE, '.']
        p = subprocess.Popen(args, cwd=work, env=env,
                             stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            wids = []
            for _ in range(20 if look_for_window else 12):
                time.sleep(0.25)
                r = subprocess.run(['xdotool', 'search', '--pid', str(p.pid)], env=env, capture_output=True, text=True)
                wids = r.stdout.split()
                if wids:
                    break
            mine = []
            for w in wids:
                pid = subprocess.run(['xprop', '-id', w, '_NET_WM_PID'], env=env, capture_output=True, text=True).stdout
                name = subprocess.run(['xdotool', 'getwindowname', w], env=env, capture_output=True, text=True).stdout.strip()
                if pid.strip().endswith(str(p.pid)):
                    mine.append((w, name))
            if look_for_window:
                n(bool(mine), f'{label}: plain goatedit in the desktop session ({display}) opens a window: {mine}')
            else:
                n(not mine, f'{label}: no X11 window - it is on Wayland: {mine}')
            n(p.poll() is None, f'{label}: keeps running (no ANSI fallback, no exit)')
            # SIGTERM arrives as SDL_QUIT - the same way out as closing the window (#49: it crash-dumped)
            p.terminate()
            try:
                rc = p.wait(timeout=5)
            except subprocess.TimeoutExpired:
                rc = None
            n(rc == 0, f'{label}: SIGTERM / window close: quits cleanly (exit {rc}{", SIGSEGV" if rc == -11 else ""})')
        finally:
            if p.poll() is None:
                p.kill()
            p.wait()


@check('#88 Close files from the open-files list: Ctrl+W on a row, the list stays; unsaved asks')
def openfiles_close(n):
    sb, work = sandbox('openfiles_close')
    for name in ('alpha.txt', 'beta.txt', 'gamma.txt'):
        write(os.path.join(work, name), name + '\n')
    # Autosave off: it would save the edit before the question could be asked
    user_config(sb, 'main:\n  autosave_timeout_ms: 0\n')
    g = Goat(sb, ['alpha.txt', 'beta.txt', 'gamma.txt'], cwd=work, skip_user_config=False)

    def header():
        return next((t for t in g.screen.lines() if '[Files]' in t), '')

    try:
        g.ready()
        g.send(alt('e'), 0.4)
        n(all(name in header() for name in ('alpha', 'beta', 'gamma')), f'three files open ({header().strip()[:80]})')
        g.send(ctrl('e'), 0.6)
        n(g.wait_text('Ctrl+W : Close file', 3), 'the list names its key on the status row')
        g.type('beta', wait=0.3)
        g.send(ctrl('w'), 0.6)
        n(g.wait_text('no hits', 3), 'beta closed - the list stays, the filter kept ("no hits")')
        g.send(ESC, 0.5)
        n('beta' not in header() and 'alpha' in header() and 'gamma' in header(), f'the header without it ({header().strip()[:80]})')

        # Unsaved: the question on top of the list, Discard closes it
        g.type('x', wait=0.3)
        edited = next((name for name in ('alpha', 'gamma') if f'* {name}' in header() or f'*{name}' in header()), None)
        n(edited is not None, f'an edit in the shown file ({header().strip()[:80]})')
        g.send(ctrl('e'), 0.6)
        g.type(edited or 'gamma', wait=0.3)
        g.send(ctrl('w'), 0.6)
        n(g.wait_text('has changes not yet saved', 3), 'unsaved: asks')
        g.type('d', wait=0.6)
        n(g.wait_for(lambda g: g.screen.find('has changes not yet saved') is None, 3), 'Discard: the question goes')
        n(g.screen.find('Ctrl+W : Close file') is not None, 'the list is back under it')
        g.send(ESC, 0.5)
        n(edited not in header(), f'{edited} closed, the edit dropped ({header().strip()[:80]})')
        with open(os.path.join(work, (edited or 'gamma') + '.txt')) as f:
            n(f.read() == (edited or 'gamma') + '.txt\n', 'the file on disk as it was')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#90 part 1: Ctrl+click on a URL in the terminal opens it (a wrapped one whole) - a fake opener, not your browser')
def terminal_url(n):
    sb, work = sandbox('terminal_url')
    write(os.path.join(work, 'notes.txt'), 'notes\n')
    # 'open' (macOS) / 'xdg-open' (Linux) first on PATH: each writes its arguments to a file, one line per call
    fake_bin = os.path.join(sb, 'fakebin')
    opened = os.path.join(sb, 'opened.txt')
    for name in ('open', 'xdg-open'):
        write(os.path.join(fake_bin, name), f'#!/bin/sh\nfor a in "$@"; do printf "%s\\n" "$a"; done >> {opened}\n')
        os.chmod(os.path.join(fake_bin, name), 0o755)
    env = {'PATH': fake_bin + os.pathsep + os.environ.get('PATH', '')}
    g = Goat(sb, ['notes.txt'], cwd=work, env=env)

    def ctrl_click(col, row):
        # SGR button code 16 = Ctrl held, as xterm reports it
        g.send(f'\x1b[<16;{col + 1};{row + 1}M'.encode(), 0.1)
        g.send(f'\x1b[<16;{col + 1};{row + 1}m'.encode(), 0.8)

    def opened_urls():
        if not os.path.exists(opened):
            return []
        with open(opened) as f:
            return [line.rstrip('\n') for line in f if line.strip()]

    try:
        g.ready()
        g.send(alt('t'), 0.5)
        g.type("printf 'upload failed, see https://ci.example.com/build/1234?log=1 (retrying)\\n'", wait=0.2)
        g.send(ENTER, 0.8)
        at = g.screen.find('see https://ci.example')
        n(at is not None, 'the line is in the terminal')
        if at:
            ctrl_click(at[1] + 12, at[0])
            n(g.wait_for(lambda g: opened_urls() == ['https://ci.example.com/build/1234?log=1'], 4),
              f'Ctrl+click on it: the opener got the URL alone, ")" and the rest left out ({opened_urls()})')

        # Longer than the terminal is wide: wrapped over rows, read as one - click its last row
        long_url = 'https://logs.example.com/' + '/'.join(f'segment{i:03d}' for i in range(20)) + '/end.log'
        g.type(f"printf '%s\\n' '{long_url}'", wait=0.2)
        g.send(ENTER, 0.8)
        tail = g.screen.find('/end.log')
        n(tail is not None and g.screen.text(tail[0]).find('https://') < 0, 'the URL wraps (its end on a row of its own)')
        if tail:
            ctrl_click(tail[1] + 2, tail[0])
            n(g.wait_for(lambda g: long_url in opened_urls(), 4), 'Ctrl+click on its last row: the whole URL opened')
        # A plain word: nothing opened
        count = len(opened_urls())
        word = g.screen.find('upload failed')
        if word:
            ctrl_click(word[1] + 1, word[0])
            g.pump(0.8)
            n(len(opened_urls()) == count, 'Ctrl+click on a word: nothing opened')
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#90 part 2: select in the terminal with the mouse - drag, double / triple click - and copy (Ctrl+Shift+C)')
def terminal_select(n):
    sb, work = sandbox('terminal_select')
    write(os.path.join(work, 'notes.txt'), 'notes\n')
    g = Goat(sb, ['notes.txt'], cwd=work)
    copy_key = b'\x1b[99;6u'      # Ctrl+Shift+C (kitty CSI u) - Ctrl+C alone is the interrupt

    def copied():
        """The last text the editor put on the clipboard - the ANSI backend sends it out as OSC 52"""
        found = re.findall(rb'\x1b\]52;c;([A-Za-z0-9+/=]*)(?:\x07|\x1b\\)', bytes(g.raw))
        return base64.b64decode(found[-1]).decode('utf-8') if found else None

    def mouse(code, col, row, final='M'):
        g.send(f'\x1b[<{code};{col + 1};{row + 1}{final}'.encode(), 0.05)

    def click(col, row):
        mouse(0, col, row)
        mouse(0, col, row, 'm')

    try:
        g.ready()
        g.send(alt('t'), 0.5)
        g.type("printf 'alpha one two\\nbeta three\\ngamma four\\n'", wait=0.2)
        g.send(ENTER, 1.0)
        # The output rows, not the printf line typed above them (it holds the same words)
        def output_row(text):
            for row in range(g.rows):
                line = g.screen.text(row)
                if line.strip() == text:
                    return row, line.find(text)
            return None
        one = output_row('alpha one two')
        beta = output_row('beta three')
        gamma = output_row('gamma four')
        n(one is not None and beta is not None and gamma is not None, 'the three lines are in the terminal')
        if not (one and beta and gamma):
            return

        # Drag from 'one' to the end of 'three': both ends included, the line end a newline
        mouse(0, one[1] + 6, one[0])
        mouse(32, one[1] + 9, one[0])
        mouse(32, beta[1] + 9, beta[0])
        mouse(0, beta[1] + 9, beta[0], 'm')
        g.pump(0.4)
        selected_bg = g.screen.runs(one[0], one[1] + 6)[0][2] if g.screen.runs(one[0], one[1] + 6) else None
        plain_bg = g.screen.runs(one[0], one[1])[0][2] if g.screen.runs(one[0], one[1]) else None
        n(selected_bg is not None and selected_bg != plain_bg, f'the selection is drawn ({selected_bg} over {plain_bg})')
        g.send(copy_key, 0.6)
        n(copied() == 'one two\nbeta three', f'Ctrl+Shift+C copies it ({copied()!r})')

        # Double click: the word; triple click: the line
        click(gamma[1] + 2, gamma[0])
        click(gamma[1] + 2, gamma[0])
        g.pump(0.3)
        g.send(copy_key, 0.6)
        n(copied() == 'gamma', f'double click: the word ({copied()!r})')
        click(beta[1] + 1, beta[0])
        click(beta[1] + 1, beta[0])
        click(beta[1] + 1, beta[0])
        g.pump(0.3)
        g.send(copy_key, 0.6)
        n(copied() == 'beta three', f'triple click: the line ({copied()!r})')

        # Typing drops it: the copy key then copies nothing new
        g.type('x', wait=0.3)
        before = len(re.findall(rb'\x1b\]52;', bytes(g.raw)))
        g.send(copy_key, 0.6)
        n(len(re.findall(rb'\x1b\]52;', bytes(g.raw))) == before, 'typed on: the selection is gone, nothing copied')
        g.send(BACKSPACE, 0.2)
        n(g.quit(), 'quits')
    finally:
        g.kill()


@check('#91 .solve / .= - an expression in decimal, hex and binary (a JS plugin over a require()d module)')
def solve(n):
    sb, work = sandbox('solve')
    write(os.path.join(work, 'notes.txt'), 'notes\n')
    g = Goat(sb, ['notes.txt'], cwd=work)
    try:
        g.ready()
        # In the terminal: a command line, not the shell's
        g.send(alt('t'), 0.5)
        g.type('.= 0x10 + 5', wait=0.2)
        g.send(ENTER, 0.5)
        n(g.wait_text('21, 0x15, %0001 0101', 3), 'terminal: .= 0x10 + 5 -> 21, 0x15, %0001 0101')
        g.type('.solve 3 + * 4', wait=0.2)
        g.send(ENTER, 0.5)
        n(g.wait_text('^ expected a number', 3), 'terminal: a mistake - the caret line under it')
        n(g.screen.find('command not found') is None, 'the shell never saw either line')
        # Quick mode, from the editor
        g.send(alt('e'), 0.4)
        g.quick('.= (1 << 12) - 1', 0.8)
        n(g.wait_text('4095, 0xfff, %1111 1111 1111', 3), 'quick mode: .= (1 << 12) - 1 -> 4095, 0xfff, ...')
        n(g.quit(), 'quits')
    finally:
        g.kill()


# ---------------------------------------------------------------------------------------------------------------
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--exe', help='the goatedit binary (e.g. cmake-build-debug/goatedit)')
    ap.add_argument('--list', action='store_true', help='list the checks and the hitlist items they cover')
    ap.add_argument('--real-agent', action='store_true',
                    help=f'run real_agent_ask with the installed claude - costs tokens; at most {REAL_AGENT_PER_HOUR}/hour')
    ap.add_argument('--real-agent-model', default='', help="the Editor Agent's model for --real-agent (main.ai_model)")
    ap.add_argument('names', nargs='*')
    args = ap.parse_args()
    if args.list:
        for c in CHECKS:
            print(f'{c.__name__:18s} {c.hitlist}')
        return 0
    if not args.exe:
        ap.error('--exe is required')
    unknown = [name for name in args.names if name not in {c.__name__ for c in CHECKS}]
    if unknown:
        ap.error(f'no such check: {", ".join(unknown)} (see --list)')
    Goat.EXE = os.path.abspath(args.exe)
    REAL_AGENT['enabled'] = args.real_agent
    REAL_AGENT['model'] = args.real_agent_model
    selected = [c for c in CHECKS if not args.names or c.__name__ in args.names]
    summary = []
    for fn in selected:
        n = Notes()
        t0 = time.time()
        try:
            fn(n)
        except Skip:
            pass
        except Exception:
            n.append(('FAIL', 'exception: ' + traceback.format_exc().strip().splitlines()[-1]))
            traceback.print_exc()
        dt = time.time() - t0
        verdict = 'FAIL' if not n.ok else 'SKIP' if n.skipped else 'PASS'
        print(f'\n== {verdict}  {fn.__name__}  ({fn.hitlist}, {dt:.1f}s)')
        for s, what in n:
            print(f'   [{s}] {what}')
        summary.append((verdict, fn.__name__))
    print('\n' + ' '.join(f'{v}:{name}' for v, name in summary))
    return 0 if all(v != 'FAIL' for v, _ in summary) else 1


if __name__ == '__main__':
    sys.exit(main())
