// DIL animation: a value on its way from where it is to where it was last told.
//
// dilc gives every animated property one of these as a member, next to the
// element or the property storage it moves. A binding that recomputes, a handler
// that assigns and a state that changes all say `to()`; the component advances
// every animation once at the top of each frame and writes what it reached into
// the element, then marks whatever reads that property dirty, so a running
// animation is an ordinary slot that re-dirties itself until it arrives. Nothing
// about the dependency graph or the layout pass count changes.
//
// Two kinds of these. Anim moves along a curve for a duration: what `animate`
// compiles to, and a `Behavior` holding one plain NumberAnimation or
// ColorAnimation. AnimTree hands the move to an animation tree instead -- a
// Behavior holding a SpringAnimation, a SmoothedAnimation or a group -- whose
// property animations write into it rather than into the property.
//
// The clock is real time: each frame advances by that frame's `dt`, so an
// animation takes as long at 120 Hz as at 60. The preview can lock `dt` with
// --frame-time, which is what makes a screenshot of one reproducible.
//
// Only a component that animates something includes this header. The curves
// are dil_easing.cpp, Anim's stepping is dil_anim.cpp and AnimTree's is
// dil_behavior.cpp, each its own translation unit. The animation elements --
// NumberAnimation and the rest -- come in with it, from dil_animation.h.
#pragma once

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_animation.h"
#include "dil/runtime/dil_easing.h"

namespace dil {

// How a change moves: over how long, along which curve, after how long a wait,
// how many times and which way round. No duration is a jump; a negative one is
// a Behavior's, which moves the way its own animation says.
struct AnimSpec
{
    float       ms         = 0.0f;
    EasingCurve easing     = Easing::Linear;
    float       delay      = 0.0f;   // ms before anything moves
    int         iterations = 1;      // Slint's iteration-count; negative for ever
    uint8_t     direction  = 0;      // 0 normal, 1 reverse, 2 alternate, 3 alternate-reverse
    Animation*  holder     = nullptr;   // hold(): the transition moving it

    static AnimSpec follow()
    {
        AnimSpec s;
        s.ms = -1.0f;
        return s;
    }

    // A state change a running transition moves: the value is only aimed.
    static AnimSpec hold(Animation* by)
    {
        AnimSpec s;
        s.ms     = -2.0f;
        s.holder = by;
        return s;
    }
    bool is_hold() const { return ms < -1.5f; }
};

// Up to four floats: one for a real, two for a width's fraction and offset, four
// for a colour.
class Anim
{
public:
    // Where it is and where it is heading, with nothing in between: the value a
    // component starts with.
    void set(const float* v, int n)
    {
        n_ = (uint8_t)n;
        for (int i = 0; i < n; ++i)
            cur_[i] = from_[i] = to_[i] = v[i];
        has_     = true;
        running_ = false;
    }

    // Heads for `v`. The same target again changes nothing, so a binding
    // recomputed to the value it already had does not restart anything. A new
    // one starts from wherever the value is now and takes the whole duration
    // again. The first target it is ever given, and any change with no
    // duration, is a jump: nothing animates into the first frame.
    void to(const float* v, int n, AnimSpec spec)
    {
        bool same = has_ && n == n_;
        for (int i = 0; same && i < n; ++i)
            same = to_[i] == v[i];
        if (same)
            return;

        // ...and so is any change made while a view hands a reused copy its new
        // row (AnimSnapScope): what it shows is another row, not a change.
        if (!has_ || spec.ms <= 0.0f || spec.iterations == 0 || anim_snapping())
        {
            set(v, n);
            return;
        }
        move(v, n, spec);
    }

    // Advances by `dt` seconds. True when the value moved, which is the
    // component's cue to write it and dirty what reads it.
    bool step(float dt);

    bool running() const { return running_; }

    // The same place in other terms: an x whose item has just moved to another
    // parent. Where it is, where it came from and where it was going all move
    // by `d`, so nothing on the screen jumps; the state's own slot, which runs
    // after the move, then aims it where the new state puts it.
    void shift(float d)
    {
        cur_[0] += d;
        from_[0] += d;
        to_[0] += d;
    }
    float current() const { return cur_[0]; }

protected:
    // From wherever the value is now to `v`, along the spec's curve.
    void move(const float* v, int n, AnimSpec spec)
    {
        n_ = (uint8_t)n;
        for (int i = 0; i < n; ++i)
        {
            from_[i] = cur_[i];
            to_[i]   = v[i];
        }
        elapsed_    = 0.0f;
        delay_       = spec.delay;
        delay_from_  = -1.0;
        delay_asked_ = frame_serial() ? frame_time() : -1.0;
        ms_         = spec.ms;
        easing_     = spec.easing;
        iterations_ = spec.iterations;
        direction_  = spec.direction;
        running_    = true;
        want_next_frame();
    }

    float       cur_[4]     = {};
    float       from_[4]    = {};
    float       to_[4]      = {};
    float       elapsed_    = 0.0f;   // ms since the delay ran out
    // The delay still to wait out, in ms, and the frame time it is counted
    // from (< 0 until the first step after it was set): on the frame clock,
    // not by adding up dt, as a Timer is (frame_time() in dil.h). `asked` is
    // the frame time the move was asked at, which the first step counts from
    // when it is fresh.
    float       delay_       = 0.0f;
    double      delay_from_  = -1.0;
    double      delay_asked_ = -1.0;
    float       ms_         = 0.0f;
    EasingCurve easing_;
    int         iterations_ = 1;
    uint8_t     direction_  = 0;
    uint8_t     n_          = 0;
    bool        has_        = false;
    bool        running_    = false;
};

// Taking a double -- what a .dil's real is (dilc review 2026-10-28) -- or a
// float or an int as one; it moves in floats, as everything drawn does.
class AnimReal : public Anim
{
public:
    void  set(double v)            { const float f = (float)v; Anim::set(&f, 1); }
    void  to(double v, AnimSpec s) { const float f = (float)v; Anim::to(&f, 1, s); }
    float value() const            { return cur_[0]; }
};

// A width or a height: the fraction of the available space and the offset in
// dp, moved together, so `50%` to `100% - 40` animates along a straight line.
class AnimSize : public Anim
{
public:
    void set(double frac, double off)
    {
        const float v[2] = { (float)frac, (float)off };
        Anim::set(v, 2);
    }
    void to(double frac, double off, AnimSpec s)
    {
        const float v[2] = { (float)frac, (float)off };
        Anim::to(v, 2, s);
    }
    float frac() const { return cur_[0]; }
    float off()  const { return cur_[1]; }
};

// Interpolated premultiplied, so fading in from transparent does not pass
// through a darker shade of the target on the way.
class AnimColor : public Anim
{
public:
    void set(Color c)
    {
        float v[4];
        premul_split(c, v);
        Anim::set(v, 4);
    }
    void to(Color c, AnimSpec s)
    {
        float v[4];
        premul_split(c, v);
        Anim::to(v, 4, s);
    }
    Color value() const { return premul_join(cur_); }
};

// ---- Behavior -----------------------------------------------------------------

// What `Behavior { }` itself holds: whether it is on. Everything else about it
// is the animation written inside, and the AnimTree dilc puts beside the
// property.
class Behavior
{
public:
    bool enabled = true;
};

// A property a Behavior moves through its own animation tree. The tree's
// property animations that name no target are given the three functions below,
// with this as their object: they read where the property is from it, ask it
// where the change is going, and write what they reach back into it. The
// component then writes value() into the property, as it does for an Anim.
//
// Retargeted while it runs, the tree starts again from where the value is; a
// SpringAnimation keeps its velocity through that. A state's
// transition naming the property takes over for that change, along its curve.
class AnimTree : public Anim
{
public:
    void bind(Animation* root) { root_ = root; }

    void set(const float* v, int n);
    void to(const float* v, int n, AnimSpec spec);
    bool step(float dt);
    bool running() const;

    static void write_cb(void* self, const float* v);
    static void read_cb(void* self, float* v);
    static bool target_cb(void* self, float* v);

    // A transition's animations write through these: only while the change
    // they belong to holds the value, so an animation left running by a
    // later, unrelated change moves nothing. A PropertyAction jumps it to
    // where it is going.
    static void held_write_cb(void* self, const float* v);
    static void held_jump_cb(void* self);

private:
    Animation* root_   = nullptr;
    Animation* holder_ = nullptr;   // the transition holding it
    bool       tree_   = false;     // the Behavior's tree is moving it, rather than a curve
    bool       held_  = false;   // a transition is moving it
    bool       wrote_ = false;   // ...and did, since the last step
};

class AnimTreeReal : public AnimTree
{
public:
    void  set(double v)            { const float f = (float)v; AnimTree::set(&f, 1); }
    void  to(double v, AnimSpec s) { const float f = (float)v; AnimTree::to(&f, 1, s); }
    float value() const           { return cur_[0]; }
};

// Kept as (offset, fraction), so a NumberAnimation's `from` and `to`, which are
// dp, land on the offset.
class AnimTreeSize : public AnimTree
{
public:
    void set(double frac, double off)
    {
        const float v[2] = { (float)off, (float)frac };
        AnimTree::set(v, 2);
    }
    void to(double frac, double off, AnimSpec s)
    {
        const float v[2] = { (float)off, (float)frac };
        AnimTree::to(v, 2, s);
    }
    float frac() const { return cur_[1]; }
    float off()  const { return cur_[0]; }
};

class AnimTreeColor : public AnimTree
{
public:
    void set(Color c)
    {
        float v[4];
        premul_split(c, v);
        AnimTree::set(v, 4);
    }
    void to(Color c, AnimSpec s)
    {
        float v[4];
        premul_split(c, v);
        AnimTree::to(v, 4, s);
    }
    Color value() const { return premul_join(cur_); }
};

} // namespace dil
