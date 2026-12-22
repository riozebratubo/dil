// DIL - NativeObject: a C++ object a component owns.
//
// What a registered C++ object is when a .dil writes one as an
// element -- `ProfileEditModel { id: model }` -- built with the component
// instance and destroyed with it:
//
//     // models.dil
//     native object ProfileEditModel : ProfileViewModel class "ProfileEditModel"
//                   header "model/profile/profileeditmodel.h"
//     {
//         readonly property real energy read getEnergy
//         function loadProfile(id: int) -> bool
//         function temp_pointsCount() -> int reads()
//         signal pointsChanged()
//     }
//
//     // a screen
//     ProfileEditModel { id: model; onPointsChanged: editor.refresh() }
//     ProfileDrawer { profileModel: model }            // a ProfileViewModel*
//     Button { onClicked: model.loadProfile(7) }
//
// dilc writes `ProfileEditModelObject`, derived from this, into the declaring
// file's header: it holds the object (default-constructed), forwards each
// declared function to it, reads each property through its getter (polled, as
// a readonly native element property is) and writes it through its setter,
// and connects each declared signal -- a dil::Signal<Args...> member
// (dil_signal.h), or a member of any type with a `connect(callable)`, as
// an app and most signal libraries have -- to the DIL handlers.
//
// It is in the tree but not in the picture: no_layout, like a Timer.
// Header-only; an app that declares no native object includes none of it.
#pragma once

#include "dil/runtime/dil.h"

#include <memory>

namespace dil {

class NativeObject : public Item
{
public:
    NativeObject() { no_layout = true; }

    void paint(const Ctx&) override {}

protected:
    Size measure_content(const Ctx&, Constraints) override { return { 0.0f, 0.0f }; }

    // A signal of the object, raised to its DIL handlers: at once inside a
    // frame (a handler called into the object, which emitted), else at the
    // start of the next one, and not at all if this is gone by then (a token
    // made the first time a raise has to wait). The object emits on the frame
    // thread; a dil::Signal emitted on any other is brought to it first.
    template <class F>
    void dil_signal_(F&& f)
    {
        if (in_frame())
        {
            f();
            want_next_frame();
            return;
        }
        struct Raised
        {
            std::weak_ptr<char> alive;
            std::decay_t<F>     f;
        };
        if (!alive_)
            alive_ = std::make_shared<char>(char(0));
        defer_to_frame(
            [](void* v) {
                std::unique_ptr<Raised> r(static_cast<Raised*>(v));
                if (r->alive.lock())
                    r->f();
            },
            new Raised{ alive_, std::forward<F>(f) });
    }

private:
    std::shared_ptr<char> alive_;
};

} // namespace dil
