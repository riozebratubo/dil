#pragma once

// DIL device runtime: MultiPointTouchArea. multi-
// finger touch area -- an Item, like MouseArea, but grabbing every point
// inside it up to `maximumTouchPoints` rather than just one. Keyboard's
// chords and glissando and DrumPads' multi-pad hits both need genuinely
// simultaneous points, which MouseArea cannot give them.
//
//     MultiPointTouchArea {
//         anchors.fill: parent
//         mouseEnabled: true
//         minimumTouchPoints: 1
//         maximumTouchPoints: 10
//         onPressed:       { for (var i = 0; i < points.length; i++) ... }
//         onTouchUpdated:  { ... }
//         onReleased:      { ... }
//         onCanceled:      { ... }
//     }
//
// Every signal carries `points: list<TouchPoint>` (dilc wires the type,
// dil_sema.cpp's multi_touch_signals()) -- referenced bare inside the handler
// body, the same way a MouseArea's `x`/`y`/`button` are, with no `(points) =>`
// needed. Shapes:
//
//   pressed(points)       the newly-pressed point(s) this event
//   touchUpdated(points)  every point currently held, after a press, a move
//                         OR a release -- so a screen that rebuilds its whole
//                         "what's sounding" set from this diffs itself down to
//                         nothing extra on a release with no onReleased
//                         handler at all (Keyboard.dil's own convention)
//   released(points)      the point(s) that just lifted
//   canceled(points)      the point(s) the platform took away; no
//                         touchUpdated follows a cancel -- a
//                         canceled point never reconciles itself
//
// Its own translation unit, so a screen without one links none of it.

#include "dil/runtime/dil_input.h"

#include <vector>

// Included from dil.h, after ItemContainer's own definition (the same
// textual-order trick dil_handlers.h relies on) -- not standalone.

namespace dil {

// One finger, With the same fields. Built fresh from a live EventPoint every
// time a signal fires; never held past that call.
struct TouchPoint
{
    int   pointId = -1;
    float x = 0.0f, y = 0.0f;
    bool  pressed = false;
    float startX = 0.0f, startY = 0.0f;
    float previousX = 0.0f, previousY = 0.0f;

    bool operator==(const TouchPoint& o) const
    {
        return pointId == o.pointId && x == o.x && y == o.y && pressed == o.pressed &&
               startX == o.startX && startY == o.startY &&
               previousX == o.previousX && previousY == o.previousY;
    }
    bool operator!=(const TouchPoint& o) const { return !(*this == o); }
};

class MultiPointTouchArea : public ItemContainer
{
public:
    MultiPointTouchArea();

    // `mouseEnabled`: a mouse press counts as one more touch point, which is
    // what lets the desktop preview drive this at all.
    bool mouse_enabled        = false;
    // `minimumTouchPoints` is accepted for parity but not enforced --
    // nothing in an app sets it above 1, and enforcing it would mean holding
    // presses back until enough fingers land, which nothing here needs.
    int  minimum_touch_points = 0;
    int  maximum_touch_points = 10;

    using TouchFn = void (*)(void*, const std::vector<TouchPoint>&);
    TouchFn on_pressed       = nullptr; void* pressed_ctx       = nullptr;
    TouchFn on_touch_updated = nullptr; void* touch_updated_ctx = nullptr;
    TouchFn on_released      = nullptr; void* released_ctx      = nullptr;
    TouchFn on_canceled      = nullptr; void* canceled_ctx      = nullptr;

private:
    // The handler that hears every point for the area -- a class of its own
    // because an Item is not itself a PointerHandler, the same split
    // MouseArea makes.
    class Area : public PointerHandler
    {
    public:
        explicit Area(MultiPointTouchArea& a);

        void handle_press(const Ctx& c, EventPoint& p) override;
        void handle_move(const Ctx& c, EventPoint& p) override;
        void handle_release(const Ctx& c, EventPoint& p) override;
        void handle_cancel(const Ctx& c, EventPoint& p) override;

    private:
        MultiPointTouchArea& a_;

        TouchPoint              from(const Ctx& c, const EventPoint& p, bool pressed_now) const;
        std::vector<TouchPoint> snapshot(const Ctx& c) const;
        void                    fire(TouchFn fn, void* ctx, std::vector<TouchPoint> pts) const;
    };

    static constexpr int kMaxPoints = 16;

    Area    area_{ *this };
    int32_t ids_[kMaxPoints] = {};
    int     count_           = 0;
};

} // namespace dil
