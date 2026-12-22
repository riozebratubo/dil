"""Drives a debug build's live inspector (dil/debug/dil_inspect.cpp).

    python tools/gaps2/inspect_probe.py [port]

Connects to 127.0.0.1:<port> (47321), and runs hello, tree, props, set,
highlight, counts, snapshot and restore, printing what comes back. For Android:
adb forward tcp:47321 localabstract:dil-inspect-<package> first.
"""
import json
import socket
import sys

port = int(sys.argv[1]) if len(sys.argv) > 1 else 47321
s = socket.create_connection(('127.0.0.1', port), timeout=5)
f = s.makefile('rw', encoding='utf-8', newline='\n')
n = 0


def ask(op, **kw):
    global n
    n += 1
    req = dict(id=n, op=op, **kw)
    f.write(json.dumps(req) + '\n')
    f.flush()
    while True:
        line = f.readline()
        if not line:
            raise SystemExit('closed')
        r = json.loads(line)
        if r.get('id') == n:
            return r


def find(node, pred, path=()):
    if pred(node):
        return node
    for c in node.get('children', []):
        hit = find(c, pred)
        if hit:
            return hit
    return None


def count(node):
    return 1 + sum(count(c) for c in node.get('children', []))


hello = ask('hello')
print('hello:', hello)
tree = ask('tree')['root']
print('tree: %d items, root kind %s' % (count(tree), tree['kind']))
named = []
def walk(nd):
    if nd.get('id'):
        named.append((nd['id'], nd['kind'], nd['node']))
    for c in nd.get('children', []):
        walk(c)
walk(tree)
print('named elements:', named[:12])
texts = []
def walk_t(nd):
    if 'text' in nd:
        texts.append(nd['text'])
    for c in nd.get('children', []):
        walk_t(c)
walk_t(tree)
print('texts:', texts[:20])

root_props = ask('props', node=tree['node'])
print('root props:', [(p['name'], p['type'], p['value'], p['editable']) for p in root_props.get('props', [])][:25])

editable = [p for p in root_props.get('props', []) if p['editable'] and p['type'] in ('string', 'int', 'bool', 'real')]
if editable:
    p = editable[0]
    newv = {'string': 'from the inspector', 'int': 7, 'bool': not p['value'], 'real': 1.5}[p['type']]
    r = ask('set', node=tree['node'], name=p['name'], value=json.dumps(newv) if p['type'] != 'string' else newv)
    print('set %s ->' % p['name'], r)
    after = ask('props', node=tree['node'])
    print('  now:', [q['value'] for q in after['props'] if q['name'] == p['name']])

print('highlight:', ask('highlight', node=tree['node'])['ok'])
c = ask('counts')['counts']
print('counts: frame', c['frame'], '| components', len(c['components']), '| gpu', c['gpu'])
snap = ask('snapshot')['state']
print('snapshot: %d properties, e.g. %s' % (len(snap), snap[:3]))
print('restore:', ask('restore', state=snap))
print('gone node:', ask('props', node='1'))
print('bad op:', ask('nope'))
s.close()
