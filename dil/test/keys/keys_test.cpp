// The two modifier tables of dil_keycodes.h, both checked on every machine: identity on Android, Windows and
// Linux; Control and Meta swapped on the Mac.
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"

#include <initializer_list>

using namespace dil::keys;

DIL_TEST(Keys, identity_off_the_mac)
{
    for (int m : std::initializer_list<int>{ NoModifier, ShiftModifier, ControlModifier, AltModifier, MetaModifier,
                   ControlModifier | ShiftModifier, ControlModifier | MetaModifier | KeypadModifier })
    {
        DIL_EXPECT_COMPARE(from_host(m, false), m);
        DIL_EXPECT_COMPARE(to_host(m, false), m);
    }
}

DIL_TEST(Keys, mac_swaps_control_and_meta)
{
    DIL_EXPECT_COMPARE(from_host(MetaModifier, true), ControlModifier);       // Command pressed: the shortcut's Ctrl
    DIL_EXPECT_COMPARE(from_host(ControlModifier, true), MetaModifier);       // the Control key: Meta
    DIL_EXPECT_COMPARE(to_host(ControlModifier | ShiftModifier, true), MetaModifier | ShiftModifier);
    DIL_EXPECT_COMPARE(from_host(AltModifier | KeypadModifier, true), AltModifier | KeypadModifier);
    DIL_EXPECT_COMPARE(from_host(ControlModifier | MetaModifier, true), ControlModifier | MetaModifier);
}

DIL_TEST(Keys, round_trip)
{
    for (int m = 0; m < 0x40; ++m)
    {
        const int mods = m << 25;   // Shift .. Keypad
        DIL_EXPECT_COMPARE(to_host(from_host(mods, true), true), mods);
    }
}

DIL_TEST(Keys, this_host)
{
#if defined(__APPLE__)
    DIL_EXPECT_COMPARE(from_host(MetaModifier), ControlModifier);
#else
    DIL_EXPECT_COMPARE(from_host(ControlModifier), ControlModifier);
#endif
}
