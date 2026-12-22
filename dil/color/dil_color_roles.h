// The colour roles of Material 3's dynamic colour, as one list.
//
// Header-only and dependency-free on purpose: dil::color (the scheme engine,
// dil_dynamic_color.h) and dil::screen (which holds the roles an Android 14+
// phone hands over, dil_screen.h) both index arrays by it, and the Material You
// style names them from its Theme. The names are the Android resource names
// (android.R.color.system_<name>_light / _dark) and the Java library's
// DynamicColor names, which are the same snake_case words.
#pragma once

// X(name): in MaterialDynamicColors' order. Appending is safe; reordering
// changes the numbers a Theme compiled against, which is only ever the one in
// the same build.
#define DIL_COLOR_ROLES(X)                            \
    X(primary_palette_key_color)                      \
    X(secondary_palette_key_color)                    \
    X(tertiary_palette_key_color)                     \
    X(neutral_palette_key_color)                      \
    X(neutral_variant_palette_key_color)              \
    X(error_palette_key_color)                        \
    X(background)                                     \
    X(on_background)                                  \
    X(surface)                                        \
    X(surface_dim)                                    \
    X(surface_bright)                                 \
    X(surface_container_lowest)                       \
    X(surface_container_low)                          \
    X(surface_container)                              \
    X(surface_container_high)                         \
    X(surface_container_highest)                      \
    X(on_surface)                                     \
    X(surface_variant)                                \
    X(on_surface_variant)                             \
    X(inverse_surface)                                \
    X(inverse_on_surface)                             \
    X(outline)                                        \
    X(outline_variant)                                \
    X(shadow)                                         \
    X(scrim)                                          \
    X(surface_tint)                                   \
    X(primary)                                        \
    X(primary_dim)                                    \
    X(on_primary)                                     \
    X(primary_container)                              \
    X(on_primary_container)                           \
    X(inverse_primary)                                \
    X(secondary)                                      \
    X(secondary_dim)                                  \
    X(on_secondary)                                   \
    X(secondary_container)                            \
    X(on_secondary_container)                         \
    X(tertiary)                                       \
    X(tertiary_dim)                                   \
    X(on_tertiary)                                    \
    X(tertiary_container)                             \
    X(on_tertiary_container)                          \
    X(error)                                          \
    X(error_dim)                                      \
    X(on_error)                                       \
    X(error_container)                                \
    X(on_error_container)                             \
    X(primary_fixed)                                  \
    X(primary_fixed_dim)                              \
    X(on_primary_fixed)                               \
    X(on_primary_fixed_variant)                       \
    X(secondary_fixed)                                \
    X(secondary_fixed_dim)                            \
    X(on_secondary_fixed)                             \
    X(on_secondary_fixed_variant)                     \
    X(tertiary_fixed)                                 \
    X(tertiary_fixed_dim)                             \
    X(on_tertiary_fixed)                              \
    X(on_tertiary_fixed_variant)                      \
    X(control_activated)                              \
    X(control_normal)                                 \
    X(control_highlight)                              \
    X(text_primary_inverse)                           \
    X(text_secondary_and_tertiary_inverse)            \
    X(text_primary_inverse_disable_only)              \
    X(text_secondary_and_tertiary_inverse_disabled)   \
    X(text_hint_inverse)

namespace dil {
namespace color {

enum class Role : int
{
#define DIL_COLOR_ROLE_ENUM_(n) n,
    DIL_COLOR_ROLES(DIL_COLOR_ROLE_ENUM_)
#undef DIL_COLOR_ROLE_ENUM_
    count
};

constexpr int kRoleCount = (int)Role::count;

} // namespace color
} // namespace dil
