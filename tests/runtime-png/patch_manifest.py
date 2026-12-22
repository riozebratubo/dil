# dilc writes <stem>.dil.assets beside the generated sources, and says what it
# decided to do with each picture.
import io

p = 'dil/compiler/dil_main.cpp'
s = io.open(p, encoding='utf-8').read()

old = """    if (!emit_to.empty())
    {
        write_if_changed(fs::path(emit_to) / (stem + ".dil.h"),   out.header);
        write_if_changed(fs::path(emit_to) / (stem + ".dil.cpp"), out.source);
    }

    return 0;
}"""
assert old in s, 'anchor'

new = """    if (!emit_to.empty())
    {
        write_if_changed(fs::path(emit_to) / (stem + ".dil.h"),   out.header);
        write_if_changed(fs::path(emit_to) / (stem + ".dil.cpp"), out.source);
    }

    // What the build has to pack beside the code: one line per picture, the
    // path the device asks for and the file it came from. Always written, empty
    // included, so the build never reads a stale list from an earlier run.
    if (!write_if_changed(fs::path(outdir) / (stem + ".dil.assets"), asset_list(file)))
        return 1;

    report_images(input, file);
    return 0;
}"""
s = s.replace(old, new, 1)

anchor = """int report(const dilc::Diags& d)"""
assert anchor in s, 'report anchor'

block = """// The manifest the build reads: "<path in the app>\\t<file on this machine>".
std::string asset_list(const dilc::File& file)
{
    std::string out;
    for (const dilc::ImageAsset& a : file.images)
    {
        out += a.path;
        out += '\\t';
        out += a.file;
        out += '\\n';
    }
    return out;
}

// Why the binary grew: for each picture, its size, what its pixels would weigh
// against what the file weighs, and which of the two went in. `decode:` on the
// Image overrides the choice.
void report_images(const std::string& input, const dilc::File& file)
{
    for (const dilc::ImageAsset& a : file.images)
        std::cout << input << ": " << a.path << "  " << a.width << "x" << a.height
                  << "  pixels " << a.pixels << " / png " << a.encoded << " -> "
                  << (a.embedded_rgba ? "pixels embedded\\n"
                                      : "png embedded, decoded at startup\\n");
}

int report(const dilc::Diags& d)"""
s = s.replace(anchor, block, 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('ok')
