// DIL animation elements: NumberAnimation, ColorAnimation,
// RotationAnimation, SequentialAnimation, ParallelAnimation, PauseAnimation,
// PropertyAction and ScriptAction.
//
// None of them is an item. dilc makes each a member of the component it is
// written in, beside the elements, and resolves what it moves when it compiles:
// `target: box; property: "x"` becomes a pair of generated functions that write
// and read box.x the way a binding would, dirtying exactly what reads it. So an
// animation that runs is an ordinary source of writes, and the dependency graph
// and layout pass counts dilc computed still hold.
//
// The clock is the frame's: the component ticks each animation it holds at the
// top of every frame with that frame's dt, as it steps an `animate`. Time is
// kept in milliseconds.
//
// A tree of these runs by passes. A pass is one loop of one node: a property
// animation going from `from` to `to`, a pause waiting, a group running its
// children. run() plays passes until `loops` of them are done and hands back
// the time left over, which is what lets a sequence start its next child part
// way through a frame rather than at the frame after.
//
// Each kind is its own translation unit -- dil_animation.cpp for the clock,
// dil_anim_group.cpp, dil_anim_property.cpp, dil_anim_action.cpp -- so a UI
// links only the kinds it writes.
#pragma once

#include <initializer_list>
#include <vector>

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_easing.h"

namespace dil {

// A colour as four premultiplied floats, each 0 to 255, which is how colours
// move: fading in from transparent does not pass through a darker shade.
inline void premul_split(Color c, float* v)
{
    const float a = (float)((c.v >> 24) & 0xFFu);
    v[0] = (float)(c.v & 0xFFu) * a / 255.0f;
    v[1] = (float)((c.v >> 8) & 0xFFu) * a / 255.0f;
    v[2] = (float)((c.v >> 16) & 0xFFu) * a / 255.0f;
    v[3] = a;
}

inline Color premul_join(const float* v)
{
    auto byte = [](float f) -> uint8_t {
        f += 0.5f;
        return f <= 0.0f ? (uint8_t)0 : f >= 255.0f ? (uint8_t)255 : (uint8_t)f;
    };
    const float a = v[3];
    if (a <= 0.0f)
        return Color::rgba(0, 0, 0, 0);
    return Color::rgba(byte(v[0] * 255.0f / a), byte(v[1] * 255.0f / a), byte(v[2] * 255.0f / a),
                       byte(a));
}

// How closely a Transition's `from` and `to` describe a change: the number of
// the two that name their state, the other being "*"; -1 when either does not
// match. `from_names` and `to_names` are state values; `*_any` is "*". The
// transition that describes a change most closely runs, the first declared
// among equals.
inline int transition_fit(int from, std::initializer_list<int> from_names, bool from_any,
                          int to, std::initializer_list<int> to_names, bool to_any)
{
    const auto side = [](int state, std::initializer_list<int> names, bool any) {
        for (int n : names)
            if (n == state)
                return 1;
        return any ? 0 : -1;
    };
    const int a = side(from, from_names, from_any);
    const int b = side(to, to_names, to_any);
    return a < 0 || b < 0 ? -1 : a + b;
}

class Animation;

// Fast frames ("Fast frames" in dil.h): what dil.cpp keeps of the
// animations that may run in one, and how it steps them -- a table of this
// file's functions, so a program linking dil.cpp without the animation
// elements needs none of them.
struct FastAnimOps
{
    bool (*tick)(Animation* a, float dt);
    bool (*steppable)(const Animation* a, float ms);
    float (*rest_ms)(const Animation* a);
};
void fast_register(Animation* a, const FastAnimOps* ops);
void fast_unregister(Animation* a);
bool in_fast_frame();

class Animation
{
public:
    virtual ~Animation()
    {
        if (fast_)
            fast_unregister(this);
    }

    // ---- what a .dil writes ---------------------------------------------------
    int  loops             = 1;       // Animation.Infinite is -2; any negative repeats forever
    bool always_run_to_end = false;   // stop() lets the loop that is running finish

    // started, stopped and finished. `finished` is only when it ran to
    // its end by itself, never when stopped.
    void (*on_started)(void*)  = nullptr;
    void*  started_ctx         = nullptr;
    void (*on_stopped)(void*)  = nullptr;
    void*  stopped_ctx         = nullptr;
    void (*on_finished)(void*) = nullptr;
    void*  finished_ctx        = nullptr;

    // `running` and `paused`, which a binding or a handler writes and a
    // binding reads back, polled.
    bool running() const { return running_; }
    bool paused()  const { return running_ && paused_; }
    void set_running(bool v) { v ? start() : stop(); }
    void set_paused(bool v)  { v ? pause() : resume(); }

    // The methods, from handlers. start() asks; the animation begins at the
    // next frame, which is when `from` is taken, `started` is said and time
    // starts to count -- so one started while the component is being built
    // waits for its bindings, and one started by a tap moves in the frame after
    // the tap, by that frame's dt.
    void start();
    void stop();
    void restart();
    void pause();
    void resume();
    void complete();

    // The top of a frame, for an animation nothing holds. `settled` is false
    // until the component has computed its bindings once. True when anything
    // was written.
    bool tick(float dt, bool settled);

    // Whether the next frame has anything to do for it.
    bool wants_frames() const { return running_ && !paused_; }

    // Which way the next start runs: a reversed transition plays backwards.
    bool start_backward = false;

    // A transition is about to run: take hold of what has to be held from the
    // frame the state changes in, before it first ticks. And the other end:
    // it was stopped, or started again, while it ran -- let go.
    virtual void prime() {}
    virtual void halted() {}

    // ---- passes, for the group that holds it --------------------------------
    //
    // How long one pass takes, in ms, and how long all of its loops take;
    // negative when that is not known ahead.
    virtual float duration() const = 0;
    float total() const;

    // From the start, in the direction given: the next run() begins a pass.
    void  rewind(bool backward);

    // Plays passes by `ms`, loops included. The ms left over once the last pass
    // has ended, or a negative number while one is still going.
    float run(float ms);

    // The pass that is running jumps to its end.
    void  run_to_end();

    Animation* group = nullptr;   // what holds it, when something does

    // ---- fast frames (dil_fast.h) -------------------------------------------
    //
    // Set by dilc on an animation it proved does nothing but turn, scale or
    // fade `items` -- a RotationAnimator, or a NumberAnimation on an item's
    // rotation, scale or opacity: while it runs, a frame nothing else asked
    // for is drawn by dil::fast_frame(), which steps it and rewrites only what
    // those items drew last frame, without building the screen. `fields`: 1
    // their rotation, 2 their opacity, 4 their scale.
    void set_fast(Item* const* items, int count, uint8_t fields);

    // A native one (StackView's slide, dil_nav.cpp): what it moves is decided
    // as it runs. `targets` names them at the top of each full frame (none:
    // no fast frames now), and `apply` runs after each fast-frame step to move
    // them, telling dil::fast_touch() which. Field 8 is a translation: the
    // targets' x and y, written without a layout pass.
    void set_fast_native(void (*targets)(void* ctx, std::vector<Item*>& out), void (*apply)(void* ctx),
                         void* ctx, uint8_t fields);
    bool fast_native() const { return fast_targets_ != nullptr; }
    void refresh_fast_items()
    {
        if (fast_targets_)
        {
            fast_items_.clear();
            fast_targets_(fast_ctx_, fast_items_);
        }
    }
    void fast_apply()
    {
        if (fast_apply_)
            fast_apply_(fast_ctx_);
    }
    bool fast() const { return fast_; }
    const std::vector<Item*>& fast_items() const { return fast_items_; }
    uint8_t fast_fields() const { return fast_fields_; }

    // Whether a fast frame may step it by `ms`: it has nothing to say
    // (started, stopped, finished) and does not end in it -- those need the
    // component, which only a full frame runs.
    bool fast_steppable(float ms) const;

    // How long until it ends by itself, in ms; negative when it never does
    // (it repeats forever) or cannot say.
    float fast_rest_ms() const;

protected:
    virtual void  begin(bool backward) = 0;   // a pass starts: take what it needs
    virtual float advance(float ms)    = 0;   // left over once the pass ends, else negative
    virtual void  finish()             = 0;   // the pass jumps to its end

    // How far into the pass running it is, in ms (fast_steppable()); negative
    // when the kind cannot say.
    virtual float pass_elapsed() const { return -1.0f; }

    bool backward() const { return backward_; }

private:
    void say(void (*fn)(void*), void* ctx) { if (fn) fn(ctx); }

    int  loop_       = 0;
    bool begun_      = false;
    bool backward_   = false;
    bool running_    = false;
    bool paused_     = false;
    bool fresh_      = false;   // asked to start, not yet begun
    bool live_       = false;   // begun: `started` has been said
    bool stopping_   = false;   // stop() with alwaysRunToEnd: end with this loop
    bool completing_ = false;   // complete(): to the end at the next frame
    bool say_stop_   = false;   // stopped between frames: say so at the next one

    bool               fast_        = false;
    uint8_t            fast_fields_ = 0;
    std::vector<Item*> fast_items_;
    void (*fast_targets_)(void*, std::vector<Item*>&) = nullptr;
    void (*fast_apply_)(void*)                        = nullptr;
    void* fast_ctx_                                   = nullptr;
};

// ---- groups ---------------------------------------------------------------

class AnimationGroup : public Animation
{
public:
    void add(Animation* a)
    {
        a->group = this;
        kids_.push_back(a);
    }

    void prime() override
    {
        for (Animation* a : kids_)
            a->prime();
    }
    void halted() override
    {
        for (Animation* a : kids_)
            a->halted();
    }

protected:
    std::vector<Animation*> kids_;
};

// Its children one after another. Played backwards, last to first.
class SequentialAnimation : public AnimationGroup
{
public:
    float duration() const override;

protected:
    void  begin(bool backward) override;
    float advance(float ms) override;
    void  finish() override;

private:
    Animation* kid(size_t i) const { return kids_[backward() ? kids_.size() - 1 - i : i]; }
    size_t at_ = 0;
};

// Its children at once; a pass ends when the last of them does.
class ParallelAnimation : public AnimationGroup
{
public:
    float duration() const override;

protected:
    void  begin(bool backward) override;
    float advance(float ms) override;
    void  finish() override;

private:
    std::vector<uint8_t> done_;
};

// Transition: its animations, run together when a state change picks
// it. The component decides which one runs -- from, to and reversible are
// compiled into that choice -- and hands it the direction.
class Transition : public ParallelAnimation
{
public:
    bool enabled    = true;
    bool reversible = false;

    void run(bool backward)
    {
        start_backward = backward;
        restart();
        prime();
    }
};

// ---- time and actions -----------------------------------------------------

class PauseAnimation : public Animation
{
public:
    float ms = 250.0f;   // default duration

    float duration() const override { return ms; }

protected:
    void  begin(bool) override { elapsed_ = 0.0f; }
    float advance(float ms) override;
    void  finish() override { elapsed_ = ms; }

private:
    float elapsed_ = 0.0f;
};

// Takes no time: runs a generated function once per pass. PropertyAction's
// sets its property; ScriptAction's is the statements written in `script`.
class ActionAnimation : public Animation
{
public:
    void (*fn)(void*) = nullptr;
    void*  fn_ctx     = nullptr;

    float duration() const override { return 0.0f; }

protected:
    void  begin(bool) override { done_ = false; }
    float advance(float ms) override;
    void  finish() override;

private:
    bool done_ = false;
};

class PropertyAction : public ActionAnimation {};
class ScriptAction   : public ActionAnimation {};

// AnchorAnimation, in a Transition: the items an AnchorChanges moves go
// from where they were to where their anchors now put them, along `easing`,
// placed by their container in the layout pass -- so what follows one of them
// follows it on the way. dil_anim_anchor.cpp.
class AnchorAnimation : public Animation
{
public:
    float       ms = 250.0f;
    EasingCurve easing;

    // The anchored items it moves. Called once, by the component's constructor.
    void set_items(Item* const* items, int count);

    float duration() const override { return ms; }

    void prime() override;
    void halted() override;

    // Whether the next frame needs a layout for it: while it moves, and once
    // more after it ends, to put the items where their anchors say.
    bool take_layout()
    {
        const bool r = layout_;
        layout_      = live_;
        return r;
    }

protected:
    void  begin(bool backward) override;
    float advance(float ms) override;
    void  finish() override;

private:
    void put(float k);
    void release();

    std::vector<Item*>        items_;
    std::vector<AnchorMotion> motions_;
    float                     elapsed_ = 0.0f;
    bool                      primed_  = false;
    bool                      live_    = false;
    bool                      layout_  = false;
};

// ParentAnimation, in a Transition: its animations at once, as a
// ParallelAnimation runs them, and `via`, which holds the items a ParentChange
// moves until they are done -- painted there, above whatever `via` is above --
// before they go where the state puts them. dil_anim_parent.cpp.
class ParentAnimation : public ParallelAnimation
{
public:
    ItemContainer* via = nullptr;

    // The items it takes through `via`. Called once, by the constructor.
    void set_items(Item* const* items, int count);

    // A ParentChange is moving `it` to `home`, at `at`: true when this took it
    // through `via` instead, which it does while its transition is starting
    // or running.
    bool route(Item* it, ItemContainer* home, int at);

    // Gone mid-run, it leaves no trip behind naming items that went with it
    // (review 2026-11-02f).
    ~ParentAnimation() override;

    void prime() override;
    void halted() override;

protected:
    float advance(float ms) override;
    void  finish() override;

private:
    void land();

    std::vector<Item*> items_;
    bool               armed_ = false;
};

// ---- moving properties ------------------------------------------------------

// One property an animation moves: two functions dilc generates, which write
// and read it as floats -- one for a number, in dp when it is a length; four for
// a colour, premultiplied.
//
// Inside a Behavior, an animation that names no target moves the Behavior's
// property instead, through dil::AnimTree: `target` then says where the change
// is going, which is `to` when the animation does not say, and `channels` how
// many floats the property is -- two for a width, which moves its offset and its
// fraction together. `from` and `to`, when written, are the first float.
struct AnimProp
{
    void (*write)(void* self, const float* v);
    void (*read)(void* self, float* v);
    bool (*target)(void* self, float* v) = nullptr;
    int  channels                         = 0;   // 0: the animation's own width
    // A fast animation's write in a fast frame (dil_fast.h): the property and
    // the item fields drawn from it, with dil::fast_touch() for each item.
    // What reads the property is still marked, for the next full frame to
    // recompute; nothing is marked for repaint or layout.
    void (*fast_write)(void* self, const float* v) = nullptr;
};

class PropertyAnimation : public Animation
{
public:
    float       ms = 250.0f;   // default duration
    EasingCurve easing;

    // What it moves, and the object the functions are handed. Called once, by
    // the constructor of the component that holds it.
    void set_props(const AnimProp* props, int count, void* self);

    float duration() const override { return ms; }

protected:
    virtual int  width() const = 0;                       // floats `from` and `to` hold
    virtual bool from_value(float* v) const = 0;          // false when `from` was not written
    virtual bool to_value(float* v) const = 0;            // false when `to` was not written
    virtual void aim(const float*, float*) const {}       // RotationAnimation picks its way round

    void  begin(bool backward) override;
    float advance(float ms) override;
    void  finish() override;
    float pass_elapsed() const override { return elapsed_; }

    // Property `i`: how many floats it is, and where they start in the arrays.
    // In a fast frame, through its fast writer, which moves only what is drawn.
    int  chan(int i) const { return props_[i].channels ? props_[i].channels : width(); }
    int  at(int i) const   { return at_[(size_t)i]; }
    void write(int i, const float* v) const
    {
        if (props_[i].fast_write && in_fast_frame())
            props_[i].fast_write(self_, v);
        else
            props_[i].write(self_, v);
    }

    const AnimProp*    props_ = nullptr;
    void*              self_  = nullptr;
    int                count_ = 0;
    std::vector<int>   at_;
    std::vector<float> from_, to_, end_;   // every property's floats, one after another

private:
    void put(float k);

    float elapsed_ = 0.0f;
};

class NumberAnimation : public PropertyAnimation
{
public:
    float from = 0.0f;
    float to   = 0.0f;
    bool  has_from = false;   // written in the .dil; otherwise a pass starts where the property is
    bool  has_to   = false;

protected:
    int  width() const override { return 1; }
    bool from_value(float* v) const override { v[0] = from; return has_from; }
    bool to_value(float* v) const override   { v[0] = to;   return has_to; }
};

class ColorAnimation : public PropertyAnimation
{
public:
    Color from{};
    Color to{};
    bool  has_from = false;
    bool  has_to   = false;

protected:
    int  width() const override { return 4; }
    bool from_value(float* v) const override { premul_split(from, v); return has_from; }
    bool to_value(float* v) const override   { premul_split(to, v);   return has_to; }
};

// A NumberAnimation that knows it is turning: `direction` decides which way
// round it goes. The last value written is `to` exactly.
class RotationAnimation : public NumberAnimation
{
public:
    enum class Direction : uint8_t { Numerical, Clockwise, Counterclockwise, Shortest };
    Direction direction = Direction::Numerical;

protected:
    void aim(const float* from, float* to) const override;
};

// SpringAnimation: a damped spring pulling the value to `to`, solved
// exactly for each frame's time, so every frame rate traces the same motion. An
// states `spring`, `damping` and `mass` per 16 ms; they become the stiffness and
// damping a second that decay and ring at the same rates. At rest once its speed
// and its distance are both under `epsilon`; `velocity` caps the speed. With no `spring` it moves at `velocity`
// instead, and with neither it jumps. `modulus` wraps the value, going the short
// way round. Retargeted while it moves, it keeps its velocity. dil_anim_spring.cpp.
class SpringAnimation : public PropertyAnimation
{
public:
    float from = 0.0f;
    float to   = 0.0f;
    bool  has_from = false;
    bool  has_to   = false;

    float spring       = 0.0f;
    float damping      = 0.0f;    // clamped to 1
    float mass         = 1.0f;
    float epsilon      = 0.01f;
    float modulus      = 0.0f;
    float max_velocity = 0.0f;    // `velocity`: units a second, 0 unbounded

    float duration() const override { return -1.0f; }

protected:
    int  width() const override { return 1; }
    bool from_value(float* v) const override { v[0] = from; return has_from; }
    bool to_value(float* v) const override   { v[0] = to;   return has_to; }

    void  begin(bool backward) override;
    float advance(float ms) override;
    void  finish() override;

private:
    std::vector<float>   vel_;     // per float, units a second
    std::vector<uint8_t> held_;    // per float: moving at the `velocity` cap
    float                lead_   = 0.0f;   // seconds a start from rest is ahead
    bool                 moving_ = false;
};

// SmoothedAnimation: eases in to `velocity`, cruises, and eases out onto
// `to`, taking at most `duration` ms when one is given. Retargeted while it
// moves, it starts from the speed it has; turned round, `reversingMode` says
// whether it eases through the turn, turns at once, or jumps to the end.
// dil_anim_smoothed.cpp.
class SmoothedAnimation : public PropertyAnimation
{
public:
    enum class Reversing : uint8_t { Eased, Immediate, Sync };

    float     from = 0.0f;
    float     to   = 0.0f;
    bool      has_from = false;
    bool      has_to   = false;

    float     velocity      = 200.0f;   // units a second
    float     max_ms        = -1.0f;    // `duration`; negative: none
    float     max_easing_ms = -1.0f;    // maximumEasingTime; negative: none
    Reversing reversing     = Reversing::Eased;

    float duration() const override { return -1.0f; }

protected:
    int  width() const override { return 1; }
    bool from_value(float* v) const override { v[0] = from; return has_from; }
    bool to_value(float* v) const override   { v[0] = to;   return has_to; }

    void  begin(bool backward) override;
    float advance(float ms) override;
    void  finish() override;

private:
    // One float's move, planned when it starts: a speed to start at, then up to
    // three stretches of steady acceleration that end at rest on the target.
    struct Leg
    {
        float secs = 0.0f, accel = 0.0f;
    };
    struct Run
    {
        float   start = 0.0f;   // where the move began
        float   sign  = 1.0f;   // +1 towards larger values, -1 towards smaller
        float   dist  = 0.0f;   // how far, always >= 0
        float   speed0 = 0.0f;  // the speed it starts with, along the move
        float   total = 0.0f;   // seconds
        Leg     legs[3];
        uint8_t nlegs = 0;
        float   vel   = 0.0f;   // its speed now, in value units a second, signed
        bool    live  = false;
    };
    static bool  plan(Run& r, float velocity, float max_ms, float max_easing_ms);
    static float along(Run& r, float t);

    std::vector<Run> runs_;
    float            time_   = 0.0f;   // seconds
    bool             moving_ = false;
};

} // namespace dil
