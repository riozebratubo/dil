// Drags from other apps onto a DIL window on Windows: an
// IDropTarget over the window, feeding dil::external_drag_* (dil_drop.cpp).
// Explorer's files arrive as CF_HDROP, text as CF_UNICODETEXT. The OLE drag
// loop calls in on the window's own thread -- the frame thread -- so no
// handing over is needed.
//
// And out of one: an Automatic drag's DragOut becomes an
// IDataObject -- text/plain as CF_UNICODETEXT, text/html as CF_HTML, file URLs
// as CF_HDROP (with "Preferred DropEffect" saying copy, so Explorer copies
// rather than moves), other URLs as UniformResourceLocator(W), image/png as
// "PNG" and any other MIME type as a format registered under its name
// registers its own -- handed to DoDragDrop from the main window's procedure.

#include "dil/support/dil_drop_win32.h"
#include "dil/runtime/dil_local_path.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_log.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

namespace dil {
namespace desktop {
namespace win32 {
namespace {

std::string narrow(const wchar_t* w, int n = -1)
{
    const int len = ::WideCharToMultiByte(CP_UTF8, 0, w, n, nullptr, 0, nullptr, nullptr);
    std::string s((size_t)(len > 0 ? len : 0), '\0');
    if (len > 0)
        ::WideCharToMultiByte(CP_UTF8, 0, w, n, &s[0], len, nullptr, nullptr);
    if (n < 0 && !s.empty() && s.back() == '\0')
        s.pop_back();
    return s;
}

std::wstring widen(const std::string& s)
{
    const int len = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)(len > 0 ? len : 0), L'\0');
    if (len > 0)
        ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], len);
    return w;
}

bool offers(IDataObject* d, CLIPFORMAT cf)
{
    FORMATETC f{ cf, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    return d && d->QueryGetData(&f) == S_OK;
}

std::vector<std::string> files_of(IDataObject* d)
{
    std::vector<std::string> out;
    FORMATETC f{ CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM m{};
    if (!d || d->GetData(&f, &m) != S_OK)
        return out;
    if (HDROP const h = (HDROP)::GlobalLock(m.hGlobal))
    {
        const UINT n = ::DragQueryFileW(h, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; ++i)
        {
            const UINT len = ::DragQueryFileW(h, i, nullptr, 0);
            std::wstring w((size_t)len + 1, L'\0');
            ::DragQueryFileW(h, i, &w[0], len + 1);
            w.resize(len);
            out.push_back(narrow(w.c_str(), (int)w.size()));
        }
        ::GlobalUnlock(m.hGlobal);
    }
    ::ReleaseStgMedium(&m);
    return out;
}

std::string text_of(IDataObject* d)
{
    std::string out;
    FORMATETC f{ CF_UNICODETEXT, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM m{};
    if (!d || d->GetData(&f, &m) != S_OK)
        return out;
    if (const wchar_t* w = (const wchar_t*)::GlobalLock(m.hGlobal))
    {
        // Up to the nul, but never past the block: the program the drag
        // came from need not have ended its text with one.
        const size_t most = ::GlobalSize(m.hGlobal) / sizeof(wchar_t);
        size_t n = 0;
        while (n < most && w[n])
            ++n;
        if (n)
            out = narrow(w, n > (size_t)INT_MAX ? INT_MAX : (int)n);
        ::GlobalUnlock(m.hGlobal);
    }
    ::ReleaseStgMedium(&m);
    return out;
}

// The data object of the drag of ours that is out, while it is: a drag over
// one of our windows that carries it is ours whatever formats it offers.
IDataObject* g_live = nullptr;

// Who hears a drag come over a window and go (set_external_drag_listener).
void (*g_drag_listener)(HWND hwnd, bool over) = nullptr;

class Target final : public IDropTarget
{
public:
    Target(HWND hwnd, const dil::WindowState* window) : hwnd_(hwnd), window_(window) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
    {
        if (riid == IID_IUnknown || riid == IID_IDropTarget)
        {
            *out = static_cast<IDropTarget*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)::InterlockedIncrement(&refs_); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const LONG r = ::InterlockedDecrement(&refs_);
        if (r == 0)
            delete this;
        return (ULONG)r;
    }

    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* d, DWORD keys, POINTL pt, DWORD* effect) override
    {
        ours_    = g_live && d == g_live;
        usable_  = ours_ || offers(d, CF_HDROP) || offers(d, CF_UNICODETEXT);
        allowed_ = *effect & (DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK);
        if (g_drag_listener)
            g_drag_listener(hwnd_, true);
        if (usable_)
        {
            external_drag_actions((int)allowed_, modifiers_of(keys));
            external_drag_enter(at(pt), window_);
        }
        *effect = verdict(pt);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD keys, POINTL pt, DWORD* effect) override
    {
        if (usable_)
        {
            external_drag_actions((int)allowed_, modifiers_of(keys));
            external_drag_move(at(pt), window_);
        }
        *effect = verdict(pt);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override
    {
        if (g_drag_listener)
            g_drag_listener(hwnd_, false);
        if (usable_)
            external_drag_leave();
        usable_ = false;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* d, DWORD keys, POINTL pt, DWORD* effect) override
    {
        *effect = DROPEFFECT_NONE;
        if (g_drag_listener)
            g_drag_listener(hwnd_, false);
        if (!usable_)
            return S_OK;
        usable_ = false;
        external_drag_actions((int)allowed_, modifiers_of(keys));
        const std::vector<std::string> files = files_of(d);
        const std::string              text  = files.empty() ? text_of(d) : std::string();
        if (external_drag_drop(at(pt), files, text, window_))
            *effect = effect_of(external_drag_action());
        return S_OK;
    }

private:
    // The window's client pixels are DIL's screen px.
    Vec2 at(POINTL pt) const
    {
        POINT p{ pt.x, pt.y };
        ::ScreenToClient(hwnd_, &p);
        return Vec2((float)p.x, (float)p.y);
    }
    DWORD verdict(POINTL pt) const
    {
        return usable_ && external_drag_over(at(pt), window_) ? effect_of(external_drag_action()) : DROPEFFECT_NONE;
    }

    // MK_* as modifiers (dil::keys).
    static int modifiers_of(DWORD keys)
    {
        return ((keys & MK_CONTROL) ? 0x04000000 : 0) | ((keys & MK_SHIFT) ? 0x02000000 : 0) |
               ((keys & MK_ALT) ? 0x08000000 : 0);
    }

    // A drop action as the effect told to the program the drag came from.
    // The numbers are OLE's. But another program's files "moved" here are
    // told as copied: the drop lands at our next frame, after DoDragDrop has
    // returned, and a source told MOVE deletes its files then -- before the
    // app could have taken them. The app that accepts MoveAction moves them
    // itself. Our own drag is told what was done (Drag.onDragFinished).
    DWORD effect_of(int action) const
    {
        if (action == MoveAction && !ours_)
            return DROPEFFECT_COPY;
        return (DWORD)action & (DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK);
    }

    HWND                    hwnd_;
    const dil::WindowState* window_;
    LONG                    refs_   = 1;
    bool                    usable_ = false;
    bool                    ours_   = false;
    DWORD                   allowed_ = DROPEFFECT_COPY;
};

//-----------------------------------------------------------------------------
// Out of the app
//-----------------------------------------------------------------------------

HGLOBAL global_of(const void* data, size_t size)
{
    HGLOBAL g = ::GlobalAlloc(GMEM_MOVEABLE, size ? size : 1);
    if (!g)
        return nullptr;
    if (void* p = ::GlobalLock(g))
    {
        if (size)
            memcpy(p, data, size);
        ::GlobalUnlock(g);
    }
    return g;
}

struct Entry
{
    CLIPFORMAT  cf = 0;
    std::string bytes;
};

class DataObject final : public IDataObject
{
public:
    explicit DataObject(std::vector<Entry> entries) : entries_(std::move(entries)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
    {
        if (riid == IID_IUnknown || riid == IID_IDataObject)
        {
            *out = static_cast<IDataObject*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)::InterlockedIncrement(&refs_); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const LONG r = ::InterlockedDecrement(&refs_);
        if (r == 0)
            delete this;
        return (ULONG)r;
    }

    HRESULT STDMETHODCALLTYPE GetData(FORMATETC* f, STGMEDIUM* m) override
    {
        const Entry* e = find(f);
        if (!e)
            return DV_E_FORMATETC;
        m->tymed          = TYMED_HGLOBAL;
        m->hGlobal        = global_of(e->bytes.data(), e->bytes.size());
        m->pUnkForRelease = nullptr;
        return m->hGlobal ? S_OK : E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* f) override { return find(f) ? S_OK : DV_E_FORMATETC; }
    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override
    {
        if (out)
            out->ptd = nullptr;
        return E_NOTIMPL;
    }
    // What the shell keeps on the object while it drags it -- its drag image,
    // what the drop did -- is kept, as it asks.
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC* f, STGMEDIUM* m, BOOL release) override
    {
        if (!f || !m || !(f->tymed & TYMED_HGLOBAL) || m->tymed != TYMED_HGLOBAL)
            return E_NOTIMPL;
        std::string bytes;
        if (const char* p = (const char*)::GlobalLock(m->hGlobal))
        {
            bytes.assign(p, ::GlobalSize(m->hGlobal));
            ::GlobalUnlock(m->hGlobal);
        }
        bool have = false;
        for (Entry& e : entries_)
            if (e.cf == f->cfFormat)
            {
                e.bytes = bytes;
                have    = true;
            }
        if (!have)
            entries_.push_back({ f->cfFormat, bytes });
        if (release)
            ::ReleaseStgMedium(m);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD dir, IEnumFORMATETC** out) override
    {
        if (dir != DATADIR_GET)
            return E_NOTIMPL;
        std::vector<FORMATETC> fs;
        for (const Entry& e : entries_)
            fs.push_back({ e.cf, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL });
        return ::SHCreateStdEnumFmtEtc((UINT)fs.size(), fs.data(), out);
    }
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }

private:
    const Entry* find(const FORMATETC* f) const
    {
        if (!f || !(f->tymed & TYMED_HGLOBAL) || f->dwAspect != DVASPECT_CONTENT)
            return nullptr;
        for (const Entry& e : entries_)
            if (e.cf == f->cfFormat)
                return &e;
        return nullptr;
    }

    std::vector<Entry> entries_;
    LONG               refs_ = 1;
};

class DropSource final : public IDropSource
{
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
    {
        if (riid == IID_IUnknown || riid == IID_IDropSource)
        {
            *out = static_cast<IDropSource*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)::InterlockedIncrement(&refs_); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const LONG r = ::InterlockedDecrement(&refs_);
        if (r == 0)
            delete this;
        return (ULONG)r;
    }
    // Escape cancels; letting go of the button that is dragging drops.
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD keys) override
    {
        if (escape)
            return DRAGDROP_S_CANCEL;
        if (!(keys & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)))
            return DRAGDROP_S_DROP;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }

private:
    LONG refs_ = 1;
};

// The UTF-16 of `s` with its nul, as bytes.
std::string wide_bytes(const std::string& s)
{
    const std::wstring w = widen(s);
    return std::string((const char*)w.c_str(), (w.size() + 1) * sizeof(wchar_t));
}

// CF_HTML: a header of byte offsets into the UTF-8 that follows, the markup
// between <!--StartFragment--> and <!--EndFragment-->.
std::string html_document(const std::string& html)
{
    static const char* const kHead = "Version:0.9\r\nStartHTML:%010d\r\nEndHTML:%010d\r\n"
                                     "StartFragment:%010d\r\nEndFragment:%010d\r\n";
    const std::string pre  = "<html><body>\r\n<!--StartFragment-->";
    const std::string post = "<!--EndFragment-->\r\n</body></html>";
    char head[160];
    const int hl = snprintf(head, sizeof head, kHead, 0, 0, 0, 0);
    const int start_html = hl, start_frag = hl + (int)pre.size();
    const int end_frag = start_frag + (int)html.size(), end_html = end_frag + (int)post.size();
    snprintf(head, sizeof head, kHead, start_html, end_html, start_frag, end_frag);
    return std::string(head) + pre + html + post + std::string(1, '\0');
}

// A file: URL as a Windows path, or "" for any other URL.
std::wstring path_of_url(const std::string& url)
{
    if (url.compare(0, 7, "file://") != 0)
        return std::wstring();
    std::string p;
    p += dil::percent_decoded(url, 7);   // checked escapes (review 2026-11-08)
    // file:///C:/x is C:/x; file://server/share/x is \\server\share\x; and
    // file://localhost/C:/x is the first.
    if (p.compare(0, 10, "localhost/") == 0)
        p.erase(0, 9);
    if (!p.empty() && p[0] == '/')
        p.erase(0, (p.size() > 2 && p[2] == ':') ? 1 : 0);
    else
        p = "//" + p;
    for (char& c : p)
        if (c == '/')
            c = '\\';
    return widen(p);
}

std::vector<Entry> entries_for(const dil::DragOut& out)
{
    std::vector<Entry>       es;
    std::vector<std::string> urls = out.urls;
    auto reg = [](const char* name) { return (CLIPFORMAT)::RegisterClipboardFormatA(name); };
    for (const auto& kv : out.data)
    {
        const std::string& mime = kv.first;
        if (mime == "text/plain")
            es.push_back({ CF_UNICODETEXT, wide_bytes(kv.second) });
        else if (mime == "text/html")
            es.push_back({ reg("HTML Format"), html_document(kv.second) });
        else if (mime == "image/png")
            es.push_back({ reg("PNG"), kv.second });
        else
        {
            es.push_back({ (CLIPFORMAT)::RegisterClipboardFormatW(widen(mime).c_str()), kv.second });
            if (mime == "text/uri-list")   // its lines are URLs too
            {
                size_t at = 0;
                while (at < kv.second.size())
                {
                    size_t end = kv.second.find('\n', at);
                    if (end == std::string::npos)
                        end = kv.second.size();
                    std::string line = kv.second.substr(at, end - at);
                    at = end + 1;
                    if (!line.empty() && line.back() == '\r')
                        line.pop_back();
                    if (!line.empty() && line[0] != '#')
                        urls.push_back(line);
                }
            }
        }
    }

    // Files as Explorer drops them: DROPFILES, the wide paths each ended by a
    // nul, then one more; any other URL as a browser's link.
    std::wstring all;
    std::string  link;
    for (const std::string& u : urls)
    {
        const std::wstring p = path_of_url(u);
        if (!p.empty())
            all += p + L'\0';
        else if (link.empty())
            link = u;
    }
    if (!all.empty())
    {
        all += L'\0';
        std::string buf(sizeof(DROPFILES) + all.size() * sizeof(wchar_t), '\0');
        DROPFILES* df = (DROPFILES*)&buf[0];
        df->pFiles    = sizeof(DROPFILES);
        df->fWide     = TRUE;
        memcpy(&buf[sizeof(DROPFILES)], all.data(), all.size() * sizeof(wchar_t));
        es.push_back({ CF_HDROP, buf });
        const DWORD copy = DROPEFFECT_COPY;
        es.push_back({ reg("Preferred DropEffect"), std::string((const char*)&copy, sizeof copy) });
    }
    if (!link.empty())
    {
        es.push_back({ reg("UniformResourceLocatorW"), wide_bytes(link) });
        es.push_back({ reg("UniformResourceLocator"), link + std::string(1, '\0') });
    }
    return es;
}

// The drag the runtime handed over, waiting for the main window to run it.
HWND          g_main    = nullptr;
dil::DragOut  g_out;
bool          g_waiting = false;

// An app's own drag, waiting the same way (run_modal_drag), and the app's
// own drop targets (set_drop_target_maker).
void (*g_modal)(void*) = nullptr;
void* g_modal_ctx      = nullptr;
DropTargetMaker g_maker = nullptr;

bool post_drag_out(const dil::DragOut& out)
{
    if (!g_main || !::IsWindow(g_main))
        return false;
    g_out     = out;
    g_waiting = true;
    return ::PostMessageW(g_main, drag_out_message(), 0, 0) != 0;
}

} // namespace

UINT drag_out_message()
{
    static const UINT m = ::RegisterWindowMessageW(L"dil.drag-out");
    return m;
}

void set_drop_target_maker(DropTargetMaker make)
{
    g_maker = make;
}

bool run_modal_drag(void (*run)(void* ctx), void* ctx)
{
    if (!g_main || !::IsWindow(g_main) || !run)
        return false;
    g_modal     = run;
    g_modal_ctx = ctx;
    return ::PostMessageW(g_main, drag_out_message(), 0, 0) != 0;
}

void run_drag_out()
{
    if (g_modal)
    {
        void (*run)(void*) = g_modal;
        void* ctx          = g_modal_ctx;
        g_modal            = nullptr;
        g_modal_ctx        = nullptr;
        run(ctx);
        if (!g_waiting)
            return;
    }
    if (!g_waiting)
        return;
    g_waiting = false;
    dil::DragOut out = std::move(g_out);
    g_out            = dil::DragOut();
    // Let go already -- a flick shorter than a frame: there is nothing to drag
    // out, and DoDragDrop would drop it where the pointer happens to be.
    const bool held = (::GetAsyncKeyState(VK_LBUTTON) | ::GetAsyncKeyState(VK_RBUTTON) |
                       ::GetAsyncKeyState(VK_MBUTTON)) & 0x8000;
    bool  dropped = false;
    DWORD done    = DROPEFFECT_NONE;
    if (held)
    {
        DataObject* const data = new DataObject(entries_for(out));
        DropSource* const src  = new DropSource();
        g_live       = data;
        DWORD effect = DROPEFFECT_NONE;
        // What the drag allows (Drag.supportedActions; the numbers are OLE's).
        DWORD ok = (DWORD)out.supported & (DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK);
        if (!ok)
            ok = DROPEFFECT_COPY;
        const HRESULT hr = ::DoDragDrop(data, src, ok, &effect);
        g_live  = nullptr;
        dropped = hr == DRAGDROP_S_DROP && effect != DROPEFFECT_NONE;
        done    = dropped ? (effect & (DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK)) : DROPEFFECT_NONE;
        data->Release();
        src->Release();
    }
    if (out.ended_action)
        out.ended_action((int)done);
    else if (out.ended)
        out.ended(dropped);
}

bool install_drop_target(HWND hwnd, const dil::WindowState* window)
{
    // OLE drag and drop wants a single-threaded apartment on the window's
    // thread; a thread something already made multithreaded gets no drops.
    const HRESULT ole = ::OleInitialize(nullptr);
    if (FAILED(ole))
    {
        dil::log_warning("dil", "drop: OleInitialize failed (0x%08lx): no drops from other apps", (unsigned long)ole);
        return false;
    }
    // The app's own target (Files: the shell's drop targets), or DIL's.
    IDropTarget* const t = g_maker ? g_maker(hwnd, window) : new Target(hwnd, window);
    if (!t)
        return false;
    const HRESULT hr = ::RegisterDragDrop(hwnd, t);
    t->Release();   // the registration holds its own reference
    if (FAILED(hr))
    {
        dil::log_warning("dil", "drop: RegisterDragDrop failed (0x%08lx)", (unsigned long)hr);
        return false;
    }
    // The app's own window carries Automatic drags out, too.
    if (!window && !g_main)
    {
        g_main = hwnd;
        dil::set_drag_out_host(&post_drag_out);
    }
    return true;
}

void set_external_drag_listener(void (*listener)(HWND hwnd, bool over))
{
    g_drag_listener = listener;
}

void remove_drop_target(HWND hwnd)
{
    ::RevokeDragDrop(hwnd);
    if (hwnd == g_main)
    {
        g_main = nullptr;
        dil::set_drag_out_host(nullptr);
    }
}

} // namespace win32
} // namespace desktop
} // namespace dil
