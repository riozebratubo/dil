# A Request field whose value is a binding is written by flush(), not by the
# constructor -- inside a repeated block the constructor has no `o_->` to read
# a row through, which is exactly what the guard above it is for.
import io
import sys

p = 'dil/compiler/dil_emit.cpp'
s = io.open(p, encoding='utf-8').read()

old = '''        // A Request's declared field, given a constant: set once on the request
        // object beside the element, which holds it until send() goes.
        if (a.req_field && a.value)
        {
            o << "    " << e.var << "q_.set_" << a.req_field->setter << "("
              << ex(*a.value, Ek{}) << ");\\n";
            return;
        }

'''
assert old in s, 'the ctor branch is not where it was'
s = s.replace(old, '', 1)

old2 = '''        // Recomputed in flush(), unless the slot is only there for handlers.
        if (a.slot >= 0 && !info.slots[(size_t)a.slot].source)
            return;
'''
new2 = '''        // Recomputed in flush(), unless the slot is only there for handlers.
        if (a.slot >= 0 && !info.slots[(size_t)a.slot].source)
            return;

        // A Request's declared field, written out: set once on the request
        // object beside the element, which holds it until send() goes. One
        // whose value is a binding is written by flush() instead, which the
        // check above has already returned for -- and has to be, because
        // inside a repeated block the constructor cannot read the copy's row.
        if (a.req_field && a.value)
        {
            o << "    " << e.var << "q_.set_" << a.req_field->setter << "("
              << ex(*a.value, Ek{}) << ");\\n";
            return;
        }
'''
assert old2 in s, 'the slot guard moved'
s = s.replace(old2, new2, 1)

io.open(p, 'w', encoding='utf-8').write(s)
sys.stdout.write('patched ' + p + '\n')
