// qt2dil's signals against Qt's connection lifetimes (dil/convert/qt2dil_compat.h,
// the header every converted project includes), review 2026-11-04: a
// connection whose receiver or context object is an Object that was
// destroyed is not called any more -- before, the listener kept a raw pointer
// and called into the destroyed object (a page closed while a longer-lived
// service still emitted). Other listeners, and ones on objects that are not
// Objects, are called as before. Also from the same review: QPointer goes
// null with its Object, and QFile::open(ReadWrite) no longer truncates.
//
//   .\dil\convert\compat-tests\compat-variant-test.ps1   (builds and runs this too)
#include "dil_compat.h"

#include <cstdio>

// No frame loop here: what qt2dil's Signal (dil::Signal) would hand to the frame thread -- an emit from
// another thread, a queued call -- runs at once. A converted app links the runtime's own.
namespace dil {
void post(std::function<void()> fn) { fn(); }
} // namespace dil

namespace {

int g_failed = 0;

void expect(bool ok, const char* what)
{
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_failed;
}

struct Service : dil_compat::Object
{
    dil_compat::Signal<int> changed;
};

struct Page : dil_compat::Object
{
    int  heard = 0;
    int* log   = nullptr;   // outlives the page: what it heard, read after it is gone
    void on_changed(int v)
    {
        heard += v;
        if (log)
            *log += v;
    }
};

struct Plain   // not an Object: nothing to watch, connected as before
{
    int  heard = 0;
    void on_changed(int v) { heard += v; }
};

} // namespace

int main()
{
    {
        Service svc;
        int     log  = 0;
        Page*   page = new Page;
        page->log    = &log;
        dil_compat::connect(svc.changed, page, &Page::on_changed);
        svc.changed(1);
        expect(page->heard == 1, "a member slot is called while its receiver lives");
        delete page;
        svc.changed(10);
        expect(log == 1, "not once its receiver is destroyed");
        expect(!svc.changed.connected(), "and the connection is dropped");
    }
    {
        Service svc;
        int     calls = 0;
        Page*   ctx   = new Page;
        dil_compat::connect(svc.changed, ctx, [&calls](int) { ++calls; });
        svc.changed(1);
        delete ctx;
        svc.changed(1);
        expect(calls == 1, "a lambda with a context object stops with the context");
    }
    {
        // A listener that destroys another listener's receiver in the same emission.
        Service svc;
        int     log_b = 0;
        Page*   b     = new Page;
        b->log        = &log_b;
        dil_compat::connect(svc.changed, [&b](int) {
            delete b;
            b = nullptr;
        });
        dil_compat::connect(svc.changed, b, &Page::on_changed);
        svc.changed(5);
        expect(b == nullptr && log_b == 0, "a receiver destroyed earlier in the same emission is skipped");
    }
    {
        // A listener that destroys the sender, mid-emission: nothing touches it after.
        Service* svc   = new Service;
        int      calls = 0;
        dil_compat::connect(svc->changed, [&](int) {
            ++calls;
            delete svc;
        });
        svc->changed(1);
        expect(calls == 1, "a listener may destroy the sender while it is being called");
    }
    {
        Service svc;
        Plain   p;
        Page    page;
        int     plain_calls = 0;
        dil_compat::connect(svc.changed, &p, &Plain::on_changed);
        dil_compat::connect(svc.changed, &p, [&plain_calls](int) { ++plain_calls; });
        dil_compat::connect(svc.changed, &page, &Page::on_changed);
        svc.changed(2);
        svc.changed(3);
        expect(p.heard == 5 && plain_calls == 2 && page.heard == 5, "a live receiver, an Object or not, hears every emit");
    }
    {
        // QPointer is null once its Object is destroyed (it kept the dangling pointer).
        Page*                 page = new Page;
        dil_compat::Pointer<Page> p(page);
        expect(p && p.data() == page, "QPointer: the object while it lives");
        delete page;
        expect(!p && p.isNull() && p.data() == nullptr, "QPointer: null once it is destroyed");
        Plain                  plain;
        dil_compat::Pointer<Plain> q(&plain);
        expect(q.data() == &plain, "QPointer to what is not an Object: a plain pointer");
    }
    {
        // QFile::open: ReadWrite keeps the file (it truncated it), WriteOnly truncates, Append appends, and
        // readLine() gives the last line without a '\n' it did not have.
        namespace fs = std::filesystem;
        const std::string path = (fs::temp_directory_path() / "qt2dil-compat-file-test.txt").string();
        std::error_code   ec;
        fs::remove(path, ec);
        dil_compat::File f(path);
        expect(f.open(dil_compat::IODevice::ReadWrite), "ReadWrite makes a file that is not there");
        f.write(std::string("one\ntwo"));
        f.close();
        expect(f.open(dil_compat::IODevice::ReadWrite) && f.readAll() == "one\ntwo", "ReadWrite keeps what is there");
        f.close();
        f.open(dil_compat::IODevice::Append);
        f.write(std::string("!"));
        f.close();
        f.open(dil_compat::IODevice::ReadOnly);
        const std::string l1 = f.readLine(), l2 = f.readLine();
        expect(l1 == "one\n" && l2 == "two!", "Append writes at the end; the last line has no '\\n' added");
        f.close();
        f.open(dil_compat::IODevice::WriteOnly);
        f.close();
        expect(f.size() == 0, "WriteOnly truncates");
        fs::remove(path, ec);
    }
    std::printf("%s\n", g_failed ? "FAILED" : "all passed");
    return g_failed ? 1 : 0;
}
