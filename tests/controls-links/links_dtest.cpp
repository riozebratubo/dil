// Links, shares and other apps' drops -- links_element.dil
// driven headless through dil::test::Screen<T>, the platform's half
// (dil/platform/dil_inbound.cpp, dil_drop.cpp's external drag) called the way
// the hosts call it.
//
//   .\tests\controls-links\links-test.ps1

#include "links_element.dil.h"
#include "theme.dil.h"

#include "dil/platform/dil_inbound.h"
#include "dil/runtime/dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;
namespace platform = dil::platform;

// Screen<T> lays out at ScreenOptions::scale px per dp.
const float kScale = dil::test::ScreenOptions{}.scale;

// The generated table a LINKS build has (gen/dil_links.cpp).
namespace dil {
namespace platform {
void install_links()
{
    static const char* const kSchemes[] = { "dillinks", "Other+Scheme" };
    set_link_schemes(kSchemes, 2);
}
} // namespace platform
} // namespace dil

DIL_TEST(Links, schemes_tell_links_from_files)
{
    platform::install_links();
    VERIFY(platform::is_link("dillinks://item/42"));
    VERIFY(platform::is_link("DILLINKS:item"));
    VERIFY(platform::is_link("other+scheme:x"));
    VERIFY(!platform::is_link("C:\\Users\\a.txt"));
    VERIFY(!platform::is_link("https://example.com/links"));
    VERIFY(!platform::is_link("notes.txt"));
    VERIFY(!platform::is_link(""));
}

// Must run first among the screens: the launch link is once per process.
DIL_TEST(Links, the_launch_link_waits_for_the_screen)
{
    // What a host does before dil_main(): nobody is listening yet.
    platform::deliver_link("dillinks://start", true);
    COMPARE(platform::launch_url(), std::string("dillinks://start"));

    Screen<ui::LinksElement> s;
    s.frames(2);
    COMPARE(s->linkHits(), 1);
    COMPARE(s->links(), std::string("dillinks://start;"));
    COMPARE(s.find("#launch").text(), std::string("dillinks://start"));

    // One arriving while it runs.
    platform::deliver_link("dillinks://item/42");
    s.frames(1);
    COMPARE(s->linkHits(), 2);
    COMPARE(s.find("#last").text(), std::string("dillinks://item/42 2 0"));
    // A later link is not the launch one.
    COMPARE(platform::launch_url(), std::string("dillinks://start"));
}

DIL_TEST(Links, a_share_arrives_with_its_files)
{
    Screen<ui::LinksElement> s;
    s.frames(2);
    platform::Shared x;
    x.text       = "look at this";
    x.subject    = "subj";
    x.files      = { "/cache/dil_shared/1/a.jpg", "/cache/dil_shared/1/b.pdf" };
    x.mime_types = { "image/jpeg", "application/pdf" };
    platform::deliver_shared(x);
    s.frames(1);
    COMPARE(s->shareHits(), 1);
    COMPARE(s->shareText(), std::string("look at this"));
    COMPARE(s->shareFiles(), std::string("/cache/dil_shared/1/a.jpg|/cache/dil_shared/1/b.pdf"));
    COMPARE(s->shareTypes(), std::string("image/jpeg|application/pdf"));
    // lastFiles, a list property of a native object, polled whole.
    VERIFY2(s.find("#last").text().find(" 2") != std::string::npos, s.find("#last").text());
}

DIL_TEST(Links, a_screen_gone_hears_nothing)
{
    {
        Screen<ui::LinksElement> s;
        s.frames(2);
    }
    // The listener the destroyed element left must not be called.
    platform::deliver_link("dillinks://after");
    platform::Shared x;
    x.text = "late";
    platform::deliver_shared(x);
    Screen<ui::LinksElement> s2;
    s2.frames(2);
    // Delivered to a listener while one existed? No: the first screen's was
    // removed, so both waited for the next one.
    COMPARE(s2->linkHits(), 1);
    COMPARE(s2->links(), std::string("dillinks://after;"));
    COMPARE(s2->shareText(), std::string("late"));
}

// A listener another one removed while a link or a share was being handed out
// is not called with it: it was, from the copy being delivered from, whatever
// its owner had become meanwhile (review 2026-11-05e).
DIL_TEST(Links, a_listener_removed_by_another_hears_nothing_more)
{
    int second_links = 0, second_shares = 0;
    int second_link = 0, second_share = 0;
    const int first_link = platform::add_link_listener([&](const std::string&) {
        platform::remove_link_listener(second_link);
    });
    second_link = platform::add_link_listener([&](const std::string&) { ++second_links; });
    const int first_share = platform::add_share_listener([&](const platform::Shared&) {
        platform::remove_share_listener(second_share);
    });
    second_share = platform::add_share_listener([&](const platform::Shared&) { ++second_shares; });

    platform::deliver_link("dillinks://removed");
    platform::Shared x;
    x.text = "removed";
    platform::deliver_shared(x);
    COMPARE(second_links, 0);
    COMPARE(second_shares, 0);

    platform::remove_link_listener(first_link);
    platform::remove_share_listener(first_share);
}

namespace {
// A stand-in for two Window elements, told apart by the item: the dragged one
// is the only one with a Drag attached. Compared, never followed.
const dil::WindowState* const kWindowA = reinterpret_cast<const dil::WindowState*>(0x1000);
const dil::WindowState* const kWindowB = reinterpret_cast<const dil::WindowState*>(0x2000);
const dil::WindowState* all_in_a(const dil::Item*) { return kWindowA; }
const dil::WindowState* chip_in_a(const dil::Item* it) { return it->drag ? kWindowA : kWindowB; }
} // namespace

// An in-app drag lands in the window it is shown in. A Window's own DropAreas
// were never found (the search looked only in the app's own window), and an
// area in another window at the same place said it held the drag.
DIL_TEST(Links, an_in_app_drag_stays_in_its_window)
{
    // Put back however this test ends: a failed check returns from it.
    struct Restore
    {
        dil::WindowOfHook was = dil::window_of_hook();
        ~Restore() { dil::set_window_of_hook(was); }
    } restore;
    {
        dil::set_window_of_hook(&all_in_a);
        Screen<ui::LinksElement> s;
        s->set_chipDragging(true);
        s.frames(2);
        VERIFY(s->keyedOver());
        s.call(&ui::LinksElement::fn_dropChip);
        s.frames(2);
        COMPARE(s->keyedHits(), 1);
    }
    {
        dil::set_window_of_hook(&chip_in_a);
        Screen<ui::LinksElement> s;
        s->set_chipDragging(true);
        s.frames(2);
        VERIFY(!s->keyedOver());
        s.call(&ui::LinksElement::fn_dropChip);
        s.frames(2);
        COMPARE(s->keyedHits(), 0);
    }
}

// A DropArea inside something hidden takes no drop: it keeps its own `visible`
// and the frame it last had, so only what holds it can say it is not shown.
DIL_TEST(Links, a_hidden_drop_area_takes_no_drop)
{
    Screen<ui::LinksElement> s;
    s->set_hiddenShown(true);
    s.frames(2);
    s->set_hiddenShown(false);
    s.frames(2);
    s->set_chipDragging(true);
    s.frames(2);
    s.call(&ui::LinksElement::fn_dropChip);
    s.frames(2);
    COMPARE(s->hiddenHits(), 0);
    COMPARE(s->keyedHits(), 1);
}

DIL_TEST(Links, another_apps_drag_lands_on_an_area_without_keys)
{
    Screen<ui::LinksElement> s;
    s.frames(2);
    const dil::Vec2 over_any((200 * kScale), (200 * kScale));
    const dil::Vec2 over_keyed((200 * kScale), (450 * kScale));
    const dil::Vec2 over_none((200 * kScale), (50 * kScale));

    dil::external_drag_enter(over_none);
    s.frames(1);
    VERIFY(dil::external_drag_active());
    VERIFY(!s->anyOver());
    VERIFY(!dil::external_drag_over(over_none));
    VERIFY(!dil::external_drag_over(over_keyed));   // it asks for keys: not another app's
    VERIFY(dil::external_drag_over(over_any));

    dil::external_drag_move(over_any);
    s.frames(1);
    VERIFY(s->anyOver());
    VERIFY(!s->keyedOver());

    dil::external_drag_move(over_keyed);
    s.frames(1);
    VERIFY(!s->anyOver());
    VERIFY(!s->keyedOver());

    dil::external_drag_move(over_any);
    s.frames(1);
    VERIFY(dil::external_drag_drop(over_any, { "C:\\a.txt", "C:\\b c.png" }, ""));
    s.frames(1);
    COMPARE(s->dropHits(), 1);
    COMPARE(s->dropFiles(), std::string("C:\\a.txt|C:\\b c.png"));
    COMPARE(s->dropText(), std::string(""));
    VERIFY(!s->anyOver());
    VERIFY(!dil::external_drag_active());

    // Text, then a drop where nothing takes it, then one that leaves.
    dil::external_drag_enter(over_any);
    s.frames(1);
    VERIFY(dil::external_drag_drop(over_any, {}, "hello"));
    s.frames(1);
    COMPARE(s->dropHits(), 2);
    COMPARE(s->dropText(), std::string("hello"));

    dil::external_drag_enter(over_keyed);
    VERIFY(!dil::external_drag_drop(over_keyed, { "x" }, ""));
    s.frames(1);
    COMPARE(s->keyedHits(), 0);
    COMPARE(s->dropHits(), 2);

    dil::external_drag_enter(over_any);
    s.frames(1);
    VERIFY(s->anyOver());
    dil::external_drag_leave();
    s.frames(1);
    VERIFY(!s->anyOver());
    COMPARE(s->dropHits(), 2);
}

//-----------------------------------------------------------------------------
// The clipboard beyond text (C5), over a fake platform half: the test never
// touches the real clipboard.
//-----------------------------------------------------------------------------

#include "dil/runtime/dil_clipboard_rich.h"
#include "dil/runtime/dil_encode.h"
#include "dil/runtime/dil_png.h"

#include <filesystem>
#include <fstream>

namespace {

struct FakeClip
{
    std::vector<uint8_t>     png;     // as a platform that keeps PNG holds it
    std::vector<uint8_t>     rgba;    // ...or one that keeps only pixels
    int                      w = 0, h = 0;
    std::vector<std::string> files;
    int                      reads = 0;
} g_clip;

std::string g_clip_text;
bool fake_read(std::string& out) { out = g_clip_text; return true; }
void fake_write(const char* t) { g_clip_text = t; }

std::vector<uint8_t> slurp(const std::string& p)
{
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

} // namespace

namespace dil {
namespace platform {
namespace clip {
bool has_image() { return !g_clip.png.empty() || !g_clip.rgba.empty(); }
bool read_image(std::vector<uint8_t>& bytes, bool& rgba, int& w, int& h)
{
    ++g_clip.reads;
    if (!g_clip.png.empty())
    {
        bytes = g_clip.png;
        rgba  = false;
        return true;
    }
    if (g_clip.rgba.empty())
        return false;
    bytes = g_clip.rgba;
    rgba  = true;
    w     = g_clip.w;
    h     = g_clip.h;
    return true;
}
bool write_image(const std::string&, const std::vector<uint8_t>& file, const std::vector<uint8_t>& pixels, int w, int h)
{
    g_clip.png  = file;
    g_clip.rgba = pixels;
    g_clip.w    = w;
    g_clip.h    = h;
    return true;
}
bool read_files(std::vector<std::string>& paths)
{
    paths = g_clip.files;
    return true;
}
bool write_files(const std::vector<std::string>& paths)
{
    g_clip.files = paths;
    return true;
}
} // namespace clip
} // namespace platform
} // namespace dil

DIL_TEST(Links, the_clipboard_carries_a_picture_and_files)
{
    dil::clipboard::set_hooks(&fake_read, &fake_write);
    const std::string dir = std::filesystem::absolute("build/dil-links/clip").generic_string();
    std::filesystem::create_directories(dir);

    // A 3x2 picture with alpha, as a PNG file.
    const uint8_t px[3 * 2 * 4] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255,
                                    10, 20, 30, 128, 200, 200, 200, 0, 1, 2, 3, 4 };
    const std::string src = dir + "/src.png";
    VERIFY(dil::write_image_file(src, px, 3, 2));

    Screen<ui::LinksElement> s;
    s.frames(2);
    VERIFY(!s->hasPic());
    COMPARE(s->pic(), std::string(""));
    COMPARE(s->fileCount(), 0);

    VERIFY(s->fn_copyImage(dil::Ctx{}, src));
    s.frames(2);
    VERIFY(s->hasPic());
    VERIFY2(s->pic().rfind("image://clipboard/", 0) == 0, s->pic());
    // The Image showing it decoded the clipboard's picture.
    VERIFY2(g_clip.reads > 0, "image://clipboard was never read");

    // Saved as the platform had it (PNG to .png), and through pixels to .jpg.
    VERIFY(s->fn_savePic(dil::Ctx{}, dir + "/out.png"));
    VERIFY(slurp(dir + "/out.png") == slurp(src));
    VERIFY(s->fn_savePic(dil::Ctx{}, dir + "/out.jpg"));
    const std::vector<uint8_t> jpg = slurp(dir + "/out.jpg");
    VERIFY(jpg.size() > 4 && jpg[0] == 0xFF && jpg[1] == 0xD8);

    // A platform with only pixels (a Windows DIB): saved as PNG, the same pixels.
    g_clip.png.clear();
    VERIFY(s->fn_savePic(dil::Ctx{}, dir + "/fromdib.png"));
    std::vector<uint8_t> back;
    int w = 0, h = 0;
    std::string err;
    const std::vector<uint8_t> b = slurp(dir + "/fromdib.png");
    VERIFY(dil::decode_png(b.data(), b.size(), back, w, h, err));
    COMPARE(w, 3);
    COMPARE(h, 2);
    VERIFY(memcmp(back.data(), px, sizeof px) == 0);
    VERIFY(!s->fn_savePic(dil::Ctx{}, dir + "/out.bmp"));   // neither .png nor .jpg

    // A new picture is a new name: the Image does not keep the old one.
    const std::string first = s->pic();
    VERIFY(s->fn_copyImage(dil::Ctx{}, src));
    s.frames(1);
    VERIFY(s->pic() != first);
    VERIFY(!s->fn_copyImage(dil::Ctx{}, dir + "/missing.png"));

    // Files.
    VERIFY(s->fn_copyFiles(dil::Ctx{}, "C:\\a.txt", "C:\\b.txt"));
    s.frames(1);
    COMPARE(s->fileCount(), 2);
    COMPARE(s->firstFile(), std::string("C:\\a.txt"));
}

#if defined(_WIN32)
//-----------------------------------------------------------------------------
// The Windows drop target (dil/support/dil_drop_win32.cpp), called as OLE's
// drag loop calls it -- from a data object Explorer would hand over -- without
// moving the real mouse.
//-----------------------------------------------------------------------------

#include "dil/support/dil_drop_win32.h"

#include <ole2.h>
#include <shlobj.h>

namespace {

// CF_HDROP and CF_UNICODETEXT, what Explorer and a text editor offer.
class FakeData final : public IDataObject
{
public:
    std::vector<std::wstring> files;
    std::wstring              text;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
    {
        if (riid == IID_IUnknown || riid == IID_IDataObject)
        {
            *out = this;
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* f) override
    {
        if (f->cfFormat == CF_HDROP && !files.empty())
            return S_OK;
        if (f->cfFormat == CF_UNICODETEXT && !text.empty())
            return S_OK;
        return DV_E_FORMATETC;
    }
    HRESULT STDMETHODCALLTYPE GetData(FORMATETC* f, STGMEDIUM* m) override
    {
        if (QueryGetData(f) != S_OK)
            return DV_E_FORMATETC;
        HGLOBAL h = nullptr;
        if (f->cfFormat == CF_HDROP)
        {
            size_t chars = 1;
            for (const std::wstring& p : files)
                chars += p.size() + 1;
            h = ::GlobalAlloc(GHND, sizeof(DROPFILES) + chars * sizeof(wchar_t));
            DROPFILES* d = (DROPFILES*)::GlobalLock(h);
            d->pFiles = sizeof(DROPFILES);
            d->fWide  = TRUE;
            wchar_t* w = (wchar_t*)((char*)d + sizeof(DROPFILES));
            for (const std::wstring& p : files)
            {
                memcpy(w, p.c_str(), (p.size() + 1) * sizeof(wchar_t));
                w += p.size() + 1;
            }
            *w = 0;
            ::GlobalUnlock(h);
        }
        else
        {
            h = ::GlobalAlloc(GHND, (text.size() + 1) * sizeof(wchar_t));
            memcpy(::GlobalLock(h), text.c_str(), (text.size() + 1) * sizeof(wchar_t));
            ::GlobalUnlock(h);
        }
        m->tymed          = TYMED_HGLOBAL;
        m->hGlobal        = h;
        m->pUnkForRelease = nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* o) override
    {
        o->ptd = nullptr;
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD, IEnumFORMATETC**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override { return E_NOTIMPL; }
};

} // namespace

DIL_TEST(Links, the_windows_drop_target_takes_explorers_files_and_text)
{
    // A borderless window at the screen's corner: its client pixels are the
    // screen's, which are the test screen's px.
    HWND hwnd = ::CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"drop", WS_POPUP, 0, 0, 1200, 2400, nullptr,
                                  nullptr, ::GetModuleHandleW(nullptr), nullptr);
    VERIFY(hwnd != nullptr);
    VERIFY(dil::desktop::win32::install_drop_target(hwnd));
    // OLE keeps the registered target on the window; in-process it is the object itself.
    IDropTarget* t = (IDropTarget*)::GetPropW(hwnd, L"OleDropTargetInterface");
    VERIFY2(t != nullptr, "no OleDropTargetInterface on the window");

    Screen<ui::LinksElement> s;
    s.frames(2);
    const POINTL over_any{ (LONG)(200 * kScale), (LONG)(200 * kScale) };
    const POINTL over_keyed{ (LONG)(200 * kScale), (LONG)(450 * kScale) };

    FakeData files;
    files.files = { L"C:\\dil\\photo one.jpg", L"C:\\dil\\\x00e9t\x00e9.txt" };
    DWORD effect = DROPEFFECT_COPY;
    COMPARE((int)t->DragEnter(&files, 0, over_keyed, &effect), (int)S_OK);
    COMPARE((int)effect, (int)DROPEFFECT_NONE);   // the keyed area does not take it
    s.frames(1);
    VERIFY(!s->anyOver());

    effect = DROPEFFECT_COPY;
    t->DragOver(0, over_any, &effect);
    COMPARE((int)effect, (int)DROPEFFECT_COPY);
    s.frames(1);
    VERIFY(s->anyOver());

    effect = DROPEFFECT_COPY;
    t->Drop(&files, 0, over_any, &effect);
    COMPARE((int)effect, (int)DROPEFFECT_COPY);
    s.frames(1);
    COMPARE(s->dropFiles(), std::string("C:\\dil\\photo one.jpg|C:\\dil\\\xc3\xa9t\xc3\xa9.txt"));
    VERIFY(!s->anyOver());

    FakeData text;
    text.text = L"dragged \x2014 text";
    effect = DROPEFFECT_COPY;
    t->DragEnter(&text, 0, over_any, &effect);
    t->Drop(&text, 0, over_any, &effect);
    s.frames(1);
    COMPARE(s->dropText(), std::string("dragged \xe2\x80\x94 text"));

    // Leaving takes the hover away; a drop nothing takes is refused.
    effect = DROPEFFECT_COPY;
    t->DragEnter(&files, 0, over_any, &effect);
    s.frames(1);
    VERIFY(s->anyOver());
    t->DragLeave();
    s.frames(1);
    VERIFY(!s->anyOver());
    const int hits = s->dropHits();
    effect = DROPEFFECT_COPY;
    t->DragEnter(&files, 0, over_keyed, &effect);
    t->Drop(&files, 0, over_keyed, &effect);
    COMPARE((int)effect, (int)DROPEFFECT_NONE);
    s.frames(1);
    COMPARE(s->dropHits(), hits);

    dil::desktop::win32::remove_drop_target(hwnd);
    ::DestroyWindow(hwnd);
}
#endif

int main(int argc, char** argv) { return dil::test::run(argc, argv); }
