# A handler writing or reading an Image's `source` goes through the setter and
# the getter, not a field that does not exist.
import io

NL = chr(92) + 'n'

p = 'dil/compiler/dil_emit.cpp'
s = io.open(p, encoding='utf-8').read()

# ---- a statement writing it ------------------------------------------------
old = ('''        const std::string f = k.of(s.elem) + s.elem->var + "." + s.spec->field;
        if (s.spec->sink == Sink::Size)''')
assert old in s, 'stmt anchor'
new = ('''        const std::string f = k.of(s.elem) + s.elem->var + "." + s.spec->field;
        if (s.spec->sink == Sink::ImageSrc)
        {
            // Reads the file and decodes it, and does nothing when the path is
            // the one it already has.
            o << in << k.of(s.elem) << s.elem->var << ".set_source("
              << ex(*s.value, plain) << ");@N@";
        }
        else if (s.spec->sink == Sink::Size)''').replace('@N@', NL)
s = s.replace(old, new, 1)

# ---- an expression reading it ----------------------------------------------
old = '''            if (!e.ref_spec)
                return self + e.ref_elem->var + "." + e.text + "()";
            const std::string v = self + e.ref_elem->var + "." + e.ref_spec->field;
            return e.ref_spec->length ? "(" + v + " / c.scale)" : v;'''
assert old in s, 'read anchor'
new = '''            if (!e.ref_spec)
                return self + e.ref_elem->var + "." + e.text + "()";
            // An Image keeps its source behind a setter, so that being given
            // one can mean reading a file; reading it back is a getter too.
            if (e.ref_spec->sink == Sink::ImageSrc)
                return self + e.ref_elem->var + ".source()";
            const std::string v = self + e.ref_elem->var + "." + e.ref_spec->field;
            return e.ref_spec->length ? "(" + v + " / c.scale)" : v;'''
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('emit ok')

# ---- sema: `decode` is a compile-time instruction, not a property ----------
p = 'dil/compiler/dil_sema.cpp'
s = io.open(p, encoding='utf-8').read()

old = '''        if (kind_of(*on) == "ScrollView" && name == "offset")'''
assert old in s, 'sema lvalue anchor'
new = '''        if (spec && spec->sink == Sink::ImageDecode)
        {
            d_.error(e.loc, "'decode' tells dilc how to carry the picture into the "
                            "binary; there is nothing to set while running");
            return;
        }

        if (kind_of(*on) == "ScrollView" && name == "offset")'''
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('sema ok')
