#!/usr/bin/env bash
# Hand-written port of tests/runtime-platform/rooted-build-dtest.ps1 (tools/linux/ps1sh.py cannot follow its copies and
# its expected dilc failure and exits 2, so regen-dtest-ports.sh leaves this file alone).
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/../../tools/linux/dtest-lib.sh"
dtest_begin rooted-build-dtest rooted-build-dtest material
dtest_dilc @here/rooted-build-test.dil -o @gen
dtest_dilc --registry @gen/rooted-registry.cpp @here/rooted-build-test.dil --namespace ui
# A UI of globals alone: its registry has no component, and still compiles.
dtest_dilc @here/rooted-registry-globals.dil -o @gen --namespace uiglob
dtest_dilc --registry @gen/rooted-registry-globals.cpp @here/rooted-registry-globals.dil --namespace uiglob
# Two files of one name in different folders: both would be <stem>.dil.h and dil_globals_<stem> to the registry,
# which says so (review 2026-11-08).
for d in twin-a twin-b; do dtest_cp @here/rooted-registry-globals.dil "@work/$d/rooted-registry-globals.dil"; done
twin_log="$("$DILC" --registry "$DTEST_GEN/twin-registry.cpp" "$DTEST_WORK"/twin-{a,b}/rooted-registry-globals.dil 2>&1)"
twin_code=$?
[ $twin_code = 1 ] && [[ "$twin_log" == *"has the same name, rooted-registry-globals.dil"* ]] ||
    dtest_die "dilc --registry took two rooted-registry-globals.dil (exit $twin_code): $twin_log"
dtest_sources \
    @here/rooted_build_dtest.cpp \
    @gen/rooted-build-test.dil.cpp \
    @gen/rooted-registry.cpp \
    @gen/rooted-registry-globals.dil.cpp \
    @gen/rooted-registry-globals.cpp \
    @root/dil/runtime/dil.cpp \
    @root/dil/runtime/dil_input.cpp \
    @root/dil/runtime/dil_tap.cpp \
    @root/dil/runtime/dil_drag.cpp \
    @root/dil/runtime/dil_pinch.cpp \
    @root/dil/runtime/dil_wheel.cpp \
    @root/dil/runtime/dil_mousearea.cpp \
    @root/dil/runtime/dil_focus.cpp \
    @root/dil/runtime/dil_item.cpp \
    @root/dil/runtime/dil_row.cpp \
    @root/dil/runtime/dil_flow.cpp \
    @root/dil/runtime/dil_grid.cpp \
    @root/dil/runtime/dil_stack.cpp \
    @root/dil/runtime/dil_anim.cpp \
    @root/dil/runtime/dil_easing.cpp \
    @root/dil/runtime/dil_animation.cpp \
    @root/dil/runtime/dil_anim_group.cpp \
    @root/dil/runtime/dil_anim_property.cpp \
    @root/dil/runtime/dil_anim_action.cpp \
    @root/dil/runtime/dil_anim_spring.cpp \
    @root/dil/runtime/dil_anim_smoothed.cpp \
    @root/dil/runtime/dil_behavior.cpp \
    @root/dil/runtime/dil_anim_anchor.cpp \
    @root/dil/runtime/dil_anim_parent.cpp \
    @root/dil/runtime/dil_view_transition.cpp \
    @root/dil/runtime/dil_textbuffer.cpp \
    @root/dil/runtime/dil_validator.cpp \
    @root/dil/runtime/dil_textinput.cpp \
    @root/dil/runtime/dil_input_mask.cpp \
    @root/dil/runtime/dil_file_dialog.cpp \
    @root/dil/runtime/dil_pick.cpp \
    @root/dil/runtime/dil_drop.cpp \
    @root/dil/runtime/dil_flick.cpp \
    @root/dil/runtime/dil_fling.cpp \
    @root/dil/runtime/dil_scrollbar.cpp \
    @root/dil/runtime/dil_builtins.cpp \
    @root/dil/runtime/dil_log.cpp \
    @root/dil/runtime/dil_unicode.cpp \
    @root/dil/runtime/dil_regex.cpp \
    @root/dil/runtime/dil_i18n.cpp \
    @root/dil/runtime/dil_date.cpp \
    @root/dil/runtime/dil_a11y.cpp \
    @root/dil/runtime/dil_screen.cpp \
    @root/dil/runtime/dil_settings.cpp \
    @root/dil/runtime/dil_window.cpp \
    @root/dil/runtime/dil_fontelems.cpp \
    @root/dil/runtime/dil_timer.cpp \
    @root/dil/runtime/dil_after.cpp \
    @root/dil/runtime/dil_model.cpp \
    @root/dil/runtime/dil_loader.cpp \
    @root/dil/runtime/dil_created.cpp \
    @root/dil/runtime/dil_signal.cpp \
    @root/dil/runtime/dil_view.cpp \
    @root/dil/runtime/dil_shape.cpp \
    @root/dil/runtime/dil_shape_ext.cpp \
    @root/dil/runtime/dil_shader_effect.cpp \
    @root/dil/runtime/dil_effects.cpp \
    @root/dil/runtime/dil_perspective.cpp \
    @root/dil/runtime/dil_pathview.cpp \
    @root/dil/runtime/dil_table.cpp \
    @root/dil/runtime/dil_tree.cpp \
    @root/dil/runtime/dil_reflect.cpp \
    @root/dil/render/dil_bidi.cpp \
    @root/dil/render/dil_box_shadow.cpp \
    @root/dil/render/dil_d3d11.cpp \
    @root/dil/render/dil_draw.cpp \
    @root/dil/render/dil_font.cpp \
    @root/dil/render/dil_gl.cpp \
    @root/dil/render/dil_gpu.cpp \
    @root/dil/render/dil_gradient.cpp \
    @root/dil/render/dil_hyphen.cpp \
    @root/dil/render/dil_layer_fx.cpp \
    @root/dil/render/dil_path.cpp \
    @root/dil/render/dil_path_dash.cpp \
    @root/dil/render/dil_path_hit.cpp \
    @root/dil/render/dil_path_split.cpp \
    @root/dil/render/dil_path_stencil.cpp \
    @root/dil/render/dil_path_text.cpp \
    @root/dil/render/dil_text_sdf.cpp \
    @root/dil/render/dil_textcolor.cpp \
    @root/dil/render/dil_textcx.cpp \
    @root/dil/render/dil_vulkan.cpp \
    @root/dil/support/dil_desktop.cpp \
    @root/dil/test/dil_test.cpp \
    @root/dil/test/dil_test_loop.cpp \
    @root/dil/test/dil_test_main.cpp \
    @root/dil/test/dil_test_screen.cpp \
    @root/dil/test/dil_test_find.cpp \
    --
dtest_flags -DDIL_TEST_HOOKS -I@root -I@gen
dtest_build
dtest_run
