#!/usr/bin/env python3
"""Turns one of the repo's raw-cl.exe `*-dtest.ps1` suite scripts into a bash script for Linux.

    ps1sh.py <script.ps1> [-o <script.sh>]

The scripts all have one shape: find dilc, run it over fixtures, list the runtime sources, build one
executable with `cl`, run it. This is a recording interpreter for exactly the PowerShell subset they use
(strings with interpolation, Join-Path, @(...) lists, +, | ForEach-Object / Where-Object, Get-ChildItem,
if/foreach blocks over known values): it does not run anything, it notes what the script would have built
and runs, and writes that as calls to tools/linux/dtest-lib.sh. What it cannot follow it says so on stderr
and exits 2 (the suite is then hand-written or skipped with a reason, see tools/linux/dtest-overrides.txt).
"""
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))


class Unsupported(Exception):
    pass


# ----------------------------------------------------------------------------------------------
# Tokens
# ----------------------------------------------------------------------------------------------

TOKEN = re.compile(r'''
    (?P<ws>[ \t]+)
  | (?P<sq>'(?:[^']|'')*')
  | (?P<dq>"(?:[^"`]|`.)*")
  | (?P<var>\$\{[^}]*\}|\$[A-Za-z_][A-Za-z0-9_]*(?::[A-Za-z_]+)?|\$_)
  | (?P<sub>\$\()
  | (?P<arr>@\()
  | (?P<hash>@\{)
  | (?P<num>\d+)
  | (?P<opt>--?[A-Za-z][A-Za-z\-]*)
  | (?P<id>[A-Za-z_][A-Za-z0-9_.\-]*)
  | (?P<op>\|\||&&|[|(){}\[\],+;=.!&])
''', re.X)


def tokenize(s):
    pos, out = 0, []
    while pos < len(s):
        m = TOKEN.match(s, pos)
        if not m:
            # an operator-ish character we have no use for: keep it as text
            out.append(('raw', s[pos]))
            pos += 1
            continue
        pos = m.end()
        k = m.lastgroup
        if k == 'ws':
            continue
        out.append((k, m.group()))
    return out


# ----------------------------------------------------------------------------------------------
# Values: str, list of str, FileInfo-ish dict {'FullName','Name'}
# ----------------------------------------------------------------------------------------------

class Env:
    def __init__(self, script):
        self.vars = {}
        self.script = script
        here = os.path.dirname(os.path.abspath(script))
        self.vars['root'] = '@root'
        self.vars['here'] = '@here'
        self.here_abs = here
        self.vars['PSScriptRoot'] = '@here'


def unq(s):
    return s[1:-1].replace("''", "'")


def interp(s, env, cur):
    """Expands $var / $(...) inside a double-quoted PowerShell string body."""
    s = s[1:-1]
    out = ''
    i = 0
    while i < len(s):
        c = s[i]
        if c == '`' and i + 1 < len(s):
            nxt = s[i + 1]
            out += {'n': '\n', 't': '\t', '"': '"', '`': '`', '$': '$'}.get(nxt, nxt)
            i += 2
            continue
        if c == '"' and i + 1 < len(s) and s[i + 1] == '"':
            out += '"'
            i += 2
            continue
        if c == '$':
            m = re.match(r'\$\{([^}]*)\}|\$([A-Za-z_][A-Za-z0-9_]*)', s[i:])
            if m:
                name = m.group(1) or m.group(2)
                if name == '_':
                    out += cur if isinstance(cur, str) else str(cur)
                elif name.startswith('env:'):
                    out += ''
                else:
                    v = env.vars.get(name)
                    if v is None:
                        raise Unsupported('unknown variable $%s in a string' % name)
                    out += v if isinstance(v, str) else ' '.join(v)
                i += m.end()
                continue
            if s[i + 1:i + 2] == '(':
                depth, j = 0, i + 1
                while j < len(s):
                    depth += s[j] == '('
                    depth -= s[j] == ')'
                    j += 1
                    if depth == 0:
                        break
                inner = s[i + 2:j - 1]
                out += str(Parser(tokenize(inner), env, cur).expr())
                i = j
                continue
        out += c
        i += 1
    return out


def to_list(v):
    if v is None:
        return []
    if isinstance(v, list):
        return v
    return [v]


class Parser:
    """Recursive descent over one expression: pipeline of additive/comma terms."""

    def __init__(self, toks, env, cur=None):
        self.t = toks
        self.i = 0
        self.env = env
        self.cur = cur

    def peek(self, k=0):
        return self.t[self.i + k] if self.i + k < len(self.t) else ('eof', '')

    def next(self):
        tok = self.peek()
        self.i += 1
        return tok

    def eat(self, kind, text=None):
        tok = self.peek()
        if tok[0] == kind and (text is None or tok[1] == text):
            self.i += 1
            return tok
        return None

    def expr(self):
        v = self.pipeline()
        return v

    def pipeline(self):
        v = self.comma()
        while self.peek() == ('op', '|'):
            self.next()
            v = self.stage(v)
        return v

    def stage(self, v):
        tok = self.next()
        name = tok[1]
        if name == 'ForEach-Object':
            self.eat('op', '{')
            body = self.until_close()
            res = []
            for x in to_list(v):
                r = Parser(tokenize(body), self.env, x).stmt_value()
                res += to_list(r)
            return res
        if name == 'Where-Object':
            self.eat('op', '{')
            body = self.until_close()
            return [x for x in to_list(v) if self.truthy(Parser(tokenize(body), self.env, x).cond())]
        if name == 'Select-Object':
            while self.peek()[0] in ('opt', 'num', 'id'):
                self.next()
            return v
        if name == 'Sort-Object':
            return sorted(to_list(v))
        if name in ('Out-Null', 'Out-String'):
            return v
        raise Unsupported('pipeline stage ' + name)

    def until_close(self):
        depth, out = 1, []
        while True:
            tok = self.next()
            if tok[0] == 'eof':
                raise Unsupported('unbalanced {')
            if tok == ('op', '{'):
                depth += 1
            if tok == ('op', '}'):
                depth -= 1
                if depth == 0:
                    break
            out.append(tok[1])
        return ' '.join(out)

    def stmt_value(self):
        return self.expr()

    def truthy(self, v):
        return bool(v)

    def cond(self):
        a = self.add()
        while self.peek()[0] == 'opt' and self.peek()[1] in ('-eq', '-ne', '-in', '-notin', '-notcontains', '-contains',
                                                              '-match', '-notmatch', '-and', '-or'):
            op = self.next()[1]
            b = self.add()
            sa = a if not isinstance(a, list) else a
            if op == '-eq': a = sa == b
            elif op == '-ne': a = sa != b
            elif op == '-in': a = sa in to_list(b)
            elif op == '-notin': a = sa not in to_list(b)
            elif op == '-notcontains': a = b not in to_list(sa)
            elif op == '-contains': a = b in to_list(sa)
            elif op == '-match': a = re.search(b, sa) is not None
            elif op == '-notmatch': a = re.search(b, sa) is None
            elif op == '-and': a = bool(sa) and bool(b)
            elif op == '-or': a = bool(sa) or bool(b)
        return a

    def comma(self):
        v = self.add()
        if self.peek() == ('op', ','):
            vs = to_list(v)
            while self.eat('op', ','):
                vs = vs + to_list(self.add())
            return vs
        return v

    def add(self):
        v = self.unary()
        while self.peek() == ('op', '+'):
            self.next()
            r = self.unary()
            if isinstance(v, list) or isinstance(r, list):
                v = to_list(v) + to_list(r)
            else:
                v = (v or '') + (r or '')
        return v

    def unary(self):
        if self.eat('op', '!'):
            return not self.unary()
        if self.peek()[0] == 'opt' and self.peek()[1] == '-not':
            self.next()
            return not self.unary()
        v = self.primary()
        # member access:  $d.FullName / $x.Name
        while self.peek() == ('op', '.') and self.peek(1)[0] == 'id':
            self.next()
            member = self.next()[1]
            if self.peek() == ('op', '(') and member in ('ToUpper', 'ToLower', 'Trim'):
                self.next()
                self.eat('op', ')')
                v = {'ToUpper': v.upper, 'ToLower': v.lower, 'Trim': v.strip}[member]()
                continue
            v = self.member(v, member)
        return v

    def member(self, v, name):
        if isinstance(v, dict):
            return v[name]
        if isinstance(v, str):
            if name == 'FullName':
                return v
            if name == 'Name':
                return os.path.basename(v)
            if name == 'Length':
                return len(v)
        if isinstance(v, list) and name == 'Count':
            return len(v)
        raise Unsupported('member .' + name)

    def primary(self):
        tok = self.next()
        k, s = tok
        if k == 'sq':
            return unq(s)
        if k == 'dq':
            return interp(s, self.env, self.cur)
        if k == 'num':
            return int(s)
        if k == 'var':
            name = s[1:].strip('{}')
            if name == '_':
                return self.cur
            if name.startswith('env:'):
                return os.environ.get(name[4:], '')
            if name in ('true', 'True'): return True
            if name in ('false', 'False', 'null'): return False
            if name in self.env.vars:
                return self.env.vars[name]
            if name in ('Quiet', 'NoBuildDilc', 'Dump', 'Rebuild', 'WinHttp', 'Warp'):
                return False
            raise Unsupported('unknown variable $' + name)
        if k == 'op' and s == '(':
            v = self.pipeline()
            self.eat('op', ')')
            return v
        if k == 'arr':
            vs = []
            if not self.eat('op', ')'):
                v = self.pipeline_until_close()
                vs = to_list(v)
            return vs
        if k == 'sub':
            v = self.pipeline_until_close()
            return v
        if k == 'id':
            return self.command(s)
        if k == 'op' and s == '[':
            # [regex]::Escape(...), [System.IO.Path]::...: not followed
            raise Unsupported('type literal')
        raise Unsupported('token %r' % (s,))

    def pipeline_until_close(self):
        v = self.pipeline()
        # statements separated by ; or newline inside @( ): newlines were already folded into spaces
        while self.eat('op', ';'):
            v = to_list(v) + to_list(self.pipeline())
        self.eat('op', ')')
        return v

    def args_until_end(self):
        """Command arguments: terms up to a pipe, close paren, comma-separated list ends, or the end."""
        out = []
        while True:
            tok = self.peek()
            if tok[0] == 'eof' or tok in (('op', '|'), ('op', ')'), ('op', '}'), ('op', ';')):
                break
            if tok[0] == 'opt':
                self.next()
                if tok[1] in ('-Filter', '-Path', '-ChildPath', '-Include', '-Name', '-Property') and (
                        self.peek()[0] in ('sq', 'dq', 'var') or self.peek() == ('op', '(')):
                    out.append((tok[1], self.arg_term()))
                else:
                    out.append((tok[1], True))
                continue
            out.append((None, self.arg_term()))
        return out

    def arg_term_list(self):
        out = []
        while self.peek()[0] != 'eof':
            if self.peek()[0] == 'opt':
                out.append(self.next()[1])
            else:
                out += to_list(self.arg_term())
        return out

    def arg_term(self):
        v = self.unary()
        if self.peek() == ('op', ','):
            vs = to_list(v)
            while self.eat('op', ','):
                vs += to_list(self.unary())
            return vs
        return v

    def command(self, name):
        if name == 'Join-Path':
            a = self.args_until_end()
            pos = [v for k, v in a if k is None or k in ('-Path', '-ChildPath')]
            if len(pos) < 2:
                raise Unsupported('Join-Path args')
            base, child = pos[0], pos[1]
            return join(base, child)
        if name == 'Split-Path':
            a = self.args_until_end()
            flags = [k for k, v in a if k]
            pos = [v for k, v in a if k is None]
            p = pos[0]
            if '-Leaf' in flags:
                return os.path.basename(p.replace('\\', '/'))
            return os.path.dirname(p.replace('\\', '/')) or '.'
        if name == 'Test-Path':
            self.args_until_end()
            return True
        if name == 'Get-ChildItem':
            a = self.args_until_end()
            d = [v for k, v in a if k is None or k == '-Path'][0]
            flt = [v for k, v in a if k == '-Filter']
            return list_dir(self.env, d, flt[0] if flt else '*')
        if name == 'Get-Content':
            self.args_until_end()
            return ''
        raise Unsupported('command ' + name)


def join(base, child):
    child = child.replace('\\', '/')
    if base.endswith('/'):
        return base + child
    return base + '/' + child


def resolve(env, p):
    if p.startswith('@root'):
        return os.path.join(ROOT, p[6:])
    if p.startswith('@here'):
        return os.path.join(env.here_abs, p[6:])
    if p.startswith('@gen') or p.startswith('@work'):
        return None
    return p


def list_dir(env, d, flt):
    real = resolve(env, d)
    if real is None:
        return []     # a generated directory: its contents are not known until dilc ran
    import fnmatch
    if not os.path.isdir(real):
        return []
    names = sorted(n for n in os.listdir(real) if fnmatch.fnmatch(n, flt) and os.path.isfile(os.path.join(real, n)))
    return [join(d, n) for n in names]


# ----------------------------------------------------------------------------------------------
# Statements
# ----------------------------------------------------------------------------------------------

def strip_comments(text):
    text = re.sub(r'<#.*?#>', '', text, flags=re.S)
    out = []
    for line in text.split('\n'):
        # a # outside a string starts a comment: strings in these scripts never hold a lone #
        in_s = None
        cut = len(line)
        for i, c in enumerate(line):
            if in_s:
                if c == in_s:
                    in_s = None
            elif c in '\'"':
                in_s = c
            elif c == '#' and (i == 0 or line[i - 1] in ' \t'):
                cut = i
                break
        out.append(line[:cut].rstrip())
    return out


def statements(lines):
    """Folds lines into top-level statements: balanced (), @(), {}; a line ending in | , + ( ` continues."""
    stmts, cur, depth = [], [], 0
    for line in lines:
        if not line.strip() and not cur:
            continue
        cur.append(line)
        d = 0
        in_s = None
        j = 0
        while j < len(line):
            c = line[j]
            if in_s:
                if c == '`' and in_s == '"':
                    j += 1
                elif c == in_s:
                    in_s = None
            elif c in '\'"':
                in_s = c
            elif c in '({[':
                d += 1
            elif c in ')}]':
                d -= 1
            j += 1
        depth += d
        tail = line.rstrip()
        if depth <= 0 and not tail.endswith(('|', ',', '+', '`')):
            stmts.append('\n'.join(cur))
            cur, depth = [], 0
    if cur:
        stmts.append('\n'.join(cur))
    return stmts


def fold(stmt):
    return re.sub(r'`?\n\s*', ' ', stmt)


class Recorder:
    def __init__(self, script):
        self.env = Env(script)
        self.env.vars['ErrorActionPreference'] = 'Stop'
        self.env.vars['LASTEXITCODE'] = 0
        self.script = script
        self.events = []
        self.defs = []
        self.incs = []
        self.srcs = None
        self.libs = []
        self.style = 'material'
        self.extra_objs = []
        self.name = os.path.splitext(os.path.basename(script))[0]
        self.workname = self.name
        self.run_args = None
        self.run_count = 0
        self.dtest_run = None   # `& $run -Dir .. -Dil .. -Cpp ..` (tests/regress/dtest-run.ps1): its arguments
        self.dump_args = None
        self.run_dir = None
        self.dump_checks = []
        self.text = open(script, encoding='utf-8-sig').read()

    # -- the param block: defaults of params and switches
    def params(self, lines):
        text = '\n'.join(lines)
        m = re.search(r'param\((.*?)\)\s*\n\s*\n', text + '\n\n', re.S)
        blk = m.group(1) if m else ''
        for pm in re.finditer(r'\$([A-Za-z]+)\s*=\s*(\'[^\']*\'|"[^"]*"|\d+)', blk):
            self.env.vars[pm.group(1)] = pm.group(2)[1:-1] if pm.group(2)[0] in '\'"' else pm.group(2)
        for pm in re.finditer(r'\[string\]\s*\$([A-Za-z]+)', blk):
            self.env.vars.setdefault(pm.group(1), '')
        for pm in re.finditer(r'\[switch\]\s*\$([A-Za-z]+)', blk):
            self.env.vars.setdefault(pm.group(1), False)
        # TestArgs is the runner's own
        self.env.vars['TestArgs'] = ''
        if 'Style' in self.env.vars:
            self.style = self.env.vars['Style']

    def value(self, text):
        p = Parser(tokenize(fold(text)), self.env)
        v = p.pipeline()
        return v

    def run(self, lines):
        self.params(lines)
        body = lines
        self.exec_block(statements(body))

    def exec_block(self, stmts):
        for s in stmts:
            self.exec_stmt(s.strip())

    def exec_stmt(self, s):
        if not s or s.startswith(('[CmdletBinding', 'param(', '$ErrorActionPreference', 'Set-Location')):
            return
        f = fold(s)
        if f.startswith('function '):
            return
        m = re.match(r'^try\s*\{(.*)\}\s*finally\s*\{.*\}\s*$', s, re.S)
        if m:
            self.exec_block(statements(m.group(1).split('\n')))
            return
        m = re.match(r'^\$dumpText\s*=\s*\(&\s*\$dilc\s+(.*?)\s+2>&1', f)
        if m:
            self.dump_args = [str(x) for x in Parser(tokenize(m.group(1)), self.env).arg_term_list()]
            self.dump_checks = []
            for em in re.finditer(r"@\{\s*q\s*=\s*'(\w+)';\s*(has|none)\s*=\s*'((?:[^']|'')*)'\s*\}", self.text):
                self.dump_checks.append((em.group(1), em.group(2), em.group(3).replace("''", "'"), 0))
            for em in re.finditer(r"if \(\$dumpText -(not)?match '((?:[^']|'')*)'\)", self.text):
                self.dump_checks.append(('', 'none' if em.group(1) is None else 'has', em.group(2).replace("''", "'"), 1))
            self.events.append(('dumpcheck',))
            return
        if re.match(r'^(\$expect\b|\$bad\b|foreach \(\$e )', f):
            return
        # A fake server the suite talks to: started in the background, stopped when the script ends.
        m = re.match(r'^\$\w+\s*=\s*Start-Process\s+-FilePath\s+(?:python3?|py)\b.*?-ArgumentList\s+(@\(.*\))\s*$', f)
        if m:
            self.events.append(('server', [str(x) for x in to_list(self.value(m.group(1)))]))
            return
        # The readiness probe: a TcpClient loop on a port.
        m = re.match(r"^for\s*\(.*?TcpClient\('127\.0\.0\.1',\s*(\$\w+|\d+)\)", f)
        if m:
            port = m.group(1)
            port = str(self.env.vars.get(port[1:])) if port.startswith('$') else port
            self.events.append(('wait_port', port))
            return
        if re.match(r'^(Start-Sleep|Stop-Process)\b', f):
            return
        m = re.match(r'^\$(\w+)\s*=\s*if\s*\((.*?)\)\s*\{(.*?)\}\s*else\s*\{(.*?)\}\s*$', f)
        if m:
            cond = Parser(tokenize(m.group(2)), self.env).cond()
            v = self.value(m.group(3) if cond else m.group(4))
            if m.group(1) == 'work':   # `$work = if ($Work) { $Work } else { Join-Path ... }`: the same as `$work = ...`
                self.workname = os.path.basename(str(v).replace('\\', '/'))
                if self.workname == 'dtest':   # too generic for a directory of its own under build/
                    self.workname = self.name
                v = '@work'
            self.env.vars[m.group(1)] = v
            return
        m = re.match(r'^Push-Location\s+(.+)$', f)
        if m:
            try:
                self.run_dir = str(self.value(m.group(1)))
            except Unsupported:
                pass
            return
        if re.match(r'^(New-Item|Remove-Item|Write-Host|Push-Location|Pop-Location)\b', f):
            return
        # if (...) { ... } [else { ... }]
        m = re.match(r'^if\s*\((.*?)\)\s*\{(.*)\}\s*$', s, re.S)
        if m and not re.search(r'\}\s*(else|elseif)', s):
            cond, body = m.group(1), m.group(2)
            if re.search(r'\$ours|\$LASTEXITCODE|\$Quiet|\$out\b|\$bad\b|\$dumpText|\$ready\b', cond):
                return
            if 'Test-Path' in cond and 'throw' in body:
                return
            try:
                val = Parser(tokenize(fold(cond)), self.env).cond()
            except Unsupported:
                raise Unsupported('if condition: ' + fold(cond)[:60])
            if val:
                self.exec_block(statements(body.split('\n')))
            return
        m = re.match(r'^foreach\s*\(\s*\$(\w+)\s+in\s+(.*?)\)\s*\{(.*)\}\s*$', s, re.S)
        if m:
            var, it, body = m.group(1), m.group(2), m.group(3)
            items = to_list(self.value(it))
            for x in items:
                self.env.vars[var] = x
                self.exec_block(statements(body.split('\n')))
            return
        # & $dilc ...
        m = re.match(r'^(?:\$\w+\s*=\s*\(?\s*)?&\s*\$dilc\s+(.*?)(?:\s+2>&1.*|\s*\|\s*Out-Null)?\)?\s*$', f)
        if m and '$dilc' in f and f.lstrip().startswith(('&', '$')):
            self.dilc(m.group(1))
            return
        if re.match(r'^&\s*\(Join-Path .*req-build-dilc\.ps1\'\)', f):
            return
        m = re.match(r'^(?:\$\w+\s*=\s*)?(?:&\s*)?(?:python3?|py)\s+\(Join-Path (\$\w+) \'([^\']+)\'\)\s*(.*?)\s*(?:\|.*)?$', f)
        if m:
            args = [m.group(1) == '$here' and '@here/' + m.group(2) or '@root/' + m.group(2)]
            rest = m.group(3)
            if rest:
                args += [str(x) for x in to_list(Parser(tokenize(rest), self.env).arg_term_list())]
            self.events.append(('py', args))
            return
        if re.match(r'^&\s*\(Join-Path .*gen-controls\.ps1\'\)', f):
            self.events.append(('gen_controls', self.env.vars.get('Style', 'material')))
            return
        # tests/harness/dil-cl.ps1 (2026-10-30), Windows' shared build: dot-sourcing it, and its
        # vcvars and stale-copy helpers, are nothing here. Get-DilControls generates the controls
        # once into a dir of their own; here they go into the suite's gen dir, as gen-controls.ps1
        # put them, so $ctlGen is $gen (its `/I$ctlGen` repeats `/I$gen`).
        if re.match(r"^\.\s*\(Join-Path \$root 'tests\\harness\\dil-cl\.ps1'\)", f) or \
                re.match(r'^(Use-DilVcEnv|Clear-DilControlsCopy)\b', f):
            return
        m = re.match(r'^\$(\w+)\s*=\s*Get-DilControls\b', f)
        if m:
            self.events.append(('gen_controls', self.env.vars.get('Style', 'material')))
            self.env.vars[m.group(1)] = '@gen'
            return
        m = re.match(r'^Copy-Item\s+(\(.*?\))\s+(\(.*?\))', f)
        if m:
            self.events.append(('cp', str(self.value(m.group(1))), str(self.value(m.group(2)))))
            return
        if re.match(r'^&\s*\$exe\b', f):
            self.run_cmd(f)
            return
        if re.match(r'^&\s*\$dilc\b', f):
            raise Unsupported('dilc form: ' + f[:80])
        # The shared screen-suite runner: tests/regress/dtest-run.sh is its Linux counterpart (a one-test CMake project).
        m = re.match(r"^&\s*\$run\s+-Dir\s+'([^']+)'\s+-Dil\s+'([^']+)'\s+-Cpp\s+'([^']+)'((?:\s+-(?:Style\s+\$?\w+|Accessibility))*)\s*$", f)
        if m:
            args = ['--dir', m.group(1).replace('\\', '/'), '--dil', m.group(2), '--cpp', m.group(3)]
            sm = re.search(r'-Style\s+(\$?)(\w+)', m.group(4))
            if sm:
                # `-Style $Style`: the param block's default.
                style = self.env.vars.get(sm.group(2)) if sm.group(1) else sm.group(2)
                if not style:
                    raise Unsupported('-Style $%s has no default' % sm.group(2))
                args += ['--style', style]
            if '-Accessibility' in m.group(4):
                args.append('--accessibility')
            self.dtest_run = args
            return
        # $var = expr / $var += expr
        m = re.match(r'^\$(\w+)\s*(\+?=)\s*(.*)$', f)
        if m:
            name, op, rhs = m.groups()
            if name in ('root', 'PSScriptRoot', 'here'):
                return
            if name in ('vswhere', 'vs', 'vcvars', 'bat', 'out', 'ours', 'dilc') or name == 'cl':
                if name == 'cl':
                    self.parse_cl(rhs)
                if name == 'dilc':
                    self.env.vars['dilc'] = '@dilc'
                return
            if re.search(r'\bcmd\b|Start-Process|Invoke-', rhs):
                return
            try:
                v = self.value(rhs)
            except Unsupported as e:
                raise Unsupported('$%s = ... (%s)' % (name, e))
            if op == '+=':
                old = self.env.vars.get(name, [])
                v = to_list(old) + to_list(v) if isinstance(old, list) or isinstance(v, list) else (old + v)
            if name == 'work':
                self.workname = os.path.basename(v.replace('\\', '/'))
                v = '@work'
            elif name == 'gen':
                v = '@gen'
            self.env.vars[name] = v
            if name == 'srcs':
                self.srcs = to_list(v)
            return
        if re.match(r'^(Set-Content|if\s*\(\$LASTEXITCODE|if\s*\(-not \$Quiet|if\s*\(\$ours|\$out\b|exit\b|Write-Output|"built)', f):
            return
        if f.startswith('"') or f.startswith("'"):
            return    # a bare string is output
        raise Unsupported('statement: ' + f[:90])

    def dilc(self, argtext):
        toks = tokenize(argtext)
        p = Parser(toks, self.env)
        args = []
        while p.peek()[0] != 'eof':
            tok = p.peek()
            if tok[0] == 'opt':
                p.next()
                args.append(tok[1])
                continue
            if tok == ('op', ')'):
                break
            args.append(str(p.unary()))
        self.events.append(('dilc', args))

    def parse_cl(self, rhs):
        # cl /nologo ... /D... /I... + srcs + objs/libs
        text = rhs
        self.defs = []
        self.incs = []
        # inline switch tokens inside the first string
        for dm in re.finditer(r'(?<![\w/])/D(\w[\w=]*)', text):
            self.defs.append(dm.group(1))
        for dm in re.finditer(r'/I\$(\w+)((?:\\[\w.\-]+)*)', text):
            if dm.group(1) == 'ctlGen' and not dm.group(2):
                continue   # Get-DilControls' dir: the suite's gen dir here (above)
            self.incs.append('$' + dm.group(1) + dm.group(2).replace('\\', '/'))
        # $def variable
        dv = self.env.vars.get('def')
        if isinstance(dv, str):
            for dm in re.finditer(r'/D(\w[\w=]*)', dv):
                if dm.group(1) not in self.defs:
                    self.defs.append(dm.group(1))
        if '$sqliteObj' in text:
            self.extra_objs.append('sqlite')
        if 'winhttp' in text.lower():
            pass
        self.defs = [d for d in self.defs if d not in ('_CRT_SECURE_NO_WARNINGS', 'NOMINMAX', 'WIN32_LEAN_AND_MEAN')]

    def run_cmd(self, f):
        self.run_args = f
        self.run_count += 1
        self.events.append(('run', f))


def screen_suite(text):
    """The scripts that spell dtest-run.ps1 out: dilc over some `Get-Item (Join-Path $here 'x.dil')` plus the controls,
    then cl over `$srcs = @((Join-Path $here 'x.cpp')...) + $own + $runtime + ...`. Returns dtest-run.sh's arguments, or
    None when the script is not that shape (or sets something dtest-run.sh would not carry over)."""
    if not re.search(r'\+\s*\$own\s*\+\s*\$runtime', text):
        return None
    dils = []
    for line in text.splitlines():
        if 'Get-Item' in line and '.dil' in line:
            dils += re.findall(r"'([^']+\.dil)'", line)
    srcs = re.search(r'^\$srcs\s*=\s*(.*)$', text, re.M)
    cpps = re.findall(r"Join-Path \$here '([^']+\.cpp)'", srcs.group(1)) if srcs else []
    style = re.search(r"^\$style\s*=\s*'(\w+)'", text, re.M)
    if not dils or not cpps:
        return None
    for d in re.findall(r'/D(\w+)', (re.search(r"^\$def\s*=\s*'([^']*)'", text, re.M) or [None, ''])[1]):
        if d not in ('DIL_TEST_HOOKS', 'NOMINMAX'):
            return None
    args = []
    for d in dils:
        args += ['--dil', d]
    for c in cpps:
        args += ['--cpp', c]
    if style and style.group(1) != 'material':
        args += ['--style', style.group(1)]
    if '--accessibility' in text:
        args.append('--accessibility')
    return args


def emit(rec, out_path):
    L = []
    L.append('#!/usr/bin/env bash')
    L.append('# Generated by tools/linux/ps1sh.py from %s. Fix the generator or add an override, not this file.' %
             os.path.relpath(rec.script, ROOT))
    L.append('. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/%s/dtest-lib.sh"' %
             os.path.relpath(os.path.join(ROOT, 'tools', 'linux'), os.path.dirname(out_path)))
    if rec.dtest_run:
        L.append('exec "$DTEST_ROOT/tests/regress/dtest-run.sh" ' + ' '.join(sh(a) for a in rec.dtest_run))
        open(out_path, 'w').write('\n'.join(L) + '\n')
        os.chmod(out_path, 0o755)
        return
    L.append('dtest_begin %s %s %s' % (sh(rec.name), sh(rec.workname), sh(rec.style)))
    for ev in rec.events:
        if ev[0] == 'dilc':
            L.append('dtest_dilc ' + ' '.join(sh(a) for a in ev[1]))
        elif ev[0] == 'py':
            L.append('dtest_py ' + ' '.join(sh(a) for a in ev[1]))
        elif ev[0] == 'dumpcheck':
            L.append('dtest_dumpcheck ' + ' '.join(sh(a) for a in rec.dump_args) + ' -- ' + ' '.join(
                sh('%s\t%s\t%s\t%d' % c) for c in rec.dump_checks))
        elif ev[0] in ('server', 'wait_port'):
            pass   # after the build: below
        elif ev[0] == 'cp':
            L.append('dtest_cp %s %s' % (sh(ev[1]), sh(ev[2])))
        elif ev[0] == 'gen_controls':
            L.append('dtest_gen_controls ' + sh(ev[1]))
    srcs = rec.srcs or []
    L.append('dtest_sources \\')
    for s in srcs:
        L.append('    %s \\' % sh(s))
    L.append('    --')
    flags = ['-D' + d for d in rec.defs]
    for i in rec.incs:
        base, _, rest = i.partition('/')
        base = {'$root': '@root', '$gen': '@gen', '$here': '@here', '$work': '@work',
                '$sqliteDir': '@root/dil/third_party/sqlite'}.get(base, base)
        flags.append('-I' + base + ('/' + rest if rest else ''))
    L.append('dtest_flags ' + ' '.join(sh(f) for f in flags))
    if 'sqlite' in rec.extra_objs:
        L.append('dtest_sqlite')
    L.append('dtest_build')
    for ev in rec.events:
        if ev[0] == 'server':
            L.append('dtest_server ' + ' '.join(sh(a) for a in ev[1]))
        elif ev[0] == 'wait_port':
            L.append('dtest_wait_port ' + sh(ev[1]))
    L.append('dtest_run' + (' ' + sh(rec.run_dir) if rec.run_dir else ''))
    open(out_path, 'w').write('\n'.join(L) + '\n')
    os.chmod(out_path, 0o755)


def sh(s):
    s = str(s)
    if re.match(r'^[A-Za-z0-9_@./=:+-]+$', s):
        return s
    return "'" + s.replace("'", "'\\''") + "'"


def main():
    args = sys.argv[1:]
    out = None
    if '-o' in args:
        i = args.index('-o')
        out = args[i + 1]
        del args[i:i + 2]
    script = os.path.abspath(args[0])
    out = out or os.path.splitext(script)[0] + '.sh'
    lines = strip_comments(open(script, encoding='utf-8-sig').read())
    rec = Recorder(script)
    shape = screen_suite('\n'.join(lines))
    if shape:
        rec.dtest_run = ['--dir', os.path.relpath(os.path.dirname(script), os.path.join(ROOT, 'tests'))] + shape
        emit(rec, out)
        return
    try:
        rec.run(lines)
    except Unsupported as e:
        print('%s: unsupported: %s' % (os.path.relpath(script, ROOT), e), file=sys.stderr)
        sys.exit(2)
    if not rec.srcs and not rec.dtest_run:
        print('%s: unsupported: no $srcs' % os.path.relpath(script, ROOT), file=sys.stderr)
        sys.exit(2)
    emit(rec, out)


main()
