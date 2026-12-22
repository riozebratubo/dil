#pragma once

// Between the store and the screens. The store knows nothing of DIL; this file
// is the one place that turns what it holds into what the screens show -- the
// Tracker global's properties and the models the pages bind -- and it runs
// again every time the store says something changed.

#include "globals.dil.h"

#include "dil/runtime/dil_model.h"

namespace habits::bridge {

// Opens the store and fills the screen's state, once. main.cpp calls it before
// the first frame; the preview reaches it through rows().
void ensure();

// The list the home screen shows, a row per habit.
dil::Model<ui::HabitInfo>* rows();

// The habit page's calendar: five weeks, ending with this one, of the habit
// select() chose.
dil::Model<ui::DayCell>* days();
void                     select(int64_t id);

} // namespace habits::bridge
