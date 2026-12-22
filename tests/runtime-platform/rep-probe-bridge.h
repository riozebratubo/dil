#pragma once
// rep-probe.dil's model, forward-declared the way the preview's
// panel_bridge.h does it; defined in rep-probe.cpp.
namespace ui { struct ProbeRow; }
namespace dil { template <class Row> class Model; }
namespace probe { dil::Model<ui::ProbeRow>* rows(); }
