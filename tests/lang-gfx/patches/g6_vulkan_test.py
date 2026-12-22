"""The Vulkan-vs-GL test's colour scenes draw through the
ColorMatrix variant (the three old shaders are gone), and it links
dil_layer_fx.cpp to register it. New scenes: a wide blur (the pyramid), an
opacity mask and an inner shadow, each the draw-list calls dil_effects.cpp
makes."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/test/vulkan/CMakeLists.txt', [
("""    "${REPO}/dil/render/dil_path_split.cpp"
    "${REPO}/dil/render/dil_gl.cpp\"""",
 """    "${REPO}/dil/render/dil_path_split.cpp"
    "${REPO}/dil/render/dil_layer_fx.cpp"
    "${REPO}/dil/render/dil_gl.cpp\""""),
])

patch('dil/render/test/vulkan/vulkan_test.cpp', [
("""void layer_with(dil::DrawList& dl, const dil::EffectParams& fx, float spread)
{
    const float x = 100, y = 70;
    const int pass = dl.begin_layer(dil::ClipRect{ x - spread, y - spread, x + 100 + spread, y + 80 + spread });
    subject(dl, x, y);
    dl.end_layer(pass, fx, 1.0f);
}""",
 """void layer_with(dil::DrawList& dl, const dil::EffectParams& fx, float spread, const dil::LayerBack* back = nullptr)
{
    const float x = 100, y = 70;
    const int pass = dl.begin_layer(dil::ClipRect{ x - spread, y - spread, x + 100 + spread, y + 80 + spread });
    subject(dl, x, y);
    dl.end_layer(pass, fx, 1.0f, nullptr, back);
}

// A layer drawn back through the colour matrix, as
// dil_effects.cpp draws Layer.Colorize and the rest.
bool colour_scene(dil::DrawList& dl, const dil::ColorMatrix& m)
{
    dil::use_color_matrix();
    dl.add_rect_filled(dil::Vec2(0, 0), dil::Vec2((float)kW, (float)kH), 0xFFF4F0E8u, 0.0f);
    dil::LayerBack back;
    back.variant = dil::Variant::ColorMatrix;
    back.vp      = m.params();
    layer_with(dl, dil::EffectParams{}, 0.0f, &back);
    return true;
}"""),
("""    else if (scene == "colorize")   { fx.kind = dil::EffectKind::Colorize; fx.color = 0xFF00A0FFu; fx.amount = 0.8f; }
    else if (scene == "brightness") { fx.kind = dil::EffectKind::Brightness; fx.amount = 0.4f; }
    else if (scene == "darken")     { fx.kind = dil::EffectKind::Brightness; fx.amount = -0.35f; }
    else if (scene == "contrast")   { fx.kind = dil::EffectKind::Contrast; fx.amount = 0.5f; }""",
 """    else if (scene == "blur_wide")  { fx.kind = dil::EffectKind::Blur; fx.radius = 90.0f; spread = 90; }
    else if (scene == "colorize")   return colour_scene(dl, dil::color_matrix::colorize(0xFF00A0FFu, 0.8f));
    else if (scene == "brightness") return colour_scene(dl, dil::color_matrix::brightness(0.4f));
    else if (scene == "darken")     return colour_scene(dl, dil::color_matrix::brightness(-0.35f));
    else if (scene == "contrast")   return colour_scene(dl, dil::color_matrix::contrast(0.5f));
    else if (scene == "saturation") return colour_scene(dl, dil::color_matrix::saturation(-0.8f));
    else if (scene == "mask")
    {
        // A circle drawn into a detached layer, tagged; the subject drawn back
        // through its alpha.
        dil::use_opacity_mask();
        static const int kMaskKey = 0;
        dl.add_rect_filled(Vec2(0, 0), Vec2((float)kW, (float)kH), 0xFFF4F0E8u, 0.0f);
        const int m = dl.begin_layer(dil::ClipRect{ 100, 70, 200, 150 }, 0, 0, false, true);
        dl.add_circle_filled(Vec2(150, 110), 40.0f, 0xFFFFFFFFu);
        dl.tag_pass(&kMaskKey, m);
        dil::LayerBack hide;
        hide.hide = true;
        dl.end_layer(m, dil::EffectParams{}, 1.0f, nullptr, &hide);
        dil::LayerBack back;
        back.variant   = dil::Variant::OpacityMask;
        back.vp.p[5]   = 1.0f;
        back.tex1      = &kMaskKey;
        back.map_frame = true;
        back.clip      = dil::ClipRect{ 100, 70, 200, 150 };
        layer_with(dl, dil::EffectParams{}, 0.0f, &back);
        return true;
    }
    else if (scene == "inner_shadow")
    {
        // The subject in a tagged layer, inside one that blurs it and is drawn
        // back as the shadow over the first.
        dil::use_inner_shadow();
        static const int kInnerKey = 0;
        dl.add_rect_filled(Vec2(0, 0), Vec2((float)kW, (float)kH), 0xFFF4F0E8u, 0.0f);
        const dil::ClipRect box{ 88, 58, 212, 162 };
        const int outer = dl.begin_layer(box);
        const int inner = dl.begin_layer(box);
        subject(dl, 100, 70);
        dl.tag_pass(&kInnerKey, inner);
        dl.end_layer(inner, dil::EffectParams{}, 1.0f);
        dil::EffectParams b;
        b.kind   = dil::EffectKind::Blur;
        b.radius = 6.0f;
        dil::LayerBack back;
        back.variant   = dil::Variant::InnerShadow;
        back.vp.p[3]   = 0.6f;   // black, 60%
        back.vp.p[4]   = 4.0f;
        back.vp.p[5]   = 4.0f;
        back.tex1      = &kInnerKey;
        back.uv_offset = true;
        dl.end_layer(outer, b, 1.0f, nullptr, &back);
        return true;
    }"""),
("""const char* const kScenes[] = { "shapes", "text", "image", "layer_opacity", "blur_small", "blur_large", "shadow",
                                "colorize", "brightness", "darken", "contrast", "custom", "nested" };""",
 """const char* const kScenes[] = { "shapes", "text", "image", "layer_opacity", "blur_small", "blur_large", "blur_wide",
                                "shadow", "colorize", "brightness", "darken", "contrast", "saturation", "mask",
                                "inner_shadow", "custom", "nested" };"""),
])
print('ok')
