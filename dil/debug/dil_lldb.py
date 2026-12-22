"""DIL's LLDB formatters.

Loaded by dil/debug/lldbinit (DILdbg passes it to lldb-dap), or by hand:

    command script import <repo>/dil/debug/dil_lldb.py
    dil-maps <folder with .dilmap files>      # optional: DIL names for components

What it shows:
  dil::Color      #RRGGBBAA, as DIL writes a colour
  dil::Rect       {x y w h}
  dil::Vec2       (x, y)
  dil::Bits<N>    the slot numbers that are dirty
  any element     its frame, and "hidden" / opacity when they apply (every class
                  derived from dil::Item, found by a recognizer, not a list)
  a component     with .dilmap files loaded (dil-maps, or the DIL_DILMAPS
                  environment variable, ';'-separated folders): its DIL
                  properties by name, then its elements by id, then [C++] for
                  the members as C++ has them. Without a map, nothing changes.

The same module serves Windows (DWARF from clang-cl, or a PDB) and Android
(DWARF). DIL's strings, lists and maps are std::string / std::vector /
std::map: LLDB's own formatters show those, libc++'s and (LLDB 21) MSVC's.
"""
import json
import os

import lldb

# --------------------------------------------------------------------------
# Plain values
# --------------------------------------------------------------------------


def color_summary(valobj, _dict):
    v = valobj.GetChildMemberWithName('v').GetValueAsUnsigned(0)
    r, g, b, a = v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF, (v >> 24) & 0xFF
    return '#%02x%02x%02x%02x' % (r, g, b, a)


def _f(valobj, name):
    c = valobj.GetChildMemberWithName(name)
    try:
        return float(c.GetValue())
    except (TypeError, ValueError):
        return 0.0


def _num(x):
    return ('%g' % x)


def rect_summary(valobj, _dict):
    return '{%s %s %s %s}' % tuple(_num(_f(valobj, n)) for n in ('x', 'y', 'w', 'h'))


def vec2_summary(valobj, _dict):
    return '(%s, %s)' % (_num(_f(valobj, 'x')), _num(_f(valobj, 'y')))


def bits_summary(valobj, _dict):
    if not valobj.GetChildMemberWithName('maybe').GetValueAsUnsigned(0):
        return 'clean'
    words = valobj.GetChildMemberWithName('w')
    set_bits = []
    for i in range(words.GetNumChildren()):
        w = words.GetChildAtIndex(i).GetValueAsUnsigned(0)
        for b in range(64):
            if w >> b & 1:
                set_bits.append(i * 64 + b)
    if not set_bits:
        return 'clean'
    shown = ', '.join(str(b) for b in set_bits[:16])
    return 'dirty {%s%s}' % (shown, ', ...' if len(set_bits) > 16 else '')


# --------------------------------------------------------------------------
# Elements: anything derived from dil::Item
# --------------------------------------------------------------------------

_item_cache = {}


def _derives_from_item(t):
    t = t.GetCanonicalType().GetUnqualifiedType()
    name = t.GetName()
    if name in _item_cache:
        return _item_cache[name]
    _item_cache[name] = False   # guards a cycle while asking
    yes = name == 'dil::Item'
    if not yes:
        for i in range(t.GetNumberOfDirectBaseClasses()):
            if _derives_from_item(t.GetDirectBaseClassAtIndex(i).GetType()):
                yes = True
                break
    _item_cache[name] = yes
    return yes


def is_element(sbtype, _dict):
    if sbtype.GetTypeClass() not in (lldb.eTypeClassClass, lldb.eTypeClassStruct):
        return False
    if not sbtype.GetName().startswith('dil::'):
        return False
    return _derives_from_item(sbtype)


def element_summary(valobj, _dict):
    v = valobj.GetNonSyntheticValue()
    frame = v.GetChildMemberWithName('frame')
    parts = [rect_summary(frame, _dict) if frame.IsValid() else '']
    vis = v.GetChildMemberWithName('visible')
    if vis.IsValid() and not vis.GetValueAsUnsigned(1):
        parts.append('hidden')
    op = v.GetChildMemberWithName('opacity')
    if op.IsValid():
        try:
            o = float(op.GetValue())
            if o != 1.0:
                parts.append('opacity %g' % o)
        except (TypeError, ValueError):
            pass
    text = v.GetChildMemberWithName('text')
    if text.IsValid() and text.GetSummary():
        parts.insert(0, text.GetSummary())
    return ' '.join(p for p in parts if p)


# --------------------------------------------------------------------------
# Components, named from the .dilmap
# --------------------------------------------------------------------------

# "ui::CalcKey" -> {"props": [(dil name, member)], "elements": [(id, member)]}
_maps = {}
_loaded_dirs = set()


def load_dilmaps(folder):
    """Reads every *.dilmap in `folder` (and below). Returns how many components."""
    n = 0
    if not folder or folder in _loaded_dirs or not os.path.isdir(folder):
        return 0
    _loaded_dirs.add(folder)
    for base, _dirs, files in os.walk(folder):
        for f in files:
            if not f.endswith('.dilmap'):
                continue
            try:
                with open(os.path.join(base, f), encoding='utf-8') as fh:
                    m = json.load(fh)
            except (OSError, ValueError):
                continue
            for c in m.get('components', []):
                props = [(p['name'], p['cxx']) for p in c.get('properties', [])
                         if not p['name'].startswith('dil') and not p.get('alias')]
                elems = [(e['id'], e['cxx']) for e in c.get('elements', [])
                         if e.get('id') and not e.get('in_block') and not e['id'].startswith('dil')]
                _maps[c['cxx']] = {'props': props, 'elements': elems}
                n += 1
    return n


def _component_map(sbtype):
    name = sbtype.GetCanonicalType().GetUnqualifiedType().GetName()
    # MSVC PDB names can carry "class " / "struct ".
    for prefix in ('class ', 'struct '):
        if name.startswith(prefix):
            name = name[len(prefix):]
    return _maps.get(name)


def is_component(sbtype, _dict):
    return bool(_maps) and _component_map(sbtype) is not None


class ComponentChildren:
    """A component's DIL properties, then its elements by id, then [C++]."""

    def __init__(self, valobj, _dict):
        self.valobj = valobj
        self.kids = []

    def _object(self):
        # LLDB gives a type's formatters to pointers to it too: `this` is a
        # ui::CalcKey *, and its children are the object's.
        v = self.valobj.GetNonSyntheticValue()
        if v.GetType().IsPointerType() or v.GetType().IsReferenceType():
            # The object comes back with this view applied: the members are
            # the non-synthetic value's.
            v = v.Dereference().GetNonSyntheticValue()
        return v

    def update(self):
        v = self._object()
        kids = []
        if self.valobj.GetName() == '[C++]':
            # The members as C++ has them: LLDB gives this child the synthetic
            # view again, whatever it was asked, so the provider steps aside.
            for i in range(v.GetNumChildren()):
                c = v.GetChildAtIndex(i)
                kids.append((c.GetName(), c))
            self.kids = kids
            return False
        m = _component_map(v.GetType()) or {'props': [], 'elements': []}
        for name, member in m['props']:
            c = v.GetChildMemberWithName(member)
            if c.IsValid():
                kids.append((name, c))
        for name, member in m['elements']:
            c = v.GetChildMemberWithName(member)
            if c.IsValid():
                kids.append((name, c))
        kids.append(('[C++]', v))
        self.kids = kids
        return False

    def num_children(self):
        return len(self.kids)

    def get_child_index(self, name):
        for i, (n, _c) in enumerate(self.kids):
            if n == name:
                return i
        return -1

    def get_child_at_index(self, i):
        if i < 0 or i >= len(self.kids):
            return None
        name, c = self.kids[i]
        v = self._object()
        if name == '[C++]':
            return v.CreateValueFromAddress('[C++]', v.GetLoadAddress(), v.GetType())
        if self.valobj.GetName() == '[C++]':
            return c
        return v.CreateChildAtOffset(name, c.GetLoadAddress() - v.GetLoadAddress(), c.GetType())

    def has_children(self):
        return True


def component_summary(valobj, _dict):
    if valobj.GetName() == '[C++]':
        return 'members'
    t = valobj.GetNonSyntheticValue().GetType()
    if t.IsPointerType() or t.IsReferenceType():
        t = t.GetPointeeType() if t.IsPointerType() else t.GetDereferencedType()
    m = _component_map(t)
    if not m:
        return ''
    return '%d properties, %d elements' % (len(m['props']), len(m['elements']))


def _cmd_dil_maps(debugger, command, result, _dict):
    total = 0
    for folder in command.split(';'):
        total += load_dilmaps(folder.strip().strip('"'))
    result.AppendMessage('dil-maps: %d components named from .dilmap files' % total)


# --------------------------------------------------------------------------
# Registration
# --------------------------------------------------------------------------


def __lldb_init_module(debugger, _dict):
    me = __name__
    # Not debugger.HandleCommand: inside lldb-dap on Windows that writes to a
    # stream the adapter has replaced, and the CRT ends the process
    # (FAST_FAIL_INVALID_ARG). The interpreter's own
    # HandleCommand keeps the output in a return object instead.
    interp = debugger.GetCommandInterpreter()

    def run(cmd):
        res = lldb.SBCommandReturnObject()
        interp.HandleCommand(cmd, res)
        return res

    run('type category define dil')
    run('type summary add -w dil -F %s.color_summary dil::Color' % me)
    run('type summary add -w dil -F %s.rect_summary dil::Rect' % me)
    run('type summary add -w dil -F %s.vec2_summary dil::Vec2' % me)
    run('type summary add -w dil -F %s.bits_summary -x "^dil::Bits<.+>$"' % me)
    run('type summary add -w dil -F %s.element_summary --recognizer-function %s.is_element' % (me, me))
    run('type summary add -w dil -F %s.component_summary --recognizer-function %s.is_component' % (me, me))
    run('type synthetic add -w dil -l %s.ComponentChildren --recognizer-function %s.is_component' % (me, me))
    run('command script add -f %s._cmd_dil_maps dil-maps' % me)
    run('type category enable dil')
    for folder in os.environ.get('DIL_DILMAPS', '').split(';'):
        load_dilmaps(folder.strip())
