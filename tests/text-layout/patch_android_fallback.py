"""One-off patch (kept per the intermediary-artifacts policy): a per-character font
fallback for the Android host (dil/support/dil_android.cpp). The phone had none:
/system/fonts was read only by family name, so Arabic, Hebrew, the Indic scripts, Thai
and emoji came out as boxes unless the screen named the right family."""
import os

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
p = os.path.join(ROOT, "dil/support/dil_android.cpp")
s = open(p, encoding="utf-8", newline="").read()
crlf = "\r\n" in s
s = s.replace("\r\n", "\n")

old = '''} // namespace

bool use_system_fonts(float default_px)
{'''
new = '''// The names of the files in /system/fonts, read once.
const std::vector<std::string>& system_font_files()
{
    static std::vector<std::string> files = [] {
        std::vector<std::string> v;
        if (DIR* d = opendir("/system/fonts"))
        {
            while (dirent* e = readdir(d))
            {
                const size_t len = strlen(e->d_name);
                if (len > 4 && (strcmp(e->d_name + len - 4, ".ttf") == 0 || strcmp(e->d_name + len - 4, ".otf") == 0 ||
                                strcmp(e->d_name + len - 4, ".ttc") == 0))
                    v.emplace_back(e->d_name);
            }
            closedir(d);
        }
        std::sort(v.begin(), v.end());
        return v;
    }();
    return files;
}

// Which of the phone's faces carry a script, by the names Android's Noto files have, best first. A
// vendor that names them otherwise loses nothing it had: the character is drawn as a box, as it was.
struct ScriptFaces
{
    char32_t    lo, hi;
    const char* names[4];
};

const ScriptFaces kScriptFaces[] = {
    { 0x0530, 0x058F, { "NotoSansArmenian", nullptr } },
    { 0x0590, 0x05FF, { "NotoSansHebrew", "NotoSerifHebrew", nullptr } },
    { 0x0600, 0x06FF, { "NotoNaskhArabic", "NotoSansArabic", "NotoKufiArabic", nullptr } },
    { 0x0700, 0x074F, { "NotoSansSyriac", "NotoSansArabic", nullptr } },
    { 0x0750, 0x077F, { "NotoNaskhArabic", "NotoSansArabic", nullptr } },
    { 0x0780, 0x07BF, { "NotoSansThaana", nullptr } },
    { 0x07C0, 0x07FF, { "NotoSansNKo", nullptr } },
    { 0x08A0, 0x08FF, { "NotoNaskhArabic", "NotoSansArabic", nullptr } },
    { 0x0900, 0x097F, { "NotoSansDevanagari", nullptr } },
    { 0x0980, 0x09FF, { "NotoSansBengali", nullptr } },
    { 0x0A00, 0x0A7F, { "NotoSansGurmukhi", nullptr } },
    { 0x0A80, 0x0AFF, { "NotoSansGujarati", nullptr } },
    { 0x0B00, 0x0B7F, { "NotoSansOriya", nullptr } },
    { 0x0B80, 0x0BFF, { "NotoSansTamil", nullptr } },
    { 0x0C00, 0x0C7F, { "NotoSansTelugu", nullptr } },
    { 0x0C80, 0x0CFF, { "NotoSansKannada", nullptr } },
    { 0x0D00, 0x0D7F, { "NotoSansMalayalam", nullptr } },
    { 0x0D80, 0x0DFF, { "NotoSansSinhala", nullptr } },
    { 0x0E00, 0x0E7F, { "NotoSansThai", nullptr } },
    { 0x0E80, 0x0EFF, { "NotoSansLao", nullptr } },
    { 0x0F00, 0x0FFF, { "NotoSerifTibetan", "NotoSansTibetan", nullptr } },
    { 0x1000, 0x109F, { "NotoSansMyanmar", nullptr } },
    { 0x10A0, 0x10FF, { "NotoSansGeorgian", nullptr } },
    { 0x1200, 0x139F, { "NotoSansEthiopic", nullptr } },
    { 0x1780, 0x17FF, { "NotoSansKhmer", nullptr } },
    { 0xFB1D, 0xFB4F, { "NotoSansHebrew", nullptr } },
    { 0xFB50, 0xFDFF, { "NotoNaskhArabic", "NotoSansArabic", nullptr } },
    { 0xFE70, 0xFEFF, { "NotoNaskhArabic", "NotoSansArabic", nullptr } },
    { 0x1100, 0x11FF, { "NotoSansCJK", "NotoSerifCJK", nullptr } },
    { 0x2E80, 0x9FFF, { "NotoSansCJK", "NotoSerifCJK", nullptr } },
    { 0xAC00, 0xD7AF, { "NotoSansCJK", "NotoSerifCJK", nullptr } },
    { 0xF900, 0xFAFF, { "NotoSansCJK", "NotoSerifCJK", nullptr } },
    { 0xFF00, 0xFFEF, { "NotoSansCJK", "NotoSerifCJK", nullptr } },
    { 0x20000, 0x2FFFF, { "NotoSansCJK", "NotoSerifCJK", nullptr } },
    { 0x1F000, 0x1FAFF, { "NotoColorEmoji", "NotoSansSymbols2", nullptr } },
    { 0x2190, 0x2BFF, { "NotoSansSymbols", "NotoSansSymbols2", "NotoColorEmoji", nullptr } },
    { 0x0300, 0x036F, { "NotoSans-", "Roboto-", nullptr } },
};

// A face with a glyph for `cp`, from the files /system/fonts has for its script.
dil::font::Face* fallback_face(char32_t cp)
{
    const std::vector<std::string>& files = system_font_files();
    for (const ScriptFaces& sf : kScriptFaces)
    {
        if (cp < sf.lo || cp > sf.hi)
            continue;
        for (const char* const* name = sf.names; *name; ++name)
        {
            const size_t n = strlen(*name);
            // Regular first, then whatever else carries the name.
            for (int pass = 0; pass < 2; ++pass)
                for (const std::string& f : files)
                {
                    if (f.compare(0, n, *name) != 0 || (pass == 0 && f.find("Regular") == std::string::npos))
                        continue;
                    char path[320];
                    snprintf(path, sizeof(path), "/system/fonts/%s", f.c_str());
                    if (dil::font::Face* face = dil::font::load_file(path))
                        if (dil::font::has_glyph(face, cp))
                            return face;
                }
        }
    }
    return nullptr;
}

} // namespace

bool use_system_fonts(float default_px)
{
    // A face for the character no loaded face has: the scripts Roboto lacks, emoji, CJK.
    dil::font::set_fallback_loader(&fallback_face);
'''
assert old in s
s = s.replace(old, new, 1)
if "#include <algorithm>" not in s:
    s = s.replace("#include <dirent.h>", "#include <dirent.h>\n#include <algorithm>\n#include <string>\n#include <vector>", 1)
open(p, "w", encoding="utf-8", newline="").write(s.replace("\n", "\r\n") if crlf else s)
print("patched", "#include <algorithm>" in s, "<dirent.h>" in s)
