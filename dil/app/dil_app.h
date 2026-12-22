// DIL as a framework: the application host.
//
// Everything between the platform and a DIL screen -- the surface, the
// render-on-demand loop, the lifecycle, input, configuration changes, the
// debug switches and the startup and frame logs -- lives in the host, once, for
// every app. There is one host per platform (dil_app_android.cpp, and on
// Windows dil_app_win32.cpp) and the app never names either: the host owns the
// real entry point (android_main, wWinMain), brings the platform up, makes the
// Application and calls the one function an app writes, dil_main(). An app is
// then a directory with its own CMakeLists.txt, its manifest, its .dil files
// and a main.cpp of five lines:
//
//     #include "dil/app/dil_app.h"
//     #include "blank.dil.h"
//
//     int dil_main(dil::Application& app)
//     {
//         return app.run<ui::Blank>();
//     }
//
// The screen is a template argument rather than an object the app makes,
// because when it is built matters: building it is when its `persist property`
// values are read back, and that can only happen once the settings store is
// open. The host opens it before dil_main(); run() builds the screen.
//
// An app with C++ of its own has two places to put it. Anything that happens
// once goes in dil_main() before run(), where the platform is already up:
//
//     int dil_main(dil::Application& app)
//     {
//         dil::add_image_provider("swatch", &swatch);
//         return app.run<ui::MainScreen>();
//     }
//
// and anything that has to happen inside the loop goes to run()'s callback,
// which is called at the top of every frame that is drawn:
//
//     app.run<ui::MainScreen>([](dil::Application& app) {
//         ++app::state.frames;
//     });
//
// The callback is a template parameter, not a std::function: an app that
// passes none pays nothing, and one that passes a lambda with captures pays no
// allocation.
//
// Built into the app itself rather than into dil_support, because the frame
// needs the controls' Theme (the colour behind the system bars, and the
// debug.dil.theme switch), which is generated into the app's own namespace.
// dil_app() adds it.
#pragma once

#include "dil/runtime/dil.h"

#include <type_traits>

// The NDK glue's struct, named only so android() can return it; an app that
// does not call android() never needs the glue's header.
struct android_app;

namespace dil {

class Application
{
public:
    // Made by the host, not by an app: dil_main() is handed one whose platform
    // is already up (the JNI attachment, the accessibility overlay and the
    // settings store on Android; the window class and the settings file on
    // Windows). The app may register image providers, read persisted settings,
    // or do anything else that needs a live platform, and then call run().
    ~Application();

    Application(const Application&)            = delete;
    Application& operator=(const Application&) = delete;

    //-------------------------------------------------------------------------
    // Running
    //-------------------------------------------------------------------------

    // Builds the screen and runs until the app is over (the activity destroyed,
    // the window closed). Returns the process's exit code, 0 for a normal end,
    // so `return app.run<S>();` is the last line of dil_main().
    template <class Screen>
    int run()
    {
        return run_(&create_<Screen>, nullptr, nullptr);
    }

    // The same, calling `per_frame(*this)` at the top of every frame that is
    // drawn -- not on frames that are skipped, because an idle app draws none.
    template <class Screen, class Fn>
    int run(Fn&& per_frame)
    {
        // The callback outlives the call: run_() does not return until the app
        // is over, and a temporary passed here lives to the end of the full
        // expression that called run().
        // An lvalue lambda makes Fn a reference, and a pointer to a reference
        // does not compile: the callable's own type is what invoke_ casts to.
        using F = typename std::remove_reference<Fn>::type;
        return run_(&create_<Screen>, &invoke_<F>, (void*)&per_frame);
    }

    //-------------------------------------------------------------------------
    // What an app may need while it runs
    //-------------------------------------------------------------------------

    // The screen, once run() has built it. Null before that.
    Component* screen() const { return screen_; }

    // The screen as its own type. Undefined before run() has built it, and the
    // caller is trusted about the type -- the runtime is built without RTTI.
    template <class Screen>
    Screen& screen_as() const
    {
        return *static_cast<Screen*>(screen_);
    }

    // The NDK glue's android_app. Android only: null on every other host.
    android_app* android() const { return static_cast<android_app*>(native_); }

    // dp -> px for this display, as the configuration last said.
    float scale() const;

    // The display minus what the system bars and the cutout cover, in pixels.
    Rect safe_area() const;

    // This frame's clock: seconds since the frame before it, and the monotonic
    // time it was built at. Both are what the screen's own animations saw.
    float  dt() const { return dt_; }
    double time() const { return now_; }

    // Frames actually drawn since the app started.
    int frames() const { return frames_; }

    // Draw one more frame, as soon as the loop can. Safe from any thread: from
    // another one it also wakes the loop out of its sleep. Work that changes
    // what a screen shows does not need this -- DIL marks itself dirty -- but
    // a host drawing something of its own over DIL does.
    void request_frame();

    // Ask the activity to finish, the way the Back key does when nothing took
    // it. The loop then unwinds through the usual teardown.
    void quit();

private:
    using Factory = Component* (*)();
    using FrameFn = void (*)(Application&, void*);

    template <class Screen>
    static Component* create_()
    {
        return dil::rooted(new Screen());
    }

    template <class Fn>
    static void invoke_(Application& app, void* fn)
    {
        (*static_cast<Fn*>(fn))(app);
    }

    int run_(Factory create, FrameFn per_frame, void* per_frame_ctx);

    // The loop's own state. Defined here rather than hidden behind a pointer
    // so an Application is one object with no allocation of its own; what it
    // holds is in dil_app.cpp.
    friend struct AppLoop;
    friend struct AppHost;   // the host's entry point makes the Application
    Application() = default;

    // The host's platform handle: the android_app on Android, unused elsewhere.
    void*      native_ = nullptr;
    Component* screen_ = nullptr;

    FrameFn per_frame_     = nullptr;
    void*   per_frame_ctx_ = nullptr;

    float  dt_     = 0.0f;
    double now_    = 0.0;
    int    frames_ = 0;

    // When the app started, for the time-to-first-frame log. Taken in the
    // constructor rather than in run(), so it still covers bringing the
    // platform up -- which is what it covered when this was android_main().
    double started_ms_ = 0.0;

    void* loop_ = nullptr;   // AppLoop*, owned by run_()
};

} // namespace dil

// The app's entry point. Write exactly one of these; the host calls it once the
// platform is up, and its return value is the process's exit code.
int dil_main(dil::Application& app);
