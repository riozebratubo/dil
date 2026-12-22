# v11 stages 4 and 5: the toolkit DIL grew out of leaves the repository, and
# with it every mention of it in code, build files and the READMEs. What it
# taught DIL is still described -- the anti-aliasing technique, the font
# metrics, the vendored stb patches -- without naming where it came from, which
# is what the user asked for. Its MIT notice is kept in dil/third_party/NOTICE,
# where a copyright notice belongs.
#
# The plan and roadmap documents are the record of the decision to leave it, so
# they still name it; so do the one-off patch scripts under tools/, which are
# kept as they were written.

def patch(path, pairs):
    s = open(path, encoding='utf-8').read()
    for a, b in pairs:
        assert s.count(a) >= 1, (path, a[:70])
        s = s.replace(a, b)
    open(path, 'w', encoding='utf-8').write(s)

patch('dil/render/dil_draw.h', [
    ("// Written for DIL's primitives rather than ported from anywhere, but the\n"
     "// anti-aliasing is Dear ImGui's technique: a shape is drawn half a pixel inside\n"
     "// its outline, with a ring of triangles fading to transparent half a pixel\n"
     "// outside it. That is what makes DIL's edges look like ImGui's did.\n",
     "// Written for DIL's primitives rather than ported from anywhere. The\n"
     "// anti-aliasing is the technique immediate-mode toolkits use: a shape is\n"
     "// drawn half a pixel inside its outline, with a ring of triangles fading to\n"
     "// transparent half a pixel outside it.\n"),
    ("// the runtime names an ImGui type. `point`, the DIL value type, is Point, and\n",
     "// the runtime names a type from anywhere else. `point`, the DIL value type,\n"
     "// is Point, and\n"),
    ("    // How much error a tessellated circle may have, in pixels. ImGui's default,\n"
     "    // so circles keep the segment counts DIL's screens were measured with.\n",
     "    // How much error a tessellated circle may have, in pixels. The value DIL's\n"
     "    // screens were measured with, so circles keep their segment counts.\n"),
])

patch('dil/render/dil_draw.cpp', [
    ("// The anti-aliasing is Dear ImGui's technique rather than its code: a filled\n",
     "// The anti-aliasing is the usual immediate-mode technique, written here: a filled\n"),
    ("// length, which is what ImGui's IM_FIXNORMAL2F does.\n",
     "// length, which is what keeps a sharp corner from spiking.\n"),
    ("    int n = ((raw + 1) / 2) * 2;      // even, as ImGui's segment count is\n",
     "    int n = ((raw + 1) / 2) * 2;      // even, so opposite sides line up\n"),
])

patch('dil/render/dil_font.h', [
    ("// rather than a baked size scaled -- but they are the same numbers ImGui gave,\n",
     "// rather than a baked size scaled -- but they are the numbers DIL's screens\n"
     "// were measured against,\n"),
])

patch('dil/render/dil_font.cpp', [
    ("// The numbers here are deliberately the ones Dear ImGui produced: the ascent is\n",
     "// The numbers here are deliberately the ones DIL's screens were measured\n"
     "// against: the ascent is\n"),
    ("// What is not ImGui's: a size is rasterised at the size it is drawn at, rather\n",
     "// What is new here: a size is rasterised at the size it is drawn at, rather\n"),
    ("// replacement character, which is what ImGui's decoder does too.\n",
     "// replacement character, as every forgiving UTF-8 decoder does.\n"),
    ("        // ImGui's fallback order, so a missing glyph is as wide as it was.\n",
     "        // The fallback order DIL's screens were measured with, so a missing\n"
     "        // glyph is as wide as it was.\n"),
    ("    // frame gives; ImGui rounds the ascent before using it the same way.\n",
     "    // frame gives; the ascent is rounded before it is used, for the same reason.\n"),
    ("    // ImGui starts a run on whole pixels, which keeps a glyph's oversampled\n",
     "    // A run starts on whole pixels, which keeps a glyph's oversampled\n"),
])

patch('dil/render/dil_gpu.h', [
    ("// GL state it touches: until v11 removes ImGui, ImGui draws either side of this\n"
     "// in the same frame and has to find the context as it left it.\n",
     "// GL state it touches, so anything else drawing into the same context in the\n"
     "// same frame finds it as it left it.\n"),
])

patch('dil/render/dil_gl.cpp', [
    ("// Until v11 removes ImGui, ImGui renders either side of this in the same frame,\n",
     "// Anything else may render either side of this in the same frame,\n"),
    ("    //-- what ImGui will expect to find again --------------------------------\n",
     "    //-- what whoever drew before will expect to find again -------------------\n"),
])

patch('dil/runtime/dil_input.h', [
    ("// Nothing here reads Dear ImGui's IO; see \"Leaving Dear ImGui\" in the plan.\n",
     "// DIL reads the platform's input itself; nothing here goes through another\n"
     "// toolkit. See the plan for how it got here.\n"),
])

patch('dil/compiler/dil_sema.h', [
    ("// Accepts #rgb, #rgba, #rrggbb and #rrggbbaa, producing ImGui's 0xAABBGGRR.\n",
     "// Accepts #rgb, #rgba, #rrggbb and #rrggbbaa, producing 0xAABBGGRR -- the\n"
     "// order a vertex colour wants.\n"),
])

patch('dil/preview/dil_preview.cpp', [
    ("    // ImGui's own win32 backend is gone, and which of the panel's or the\n",
     "    // The window's messages are read here, and which of the panel's or the\n"),
    ("    // down (not a repeat), the way ImGui::IsKeyPressed(k, false) read them.\n",
     "    // down (not a repeat), which is what a shortcut wants.\n"),
    ("// v11 stage 5: DIL's own clock, in place of ImGui's -- seconds since the\n",
     "// v11 stage 5: DIL's own clock -- seconds since the\n"),
])

patch('dil/preview/panel.dil', [
    ("// Known gaps against the ImGui panel it replaces (v3-v10 built these; this\n",
     "// Known gaps against the panel it replaces (v3-v10 built these; this\n"),
])

patch('dil/preview/CMakeLists.txt', [
    ("# v11 stage 5: no ImGui anywhere in here (third_party/imgui is still in the\n",
     "# v11 stage 5: the preview is DIL all the way down (the toolkit it grew out of\n"
     "# left the repository in stage 4; see\n"),
])

patch('dil/CMakeLists.txt', [
    ("    # render/ is DIL's own renderer, which v7.1 took out of Dear ImGui: the draw\n",
     "    # render/ is DIL's own renderer, written in v7.1: the draw\n"),
    ("    # This is not tidiness, it is correctness. imgui.h changes the *layout* of\n"
     "    # ImGuiIO under IMGUI_DISABLE_OBSOLETE_KEYIO, so a dil_support compiled\n"
     "    # without the app's definitions would read ImGui's members at different\n"
     "    # offsets than imgui.cpp wrote them -- a silent, very confusing failure.\n"
     "    # The flags matter too: a library built with default visibility, without\n",
     "    # This is not tidiness, it is correctness: a definition that changes what a\n"
     "    # shared header declares, set for the app but not for dil_support, is a\n"
     "    # silent and very confusing failure. The flags matter too: a library built\n"
     "    # with default visibility, without\n"),
    ("# copy of ImGui and a DLL nobody ships, and an Android build should not pay for\n",
     "# toolchain and a DLL nobody ships, and an Android build should not pay for\n"),
])

patch('ui/controls_gallery.dil', [
    ("// The DIL controls gallery: v10's counterpart of the app's ImGui gallery.\n",
     "// The DIL controls gallery: every control v10 built, on one page.\n"),
])
print('ok')
