#!/usr/bin/env python3
"""AT-SPI smoke driver for a DIL app on Linux: what tools/windows/uia-smoke.ps1 is for UI Automation.

Starts a built app, finds it on the accessibility bus from outside the process (libatspi through
GObject introspection, which is what Orca and Accerciser use), prints its tree, clicks a button through
its Action interface and checks the app reacted.

    tools/linux/atspi-smoke.py                                   # out/blank-linux-<arch>/blank
    tools/linux/atspi-smoke.py --app blank-ax                    # a copy of samples/blank that says ACCESSIBILITY
    tools/linux/atspi-smoke.py --app notes --button Add --expect-after 'Untitled'
    tools/linux/atspi-smoke.py --exe /path/to/an/rdil/build/blank

Needs the app built with ACCESSIBILITY (samples/blank itself does not say it: add the word to its dil_app(),
or to a copy's, as tests/controls-a11y/LINUX-ATSPI-CHECK.md shows), a session with an accessibility bus (any desktop; under a bare X
server start one with `dbus-run-session -- sh -c '/usr/libexec/at-spi-bus-launcher --launch-immediately &
...'`), and python3-gi with gir1.2-atspi-2.0. Exit code 0 when every check passed.
"""
import argparse
import glob
import os
import platform
import subprocess
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--app', default='blank', help="a sample built into out/<app>-linux-<arch>/")
    ap.add_argument('--exe', default='', help='an executable anywhere (an rdil build), instead of --app')
    ap.add_argument('--button', default='Tap me', help='the name of the button to click')
    ap.add_argument('--expect-after', default='Tapped 1 time(s)', help='a name that must be in the tree after the click')
    ap.add_argument('--timeout', type=float, default=10.0)
    a = ap.parse_args()

    try:
        import gi
        gi.require_version('Atspi', '2.0')
        from gi.repository import Atspi
    except (ImportError, ValueError) as e:
        print(f'atspi-smoke: libatspi for Python is missing ({e}): apt install python3-gi gir1.2-atspi-2.0', file=sys.stderr)
        return 2

    exe = a.exe
    if not exe:
        arch = platform.machine()
        found = [p for p in glob.glob(os.path.join(ROOT, 'out', f'{a.app}-linux-{arch}', '*'))
                 if os.path.isfile(p) and os.access(p, os.X_OK) and '.' not in os.path.basename(p)]
        if not found:
            print(f'atspi-smoke: build {a.app} for Linux first (./build.sh --platform linux samples/{a.app})', file=sys.stderr)
            return 2
        exe = found[0]

    ok = True

    def check(cond, text):
        nonlocal ok
        print(('PASS  ' if cond else 'FAIL  ') + text)
        ok = ok and bool(cond)

    Atspi.init()
    proc = subprocess.Popen([exe])
    try:
        # The application, among the desktop's children, by its process.
        app = None
        until = time.time() + a.timeout
        while app is None and time.time() < until:
            desktop = Atspi.get_desktop(0)
            for i in range(desktop.get_child_count()):
                c = desktop.get_child_at_index(i)
                try:
                    if c is not None and c.get_process_id() == proc.pid:
                        app = c
                        break
                except Exception:   # an application that went away while we looked
                    pass
            if app is None:
                time.sleep(0.2)
        check(app is not None, 'the app is on the accessibility bus')
        if app is None:
            return 1
        print(f'      application "{app.get_name()}", toolkit {app.get_toolkit_name()} {app.get_toolkit_version()}')

        def walk(node, depth, out):
            for i in range(node.get_child_count()):
                c = node.get_child_at_index(i)
                if c is None:
                    continue
                out.append((depth, c))
                walk(c, depth + 1, out)
            return out

        def tree():
            # Nothing here runs a main loop, so libatspi never hears the app's events: what it remembers of
            # the app is dropped before each look.
            app.clear_cache()
            return walk(app, 0, [])

        def dump(nodes):
            for depth, n in nodes:
                e = n.get_extents(Atspi.CoordType.WINDOW) if n.get_component_iface() else None
                where = f' [{e.x},{e.y} {e.width}x{e.height}]' if e else ''
                states = ' '.join(s.value_nick for s in n.get_state_set().get_states())
                print(f'      {"  " * depth}{n.get_role_name()} "{n.get_name()}"{where} ({states})')

        # The tree is published from the frame after the first question: ask, then look again.
        nodes = tree()
        until = time.time() + a.timeout
        while len(nodes) < 2 and time.time() < until:
            time.sleep(0.3)
            nodes = tree()
        dump(nodes)
        check(nodes and nodes[0][1].get_role() == Atspi.Role.FRAME, 'its one child is a frame')
        check(len(nodes) > 1, f'the frame holds the tree ({len(nodes) - 1} nodes)')

        button = next((n for _, n in nodes if n.get_name() == a.button), None)
        check(button is not None, f'a node named "{a.button}"')
        if button is None:
            return 1
        check(button.get_role() == Atspi.Role.PUSH_BUTTON, 'it is a push button')
        act = button.get_action_iface()
        check(act is not None and act.get_n_actions() >= 1 and act.get_action_name(0) == 'click', 'it offers "click"')
        e = button.get_extents(Atspi.CoordType.WINDOW)
        check(e.width > 0 and e.height > 0, f'it has a place ({e.x},{e.y} {e.width}x{e.height})')
        at = nodes[0][1].get_component_iface().get_accessible_at_point(e.x + e.width // 2, e.y + e.height // 2, Atspi.CoordType.WINDOW)
        check(at is not None and at.get_name() == a.button, 'the frame finds it at its centre')

        check(act is not None and act.do_action(0), 'the click is taken')
        seen = False
        until = time.time() + a.timeout
        while not seen and time.time() < until:
            time.sleep(0.2)
            seen = any(n.get_name() == a.expect_after for _, n in tree())
        check(seen, f'"{a.expect_after}" is in the tree after it')
        check(proc.poll() is None, 'the app is still running')
    finally:
        proc.terminate()
        try:
            proc.wait(3)
        except subprocess.TimeoutExpired:
            proc.kill()
    print('atspi-smoke: ' + ('all passed' if ok else 'FAILED'))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
