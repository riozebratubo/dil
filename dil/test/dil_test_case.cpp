// dil::test::TestCaseBase. See dil_test_case.h.
//
// Mirrors dil_test_screen.cpp's ScreenHost + Screen<T>, operating on `*this`
// (a dil::Component) instead of an externally held `comp_`: build()/root()/
// type_info() reach the generated class through ordinary virtual dispatch,
// so nothing here needs to know that class's name. Only ever compiled with
// DIL_TEST_HOOKS defined (dil_add_test's DIL argument does this): type_info()
// does not exist on dil::Component otherwise.

#include "dil/test/dil_test_case.h"

#include "dil/runtime/dil_after.h"

#include <math.h>
#include <stdlib.h>

namespace dil {
namespace test {

TestCaseBase::TestCaseBase() : session_(input::new_session())
{
    // Before the generated class's own members exist, as a Screen's host is
    // made before its component (dil_test_screen.h).
    detail::prepare_screen(scale_);
}

namespace {
// tryCompare/tryVerify (dilc writes ::dil::test::wait_until()) run this
// TestCase's frames while they wait: dil_test_loop.cpp's frame pump.
void pump_testcase(void* tc, double* now)
{
    static_cast<const TestCaseBase*>(tc)->dil_test_pump_frame_(now);
}
} // namespace

void TestCaseBase::dil_test_pump_frame_(double* now) const
{
    dil_test_frame_();
    *now = now_;
}

TestCaseBase::~TestCaseBase()
{
    input::delete_session(session_);
}

void TestCaseBase::dil_test_frame_() const
{
    dil::run_frame_tasks();
    now_ += 1.0 / 60.0;
    dil::set_frame_time(1.0f / 60.0f, now_);
    Frame f = dil::begin_region(Rect{ 0.0f, 0.0f, width_ * scale_, height_ * scale_ }, scale_,
                                 session_);
    // Not really const: dilc's own notion of "const" (fn_test_tap() const)
    // just means "writes no DIL property", never a promise the C++ object
    // is not mutated. build() genuinely changes state (dirty bits, layout).
    const_cast<TestCaseBase*>(this)->dil_tc_build_(f.ctx);
    dil::end(f);
}

void TestCaseBase::dil_test_begin_()
{
    dil_test_frame_();   // an item's fields are not valid until laid out once
    set_frame_pump(&pump_testcase, this);
}

void TestCaseBase::dil_test_call_ctx_(const std::function<void(const dil::Ctx&)>& body) const
{
    dil::run_frame_tasks();
    now_ += 1.0 / 60.0;
    dil::set_frame_time(1.0f / 60.0f, now_);
    Frame f = dil::begin_region(Rect{ 0.0f, 0.0f, width_ * scale_, height_ * scale_ }, scale_,
                                 session_);
    const_cast<TestCaseBase*>(this)->dil_tc_build_(f.ctx);
    body(f.ctx);
    dil::end(f);
}

void TestCaseBase::dil_test_end_()
{
    set_frame_pump(nullptr, nullptr);
    input::reset(&this->root(), session_);
    // A dil::after/dil::every this instance's own handlers started, its
    // std::function often capturing `this` or one of its elements, would
    // otherwise sit in the process-wide queue and fire into freed memory once
    // this TestCase is gone (dil_test_screen.cpp's teardown() does the same).
    dil::cancel_all_timers();
}

void TestCaseBase::dil_test_advance_(int ms) const
{
    const double until = now_ + (double)ms / 1000.0;
    do
        dil_test_frame_();
    while (now_ < until);
}

void TestCaseBase::dil_test_tap_px_(float px, float py) const
{
    input::press(1, px, py, now_, PointerDevice::Touch, kLeftButton, 1.0f, session_);
    dil_test_frame_();
    input::release(1, px, py, now_, PointerDevice::Touch, kLeftButton, session_);
    dil_test_frame_();
    dil_test_frame_();   // the release's own frame, and the one a handler shows in
}

void TestCaseBase::dil_test_tap_sel_(const std::string& selector) const
{
    const dil::Rect r = Found(find_one(const_cast<TestCaseBase&>(*this), this->type_info(), selector, scale_),
                              selector)
                            .rect();
    dil_test_tap_px_(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
}

void TestCaseBase::dil_test_tap_xy_(float x, float y) const
{
    dil_test_tap_px_(dil_test_dp_(x), dil_test_dp_(y));
}

void TestCaseBase::dil_test_long_press_(const std::string& selector, int ms) const
{
    const dil::Rect r  = Found(find_one(const_cast<TestCaseBase&>(*this), this->type_info(), selector, scale_),
                               selector)
                             .rect();
    const float     px = r.x + r.w * 0.5f, py = r.y + r.h * 0.5f;
    input::press(1, px, py, now_, PointerDevice::Touch, kLeftButton, 1.0f, session_);
    const double until = now_ + (double)ms / 1000.0;
    do
        dil_test_frame_();
    while (now_ < until);
    input::release(1, px, py, now_, PointerDevice::Touch, kLeftButton, session_);
    dil_test_frame_();
    dil_test_frame_();
}

void TestCaseBase::dil_test_double_tap_(const std::string& selector) const
{
    dil_test_tap_sel_(selector);
    dil_test_tap_sel_(selector);
}

void TestCaseBase::dil_test_swipe_(const std::string& selector, float dx, float dy, int ms) const
{
    const dil::Rect r  = Found(find_one(const_cast<TestCaseBase&>(*this), this->type_info(), selector, scale_),
                               selector)
                             .rect();
    const float     px = r.x + r.w * 0.5f, py = r.y + r.h * 0.5f;
    const float     pdx = dil_test_dp_(dx), pdy = dil_test_dp_(dy);
    const int       steps = ms / 16 < 1 ? 1 : ms / 16;
    input::press(1, px, py, now_, PointerDevice::Touch, kLeftButton, 1.0f, session_);
    dil_test_frame_();
    for (int i = 1; i <= steps; ++i)
    {
        const float t = (float)i / (float)steps;
        input::move(1, px + pdx * t, py + pdy * t, now_, PointerDevice::Touch, 1.0f, session_);
        dil_test_frame_();
    }
    input::release(1, px + pdx, py + pdy, now_, PointerDevice::Touch, kLeftButton, session_);
    dil_test_frame_();
    dil_test_frame_();
}

void TestCaseBase::dil_test_key_click_(int key_code, int modifiers) const
{
    input::key(true, key_code, modifiers, nullptr, false, now_, session_);
    input::key(false, key_code, modifiers, nullptr, false, now_, session_);
    dil_test_frame_();
}

void TestCaseBase::dil_test_type_(const std::string& utf8_text) const
{
    size_t i = 0;
    while (i < utf8_text.size())
    {
        const unsigned char lead = (unsigned char)utf8_text[i];
        size_t              n    = 1;
        if ((lead & 0xE0) == 0xC0) n = 2;
        else if ((lead & 0xF0) == 0xE0) n = 3;
        else if ((lead & 0xF8) == 0xF0) n = 4;
        if (i + n > utf8_text.size())
            n = utf8_text.size() - i;
        const std::string ch = utf8_text.substr(i, n);
        input::key(true, 0, 0, ch.c_str(), false, now_, session_);
        input::key(false, 0, 0, ch.c_str(), false, now_, session_);
        dil_test_frame_();
        i += n;
    }
}

bool TestCaseBase::dil_test_back_() const
{
    input::key(true, dil::keys::Key_Back, 0, nullptr, false, now_, session_);
    input::key(false, dil::keys::Key_Back, 0, nullptr, false, now_, session_);
    dil_test_frame_();
    bool press_accepted = false;
    for (const dil::input::KeyResult& r : dil::input::key_results(session_))
        if (r.key == dil::keys::Key_Back && r.press)
            press_accepted = r.accepted;
    dil_test_frame_();
    dil_test_frame_();
    dil_test_frame_();
    return press_accepted;
}

// ---- Test action names ---------------------------------

void TestCaseBase::dil_test_point_(const std::string& target, float x, float y, float& px,
                                   float& py) const
{
    const dil::Rect r = Found(find_one(const_cast<TestCaseBase&>(*this), this->type_info(), target,
                                       scale_),
                              target)
                            .rect();
    px = isnan(x) ? r.x + r.w * 0.5f : r.x + dil_test_dp_(x);
    py = isnan(y) ? r.y + r.h * 0.5f : r.y + dil_test_dp_(y);
}

void TestCaseBase::dil_test_delay_(int ms) const
{
    if (ms > 0)
        dil_test_advance_(ms);
}

void TestCaseBase::dil_test_mods_(int modifiers, bool down) const
{
    static const struct { int mod; int key; } kMods[] = {
        { dil::keys::ShiftModifier, dil::keys::Key_Shift },
        { dil::keys::ControlModifier, dil::keys::Key_Control },
        { dil::keys::AltModifier, dil::keys::Key_Alt },
        { dil::keys::MetaModifier, dil::keys::Key_Meta },
    };
    int held = 0;
    for (const auto& m : kMods)
        if (modifiers & m.mod)
        {
            held |= m.mod;
            input::key(down, m.key, down ? held : modifiers & ~held, nullptr, false, now_, session_);
        }
}

static uint8_t mouse_button(int button_bits)
{
    switch (button_bits)
    {
    case 2: return kRightButton;
    case 4: return kMiddleButton;
    default: return kLeftButton;
    }
}

void TestCaseBase::dil_test_mouse_(int op, const std::string& target, float x, float y, int button,
                                   int modifiers, int delay) const
{
    dil_test_delay_(delay);
    float px = 0, py = 0;
    dil_test_point_(target, x, y, px, py);
    const uint8_t       b = mouse_button(button);
    const PointerDevice m = PointerDevice::Mouse;
    dil_test_mods_(modifiers, true);
    switch (op)
    {
    case MousePress:
        input::move(0, px, py, now_, m, 1.0f, session_);
        input::press(0, px, py, now_, m, b, 1.0f, session_);
        dil_test_frame_();
        break;
    case MouseRelease:
        input::release(0, px, py, now_, m, b, session_);
        dil_test_frame_();
        break;
    case MouseMove:
        input::move(0, px, py, now_, m, 1.0f, session_);
        dil_test_frame_();
        break;
    case MouseDoubleClick:
    case MouseClick:
        for (int n = op == MouseDoubleClick ? 2 : 1; n > 0; --n)
        {
            input::move(0, px, py, now_, m, 1.0f, session_);
            input::press(0, px, py, now_, m, b, 1.0f, session_);
            dil_test_frame_();
            input::release(0, px, py, now_, m, b, session_);
            dil_test_frame_();
        }
        dil_test_frame_();
        break;
    }
    dil_test_mods_(modifiers, false);
}

void TestCaseBase::dil_test_mouse_drag_(const std::string& target, float x, float y, float dx,
                                        float dy, int button, int modifiers, int delay) const
{
    dil_test_delay_(delay);
    float px = 0, py = 0;
    dil_test_point_(target, x, y, px, py);
    const float         pdx = dil_test_dp_(dx), pdy = dil_test_dp_(dy);
    const uint8_t       b = mouse_button(button);
    const PointerDevice m = PointerDevice::Mouse;
    dil_test_mods_(modifiers, true);
    input::move(0, px, py, now_, m, 1.0f, session_);
    input::press(0, px, py, now_, m, b, 1.0f, session_);
    dil_test_frame_();
    // Move halfway first, past the drag threshold, then to the end.
    input::move(0, px + pdx * 0.5f, py + pdy * 0.5f, now_, m, 1.0f, session_);
    dil_test_frame_();
    input::move(0, px + pdx, py + pdy, now_, m, 1.0f, session_);
    dil_test_frame_();
    input::release(0, px + pdx, py + pdy, now_, m, b, session_);
    dil_test_frame_();
    dil_test_frame_();
    dil_test_mods_(modifiers, false);
}

void TestCaseBase::dil_test_mouse_wheel_(const std::string& target, float x, float y, float xd,
                                         float yd, int modifiers, int delay) const
{
    dil_test_delay_(delay);
    float px = 0, py = 0;
    dil_test_point_(target, x, y, px, py);
    dil_test_mods_(modifiers, true);
    // Deltas are eighths of a degree (120 a notch); DIL's wheel takes notches.
    input::wheel(px, py, xd / 120.0f, yd / 120.0f, now_, session_);
    dil_test_frame_();
    dil_test_mods_(modifiers, false);
}

void TestCaseBase::dil_test_key_press_(int key_code, int modifiers, int delay) const
{
    dil_test_delay_(delay);
    input::key(true, key_code, modifiers, nullptr, false, now_, session_);
    dil_test_frame_();
}

void TestCaseBase::dil_test_key_release_(int key_code, int modifiers, int delay) const
{
    dil_test_delay_(delay);
    input::key(false, key_code, modifiers, nullptr, false, now_, session_);
    dil_test_frame_();
}

void TestCaseBase::dil_test_key_sequence_(const std::string& encoded) const
{
    // "key:mods,key:mods": each step a press and release with its modifiers held.
    const char* p = encoded.c_str();
    while (p && *p)
    {
        char*     end  = nullptr;
        const int key  = (int)strtol(p, &end, 10);
        int       mods = 0;
        if (end && *end == ':')
            mods = (int)strtol(end + 1, &end, 10);
        dil_test_mods_(mods, true);
        input::key(true, key, mods, nullptr, false, now_, session_);
        input::key(false, key, mods, nullptr, false, now_, session_);
        dil_test_frame_();
        dil_test_mods_(mods, false);
        p = end && *end == ',' ? end + 1 : nullptr;
    }
}

TestCaseBase::TouchSeq TestCaseBase::dil_test_touch_(const std::string& target) const
{
    (void)target;   // each step names its own
    return TouchSeq(this);
}

TestCaseBase::TouchSeq& TestCaseBase::TouchSeq::press(int id, const std::string& target, float x,
                                                      float y)
{
    Step s{ 'p', id, 0, 0 };
    tc_->dil_test_point_(target, x, y, s.px, s.py);
    steps_.push_back(s);
    return *this;
}

TestCaseBase::TouchSeq& TestCaseBase::TouchSeq::move(int id, const std::string& target, float x,
                                                     float y)
{
    Step s{ 'm', id, 0, 0 };
    tc_->dil_test_point_(target, x, y, s.px, s.py);
    steps_.push_back(s);
    return *this;
}

TestCaseBase::TouchSeq& TestCaseBase::TouchSeq::release(int id, const std::string& target, float x,
                                                        float y)
{
    Step s{ 'r', id, 0, 0 };
    tc_->dil_test_point_(target, x, y, s.px, s.py);
    steps_.push_back(s);
    return *this;
}

TestCaseBase::TouchSeq& TestCaseBase::TouchSeq::stationary(int id)
{
    (void)id;   // a finger that stays where it is sends nothing
    return *this;
}

TestCaseBase::TouchSeq& TestCaseBase::TouchSeq::commit()
{
    // Touch ids from 1: id 0 is the mouse's in dil::input.
    for (const Step& s : steps_)
    {
        if (s.op == 'p')
            input::press(s.id + 1, s.px, s.py, tc_->now_, PointerDevice::Touch, kLeftButton, 1.0f,
                         tc_->session_);
        else if (s.op == 'm')
            input::move(s.id + 1, s.px, s.py, tc_->now_, PointerDevice::Touch, 1.0f, tc_->session_);
        else
            input::release(s.id + 1, s.px, s.py, tc_->now_, PointerDevice::Touch, kLeftButton,
                           tc_->session_);
    }
    steps_.clear();
    tc_->dil_test_frame_();
    return *this;
}

void TestCaseBase::dil_test_spy_attach_(SignalSpy& spy, const char* target_path,
                                        const char* signal) const
{
    TestCaseBase& self = const_cast<TestCaseBase&>(*this);
    Component*    c    = target_path && target_path[0] ? find_component(self, target_path) : &self;
    if (!c || !spy.attach(*c, signal))
        detail::fail(std::string("SignalSpy: no signal '") + signal + "' on '" +
                         (target_path ? target_path : "") + "'",
                     detail::Loc{ __FILE__, __LINE__ });
}

bool TestCaseBase::dil_test_spy_wait_(SignalSpy& spy, int ms) const
{
    const int    before = spy.count();
    const double until  = now_ + (double)ms / 1000.0;
    while (spy.count() == before && now_ < until)
        dil_test_frame_();
    return spy.count() > before;
}

} // namespace test
} // namespace dil
