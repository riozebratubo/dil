// Material Design's colour palette and shading, for the material2 style.
//
// Material.color(Material.Red, Material.Shade600) and Material.shade(c, shade,
// dark) compile to these. Their own translation unit, so an app that never
// names Material links none of it: the table is 1 KB and nothing else here is.
//
// The table is Material Design's published palette, 0xAARRGGBB.
#include "dil/runtime/dil_builtins.h"

namespace dil {

namespace {

// 19 colours x 14 shades, 0xAARRGGBB as Material lists them.
const uint32_t kPalette[19][14] = {
    { 0xFFFFEBEE, 0xFFFFCDD2, 0xFFEF9A9A, 0xFFE57373, 0xFFEF5350, 0xFFF44336, 0xFFE53935, 0xFFD32F2F, 0xFFC62828, 0xFFB71C1C, 0xFFFF8A80, 0xFFFF5252, 0xFFFF1744, 0xFFD50000 },
    { 0xFFFCE4EC, 0xFFF8BBD0, 0xFFF48FB1, 0xFFF06292, 0xFFEC407A, 0xFFE91E63, 0xFFD81B60, 0xFFC2185B, 0xFFAD1457, 0xFF880E4F, 0xFFFF80AB, 0xFFFF4081, 0xFFF50057, 0xFFC51162 },
    { 0xFFF3E5F5, 0xFFE1BEE7, 0xFFCE93D8, 0xFFBA68C8, 0xFFAB47BC, 0xFF9C27B0, 0xFF8E24AA, 0xFF7B1FA2, 0xFF6A1B9A, 0xFF4A148C, 0xFFEA80FC, 0xFFE040FB, 0xFFD500F9, 0xFFAA00FF },
    { 0xFFEDE7F6, 0xFFD1C4E9, 0xFFB39DDB, 0xFF9575CD, 0xFF7E57C2, 0xFF673AB7, 0xFF5E35B1, 0xFF512DA8, 0xFF4527A0, 0xFF311B92, 0xFFB388FF, 0xFF7C4DFF, 0xFF651FFF, 0xFF6200EA },
    { 0xFFE8EAF6, 0xFFC5CAE9, 0xFF9FA8DA, 0xFF7986CB, 0xFF5C6BC0, 0xFF3F51B5, 0xFF3949AB, 0xFF303F9F, 0xFF283593, 0xFF1A237E, 0xFF8C9EFF, 0xFF536DFE, 0xFF3D5AFE, 0xFF304FFE },
    { 0xFFE3F2FD, 0xFFBBDEFB, 0xFF90CAF9, 0xFF64B5F6, 0xFF42A5F5, 0xFF2196F3, 0xFF1E88E5, 0xFF1976D2, 0xFF1565C0, 0xFF0D47A1, 0xFF82B1FF, 0xFF448AFF, 0xFF2979FF, 0xFF2962FF },
    { 0xFFE1F5FE, 0xFFB3E5FC, 0xFF81D4FA, 0xFF4FC3F7, 0xFF29B6F6, 0xFF03A9F4, 0xFF039BE5, 0xFF0288D1, 0xFF0277BD, 0xFF01579B, 0xFF80D8FF, 0xFF40C4FF, 0xFF00B0FF, 0xFF0091EA },
    { 0xFFE0F7FA, 0xFFB2EBF2, 0xFF80DEEA, 0xFF4DD0E1, 0xFF26C6DA, 0xFF00BCD4, 0xFF00ACC1, 0xFF0097A7, 0xFF00838F, 0xFF006064, 0xFF84FFFF, 0xFF18FFFF, 0xFF00E5FF, 0xFF00B8D4 },
    { 0xFFE0F2F1, 0xFFB2DFDB, 0xFF80CBC4, 0xFF4DB6AC, 0xFF26A69A, 0xFF009688, 0xFF00897B, 0xFF00796B, 0xFF00695C, 0xFF004D40, 0xFFA7FFEB, 0xFF64FFDA, 0xFF1DE9B6, 0xFF00BFA5 },
    { 0xFFE8F5E9, 0xFFC8E6C9, 0xFFA5D6A7, 0xFF81C784, 0xFF66BB6A, 0xFF4CAF50, 0xFF43A047, 0xFF388E3C, 0xFF2E7D32, 0xFF1B5E20, 0xFFB9F6CA, 0xFF69F0AE, 0xFF00E676, 0xFF00C853 },
    { 0xFFF1F8E9, 0xFFDCEDC8, 0xFFC5E1A5, 0xFFAED581, 0xFF9CCC65, 0xFF8BC34A, 0xFF7CB342, 0xFF689F38, 0xFF558B2F, 0xFF33691E, 0xFFCCFF90, 0xFFB2FF59, 0xFF76FF03, 0xFF64DD17 },
    { 0xFFF9FBE7, 0xFFF0F4C3, 0xFFE6EE9C, 0xFFDCE775, 0xFFD4E157, 0xFFCDDC39, 0xFFC0CA33, 0xFFAFB42B, 0xFF9E9D24, 0xFF827717, 0xFFF4FF81, 0xFFEEFF41, 0xFFC6FF00, 0xFFAEEA00 },
    { 0xFFFFFDE7, 0xFFFFF9C4, 0xFFFFF59D, 0xFFFFF176, 0xFFFFEE58, 0xFFFFEB3B, 0xFFFDD835, 0xFFFBC02D, 0xFFF9A825, 0xFFF57F17, 0xFFFFFF8D, 0xFFFFFF00, 0xFFFFEA00, 0xFFFFD600 },
    { 0xFFFFF8E1, 0xFFFFECB3, 0xFFFFE082, 0xFFFFD54F, 0xFFFFCA28, 0xFFFFC107, 0xFFFFB300, 0xFFFFA000, 0xFFFF8F00, 0xFFFF6F00, 0xFFFFE57F, 0xFFFFD740, 0xFFFFC400, 0xFFFFAB00 },
    { 0xFFFFF3E0, 0xFFFFE0B2, 0xFFFFCC80, 0xFFFFB74D, 0xFFFFA726, 0xFFFF9800, 0xFFFB8C00, 0xFFF57C00, 0xFFEF6C00, 0xFFE65100, 0xFFFFD180, 0xFFFFAB40, 0xFFFF9100, 0xFFFF6D00 },
    { 0xFFFBE9E7, 0xFFFFCCBC, 0xFFFFAB91, 0xFFFF8A65, 0xFFFF7043, 0xFFFF5722, 0xFFF4511E, 0xFFE64A19, 0xFFD84315, 0xFFBF360C, 0xFFFF9E80, 0xFFFF6E40, 0xFFFF3D00, 0xFFDD2C00 },
    { 0xFFEFEBE9, 0xFFD7CCC8, 0xFFBCAAA4, 0xFFA1887F, 0xFF8D6E63, 0xFF795548, 0xFF6D4C41, 0xFF5D4037, 0xFF4E342E, 0xFF3E2723, 0xFF000000, 0xFF000000, 0xFF000000, 0xFF000000 },
    { 0xFFFAFAFA, 0xFFF5F5F5, 0xFFEEEEEE, 0xFFE0E0E0, 0xFFBDBDBD, 0xFF9E9E9E, 0xFF757575, 0xFF616161, 0xFF424242, 0xFF212121, 0xFF000000, 0xFF000000, 0xFF000000, 0xFF000000 },
    { 0xFFECEFF1, 0xFFCFD8DC, 0xFFB0BEC5, 0xFF90A4AE, 0xFF78909C, 0xFF607D8B, 0xFF546E7A, 0xFF455A64, 0xFF37474F, 0xFF263238, 0xFF000000, 0xFF000000, 0xFF000000, 0xFF000000 },
};

// 0xAARRGGBB to DIL's packing.
Color from_argb(uint32_t argb)
{
    return Color::rgba((uint8_t)(argb >> 16), (uint8_t)(argb >> 8), (uint8_t)argb,
                       (uint8_t)(argb >> 24));
}

// The same colour with its HSL lightness moved by `amount`, clamped.
Color shift_lightness(Color c, float amount)
{
    const float r = (float)(c.v & 0xFFu) / 255.0f;
    const float g = (float)((c.v >> 8) & 0xFFu) / 255.0f;
    const float b = (float)((c.v >> 16) & 0xFFu) / 255.0f;
    const float a = (float)((c.v >> 24) & 0xFFu) / 255.0f;

    const float mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    const float mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    float       h = 0.0f, s = 0.0f;
    float       l = (mx + mn) * 0.5f;
    const float d = mx - mn;
    if (d > 0.0f)
    {
        s = l > 0.5f ? d / (2.0f - mx - mn) : d / (mx + mn);
        if (mx == r)      h = (g - b) / d + (g < b ? 6.0f : 0.0f);
        else if (mx == g) h = (b - r) / d + 2.0f;
        else              h = (r - g) / d + 4.0f;
        h /= 6.0f;
    }
    l += amount;
    l = l < 0.0f ? 0.0f : (l > 1.0f ? 1.0f : l);
    return hsla(h, s, l, a);
}

} // namespace

Color material_color(int colour, int shade)
{
    if (colour < 0 || colour >= 19 || shade < 0 || shade >= 14)
        return Color();
    return from_argb(kPalette[colour][shade]);
}

// A shade of any colour, taken as the theme's own shade (500 light, 200 dark).
// Shades are 0 = 50 ... 9 = 900, 10 = A100 ... 13 = A700. Each moves the HSL
// lightness by as much as that shade typically differs from 500 across the
// published palette.
Color material_shade(Color c, int shade, bool dark)
{
    static const float kFrom500[14] = { 0.439f, 0.349f, 0.251f, 0.151f, 0.075f, 0.000f, -0.031f,
                                        -0.078f, -0.118f, -0.180f, 0.235f, 0.112f, -0.022f, -0.049f };
    if (shade < 0 || shade >= 14)
        return c;
    return shift_lightness(c, kFrom500[shade] - kFrom500[dark ? 2 : 5]);
}

namespace {

struct ShadowRow { signed char offset, blur, spread; };

// Umbra, penumbra and ambient box shadow of a surface raised 0 to 24 dp.
const ShadowRow kShadows[25][3] = {
    { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } },   // 0 dp
    { { 2, 1, -1 }, { 1, 1, 0 }, { 1, 3, 0 } },   // 1 dp
    { { 3, 1, -2 }, { 2, 2, 0 }, { 1, 5, 0 } },   // 2 dp
    { { 3, 3, -2 }, { 3, 4, 0 }, { 1, 8, 0 } },   // 3 dp
    { { 2, 4, -1 }, { 4, 5, 0 }, { 1, 10, 0 } },   // 4 dp
    { { 3, 5, -1 }, { 5, 8, 0 }, { 1, 14, 0 } },   // 5 dp
    { { 3, 5, -1 }, { 6, 10, 0 }, { 1, 18, 0 } },   // 6 dp
    { { 4, 5, -2 }, { 7, 10, 1 }, { 2, 16, 1 } },   // 7 dp
    { { 5, 5, -3 }, { 8, 10, 1 }, { 3, 14, 2 } },   // 8 dp
    { { 5, 6, -3 }, { 9, 12, 1 }, { 3, 16, 2 } },   // 9 dp
    { { 6, 6, -3 }, { 10, 14, 1 }, { 4, 18, 3 } },   // 10 dp
    { { 6, 7, -4 }, { 11, 15, 1 }, { 4, 20, 3 } },   // 11 dp
    { { 7, 8, -4 }, { 12, 17, 2 }, { 5, 22, 4 } },   // 12 dp
    { { 7, 8, -4 }, { 13, 19, 2 }, { 5, 24, 4 } },   // 13 dp
    { { 7, 9, -4 }, { 14, 21, 2 }, { 5, 26, 4 } },   // 14 dp
    { { 8, 9, -5 }, { 15, 22, 2 }, { 6, 28, 5 } },   // 15 dp
    { { 8, 10, -5 }, { 16, 24, 2 }, { 6, 30, 5 } },   // 16 dp
    { { 8, 11, -5 }, { 17, 26, 2 }, { 6, 32, 5 } },   // 17 dp
    { { 9, 11, -5 }, { 18, 28, 2 }, { 7, 34, 6 } },   // 18 dp
    { { 9, 12, -6 }, { 19, 29, 2 }, { 7, 36, 6 } },   // 19 dp
    { { 10, 13, -6 }, { 20, 31, 3 }, { 8, 38, 7 } },   // 20 dp
    { { 10, 13, -6 }, { 21, 33, 3 }, { 8, 40, 7 } },   // 21 dp
    { { 10, 14, -6 }, { 22, 35, 3 }, { 8, 42, 7 } },   // 22 dp
    { { 11, 14, -7 }, { 23, 36, 3 }, { 9, 44, 8 } },   // 23 dp
    { { 11, 15, -7 }, { 24, 38, 3 }, { 9, 46, 8 } },   // 24 dp
};

} // namespace

// One number of a surface's elevation shadow (Material 2), in dp: `what` is 0
// the y offset, 1 the blur and 2 the spread; `layer` is 0 the umbra, 1 the
// penumbra and 2 the ambient shadow.
float material_shadow(int what, int elevation, int layer)
{
    if (layer < 0 || layer > 2)
        return 0.0f;
    const int       dp = elevation < 0 ? 0 : (elevation > 24 ? 24 : elevation);
    const ShadowRow r  = kShadows[dp][layer];
    return (float)(what == 0 ? r.offset : what == 1 ? r.blur : r.spread);
}

} // namespace dil
