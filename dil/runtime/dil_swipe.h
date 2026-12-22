// DIL - which row is swiped open.
//
// One keeps SwipeDelegate open at a time, and two rows are two instances
// of the same class with no way to reach each other from DIL. So a row that
// opens says so here, and whichever was open before is told to close.
//
// A screen with no SwipeDelegate links none of it.
#pragma once

namespace dil {

struct Ctx;

// Said when a row has opened: `close` is how whichever row was open before is
// closed again. Both take the frame's Ctx, because closing a row runs its
// settling animation.
void swipe_opened(void* row, const Ctx& c, void (*close)(void*, const Ctx&));

// Said when a row goes away.
void swipe_left(void* row);

// Closes whichever row is open, if any, and says whether there was one.
bool swipe_close_open(const Ctx& c);

// Whether any row is open at all: what the back key asks before it takes the
// press, since it has to decide on the way down.
bool swipe_any_open();

} // namespace dil
