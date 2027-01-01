# Seventh audit's fixes (2027-01-01): the system's "reduce motion" setting
# reaches the controls. Screen.reduceMotion (runtime, dilc, every host) and
# Theme.followSystemMotion, which the ApplicationWindow keeps Theme.reduceMotion
# in step by, as it does Theme.dark by followSystemDark.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
D = os.path.join(ROOT, 'dil')


def p(*a):
    return os.path.join(D, *a)


# ---- the runtime -----------------------------------------------------------
edit(p('runtime', 'dil_screen.h'), [(
    """    // The system's dark-mode setting (Android's uiMode night bit).
    bool        dark = false;
""",
    """    // The system's dark-mode setting (Android's uiMode night bit).
    bool        dark = false;

    // The system's "reduce motion" setting, Screen.reduceMotion: Windows'
    // "Animation effects" off, Android's "Remove animations", reduce motion
    // on iOS and macOS, GNOME's enable-animations off.
    bool        reduce_motion = false;
"""), (
    """void set_dark(bool dark);
""",
    """void set_dark(bool dark);
void set_reduce_motion(bool reduce);
"""),
])
edit(p('runtime', 'dil_screen.cpp'), [(
    """    set_dark(m.dark);
""",
    """    set_dark(m.dark);
    set_reduce_motion(m.reduce_motion);
"""), (
    """void set_dark(bool dark)
{
    if (g_metrics.dark == dark)
        return;
    g_metrics.dark = dark;
    ++g_version;
}
""",
    """void set_dark(bool dark)
{
    if (g_metrics.dark == dark)
        return;
    g_metrics.dark = dark;
    ++g_version;
}

void set_reduce_motion(bool reduce)
{
    if (g_metrics.reduce_motion == reduce)
        return;
    g_metrics.reduce_motion = reduce;
    ++g_version;
}
"""),
])
edit(p('compiler', 'dil_sema.cpp'), [(
    """    { "Screen", "darkMode",         TypeKind::Bool,   false, "dil::screen::metrics().dark",               "dil::screen::version()" },
""",
    """    { "Screen", "darkMode",         TypeKind::Bool,   false, "dil::screen::metrics().dark",               "dil::screen::version()" },
    { "Screen", "reduceMotion",     TypeKind::Bool,   false, "dil::screen::metrics().reduce_motion",      "dil::screen::version()" },
"""),
])

# ---- the desktop hosts' shared state ---------------------------------------
edit(p('support', 'dil_desktop.h'), [(
    """void set_dark(bool dark);
""",
    """void set_dark(bool dark);
void set_reduce_motion(bool reduce);
"""),
])
edit(p('support', 'dil_desktop.cpp'), [(
    """    bool   dark       = false;  // the phone's dark-mode setting, simulated
""",
    """    bool   dark       = false;  // the phone's dark-mode setting, simulated
    bool   reduce_motion = false;   // the system's "reduce motion"
"""), (
    """void set_dark(bool d)        { g_state.dark = d; }
""",
    """void set_dark(bool d)        { g_state.dark = d; }
void set_reduce_motion(bool r) { g_state.reduce_motion = r; }
"""), (
    """    dil::screen::set_dark(g_state.dark);
""",
    """    dil::screen::set_dark(g_state.dark);
    dil::screen::set_reduce_motion(g_state.reduce_motion);
"""),
])

# ---- Windows ----------------------------------------------------------------
edit(p('support', 'dil_win32_theme.h'), [(
    """    float    text_scale = 1.0f;    // Settings > Accessibility > Text size, 1.0 to 2.25
""",
    """    float    text_scale = 1.0f;    // Settings > Accessibility > Text size, 1.0 to 2.25
    bool     reduce_motion = false;   // Settings > Accessibility > Visual effects > "Animation effects" off
"""),
])
edit(p('support', 'dil_win32_theme.cpp'), [(
    """    // AccentColor is 0xAABBGGRR, the packing dil::Color uses.
""",
    """    // "Animation effects": off is the system's reduce motion.
    BOOL anim = TRUE;
    if (::SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &anim, 0))
        t.reduce_motion = anim == FALSE;

    // AccentColor is 0xAABBGGRR, the packing dil::Color uses.
"""),
])
edit(p('app', 'dil_app_win32.cpp'), [(
    """    if (!force && now.dark == theme.dark && now.text_scale == theme.text_scale && now.accent == theme.accent &&
        same_palette)
""",
    """    if (!force && now.dark == theme.dark && now.text_scale == theme.text_scale && now.accent == theme.accent &&
        now.reduce_motion == theme.reduce_motion && same_palette)
"""), (
    """    dil::desktop::set_dark(now.dark);
    dil::desktop::set_font_scale(now.text_scale);
""",
    """    dil::desktop::set_dark(now.dark);
    dil::desktop::set_reduce_motion(now.reduce_motion);
    dil::desktop::set_font_scale(now.text_scale);
"""),
])

# ---- Android ----------------------------------------------------------------
edit(p('support', 'dil_android.cpp'), [(
    """    float font_scale  = 1.0f;
    bool  dark        = false;
};
Config g_config;
""",
    """    float font_scale  = 1.0f;
    bool  dark        = false;
    bool  reduce_motion = false;   // "Remove animations": the animator scale at 0
};
Config g_config;
"""), (
    """static void config_refresh(bool full)
{
""",
    """// Settings > Accessibility > Remove animations (or the developer options'
// animator duration scale at "off"): Settings.Global's animator_duration_scale
// is 0. Not in the Configuration, so it is read with the displays, every few
// seconds and on a configuration change.
static bool read_reduce_motion(JNIEnv* env)
{
    jobject   activity = g_state.activity->clazz;
    jclass    act_cls  = env->GetObjectClass(activity);
    jmethodID get_cr   = env->GetMethodID(act_cls, "getContentResolver", "()Landroid/content/ContentResolver;");
    jobject   cr       = get_cr ? env->CallObjectMethod(activity, get_cr) : nullptr;
    env->DeleteLocalRef(act_cls);
    bool   off    = false;
    jclass global = env->ExceptionCheck() ? nullptr : env->FindClass("android/provider/Settings$Global");
    if (cr && global && !env->ExceptionCheck())
    {
        jmethodID get = env->GetStaticMethodID(global, "getFloat",
                                               "(Landroid/content/ContentResolver;Ljava/lang/String;F)F");
        jstring   key = get ? env->NewStringUTF("animator_duration_scale") : nullptr;
        if (get && key)
            off = env->CallStaticFloatMethod(global, get, cr, key, 1.0f) == 0.0f;
        if (key)
            env->DeleteLocalRef(key);
    }
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        off = false;
    }
    if (global)
        env->DeleteLocalRef(global);
    if (cr)
        env->DeleteLocalRef(cr);
    return off;
}

static void config_refresh(bool full)
{
"""), (
    """    if (full)
    {
        g_sig     = sig;
        next_full = now_ms + kFullEveryMs;
    }
    g_config = c;
""",
    """    if (full)
    {
        g_sig     = sig;
        next_full = now_ms + kFullEveryMs;
        c.reduce_motion = read_reduce_motion(env);
    }
    g_config = c;
"""), (
    """    dil::screen::set_dark(g_config.dark);
}
""",
    """    dil::screen::set_dark(g_config.dark);
    dil::screen::set_reduce_motion(g_config.reduce_motion);
}
"""),
])

# ---- iOS and macOS: both already read it into their state ------------------
edit(p('app', 'dil_app_ios.mm'), [(
    """    dil::desktop::set_dark(s.dark);
""",
    """    dil::desktop::set_dark(s.dark);
    dil::desktop::set_reduce_motion(s.reduce_motion);
"""),
])
edit(p('app', 'dil_app_macos.mm'), [(
    """    dil::desktop::set_dark(a.dark);
""",
    """    dil::desktop::set_dark(a.dark);
    dil::desktop::set_reduce_motion(a.reduce_motion);
"""),
])

# ---- Linux ------------------------------------------------------------------
edit(p('platform', 'dil_platform_linux.h'), [(
    """    float    text_scale    = 1.0f;   // GNOME's text-scaling-factor, 1.0 elsewhere
""",
    """    float    text_scale    = 1.0f;   // GNOME's text-scaling-factor, 1.0 elsewhere
    bool     reduce_motion = false;  // GNOME's enable-animations off
"""),
])
edit(p('platform', 'dil_platform_linux.cpp'), [(
    """        else
            return;
        const bool changed = t.dark != theme.dark || t.high_contrast != theme.high_contrast ||
                             t.text_scale != theme.text_scale || t.accent != theme.accent;
""",
    """        else if (ns == "org.gnome.desktop.interface" && key == "enable-animations")
            t.reduce_motion = !v.boolean(true);
        else
            return;
        const bool changed = t.dark != theme.dark || t.high_contrast != theme.high_contrast ||
                             t.text_scale != theme.text_scale || t.accent != theme.accent ||
                             t.reduce_motion != theme.reduce_motion;
"""), (
    """    if (d->read("org.gnome.desktop.interface", "text-scaling-factor", v))
        d->apply_setting("org.gnome.desktop.interface", "text-scaling-factor", v, false);
""",
    """    if (d->read("org.gnome.desktop.interface", "text-scaling-factor", v))
        d->apply_setting("org.gnome.desktop.interface", "text-scaling-factor", v, false);
    if (d->read("org.gnome.desktop.interface", "enable-animations", v))
        d->apply_setting("org.gnome.desktop.interface", "enable-animations", v, false);
"""),
])
edit(p('app', 'dil_app_linux.cpp'), [(
    """                    dil::desktop::set_dark(t.dark);
                    dil::desktop::set_accent(t.accent);
""",
    """                    dil::desktop::set_dark(t.dark);
                    dil::desktop::set_reduce_motion(t.reduce_motion);
                    dil::desktop::set_accent(t.accent);
"""), (
    """                dil::desktop::set_dark(t.dark);
                dil::desktop::set_accent(t.accent);
""",
    """                dil::desktop::set_dark(t.dark);
                dil::desktop::set_reduce_motion(t.reduce_motion);
                dil::desktop::set_accent(t.accent);
"""),
])

# ---- the styles and the window ----------------------------------------------
for style in ('simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu'):
    edit(p('controls', style, 'theme.dil'), [(
        """    property bool  reduceMotion: false
""",
        """    property bool  reduceMotion: false
    // reduceMotion follows the system's own setting (Screen.reduceMotion):
    // the root ApplicationWindow turns it on at start when the system says
    // so, and writes it at every change. A screen that keeps its own says
    // followSystemMotion = false (controls audit 2027-01-01g).
    property bool  followSystemMotion: true
"""),
    ])

edit(p('controls', 'common', 'application_window.dil'), [(
    """        if Material_primary.a > 0 {
            Theme.primaryColor  = Material_primary
            Theme.customPrimary = true
        }
""",
    """        // The system asks for less motion: so do the controls (never turned
        // off here at start: an app may have set it from its own setting).
        if Theme.followSystemMotion && Screen.reduceMotion {
            Theme.reduceMotion = true
        }
        if Material_primary.a > 0 {
            Theme.primaryColor  = Material_primary
            Theme.customPrimary = true
        }
"""), (
    """    onMaterial_themeChanged:   { dil_material() }
""",
    """    // The system's reduce motion, for a Theme that follows it
    // (Theme.followSystemMotion): kept in step live.
    property bool dil_systemMotion: Screen.reduceMotion
    onDil_systemMotionChanged: {
        if Theme.followSystemMotion {
            Theme.reduceMotion = Screen.reduceMotion
        }
    }

    onMaterial_themeChanged:   { dil_material() }
"""),
])
print('ok')
