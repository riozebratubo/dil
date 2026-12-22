# The Image blocks in ctor_assignment() sat before the guard that skips
# anything flush() recomputes, so a source bound to an expression was written
# twice. Move them after it.
import io

p = 'dil/compiler/dil_emit.cpp'
s = io.open(p, encoding='utf-8').read()

NL = chr(92) + 'n'

block = ('''
        // `decode:` told dilc how to carry the picture; there is nothing to
        // write at run time.
        if (a.spec->sink == Sink::ImageDecode)
            return;

        if (a.spec->sink == Sink::ImageSrc)
        {
            // A literal source became bytes in this file. Anything else that is
            // still constant -- a source folded from constants -- is handed over
            // as a path and read through the platform's assets.
            if (!e.image_data.empty())
            {
                const std::string blob = image_blob_name(e);
                o << "    " << e.var << (e.image_rgba ? ".embed_rgba(" : ".embed_png(")
                  << cxx_string(e.image_path) << ", " << blob << ", ";
                if (e.image_rgba)
                    o << e.image_w << ", " << e.image_h << ");@N@";
                else
                    o << "sizeof(" << blob << "));@N@";
                return;
            }
            o << "    " << e.var << ".set_source(" << ex(*a.value, Ek{}) << ");@N@";
            return;
        }
''').replace('@N@', NL)

assert block in s, 'block not found'
s = s.replace(block, '', 1)

guard = """        // Recomputed in flush(), unless the slot is only there for handlers.
        if (a.slot >= 0 && !info.slots[(size_t)a.slot].source)
            return;
"""
assert guard in s, 'guard not found'
s = s.replace(guard, guard + block, 1)

io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('ok')
