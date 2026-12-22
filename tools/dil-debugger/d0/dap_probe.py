"""Drive lldb-dap by hand and record the transcript.

    py tools/dil-debugger/d0/dap_probe.py <program.exe> <file.dil> <line> [out.jsonl] [--attach-cmds FILE]

Launches the program under lldb-dap (dil/third_party/lldb/bin, or DIL_LLDB_DAP),
sets a breakpoint at <file.dil>:<line>, waits for the stop, reads the stack, the
first frame's scopes and variables and one evaluate, then terminates the
program. Every message both ways goes to out.jsonl (one JSON object per line,
"dir": "->" or "<-"), which D5's fake adapter replays.
"""
import json, os, subprocess, sys, threading, time, queue

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..'))
DAP = os.environ.get('DIL_LLDB_DAP') or os.path.join(ROOT, 'dil', 'third_party', 'lldb', 'bin', 'lldb-dap.exe')


class Dap:
    def __init__(self, log_path):
        self.p = subprocess.Popen([DAP], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.seq = 0
        self.q = queue.Queue()
        self.log = open(log_path, 'w', encoding='utf-8')
        threading.Thread(target=self._reader, daemon=True).start()
        threading.Thread(target=self._err, daemon=True).start()

    def _err(self):
        for line in self.p.stderr:
            sys.stderr.write('[lldb-dap stderr] ' + line.decode('utf-8', 'replace'))

    def _reader(self):
        f = self.p.stdout
        while True:
            headers = {}
            while True:
                line = f.readline()
                if not line:
                    self.q.put(None)
                    return
                line = line.strip()
                if not line:
                    break
                k, _, v = line.decode().partition(':')
                headers[k.strip().lower()] = v.strip()
            body = f.read(int(headers['content-length']))
            msg = json.loads(body)
            self.log.write(json.dumps({'dir': '<-', 't': time.time(), 'msg': msg}) + '\n')
            self.log.flush()
            self.q.put(msg)

    def send(self, command, arguments=None):
        self.seq += 1
        msg = {'seq': self.seq, 'type': 'request', 'command': command}
        if arguments is not None:
            msg['arguments'] = arguments
        data = json.dumps(msg).encode()
        self.log.write(json.dumps({'dir': '->', 't': time.time(), 'msg': msg}) + '\n')
        self.log.flush()
        self.p.stdin.write(b'Content-Length: %d\r\n\r\n' % len(data) + data)
        self.p.stdin.flush()
        return self.seq

    def wait(self, pred, timeout=60):
        end = time.time() + timeout
        while time.time() < end:
            try:
                m = self.q.get(timeout=max(0.1, end - time.time()))
            except queue.Empty:
                break
            if m is None:
                raise RuntimeError('lldb-dap exited')
            if m.get('type') == 'event' and m.get('event') == 'output':
                sys.stdout.write('[output] ' + m['body'].get('output', ''))
            if pred(m):
                return m
        raise TimeoutError('timed out')

    def request(self, command, arguments=None, timeout=60):
        s = self.send(command, arguments)
        r = self.wait(lambda m: m.get('type') == 'response' and m.get('request_seq') == s, timeout)
        if not r.get('success'):
            print('!! %s failed: %s' % (command, r.get('message')), r.get('body'))
        return r


def main():
    args = sys.argv[1:]
    attach_cmds = None
    if '--attach-cmds' in args:
        i = args.index('--attach-cmds')
        attach_cmds = [l.rstrip('\n') for l in open(args[i + 1], encoding='utf-8') if l.strip()]
        del args[i:i + 2]
    prog, dil, line = args[0], args[1], int(args[2])
    out = args[3] if len(args) > 3 else os.path.join(os.path.dirname(__file__), 'transcript.jsonl')
    d = Dap(out)
    r = d.request('initialize', {'clientID': 'dildbg-probe', 'adapterID': 'lldb-dap', 'linesStartAt1': True,
                                 'columnsStartAt1': True, 'pathFormat': 'path', 'supportsVariableType': True})
    print('capabilities:', sorted(k for k, v in (r.get('body') or {}).items() if v is True)[:40])
    if attach_cmds:
        s = d.send('attach', {'attachCommands': attach_cmds, 'program': prog})
    else:
        la = {'program': os.path.abspath(prog), 'cwd': os.path.dirname(os.path.abspath(prog)), 'stopOnEntry': False}
        if os.environ.get('PROBE_INIT'):
            la['initCommands'] = os.environ['PROBE_INIT'].split('|')
        s = d.send('launch', la)
    d.wait(lambda m: m.get('type') == 'event' and m.get('event') == 'initialized')
    r = d.request('setBreakpoints', {'source': {'path': os.path.abspath(dil)}, 'breakpoints': [{'line': line}]})
    print('breakpoints:', json.dumps(r.get('body')))
    d.request('configurationDone')
    # lldb-dap 20 answers launch before it sends `initialized`; attach after.
    st = d.wait(lambda m: m.get('type') == 'event' and m.get('event') == 'stopped', timeout=120)
    print('stopped:', json.dumps(st['body']))
    tid = st['body'].get('threadId')
    tr = d.request('stackTrace', {'threadId': tid, 'startFrame': 0, 'levels': 8})
    frames = tr['body']['stackFrames']
    for f in frames:
        src = f.get('source', {}).get('path', '')
        print('  frame %-60s %s:%s' % (f['name'][:60], src, f.get('line')))
    sc = d.request('scopes', {'frameId': frames[0]['id']})
    for scope in sc['body']['scopes']:
        print(' scope', scope['name'], scope['variablesReference'])
        if scope['variablesReference']:
            vr = d.request('variables', {'variablesReference': scope['variablesReference']})
            for v in vr['body']['variables'][:25]:
                print('    %-28s %-30s %s' % (v['name'], v.get('type', ''), v.get('value', '')[:80]))
    for expr in ('this->label_', 'self.label_', 'p_x'):
        ev = d.request('evaluate', {'expression': expr, 'frameId': frames[0]['id'], 'context': 'watch'})
        print('  evaluate %s -> %s' % (expr, (ev.get('body') or {}).get('result', ev.get('message'))))
    d.request('next', {'threadId': tid})
    st = d.wait(lambda m: m.get('type') == 'event' and m.get('event') == 'stopped', timeout=60)
    tr = d.request('stackTrace', {'threadId': tid, 'startFrame': 0, 'levels': 1})
    f = tr['body']['stackFrames'][0]
    print('after next:', f['name'], f.get('source', {}).get('path'), f.get('line'))
    d.request('disconnect', {'terminateDebuggee': True})
    time.sleep(1)
    d.p.kill()
    print('transcript ->', out)


if __name__ == '__main__':
    main()
