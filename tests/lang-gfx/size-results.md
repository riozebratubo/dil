# The graphics work sizes, 2026-10-14

HEAD 3377203 (before any graphics stage, built in a temporary worktree) against the
working tree after G1-G9, arm64-v8a, `build.ps1 samples\<name>`, Release.

| sample | stripped libmain.so before | after | change | APK before | after | change |
|---|---|---|---|---|---|---|
| blank   |   571,096 |   580,424 |  +9,328 | 286,937 | 291,033 |  +4,096 |
| effects |   457,656 |   471,896 | +14,240 | 217,305 | 225,497 |  +8,192 |
| demo    | 1,479,184 | 1,506,816 | +27,632 | 873,219 | 889,603 | +16,384 |

Where it went (symbol lists beside this file: `*-base-syms.txt`, `*-now-syms.txt`):

- every app: the backends' new paths (variants and their second texture, samplers and
  mipmaps, the backdrop copy, the vertex mesh, the blur pyramid, the Porter-Duff blend
  states) inside `gpu::render`, and `begin_layer`/`end_layer`/`Item::render` -- about 4 KB
  of APK on Android. LTO moves `gpu::render` in and out of `AppLoop::draw_frame` and
  `Application::run_`, so compare totals, not those three symbols.
- effects: the nested-layer effects (`dil_effects.cpp`, 2.6 KB) its Layer.Colorize,
  Brightness and Contrast now use, the colour-matrix shader text.
- demo: the self-crossing splitter every filled ShapePath links (about 8 KB with its
  sorts), the effects, `shader_effect_apply`.

Two leaks found and fixed on the way: G5's ShaderEffect setup in `Item::render` named
`Image::ready_texture`, linking all picture loading into every app (+40 KB on `effects`);
and G8's perspective maths sat in `Item::render`. Both now behind pointers dilc sets
(`ShaderEffectDef::apply` / `image_texture`, `use_perspective()`).

`llvm-nm` on blank finds none of: dash_path, split_crossings, path_fill_contains,
add_text_outline, begin_gradient, use_round_clip, use_blend_shader, use_color_matrix,
use_opacity_mask, use_inner_shadow, use_pattern, layer_fx_ops, MultiEffect,
CanvasContext, Canvas::, shape_fill_contains, image_mipmap, make_mipmapped, Mat3,
local_projective, render_to_rgba.
