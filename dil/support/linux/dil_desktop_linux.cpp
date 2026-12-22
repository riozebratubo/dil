#include "dil/support/linux/dil_desktop_linux.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_case.h"
#include "dil/support/linux/dil_dl_libs.h"

#include <xkbcommon/xkbcommon-keysyms.h>

#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <ctype.h>
#include <string.h>

namespace dil {
namespace desktop {
namespace lx {

//-----------------------------------------------------------------------------
// Keysym -> DIL key
//-----------------------------------------------------------------------------

int dil_key_from_keysym(uint32_t sym, bool& keypad)
{
    using namespace dil::keys;
    keypad = false;
    if (sym >= XKB_KEY_a && sym <= XKB_KEY_z)
        return (int)(sym - XKB_KEY_a) + 'A';
    if (sym >= XKB_KEY_A && sym <= XKB_KEY_Z)
        return (int)sym;
    if (sym >= XKB_KEY_0 && sym <= XKB_KEY_9)
        return (int)sym;
    if (sym >= XKB_KEY_KP_0 && sym <= XKB_KEY_KP_9)
    {
        keypad = true;
        return '0' + (int)(sym - XKB_KEY_KP_0);
    }
    if (sym >= XKB_KEY_F1 && sym <= XKB_KEY_F24)
        return Key_F1 + (int)(sym - XKB_KEY_F1);
    switch (sym)
    {
    case XKB_KEY_Escape:       return Key_Escape;
    case XKB_KEY_Tab:          return Key_Tab;
    case XKB_KEY_ISO_Left_Tab: return Key_Backtab;
    case XKB_KEY_BackSpace:    return Key_Backspace;
    case XKB_KEY_Return:       return Key_Return;
    case XKB_KEY_KP_Enter:     keypad = true; return Key_Enter;
    case XKB_KEY_Insert:       return Key_Insert;
    case XKB_KEY_Delete:       return Key_Delete;
    case XKB_KEY_Pause:        return Key_Pause;
    case XKB_KEY_Print:        return Key_Print;
    case XKB_KEY_Home:         return Key_Home;
    case XKB_KEY_End:          return Key_End;
    case XKB_KEY_Left:         return Key_Left;
    case XKB_KEY_Up:           return Key_Up;
    case XKB_KEY_Right:        return Key_Right;
    case XKB_KEY_Down:         return Key_Down;
    case XKB_KEY_Prior:        return Key_PageUp;
    case XKB_KEY_Next:         return Key_PageDown;
    case XKB_KEY_KP_Home:      keypad = true; return Key_Home;
    case XKB_KEY_KP_End:       keypad = true; return Key_End;
    case XKB_KEY_KP_Left:      keypad = true; return Key_Left;
    case XKB_KEY_KP_Up:        keypad = true; return Key_Up;
    case XKB_KEY_KP_Right:     keypad = true; return Key_Right;
    case XKB_KEY_KP_Down:      keypad = true; return Key_Down;
    case XKB_KEY_KP_Prior:     keypad = true; return Key_PageUp;
    case XKB_KEY_KP_Next:      keypad = true; return Key_PageDown;
    case XKB_KEY_KP_Insert:    keypad = true; return Key_Insert;
    case XKB_KEY_KP_Delete:    keypad = true; return Key_Delete;
    case XKB_KEY_Shift_L:
    case XKB_KEY_Shift_R:      return Key_Shift;
    case XKB_KEY_Control_L:
    case XKB_KEY_Control_R:    return Key_Control;
    case XKB_KEY_Alt_L:
    case XKB_KEY_Alt_R:
    case XKB_KEY_ISO_Level3_Shift: return Key_Alt;
    case XKB_KEY_Super_L:
    case XKB_KEY_Super_R:
    case XKB_KEY_Meta_L:
    case XKB_KEY_Meta_R:       return Key_Meta;
    case XKB_KEY_Caps_Lock:    return Key_CapsLock;
    case XKB_KEY_Num_Lock:     return Key_NumLock;
    case XKB_KEY_Menu:         return Key_Menu;
    case XKB_KEY_XF86Back:     return Key_Back;
    case XKB_KEY_XF86Forward:  return Key_Forward;
    case XKB_KEY_XF86AudioLowerVolume: return Key_VolumeDown;
    case XKB_KEY_XF86AudioMute:        return Key_VolumeMute;
    case XKB_KEY_XF86AudioRaiseVolume: return Key_VolumeUp;
    case XKB_KEY_space:        return Key_Space;
    case XKB_KEY_KP_Space:     keypad = true; return Key_Space;
    case XKB_KEY_KP_Multiply:  keypad = true; return '*';
    case XKB_KEY_KP_Add:       keypad = true; return '+';
    case XKB_KEY_KP_Subtract:  keypad = true; return '-';
    case XKB_KEY_KP_Decimal:
    case XKB_KEY_KP_Separator: keypad = true; return '.';
    case XKB_KEY_KP_Divide:    keypad = true; return '/';
    case XKB_KEY_KP_Equal:     keypad = true; return '=';
    default: break;
    }
    // Printable Latin-1 punctuation is its own ASCII code.
    if (sym > 0x20 && sym < 0x7f)
        return (int)sym;
    // Anything else with a Unicode value: such a key is named by the character.
    if (sym >= 0x01000100 && sym <= 0x0110ffff)
        return (int)(sym - 0x01000000);
    return 0;
}

//-----------------------------------------------------------------------------
// Keyboard (xkbcommon)
//-----------------------------------------------------------------------------

struct Keyboard::Impl
{
    const dl::Xkb*    x       = nullptr;
    xkb_context*      ctx     = nullptr;
    xkb_keymap*       keymap  = nullptr;
    xkb_state*        state   = nullptr;
    xkb_compose_table* ctable = nullptr;
    xkb_compose_state* cstate = nullptr;
};

Keyboard::Keyboard() : d(new Impl)
{
    const dl::Xkb& x = dl::Xkb::get();
    if (!x.ok)
        return;
    d->x   = &x;
    d->ctx = x.xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!d->ctx)
        return;
    // Compose sequences for the user's locale: dead keys and the Compose key.
    const char* loc = getenv("LC_ALL");
    if (!loc || !*loc) loc = getenv("LC_CTYPE");
    if (!loc || !*loc) loc = getenv("LANG");
    if (!loc || !*loc) loc = "C";
    d->ctable = x.xkb_compose_table_new_from_locale(d->ctx, loc, XKB_COMPOSE_COMPILE_NO_FLAGS);
    if (d->ctable)
        d->cstate = x.xkb_compose_state_new(d->ctable, XKB_COMPOSE_STATE_NO_FLAGS);
}

Keyboard::~Keyboard()
{
    if (d->x)
    {
        if (d->cstate) d->x->xkb_compose_state_unref(d->cstate);
        if (d->ctable) d->x->xkb_compose_table_unref(d->ctable);
        if (d->state)  d->x->xkb_state_unref(d->state);
        if (d->keymap) d->x->xkb_keymap_unref(d->keymap);
        if (d->ctx)    d->x->xkb_context_unref(d->ctx);
    }
    delete d;
}

bool Keyboard::available() const { return d->state != nullptr; }

bool Keyboard::set_keymap_fd(int fd, uint32_t size)
{
    if (!d->x || !d->ctx)
    {
        close(fd);
        return false;
    }
    void* map = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED)
        return false;
    xkb_keymap* km = d->x->xkb_keymap_new_from_string(d->ctx, (const char*)map, XKB_KEYMAP_FORMAT_TEXT_V1,
                                                      XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(map, size);
    if (!km)
        return false;
    xkb_state* st = d->x->xkb_state_new(km);
    if (!st)
    {
        d->x->xkb_keymap_unref(km);
        return false;
    }
    if (d->state)  d->x->xkb_state_unref(d->state);
    if (d->keymap) d->x->xkb_keymap_unref(d->keymap);
    d->keymap = km;
    d->state  = st;
    return true;
}

bool Keyboard::set_default_keymap()
{
    if (!d->x || !d->ctx)
        return false;
    xkb_rule_names names{};   // the system default (XKB_DEFAULT_* in the environment, else "us")
    xkb_keymap* km = d->x->xkb_keymap_new_from_names(d->ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (!km)
        return false;
    xkb_state* st = d->x->xkb_state_new(km);
    if (!st)
    {
        d->x->xkb_keymap_unref(km);
        return false;
    }
    if (d->state)  d->x->xkb_state_unref(d->state);
    if (d->keymap) d->x->xkb_keymap_unref(d->keymap);
    d->keymap = km;
    d->state  = st;
    return true;
}

bool Keyboard::set_x11_keymap(void* conn)
{
    const dl::XkbX11& kx = dl::XkbX11::get();
    if (!kx.ok || !d->x || !d->ctx || !conn)
        return false;
    xcb_connection_t* c = (xcb_connection_t*)conn;
    uint16_t major = 0, minor = 0;
    uint8_t  base_event = 0, base_error = 0;
    if (!kx.xkb_x11_setup_xkb_extension(c, 1, 0, XKB_X11_SETUP_XKB_EXTENSION_NO_FLAGS, &major, &minor, &base_event,
                                        &base_error))
        return false;
    const int32_t dev = kx.xkb_x11_get_core_keyboard_device_id(c);
    if (dev < 0)
        return false;
    xkb_keymap* km = kx.xkb_x11_keymap_new_from_device(d->ctx, c, dev, XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (!km)
        return false;
    xkb_state* st = kx.xkb_x11_state_new_from_device(km, c, dev);
    if (!st)
    {
        d->x->xkb_keymap_unref(km);
        return false;
    }
    if (d->state)  d->x->xkb_state_unref(d->state);
    if (d->keymap) d->x->xkb_keymap_unref(d->keymap);
    d->keymap = km;
    d->state  = st;
    return true;
}

void Keyboard::update_mask(uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group)
{
    if (d->state)
        d->x->xkb_state_update_mask(d->state, depressed, latched, locked, 0, 0, group);
}

int Keyboard::modifiers() const
{
    if (!d->state)
        return 0;
    using namespace dil::keys;
    const dl::Xkb& x = *d->x;
    int m = 0;
    auto on = [&](const char* name) { return x.xkb_state_mod_name_is_active(d->state, name, XKB_STATE_MODS_EFFECTIVE) > 0; };
    if (on(XKB_MOD_NAME_SHIFT)) m |= ShiftModifier;
    if (on(XKB_MOD_NAME_CTRL))  m |= ControlModifier;
    if (on(XKB_MOD_NAME_ALT))   m |= AltModifier;
    if (on(XKB_MOD_NAME_LOGO))  m |= MetaModifier;
    return m;
}

bool Keyboard::press(uint32_t code, bool down, Result& out)
{
    if (!d->state)
        return false;
    const dl::Xkb& x = *d->x;
    const xkb_keycode_t kc = code + 8;
    out = Result{};
    out.mods    = modifiers();
    out.repeats = x.xkb_keymap_key_repeats(d->keymap, kc) != 0;

    const xkb_keysym_t sym = x.xkb_state_key_get_one_sym(d->state, kc);
    out.keysym = sym;

    // The key's own symbol, unshifted: layout level 0 (the Windows host names a key by what it types
    // without Shift). Letters are the same whatever the level.
    const xkb_layout_index_t layout = x.xkb_state_key_get_layout(d->state, kc);
    const xkb_keysym_t* syms = nullptr;
    int n = x.xkb_keymap_key_get_syms_by_level(d->keymap, kc, layout, 0, &syms);
    xkb_keysym_t base = (n > 0 && syms) ? syms[0] : sym;
    bool keypad = false;
    int  key    = dil_key_from_keysym(base, keypad);
    // Shift+Tab is its own key in the key numbers.
    if (sym == XKB_KEY_ISO_Left_Tab)
        key = dil::keys::Key_Backtab;
    // A key that has a keypad level only with NumLock: the effective symbol says whether it is one.
    bool kp2 = false;
    if (!key)
        key = dil_key_from_keysym(sym, kp2);
    // A letter outside the Unicode keysym range (Latin-1 0xa0-0xff such as ccedilla, the legacy Cyrillic,
    // Greek, Hebrew, Arabic, Thai, Kana blocks): it is named by its character, upper-cased, as for 'a' -> Key_A.
    // Mapping these to 0 dropped the key, and with it the text it types.
    if (!key)
    {
        uint32_t u = x.xkb_keysym_to_utf32(base);
        if (u < 0x20 || u == 0x7f || (u >= 0x80 && u < 0xa0))
            u = x.xkb_keysym_to_utf32(sym);
        if (u >= 0xa0 && u <= 0x10ffff)
            key = (int)dil::ucase::to_upper(u);
    }
    keypad = keypad || kp2;
    if (keypad)
        out.mods |= dil::keys::KeypadModifier;
    out.key = key;

    if (!down)
        return key != 0;

    // What it types: compose first (dead keys, the Compose key), else the key's own text.
    bool composing = false;
    if (d->cstate)
    {
        x.xkb_compose_state_feed(d->cstate, sym);
        const xkb_compose_status st = x.xkb_compose_state_get_status(d->cstate);
        if (st == XKB_COMPOSE_COMPOSING)
        {
            composing = true;
        }
        else if (st == XKB_COMPOSE_COMPOSED)
        {
            x.xkb_compose_state_get_utf8(d->cstate, out.text, sizeof out.text);
            x.xkb_compose_state_reset(d->cstate);
        }
        else if (st == XKB_COMPOSE_CANCELLED)
        {
            x.xkb_compose_state_reset(d->cstate);
        }
    }
    if (composing)
    {
        out.dead = true;
        return false;
    }
    if (!out.text[0])
        x.xkb_state_key_get_utf8(d->state, kc, out.text, sizeof out.text);
    // Control characters are not text: Ctrl+C is a shortcut, Enter and Tab and Backspace are keys.
    if ((unsigned char)out.text[0] < 0x20 || out.text[0] == 0x7f ||
        (out.mods & (dil::keys::ControlModifier | dil::keys::AltModifier | dil::keys::MetaModifier)))
        out.text[0] = 0;
    return key != 0;
}

//-----------------------------------------------------------------------------
// Delivering keys
//-----------------------------------------------------------------------------

const char* cursor_name(int dil_shape)
{
    switch (dil_shape)
    {
    case 2:  return "crosshair";
    case 3:  return "wait";
    case 4:  return "text";
    case 5:  return "ns-resize";     // SizeVerCursor
    case 6:  return "ew-resize";     // SizeHorCursor
    case 7:  return "nesw-resize";
    case 8:  return "nwse-resize";
    case 9:  return "move";          // SizeAllCursor
    case 10: return nullptr;         // BlankCursor
    case 11: return "row-resize";    // SplitVCursor
    case 12: return "col-resize";    // SplitHCursor
    case 13: return "pointer";
    case 14: return "not-allowed";
    case 15: return "help";
    case 16: return "progress";
    case 17: return "grab";
    case 18: return "grabbing";
    case 19: return "copy";
    case 20: return "move";
    case 21: return "alias";
    default: return "default";
    }
}

uint32_t deliver_key(const Keyboard::Result& r, bool down, bool repeat, double t, dil::input::Session* session)
{
    if (!r.key)
        return 0;
    int key  = r.key;
    int mods = r.mods;
    if (key == dil::keys::Key_Left && (mods & dil::keys::AltModifier) &&
        !(mods & (dil::keys::ControlModifier | dil::keys::ShiftModifier | dil::keys::KeypadModifier)))
    {
        key  = dil::keys::Key_Back;
        mods = 0;
    }
    return host::deliver_key(key, mods, r.text, down, repeat, t, session);
}

} // namespace lx
} // namespace desktop
} // namespace dil
