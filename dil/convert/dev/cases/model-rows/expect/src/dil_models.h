// Written by qt2dil: the Qt app's list models as DIL rows (ui/globals.dil) and the container that holds them.
// dil::VecModel<T> announces its own changes (append, insert, remove, move, set, edit, clear, assign); where the
// Qt model did beginInsertRows/endInsertRows, call those instead. The comments list what each role was in data().
#pragma once

#include "dil/runtime/dil_model.h"
#include "globals.dil.h"

namespace dil_compat {

// ItemModel (src/itemmodel.h)
using ItemRows = dil::VecModel<ui::ItemRow>;
//   title <- item.title
//   count <- item.count
//   done <- item.done
//   ratio <- item.ratio
//   label <- QStringLiteral("%1 (%2)").arg(item.title).arg(item.count)

} // namespace dil_compat
