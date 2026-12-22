#pragma once

// The pantry: the app's state that is not the UI's.
//
// It owns the items, changes them only through the functions below, and
// after every change publishes what the screens read: the rows (a
// dil::VecModel, which announces each insert, removal and change), the
// counts on the Pantry global, and Pantry.itemChanged(id) for the screens
// that follow one item by its id.
//
// Every function here runs on the frame thread. import_slowly() starts a
// thread of its own, and that thread touches nothing here: it hands its
// result back with dil::post().

#include "globals.dil.h"   // ui::Grocery, ui::Pantry

#include "dil/runtime/dil_model.h"

#include <string>

namespace app::pantry {

void start();                     // once; later calls do nothing

dil::Model<ui::Grocery>* rows();

int  add(const std::string& name, int qty);
void save(int id, const std::string& name, int qty);
void toggle(int id);              // optimistic: flips now, the "server" may undo it
void remove(int id);
void restore_last_removed();      // the snackbar's Undo

std::string name_of(int id);      // "" when there is no such item
int         qty_of(int id);       // 0 when there is no such item
bool        done_of(int id);
bool        exists(int id);

void import_slowly(int n);        // n items made on a worker thread

} // namespace app::pantry
