// The Vulkan backend against the GL one: the same draw lists rendered by both through
// render_to_rgba(), and compared with the Windows tolerance -- every channel within 2 over at least 99.9 % of the
// pixels, and the rest (anti-aliased edges) within 8.
//
// GL runs on EGL's surfaceless platform, Vulkan headless; each in a child process of its own (the font atlas and
// every texture belong to one backend), writing what it drew to a scratch directory the cases then read.
//
//   DIL_VULKAN_DEVICE=llvmpipe   Vulkan on lavapipe instead of the GPU
//   LIBGL_ALWAYS_SOFTWARE=1      GL on llvmpipe
//   DIL_VK_TEST_KEEP=<dir>       keep the pictures there (PNG pairs are not written; raw RGBA)

#include "dil/test/dil_test.h"

#include "dil/compiler/dil_spirv.h"
#include "dil/render/dil_color_matrix.h"
#include "dil/render/dil_draw.h"
#include "dil/render/dil_font.h"
#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil.h"
#include "dil/support/linux/dil_egl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <map>
#include <string>
#include <vector>

// dil_gpu.cpp calls this before each frame; dil.cpp (not linked here) defines it.
namespace dil { void run_gpu_frame_begin_hook() {} }

namespace {

constexpr int kW = 320, kH = 240;

const char* const kCustomShader =
    "void main() { lowp vec4 t = texture(source, dil_TexCoord0); fColor = vec4(mix(t.rgb, vec3(u0, u1, 0.2), 0.5) * t.a, t.a); }";

std::string font_path()
{
    const char* root = getenv("DIL_REPO");
    std::string r = root ? root : DIL_REPO_DEFAULT;
    return r + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf";
}

struct Ctx
{
    dil::font::Face* face    = nullptr;
    dil::TextureId   checker = 0;
};

// Something to blur: a few shapes with colour, alpha and hard edges.
void subject(dil::DrawList& dl, float x, float y)
{
    using dil::Vec2;
    dl.add_rect_filled(Vec2(x + 10, y + 10), Vec2(x + 90, y + 70), 0xFF3050E0u, 12.0f);
    dl.add_circle_filled(Vec2(x + 70, y + 60), 26.0f, 0xC020C080u);
    dl.add_rect(Vec2(x + 20, y + 20), Vec2(x + 60, y + 50), 0xFFFFFFFFu, 4.0f, 3.0f);
}

void layer_with(dil::DrawList& dl, const dil::EffectParams& fx, float spread, const dil::LayerBack* back = nullptr)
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
}

bool build(const std::string& scene, dil::DrawList& dl, const Ctx& c)
{
    using dil::Vec2;
    dl.begin(dil::ClipRect{ 0, 0, (float)kW, (float)kH });
    if (scene == "shapes")
    {
        dl.add_rect_filled(Vec2(10, 10), Vec2(150, 90), 0xFF2040C0u, 0.0f);
        dl.add_rect_filled(Vec2(170, 10), Vec2(310, 90), 0x80C04020u, dil::Corners(4, 16, 30, 0));
        dl.add_rect(Vec2(20, 110), Vec2(140, 220), 0xFF000000u, 10.0f, 2.5f);
        dl.add_circle_filled(Vec2(230, 165), 55.0f, 0xFF10A060u);
        dl.add_line(Vec2(10, 230), Vec2(310, 100), 0xFF8000F0u, 3.0f);
        dil::GradientStop st[3] = { { 0.0f, 0xFFFF0000u }, { 0.5f, 0x8000FF00u }, { 1.0f, 0xFF0000FFu } };
        dil::Gradient g;
        g.stops = st;
        g.count = 3;
        g.angle = 30.0f;
        dl.add_rect_gradient(Vec2(40, 130), Vec2(130, 200), g, dil::Corners(8.0f));
        dl.add_triangle_filled(Vec2(160, 200), Vec2(200, 120), Vec2(240, 230), 0xA0F0A000u);
        return true;
    }
    if (scene == "text")
    {
        if (!c.face)
            return false;
        const char* a = "Declarative Interface Library";
        const char* b = "The quick brown fox 0123456789 \xc3\xa9\xc3\xa7";
        dil::font::draw(&dl, c.face, 26.0f, Vec2(10, 20), 0xFF202020u, a, a + strlen(a));
        dil::font::draw(&dl, c.face, 14.0f, Vec2(10, 70), 0xFFC03020u, b, b + strlen(b));
        const char* g = "Ag";
        dil::font::draw(&dl, c.face, 40.0f, Vec2(10, 120), 0x9020A0F0u, g, g + 2);
        return true;
    }
    if (scene == "image")
    {
        dl.add_image(c.checker, Vec2(10, 10), Vec2(138, 138));
        const Vec2 p[4] = { Vec2(180, 20), Vec2(300, 60), Vec2(260, 200), Vec2(150, 160) };
        const Vec2 uv[4] = { Vec2(0, 0), Vec2(1, 0), Vec2(1, 1), Vec2(0, 1) };
        dl.add_image_quad(c.checker, p, uv, 0xC0FFFFFFu);
        return true;
    }
    if (scene == "layer_opacity")
    {
        const int pass = dl.begin_layer(dil::ClipRect{ 40, 30, 280, 210 });
        dl.add_rect_filled(Vec2(50, 40), Vec2(200, 160), 0xFF0060FFu, 10.0f);
        dl.add_rect_filled(Vec2(120, 90), Vec2(270, 200), 0xFFFF6000u, 10.0f);
        dil::EffectParams none;
        dl.end_layer(pass, none, 0.5f);
        return true;
    }
    dil::EffectParams fx;
    float spread = 0.0f;
    if (scene == "blur_small")      { fx.kind = dil::EffectKind::Blur; fx.radius = 2.5f; spread = 6; }
    else if (scene == "blur_large") { fx.kind = dil::EffectKind::Blur; fx.radius = 12.0f; spread = 24; }
    else if (scene == "shadow")
    {
        fx.kind = dil::EffectKind::Shadow; fx.radius = 8.0f; fx.offset_x = 6; fx.offset_y = 8; fx.color = 0xA0000000u; spread = 20;
    }
    else if (scene == "blur_wide")  { fx.kind = dil::EffectKind::Blur; fx.radius = 90.0f; spread = 90; }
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
    }
    else if (scene == "custom")
    {
        fx.kind          = dil::EffectKind::Custom;
        fx.program       = dl.add_shader(kCustomShader);
        dil::CustomEffect ce;   // the graphics work: the numbers moved to a side table
        ce.u[0]          = 0.9f;
        ce.u[1]          = 0.3f;
        fx.custom        = (int16_t)dl.add_custom(ce);
    }
    else if (scene == "nested")
    {
        // A blurred layer inside a half-transparent one.
        const int outer = dl.begin_layer(dil::ClipRect{ 20, 20, 300, 220 });
        dl.add_rect_filled(Vec2(30, 30), Vec2(290, 210), 0xFFE0E0E0u, 16.0f);
        dil::EffectParams b;
        b.kind   = dil::EffectKind::Blur;
        b.radius = 5.0f;
        layer_with(dl, b, 12);
        dil::EffectParams none;
        dl.end_layer(outer, none, 0.7f);
        return true;
    }
    else
        return false;
    // A background under the layer, so the composite is checked too.
    dl.add_rect_filled(Vec2(0, 0), Vec2((float)kW, (float)kH), 0xFFF4F0E8u, 0.0f);
    layer_with(dl, fx, spread);
    return true;
}

const char* const kScenes[] = { "shapes", "text", "image", "layer_opacity", "blur_small", "blur_large", "blur_wide",
                                "shadow", "colorize", "brightness", "darken", "contrast", "saturation", "mask",
                                "inner_shadow", "custom", "nested" };

// In a child: one backend, every scene, each written to <dir>/<scene>.<tag>. Exit status 0 when all were drawn.
int render_all(bool vulkan, const std::string& dir)
{
    // Software GL (tests/dil-test.sh sets it) is compared with software Vulkan: a GPU's pixels against a
    // software rasteriser's differ by more than two backends on the same kind of device do.
    const char* sw = getenv("LIBGL_ALWAYS_SOFTWARE");
    if (vulkan && sw && *sw && strcmp(sw, "0") != 0)
        setenv("DIL_VULKAN_DEVICE", "llvmpipe", 0);   // 0: what the caller named stays
    dil::desktop::lx::egl::Context egl;
    if (vulkan)
    {
        dil::gpu::select(dil::gpu::Api::Vulkan);
        if (!dil::gpu::init())
            return 3;
        // A ShaderEffect's SPIR-V, made by dilc's own emitter from the same text GL compiles.
        const dilc::SpirvResult r = dilc::glsl_to_spirv(kCustomShader);
        if (!r.ok)
        {
            fprintf(stderr, "spirv: %s\n", r.error.c_str());
            return 4;
        }
        dil::register_effect_spirv(kCustomShader, r.words.data(), (unsigned)(r.words.size() * 4));
    }
    else
    {
        if (!egl.create(dil::desktop::lx::egl::Platform::Surfaceless, nullptr) || !egl.make_current(nullptr))
            return 3;
        dil::gpu::set_gl_loader(&dil::desktop::lx::egl::get_proc);
        dil::gpu::select(dil::gpu::Api::OpenGL);
        if (!dil::gpu::init())
            return 3;
    }
    Ctx c;
    c.face = dil::font::load_file(font_path().c_str());
    if (c.face)
        dil::font::set_default(c.face, 16.0f);
    std::vector<uint8_t> chk(64 * 64 * 4);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x)
        {
            uint8_t* p = &chk[(size_t)(y * 64 + x) * 4];
            const bool on = ((x / 8) + (y / 8)) & 1;
            p[0] = on ? 230 : 30; p[1] = (uint8_t)(x * 4); p[2] = (uint8_t)(y * 4); p[3] = on ? 255 : 128;
            // premultiplied? DIL's pictures are straight; the shader multiplies by alpha.
        }
    c.checker = dil::gpu::create_texture(64, 64, dil::gpu::Format::RGBA8, chk.data());
    int failed = 0;
    for (const char* s : kScenes)
    {
        dil::DrawList dl;
        if (!build(s, dl, c))
        {
            ++failed;
            continue;
        }
        dil::font::flush_uploads();   // the glyphs build() rasterised: a frame does this itself
        std::vector<uint8_t> px;
        // Twice: the second frame goes through the layer cache, which must give the same picture.
        bool ok = dil::gpu::render_to_rgba(dl, kW, kH, px);
        std::vector<uint8_t> again;
        ok = ok && dil::gpu::render_to_rgba(dl, kW, kH, again) && again == px;
        if (!ok)
        {
            fprintf(stderr, "%s: %s did not render (or the cached frame differed)\n", vulkan ? "vulkan" : "gl", s);
            ++failed;
            continue;
        }
        const std::string path = dir + "/" + s + (vulkan ? ".vk" : ".gl");
        if (FILE* f = fopen(path.c_str(), "wb"))
        {
            fwrite(px.data(), 1, px.size(), f);
            fclose(f);
        }
    }
    dil::gpu::shutdown();
    return failed ? 5 : 0;
}

struct Run
{
    std::string dir;
    int         gl_status = -1, vk_status = -1;
};

int child(bool vulkan, const std::string& dir)
{
    const pid_t pid = fork();
    if (pid == 0)
        _exit(render_all(vulkan, dir));
    int st = 0;
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 100 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
}

const Run& run()
{
    static Run r;
    static bool done = false;
    if (done)
        return r;
    done = true;
    const char* keep = getenv("DIL_VK_TEST_KEEP");
    if (keep && *keep)
    {
        r.dir = keep;
        mkdir(keep, 0755);
    }
    else
    {
        char tmpl[] = "/tmp/dil-vk-test-XXXXXX";
        r.dir = mkdtemp(tmpl) ? tmpl : "/tmp";
    }
    r.gl_status = child(false, r.dir);
    r.vk_status = child(true, r.dir);
    printf("vulkan_test: pictures in %s (gl %d, vulkan %d)\n", r.dir.c_str(), r.gl_status, r.vk_status);
    return r;
}

bool read_file(const std::string& p, std::vector<uint8_t>& out)
{
    FILE* f = fopen(p.c_str(), "rb");
    if (!f)
        return false;
    out.assign((size_t)kW * kH * 4, 0);
    const size_t n = fread(out.data(), 1, out.size(), f);
    fclose(f);
    return n == out.size();
}

void compare(const char* scene)
{
    const Run& r = run();
    if (r.vk_status == 3)
        DIL_SKIP("no Vulkan device (DIL_VULKAN_DEVICE=llvmpipe for lavapipe)");
    if (r.gl_status == 3)
        DIL_SKIP("no EGL surfaceless context for the GL reference");
    std::vector<uint8_t> gl, vk;
    DIL_VERIFY2(read_file(r.dir + "/" + scene + ".gl", gl), "the GL picture is missing");
    DIL_VERIFY2(read_file(r.dir + "/" + scene + ".vk", vk), "the Vulkan picture is missing");
    int    worst = 0;
    size_t within2 = 0, total = (size_t)kW * kH, covered = 0;
    for (size_t i = 0; i < total; ++i)
    {
        int d = 0;
        for (int k = 0; k < 4; ++k)
        {
            // A transparent pixel's colour is not a colour: compare alpha only there.
            if (k < 3 && gl[i * 4 + 3] == 0 && vk[i * 4 + 3] == 0)
                continue;
            const int e = abs((int)gl[i * 4 + k] - (int)vk[i * 4 + k]);
            d = e > d ? e : d;
        }
        if (gl[i * 4 + 3] || vk[i * 4 + 3])
            ++covered;
        if (d <= 2)
            ++within2;
        worst = d > worst ? d : worst;
    }
    const double pct = 100.0 * (double)within2 / (double)total;
    printf("  %-14s within 2: %8.4f %%   worst %3d   (%zu px drawn)\n", scene, pct, worst, covered);
    DIL_VERIFY2(covered > 0, "nothing was drawn");
    // The gradient in "shapes" is cut into bands; GL draws the read-back target bottom-up, so the fill rule breaks
    // ties on the bands' shared edges the other way, and those seam pixels take the neighbouring band's
    // interpolation (within 4, measured on llvmpipe vs lavapipe: 0.13 % of the picture). They are edges in all
    // but name; the bound below them stays the Windows one.
    const double need = strcmp(scene, "shapes") == 0 ? 99.8 : 99.9;
    DIL_VERIFY2(pct >= need, "too few pixels within 2 of GL");
    DIL_VERIFY2(worst <= 8, "a pixel more than 8 from GL");
}

} // namespace

DIL_TEST(VulkanVsGl, shapes) { compare("shapes"); }
DIL_TEST(VulkanVsGl, text) { compare("text"); }
DIL_TEST(VulkanVsGl, image) { compare("image"); }
DIL_TEST(VulkanVsGl, layer_opacity) { compare("layer_opacity"); }
DIL_TEST(VulkanVsGl, blur_small) { compare("blur_small"); }
DIL_TEST(VulkanVsGl, blur_large) { compare("blur_large"); }
DIL_TEST(VulkanVsGl, shadow) { compare("shadow"); }
DIL_TEST(VulkanVsGl, colorize) { compare("colorize"); }
DIL_TEST(VulkanVsGl, brightness) { compare("brightness"); }
DIL_TEST(VulkanVsGl, darken) { compare("darken"); }
DIL_TEST(VulkanVsGl, contrast) { compare("contrast"); }
DIL_TEST(VulkanVsGl, custom_shader) { compare("custom"); }
DIL_TEST(VulkanVsGl, nested_layers) { compare("nested"); }

// Losing the device and coming back: the generation moves, and a frame drawn after the rebuild is the frame drawn
// before it.
DIL_TEST(Vulkan, device_loss_recovers)
{
    const pid_t pid = fork();
    if (pid == 0)
    {
        dil::gpu::select(dil::gpu::Api::Vulkan);
        if (!dil::gpu::init())
            _exit(3);
        dil::DrawList dl;
        Ctx c;
        build("shapes", dl, c);
        std::vector<uint8_t> a, b;
        if (!dil::gpu::render_to_rgba(dl, kW, kH, a))
            _exit(4);
        const int gen = dil::gpu::generation();
        dil::gpu::lost();
        if (dil::gpu::ready() || dil::gpu::generation() != gen + 1)
            _exit(5);
        if (!dil::gpu::init() || !dil::gpu::render_to_rgba(dl, kW, kH, b))
            _exit(6);
        _exit(a == b ? 0 : 7);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    const int code = WIFEXITED(st) ? WEXITSTATUS(st) : 100;
    if (code == 3)
        DIL_SKIP("no Vulkan device");
    DIL_COMPARE(code, 0);
}
