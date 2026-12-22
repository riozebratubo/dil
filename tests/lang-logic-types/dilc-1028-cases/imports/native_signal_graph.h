// ok_native_signal_native_type.dil's `native element`: the app's class.
#pragma once

#include "native_signal_decl.dil.h"   // ui::NsGraphBase, generated

class NsGraph : public ui::NsGraphBase
{
public:
    void paint(dil::Painter& p) override { (void)p; }
    // What the app does when a point is picked: the signal, with its series.
    void pick(int index) { emit_picked(series(), index); }
};
