# Adds image_blobs()/image_blob_name() to the emitter and calls it from source().
import io

p = 'dil/compiler/dil_emit.cpp'
s = io.open(p, encoding='utf-8').read()

old = """        global_defs(o);
        conversions(o);"""
assert old in s, 'source() anchor'
s = s.replace(old, """        global_defs(o);
        image_blobs(o);
        conversions(o);""", 1)

anchor = """    //-------------------------------------------------------------------------
    // Enums, structs and lists as dil::Values
    //-------------------------------------------------------------------------"""
assert anchor in s, 'section anchor'

block = r'''    //-------------------------------------------------------------------------
    // Pictures
    //-------------------------------------------------------------------------
    //
    // An Image whose source was a literal: dilc read the file and decided
    // whether the binary carries its pixels or the PNG itself. Either way the
    // bytes land here, in this file's anonymous namespace, so they are const
    // data with no name anyone outside can reach and nothing runs at load to
    // build them.

    static std::string image_blob_name(const Info& info, const Element& e)
    {
        return "kImage_" + info.comp->name + "_" + e.var;
    }

    void image_blobs(std::ostringstream& o) const
    {
        std::vector<std::pair<const Info*, const Element*>> all;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
                if (!e->image_data.empty())
                    all.push_back({ info, e });

        if (all.empty())
            return;

        o << "\nnamespace {\n";
        for (const std::pair<const Info*, const Element*>& it : all)
        {
            const Element& e = *it.second;

            o << "\n// " << e.image_path << " -- " << e.image_w << "x" << e.image_h << ", "
              << (e.image_rgba ? "its pixels" : "the PNG, decoded the first time it is drawn")
              << " (" << e.image_data.size() << " bytes)\n"
                 "const uint8_t " << image_blob_name(*it.first, e) << "[] = {";

            char buf[8];
            for (size_t i = 0; i < e.image_data.size(); ++i)
            {
                o << (i % 16 == 0 ? "\n    " : " ");
                snprintf(buf, sizeof(buf), "0x%02X,", (unsigned)e.image_data[i]);
                o << buf;
            }
            o << "\n};\n";
        }
        o << "\n} // namespace\n";
    }

''' + anchor

s = s.replace(anchor, block, 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('ok')
