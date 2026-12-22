// System fonts on Linux (stage L8's fallback): fontconfig, through dlopen, says which
// file is a family at a weight and which font has a code point, and dil::font loads the file. Without
// fontconfig (a minimal container) the usual font directories are searched by file name.
#include "dil/support/dil_desktop.h"

#include "dil/render/dil_font.h"
#include "dil/runtime/dil_log.h"
#include "dil/support/linux/dil_dl_libs.h"

#include <dirent.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include <string>

namespace dil {
namespace desktop {

namespace {

const dl::Fontconfig* fc()
{
    const dl::Fontconfig& f = dl::Fontconfig::get();
    static bool inited = false;
    if (f.ok && !inited)
    {
        inited = true;
        f.FcInit();
    }
    return f.ok ? &f : nullptr;
}

int fc_weight(int dil_weight)
{
    // OpenType weight -> fontconfig's scale (FcWeightFromOpenType, which older fontconfigs lack).
    struct { int ot, fc; } t[] = { { 100, 0 }, { 200, 40 }, { 300, 50 }, { 350, 55 }, { 380, 75 }, { 400, 80 },
                                   { 500, 100 }, { 600, 180 }, { 700, 200 }, { 800, 205 }, { 900, 210 } };
    for (int i = 1; i < 11; ++i)
        if (dil_weight <= t[i].ot)
        {
            const int span = t[i].ot - t[i - 1].ot;
            return t[i - 1].fc + (t[i].fc - t[i - 1].fc) * (dil_weight - t[i - 1].ot) / (span ? span : 1);
        }
    return 210;
}

bool generic_family(const std::string& f)
{
    return f == "sans-serif" || f == "sans" || f == "serif" || f == "monospace" || f == "mono" || f == "system-ui" ||
           f == "cursive" || f == "fantasy";
}

std::string fc_name_for(const std::string& family)
{
    if (family == "sans" || family == "system-ui" || family == "Segoe UI" || family == "Segoe UI Variable")
        return "sans-serif";
    if (family == "mono")
        return "monospace";
    return family;
}

dil::font::Face* face_from_pattern(const dl::Fontconfig& f, FcPattern* match)
{
    FcChar8* file = nullptr;
    if (f.FcPatternGetString(match, FC_FILE, 0, &file) != FcResultMatch || !file)
        return nullptr;
    return dil::font::load_file((const char*)file);
}

// A family at a weight and slant, or null when fontconfig would only offer another family instead.
dil::font::Face* resolve_linux_face(const char* family, int weight, bool italic)
{
    const dl::Fontconfig* f = fc();
    if (!family || !*family || !f)
        return nullptr;
    const std::string asked = fc_name_for(family);
    FcPattern* pat = f->FcPatternCreate();
    f->FcPatternAddString(pat, FC_FAMILY, (const FcChar8*)asked.c_str());
    f->FcPatternAddInteger(pat, FC_WEIGHT, fc_weight(weight));
    f->FcPatternAddInteger(pat, FC_SLANT, italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
    f->FcConfigSubstitute(nullptr, pat, FcMatchPattern);
    f->FcDefaultSubstitute(pat);
    FcResult   res;
    FcPattern* match = f->FcFontMatch(nullptr, pat, &res);
    dil::font::Face* face = nullptr;
    if (match)
    {
        bool ok = true;
        if (!generic_family(asked))
        {
            // A named family that is not installed must not become some other font.
            FcChar8* got = nullptr;
            ok = f->FcPatternGetString(match, FC_FAMILY, 0, &got) == FcResultMatch && got &&
                 strcasecmp((const char*)got, asked.c_str()) == 0;
        }
        if (ok)
            face = face_from_pattern(*f, match);
        f->FcPatternDestroy(match);
    }
    f->FcPatternDestroy(pat);
    return face;
}

// The first font fontconfig lists for the user's language that has the code point: CJK, symbols, emoji.
dil::font::Face* fallback_face(char32_t cp)
{
    const dl::Fontconfig* f = fc();
    if (!f)
        return nullptr;
    FcPattern* pat = f->FcPatternCreate();
    FcCharSet* cs  = f->FcCharSetCreate();
    f->FcCharSetAddChar(cs, (FcChar32)cp);
    f->FcPatternAddCharSet(pat, FC_CHARSET, cs);
    f->FcConfigSubstitute(nullptr, pat, FcMatchPattern);
    f->FcDefaultSubstitute(pat);
    FcResult   res;
    // No union charset asked for: one returned is the caller's to destroy, and
    // was leaked here once per code point looked up (review 2026-11-05b).
    FcFontSet* set = f->FcFontSort(nullptr, pat, FcTrue, nullptr, &res);
    dil::font::Face* face = nullptr;
    if (set)
    {
        for (int i = 0; i < set->nfont && !face; ++i)
        {
            FcCharSet* have = nullptr;
            if (f->FcPatternGetCharSet(set->fonts[i], FC_CHARSET, 0, &have) == FcResultMatch && have &&
                f->FcCharSetHasChar(have, (FcChar32)cp))
                face = face_from_pattern(*f, set->fonts[i]);
        }
        f->FcFontSetDestroy(set);
    }
    f->FcCharSetDestroy(cs);
    f->FcPatternDestroy(pat);
    return face;
}

// No fontconfig: a few well-known files.
dil::font::Face* try_paths()
{
    static const char* const kPaths[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
    };
    return dil::font::load_first(kPaths, (int)(sizeof kPaths / sizeof kPaths[0]));
}

} // namespace

namespace lx {
// A system face by family, weight and slant (fontconfig), for a host that installs a resolver of its own and
// still wants the desktop's faces behind it: the preview, whose resolver looks for the device's files first.
dil::font::Face* system_face(const char* family, int weight, bool italic)
{
    return resolve_linux_face(family, weight, italic);
}
} // namespace lx

bool use_system_fonts(float default_px)
{
    dil::font::set_fallback_loader(&fallback_face);
    dil::font::Face* def = resolve_linux_face("sans-serif", 400, false);
    if (!def)
        def = try_paths();
    if (!def)
    {
        dil::log_error("dil", "no system font could be found (fontconfig missing, and none of the usual files)");
        return false;
    }
    dil::font::set_default(def, default_px);
    dil::font::set_default_family("sans-serif");
    dil::font::set_resolver(&resolve_linux_face);
    dil::font::register_face("sans-serif", dil::font::WeightNormal, false, def);
    return true;
}

void use_fluent_faces(bool) {}

} // namespace desktop
} // namespace dil
