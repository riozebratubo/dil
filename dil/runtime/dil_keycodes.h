// DIL - key codes and modifier bits.
//
// What a Keys handler compares `key` and `modifiers` against, what `Dil.Key_Left`
// and `Dil.ControlModifier` compile to, and what every host turns its own key
// codes into -- Android's AKEYCODE_*, Windows' virtual keys -- so one screen
// reads the same key on both. dilc includes this too, for the names.
#pragma once

namespace dil {
namespace keys {

enum : int
{
    Key_Escape     = 0x01000000,
    Key_Tab        = 0x01000001,
    Key_Backtab    = 0x01000002,
    Key_Backspace  = 0x01000003,
    Key_Return     = 0x01000004,
    Key_Enter      = 0x01000005,
    Key_Insert     = 0x01000006,
    Key_Delete     = 0x01000007,
    Key_Pause      = 0x01000008,
    Key_Print      = 0x01000009,
    Key_Home       = 0x01000010,
    Key_End        = 0x01000011,
    Key_Left       = 0x01000012,
    Key_Up         = 0x01000013,
    Key_Right      = 0x01000014,
    Key_Down       = 0x01000015,
    Key_PageUp     = 0x01000016,
    Key_PageDown   = 0x01000017,
    Key_Shift      = 0x01000020,
    Key_Control    = 0x01000021,
    Key_Meta       = 0x01000022,
    Key_Alt        = 0x01000023,
    Key_CapsLock   = 0x01000024,
    Key_NumLock    = 0x01000025,
    Key_F1         = 0x01000030,
    Key_F2         = 0x01000031,
    Key_F3         = 0x01000032,
    Key_F4         = 0x01000033,
    Key_F5         = 0x01000034,
    Key_F6         = 0x01000035,
    Key_F7         = 0x01000036,
    Key_F8         = 0x01000037,
    Key_F9         = 0x01000038,
    Key_F10        = 0x01000039,
    Key_F11        = 0x0100003a,
    Key_F12        = 0x0100003b,
    Key_Menu       = 0x01000055,
    Key_Back       = 0x01000061,
    Key_Forward    = 0x01000062,
    Key_VolumeDown = 0x01000070,
    Key_VolumeMute = 0x01000071,
    Key_VolumeUp   = 0x01000072,
    Key_Select     = 0x01010000,
    Key_Yes        = 0x01010001,
    Key_No         = 0x01010002,
    Key_Cancel     = 0x01020001,
    Key_Context1   = 0x01100000,
    Key_Context2   = 0x01100001,
    Key_Context3   = 0x01100002,
    Key_Context4   = 0x01100003,
    Key_Call       = 0x01100004,
    Key_Hangup     = 0x01100005,
    Key_Flip       = 0x01100006,

    Key_Space      = 0x20,
    Key_Asterisk   = 0x2a,
    Key_Plus       = 0x2b,
    Key_Comma      = 0x2c,
    Key_Minus      = 0x2d,
    Key_Period     = 0x2e,
    Key_Slash      = 0x2f,
    Key_0          = 0x30,
    Key_9          = 0x39,
    Key_A          = 0x41,
    Key_Z          = 0x5a,

    NoModifier      = 0x00000000,
    ShiftModifier   = 0x02000000,
    ControlModifier = 0x04000000,
    AltModifier     = 0x08000000,
    MetaModifier    = 0x10000000,
    KeypadModifier  = 0x20000000,
    // "Whatever is held": a pointer handler's acceptedModifiers default.
    KeyboardModifierMask = (int)0xfe000000,
};

// Which physical key a modifier of a DIL shortcut is, per platform. A DIL screen writes `Ctrl+S` or Dil.ControlModifier and means
// "the platform's command key": the Control key on Android, Windows and Linux, the Command
// key (⌘) on the Mac -- so on the Mac ControlModifier is Command and
// MetaModifier is the Control key. A host turns what the keyboard says into the logical
// bits with from_host() before it reaches a screen, and what a screen asks for into the
// physical ones with to_host() (the preview's key injection, a shortcut label). The two
// tables are identity everywhere but the Mac; the `mac` argument is there so a test can
// run both on any machine.
constexpr int swap_ctrl_meta(int mods)
{
    return (mods & ~(ControlModifier | MetaModifier)) |
           ((mods & ControlModifier) ? MetaModifier : 0) |
           ((mods & MetaModifier) ? ControlModifier : 0);
}
constexpr int from_host(int mods, bool mac) { return mac ? swap_ctrl_meta(mods) : mods; }
constexpr int to_host(int mods, bool mac)   { return mac ? swap_ctrl_meta(mods) : mods; }
#if defined(__APPLE__)
constexpr bool kHostIsMac = true;
#else
constexpr bool kHostIsMac = false;
#endif
constexpr int from_host(int mods) { return from_host(mods, kHostIsMac); }
constexpr int to_host(int mods)   { return to_host(mods, kHostIsMac); }

struct Named
{
    const char* name;
    int         code;
};

// Every `Dil.<name>` dilc turns into a number. The digits and the letters are
// ASCII too: Dil.Key_7 is '7', Dil.Key_Q is 'Q'.
inline const Named* named(int& count)
{
    static const Named table[] = {
        { "Key_Escape", Key_Escape },     { "Key_Tab", Key_Tab },           { "Key_Backtab", Key_Backtab },
        { "Key_Backspace", Key_Backspace }, { "Key_Return", Key_Return },   { "Key_Enter", Key_Enter },
        { "Key_Insert", Key_Insert },     { "Key_Delete", Key_Delete },     { "Key_Pause", Key_Pause },
        { "Key_Print", Key_Print },       { "Key_Home", Key_Home },         { "Key_End", Key_End },
        { "Key_Left", Key_Left },         { "Key_Up", Key_Up },             { "Key_Right", Key_Right },
        { "Key_Down", Key_Down },         { "Key_PageUp", Key_PageUp },     { "Key_PageDown", Key_PageDown },
        { "Key_Shift", Key_Shift },       { "Key_Control", Key_Control },   { "Key_Meta", Key_Meta },
        { "Key_Alt", Key_Alt },           { "Key_CapsLock", Key_CapsLock }, { "Key_NumLock", Key_NumLock },
        { "Key_F1", Key_F1 },   { "Key_F2", Key_F2 },   { "Key_F3", Key_F3 },   { "Key_F4", Key_F4 },
        { "Key_F5", Key_F5 },   { "Key_F6", Key_F6 },   { "Key_F7", Key_F7 },   { "Key_F8", Key_F8 },
        { "Key_F9", Key_F9 },   { "Key_F10", Key_F10 }, { "Key_F11", Key_F11 }, { "Key_F12", Key_F12 },
        { "Key_Menu", Key_Menu },         { "Key_Back", Key_Back },         { "Key_Forward", Key_Forward },
        { "Key_VolumeDown", Key_VolumeDown }, { "Key_VolumeMute", Key_VolumeMute },
        { "Key_VolumeUp", Key_VolumeUp },
        { "Key_Select", Key_Select },     { "Key_Yes", Key_Yes },           { "Key_No", Key_No },
        { "Key_Cancel", Key_Cancel },
        { "Key_Context1", Key_Context1 }, { "Key_Context2", Key_Context2 },
        { "Key_Context3", Key_Context3 }, { "Key_Context4", Key_Context4 },
        { "Key_Call", Key_Call },         { "Key_Hangup", Key_Hangup },     { "Key_Flip", Key_Flip },
        { "Key_Space", Key_Space },       { "Key_Asterisk", Key_Asterisk }, { "Key_Plus", Key_Plus },
        { "Key_Comma", Key_Comma },       { "Key_Minus", Key_Minus },       { "Key_Period", Key_Period },
        { "Key_Slash", Key_Slash },
        { "Key_0", '0' }, { "Key_1", '1' }, { "Key_2", '2' }, { "Key_3", '3' }, { "Key_4", '4' },
        { "Key_5", '5' }, { "Key_6", '6' }, { "Key_7", '7' }, { "Key_8", '8' }, { "Key_9", '9' },
        { "Key_A", 'A' }, { "Key_B", 'B' }, { "Key_C", 'C' }, { "Key_D", 'D' }, { "Key_E", 'E' },
        { "Key_F", 'F' }, { "Key_G", 'G' }, { "Key_H", 'H' }, { "Key_I", 'I' }, { "Key_J", 'J' },
        { "Key_K", 'K' }, { "Key_L", 'L' }, { "Key_M", 'M' }, { "Key_N", 'N' }, { "Key_O", 'O' },
        { "Key_P", 'P' }, { "Key_Q", 'Q' }, { "Key_R", 'R' }, { "Key_S", 'S' }, { "Key_T", 'T' },
        { "Key_U", 'U' }, { "Key_V", 'V' }, { "Key_W", 'W' }, { "Key_X", 'X' }, { "Key_Y", 'Y' },
        { "Key_Z", 'Z' },
        { "NoModifier", NoModifier },         { "ShiftModifier", ShiftModifier },
        { "ControlModifier", ControlModifier }, { "AltModifier", AltModifier },
        { "MetaModifier", MetaModifier },     { "KeypadModifier", KeypadModifier },
        { "KeyboardModifierMask", KeyboardModifierMask },
        // Dil.DropAction: Drag.supportedActions, Drag.proposedAction, a drop's action.
        { "IgnoreAction", 0 }, { "CopyAction", 1 }, { "MoveAction", 2 }, { "LinkAction", 4 },
    };
    count = (int)(sizeof(table) / sizeof(table[0]));
    return table;
}

} // namespace keys
} // namespace dil
