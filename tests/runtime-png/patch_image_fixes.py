# Three corrections to the first working cut of Image:
#   - `decode:` is read before the source is resolved, whatever order they are
#     written in
#   - the manifest lists each picture once
#   - two Images naming the same file share one blob in the binary
import io

# ---- sema ------------------------------------------------------------------
p = 'dil/compiler/dil_sema.cpp'
s = io.open(p, encoding='utf-8').read()

old = """        const bool pixels = e.image_force == 'b' ? true
                          : e.image_force == 'l' ? false
                          : rgba.size() <= kAlwaysPixels ||
                            rgba.size() <= png.size() * (size_t)kFactor;"""
assert old in s, 'choice anchor'
new = """        // `decode:` is read here rather than left to the assignment loop,
        // which walks the element's properties in the order they were written:
        // `decode` after `source` would otherwise arrive too late to matter.
        char force = e.image_force;
        for (const Assignment& other : e.props)
            if (other.name == "decode" && other.value &&
                other.value->kind == ExprKind::StringLit)
                force = other.value->text == "build" ? 'b'
                      : other.value->text == "load"  ? 'l' : force;

        const bool pixels = force == 'b' ? true
                          : force == 'l' ? false
                          : rgba.size() <= kAlwaysPixels ||
                            rgba.size() <= png.size() * (size_t)kFactor;"""
s = s.replace(old, new, 1)

old = """        e.image_data = pixels ? std::move(rgba) : std::move(png);
        if (file_)
            file_->images.push_back(asset);"""
assert old in s, 'manifest anchor'
new = """        e.image_data = pixels ? std::move(rgba) : std::move(png);

        // Several Images may name the same file; the build packs it once.
        if (file_)
        {
            for (const ImageAsset& seen : file_->images)
                if (seen.path == asset.path)
                    return;
            file_->images.push_back(asset);
        }"""
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('sema ok')

# ---- emit ------------------------------------------------------------------
p = 'dil/compiler/dil_emit.cpp'
s = io.open(p, encoding='utf-8').read()

old = """    static std::string image_blob_name(const Info& info, const Element& e)
    {
        return "kImage_" + info.comp->name + "_" + e.var;
    }"""
assert old in s, 'blob name anchor'
new = """    // Named after the file rather than the element, so two Images showing the
    // same picture share one copy of it. The suffix keeps the two forms apart,
    // for the rare screen that asks for both.
    static std::string image_blob_name(const Element& e)
    {
        std::string n = "kImage_";
        for (char c : e.image_path)
            n += (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
                 ? c : '_';
        return n + (e.image_rgba ? "_px" : "_png");
    }"""
s = s.replace(old, new, 1)

old = """        std::vector<std::pair<const Info*, const Element*>> all;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
                if (!e->image_data.empty())
                    all.push_back({ info, e });

        if (all.empty())
            return;

        o << "\\nnamespace {\\n";
        for (const std::pair<const Info*, const Element*>& it : all)
        {
            const Element& e = *it.second;
"""
assert old in s, 'blobs loop anchor'
new = """        std::vector<const Element*> all;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
            {
                if (e->image_data.empty())
                    continue;
                bool seen = false;
                for (const Element* other : all)
                    seen = seen || image_blob_name(*other) == image_blob_name(*e);
                if (!seen)
                    all.push_back(e);
            }

        if (all.empty())
            return;

        o << "\\nnamespace {\\n";
        for (const Element* it : all)
        {
            const Element& e = *it;
"""
s = s.replace(old, new, 1)

old = """                 "const uint8_t " << image_blob_name(*it.first, e) << "[] = {";"""
assert old in s, 'blob emit anchor'
s = s.replace(old, """                 "const uint8_t " << image_blob_name(e) << "[] = {";""", 1)

old = """                const std::string blob = image_blob_name(info, e);"""
assert old in s, 'ctor blob anchor'
s = s.replace(old, """                const std::string blob = image_blob_name(e);""", 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('emit ok')
