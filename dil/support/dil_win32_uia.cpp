#include "dil/support/dil_win32_uia.h"

// Built only for an app with ACCESSIBILITY (the header has the no-ops otherwise);
// the preview compiles it either way.
#if defined(_WIN32) && DIL_ACCESSIBILITY

#include <oleauto.h>
#include <uiautomation.h>
#include <wrl.h>

#include <atomic>
#include <mutex>
#include <string>
#include <unordered_map>

#include "dil/runtime/dil_a11y.h"
#include "dil/runtime/dil_input.h"

#ifdef _MSC_VER
#pragma comment(lib, "uiautomationcore.lib")
#pragma comment(lib, "oleaut32.lib")
#endif

using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Make;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

namespace dil {
namespace desktop {
namespace win32 {
namespace uia {

namespace {

//-----------------------------------------------------------------------------
// The snapshot the frame thread publishes and UIA's threads read
//-----------------------------------------------------------------------------

struct Shared
{
    std::mutex              mu;
    std::vector<a11y::Node> nodes;
    // Each node's element id, beside it: what a provider is bound to (review
    // 2026-11-21b B1). An index alone went to another node when the tree
    // changed above it, and a provider Narrator held read -- and tapped -- that one.
    std::vector<int>        ids;
    std::vector<int>        top;   // nodes with no parent
    int                     focused = -1;
    HWND                    hwnd    = nullptr;
    std::wstring            title;
    std::vector<Vec2>       taps;
    // Sliders Narrator moved to: given the keyboard focus on the frame thread
    // (input::adjust with no step), so the arrow keys that follow step them.
    std::vector<const void*> focus_items;
    std::atomic<bool>       asked{ false };   // a client has asked for the tree
};

class RootProv;

// One window UIA describes: the main one, or a Window element's own.
// Never freed once made -- a closed window's is left dead,
// hwnd null and empty -- so a provider a client still holds never dangles.
struct Win
{
    Shared           s;
    ComPtr<RootProv> root;
    // The frame thread's own: the focus last published, the tree dil::a11y
    // rebuilds into (it remembers panes by it), and the element id each item
    // was given. s.nodes is what was published -- only this thread writes it,
    // so this thread reads it without the lock.
    int                     last_focus = -1;
    std::vector<a11y::Node> work;
    std::unordered_map<const void*, int> id_of;
    int                     next_id = 1;
};

std::mutex& wins_mu()
{
    static std::mutex m;
    return m;
}

std::vector<Win*>& wins()
{
    static std::vector<Win*> v;
    return v;
}

Win* win_of(HWND hwnd)
{
    std::lock_guard<std::mutex> hold(wins_mu());
    for (Win* w : wins())
        if (w->s.hwnd == hwnd)
            return w;
    return nullptr;
}

// The main window: the first attached, while it lives.
Win* main_win()
{
    std::lock_guard<std::mutex> hold(wins_mu());
    for (Win* w : wins())
        if (w->s.hwnd)
            return w;
    return nullptr;
}

std::wstring widen(const std::string& s)
{
    if (s.empty())
        return std::wstring();
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)(n > 0 ? n : 0), L'\0');
    if (n > 0)
        ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

// The control type UIA reports for a role.
int control_type(AccessibleRole role)
{
    using R = AccessibleRole;
    switch (role)
    {
    case R::Button:       return UIA_ButtonControlTypeId;
    case R::CheckBox:     return UIA_CheckBoxControlTypeId;
    case R::RadioButton:  return UIA_RadioButtonControlTypeId;
    case R::Switch:       return UIA_ButtonControlTypeId;   // toggled, as Windows' own switch is
    case R::StaticText:   return UIA_TextControlTypeId;
    case R::EditableText: return UIA_EditControlTypeId;
    case R::Image:        return UIA_ImageControlTypeId;
    case R::Slider:       return UIA_SliderControlTypeId;
    case R::ProgressBar:  return UIA_ProgressBarControlTypeId;
    case R::ComboBox:     return UIA_ComboBoxControlTypeId;
    case R::Link:         return UIA_HyperlinkControlTypeId;
    case R::Header:       return UIA_HeaderControlTypeId;
    case R::ListItem:     return UIA_ListItemControlTypeId;
    case R::AlertMessage: return UIA_TextControlTypeId;
    case R::PageTab:      return UIA_TabItemControlTypeId;
    case R::MenuItem:     return UIA_MenuItemControlTypeId;
    case R::Dialog:       return UIA_PaneControlTypeId;      // a pane named by the dialog's title
    case R::List:         return UIA_ListControlTypeId;
    default:              return UIA_GroupControlTypeId;
    }
}

// The roles whose state is a value, read out by the Value pattern (review
// 2026-11-21b U1). The common controls write it into Accessible.description
// (Slider "{value}", ProgressBar "37%", a TextField its text unless masked);
// a ComboBox's too, where a label or the screen names it; with neither it is
// called by its value, which is said once, as the name (dil_a11y.cpp).
bool has_value(AccessibleRole role)
{
    using R = AccessibleRole;
    return role == R::Slider || role == R::ProgressBar || role == R::EditableText || role == R::ComboBox;
}

const std::string& value_of(const a11y::Node& n)
{
    return n.role == AccessibleRole::ComboBox && n.description.empty() ? n.name : n.description;
}

// What UIA names it: the name, or for want of one the description -- except
// where either is the value (an unlabelled ComboBox's name), said as the value.
const std::string& name_of(const a11y::Node& n)
{
    if (n.role == AccessibleRole::ComboBox && n.description.empty())
        return n.description;
    if (n.name.empty() && !has_value(n.role))
        return n.description;
    return n.name;
}

// A ComboBox is open while a layer it opened (its list) is in the tree.
bool expanded(const std::vector<a11y::Node>& nodes, size_t i)
{
    const void* const item = nodes[i].item;
    for (const a11y::Node& k : nodes)
        if (k.opener && k.opener == item)
            return true;
    return false;
}

VARIANT v_int(int v)
{
    VARIANT r;
    VariantInit(&r);
    r.vt   = VT_I4;
    r.lVal = v;
    return r;
}

VARIANT v_bool(bool b)
{
    VARIANT r;
    VariantInit(&r);
    r.vt      = VT_BOOL;
    r.boolVal = b ? VARIANT_TRUE : VARIANT_FALSE;
    return r;
}

VARIANT v_str(const std::wstring& s)
{
    VARIANT r;
    VariantInit(&r);
    r.vt      = VT_BSTR;
    r.bstrVal = ::SysAllocStringLen(s.data(), (UINT)s.size());
    return r;
}

SAFEARRAY* runtime_id(int id)
{
    SAFEARRAY* sa = ::SafeArrayCreateVector(VT_I4, 0, 2);
    if (!sa)
        return nullptr;
    const int vals[2] = { UiaAppendRuntimeId, id };
    for (LONG i = 0; i < 2; ++i)
        ::SafeArrayPutElement(sa, &i, (void*)&vals[i]);
    return sa;
}

// A node's box in screen pixels.
bool screen_rect(Win& w, const a11y::Node& n, UiaRect& r)
{
    Shared& s = w.s;
    POINT   p = { 0, 0 };
    if (!s.hwnd || !::ClientToScreen(s.hwnd, &p))
        return false;
    r.left   = (double)p.x + (double)n.bounds.x;
    r.top    = (double)p.y + (double)n.bounds.y;
    r.width  = (double)n.bounds.w;
    r.height = (double)n.bounds.h;
    return true;
}

class NodeProv;

// The provider of the node at `index` now, bound to its element id. Called
// with w->s.mu held: it reads s.ids.
ComPtr<IRawElementProviderFragment> node_provider(Win* w, int index);

//-----------------------------------------------------------------------------
// The window's own provider
//-----------------------------------------------------------------------------

class RootProv : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IRawElementProviderSimple,
                                     IRawElementProviderFragment, IRawElementProviderFragmentRoot>
{
public:
    RootProv() = default;
    HRESULT RuntimeClassInitialize(Win* w)
    {
        w_ = w;
        return S_OK;
    }
    // IRawElementProviderSimple
    IFACEMETHODIMP get_ProviderOptions(ProviderOptions* o) override
    {
        *o = ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading;
        return S_OK;
    }
    IFACEMETHODIMP GetPatternProvider(PATTERNID, IUnknown** p) override
    {
        *p = nullptr;
        return S_OK;
    }
    IFACEMETHODIMP GetPropertyValue(PROPERTYID id, VARIANT* v) override
    {
        VariantInit(v);
        Shared& s = w_->s;
        // UIA asks on its own threads; attach() rewrites the title (and
        // detach() the window) on the frame thread, under the lock.
        std::lock_guard<std::mutex> hold(s.mu);
        switch (id)
        {
        case UIA_ControlTypePropertyId:        *v = v_int(UIA_WindowControlTypeId); break;
        case UIA_NamePropertyId:               *v = v_str(s.title); break;
        case UIA_FrameworkIdPropertyId:        *v = v_str(L"DIL"); break;
        case UIA_IsControlElementPropertyId:
        case UIA_IsContentElementPropertyId:   *v = v_bool(true); break;
        case UIA_IsEnabledPropertyId:          *v = v_bool(true); break;
        case UIA_NativeWindowHandlePropertyId: *v = v_int((int)(INT_PTR)s.hwnd); break;
        default: break;
        }
        return S_OK;
    }
    IFACEMETHODIMP get_HostRawElementProvider(IRawElementProviderSimple** p) override
    {
        HWND hwnd = nullptr;
        {
            std::lock_guard<std::mutex> hold(w_->s.mu);
            hwnd = w_->s.hwnd;
        }
        if (!hwnd)
        {
            *p = nullptr;
            return UIA_E_ELEMENTNOTAVAILABLE;
        }
        return ::UiaHostProviderFromHwnd(hwnd, p);
    }

    // IRawElementProviderFragment
    IFACEMETHODIMP Navigate(NavigateDirection dir, IRawElementProviderFragment** out) override
    {
        *out = nullptr;
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        if (s.top.empty())
            return S_OK;
        if (dir == NavigateDirection_FirstChild)
            node_provider(w_, s.top.front()).CopyTo(out);
        else if (dir == NavigateDirection_LastChild)
            node_provider(w_, s.top.back()).CopyTo(out);
        return S_OK;
    }
    IFACEMETHODIMP GetRuntimeId(SAFEARRAY** id) override
    {
        *id = nullptr;   // the host window supplies the root's
        return S_OK;
    }
    IFACEMETHODIMP get_BoundingRectangle(UiaRect* r) override
    {
        HWND hwnd = nullptr;
        {
            std::lock_guard<std::mutex> hold(w_->s.mu);
            hwnd = w_->s.hwnd;
        }
        RECT  rc{};
        POINT p{ 0, 0 };
        if (!hwnd || !::GetClientRect(hwnd, &rc) || !::ClientToScreen(hwnd, &p))
            return UIA_E_ELEMENTNOTAVAILABLE;
        r->left   = p.x;
        r->top    = p.y;
        r->width  = rc.right - rc.left;
        r->height = rc.bottom - rc.top;
        return S_OK;
    }
    IFACEMETHODIMP GetEmbeddedFragmentRoots(SAFEARRAY** roots) override
    {
        *roots = nullptr;
        return S_OK;
    }
    IFACEMETHODIMP SetFocus() override { return S_OK; }
    IFACEMETHODIMP get_FragmentRoot(IRawElementProviderFragmentRoot** root) override
    {
        return QueryInterface(IID_PPV_ARGS(root));
    }

    // IRawElementProviderFragmentRoot
    IFACEMETHODIMP ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** out) override
    {
        *out = nullptr;
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        POINT                       o{ 0, 0 };
        if (!s.hwnd || !::ClientToScreen(s.hwnd, &o))
            return S_OK;
        const float cx = (float)(x - o.x), cy = (float)(y - o.y);
        // The deepest node holding the point: parents come before children, so the last wins.
        int best = -1;
        for (size_t i = 0; i < s.nodes.size(); ++i)
        {
            const Rect& b = s.nodes[i].bounds;
            if (cx >= b.x && cx < b.x + b.w && cy >= b.y && cy < b.y + b.h)
                best = (int)i;
        }
        if (best >= 0)
            node_provider(w_, best).CopyTo(out);
        return S_OK;
    }
    IFACEMETHODIMP GetFocus(IRawElementProviderFragment** out) override
    {
        *out = nullptr;
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        if (s.focused >= 0)
            node_provider(w_, s.focused).CopyTo(out);
        return S_OK;
    }

private:
    Win* w_ = nullptr;
};

//-----------------------------------------------------------------------------
// One node of the tree
//-----------------------------------------------------------------------------

class NodeProv : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IRawElementProviderSimple,
                                     IRawElementProviderFragment, IInvokeProvider, IToggleProvider,
                                     ISelectionItemProvider, IValueProvider, IExpandCollapseProvider>
{
public:
    NodeProv() = default;
    HRESULT RuntimeClassInitialize(Win* w, int index, int id)
    {
        w_    = w;
        hint_ = index;
        id_   = id;
        return S_OK;
    }

    // IRawElementProviderSimple
    IFACEMETHODIMP get_ProviderOptions(ProviderOptions* o) override
    {
        *o = ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading;
        return S_OK;
    }

    IFACEMETHODIMP GetPatternProvider(PATTERNID id, IUnknown** p) override
    {
        *p = nullptr;
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        const int i = at(s);
        if (i < 0)
            return UIA_E_ELEMENTNOTAVAILABLE;
        const a11y::Node& n = s.nodes[(size_t)i];
        using R = AccessibleRole;
        const bool toggle = n.checkable && (n.role == R::CheckBox || n.role == R::Switch);
        const bool radio  = n.role == R::RadioButton;
        const bool combo  = n.role == R::ComboBox;
        if (id == UIA_InvokePatternId && n.clickable && !toggle && !radio && !combo)
            return QueryInterface(IID_PPV_ARGS(reinterpret_cast<IInvokeProvider**>(p)));
        if (id == UIA_TogglePatternId && toggle)
            return QueryInterface(IID_PPV_ARGS(reinterpret_cast<IToggleProvider**>(p)));
        if (id == UIA_SelectionItemPatternId && radio)
            return QueryInterface(IID_PPV_ARGS(reinterpret_cast<ISelectionItemProvider**>(p)));
        if (id == UIA_ValuePatternId && has_value(n.role))
            return QueryInterface(IID_PPV_ARGS(reinterpret_cast<IValueProvider**>(p)));
        if (id == UIA_ExpandCollapsePatternId && combo)
            return QueryInterface(IID_PPV_ARGS(reinterpret_cast<IExpandCollapseProvider**>(p)));
        return S_OK;
    }

    IFACEMETHODIMP GetPropertyValue(PROPERTYID id, VARIANT* v) override
    {
        VariantInit(v);
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        const int i = at(s);
        if (i < 0)
            return UIA_E_ELEMENTNOTAVAILABLE;
        const a11y::Node& n = s.nodes[(size_t)i];
        switch (id)
        {
        case UIA_ControlTypePropertyId:      *v = v_int(control_type(n.role)); break;
        case UIA_NamePropertyId:             *v = v_str(widen(name_of(n))); break;
        case UIA_HelpTextPropertyId:
            if (!n.description.empty() && !has_value(n.role))
                *v = v_str(widen(n.description));
            break;
        case UIA_AutomationIdPropertyId:     *v = v_str(L"dil-" + std::to_wstring(id_)); break;
        case UIA_FrameworkIdPropertyId:      *v = v_str(L"DIL"); break;
        case UIA_IsEnabledPropertyId:        *v = v_bool(n.enabled); break;
        case UIA_IsControlElementPropertyId:
        case UIA_IsContentElementPropertyId: *v = v_bool(true); break;
        case UIA_HasKeyboardFocusPropertyId: *v = v_bool(n.focused); break;
        case UIA_IsKeyboardFocusablePropertyId:
            *v = v_bool(n.clickable || n.adjustable || n.role == AccessibleRole::EditableText);
            break;
        case UIA_LocalizedControlTypePropertyId:
            *v = v_str(widen(a11y::role_name(n.role)));
            break;
        case UIA_ToggleToggleStatePropertyId:
            if (n.checkable)
                *v = v_int(n.checked ? ToggleState_On : ToggleState_Off);
            break;
        case UIA_ValueValuePropertyId:
            if (has_value(n.role))
                *v = v_str(widen(value_of(n)));
            break;
        case UIA_ValueIsReadOnlyPropertyId:
            if (has_value(n.role))
                *v = v_bool(read_only(n));
            break;
        case UIA_ExpandCollapseExpandCollapseStatePropertyId:
            if (n.role == AccessibleRole::ComboBox)
                *v = v_int(expanded(s.nodes, (size_t)i) ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed);
            break;
        case UIA_IsOffscreenPropertyId:
        {
            RECT rc{};
            *v = v_bool(!s.hwnd || !::GetClientRect(s.hwnd, &rc) || n.bounds.x >= (float)rc.right ||
                        n.bounds.y >= (float)rc.bottom || n.bounds.x + n.bounds.w <= 0.0f ||
                        n.bounds.y + n.bounds.h <= 0.0f);
            break;
        }
        default: break;
        }
        return S_OK;
    }

    IFACEMETHODIMP get_HostRawElementProvider(IRawElementProviderSimple** p) override
    {
        *p = nullptr;
        return S_OK;
    }

    // IRawElementProviderFragment
    IFACEMETHODIMP Navigate(NavigateDirection dir, IRawElementProviderFragment** out) override
    {
        *out = nullptr;
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        const int i = at(s);
        if (i < 0)
            return UIA_E_ELEMENTNOTAVAILABLE;
        const a11y::Node&       n   = s.nodes[(size_t)i];
        const std::vector<int>& sib = n.parent < 0 ? s.top : s.nodes[(size_t)n.parent].children;
        switch (dir)
        {
        case NavigateDirection_Parent:
            if (n.parent < 0)
                w_->root.CopyTo(out);
            else
                node_provider(w_, n.parent).CopyTo(out);
            break;
        case NavigateDirection_FirstChild:
            if (!n.children.empty())
                node_provider(w_, n.children.front()).CopyTo(out);
            break;
        case NavigateDirection_LastChild:
            if (!n.children.empty())
                node_provider(w_, n.children.back()).CopyTo(out);
            break;
        case NavigateDirection_NextSibling:
        case NavigateDirection_PreviousSibling:
            for (size_t k = 0; k < sib.size(); ++k)
                if (sib[k] == i)
                {
                    const int to = dir == NavigateDirection_NextSibling ? (int)k + 1 : (int)k - 1;
                    if (to >= 0 && (size_t)to < sib.size())
                        node_provider(w_, sib[(size_t)to]).CopyTo(out);
                    break;
                }
            break;
        }
        return S_OK;
    }
    // The element's own id, whatever index it is at now: what it was made
    // with, so a client's cached id still finds it after the tree changes.
    IFACEMETHODIMP GetRuntimeId(SAFEARRAY** id) override
    {
        *id = runtime_id(id_ + 1);
        return S_OK;
    }
    IFACEMETHODIMP get_BoundingRectangle(UiaRect* r) override
    {
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        const int i = at(s);
        if (i < 0 || !screen_rect(*w_, s.nodes[(size_t)i], *r))
            return UIA_E_ELEMENTNOTAVAILABLE;
        return S_OK;
    }
    IFACEMETHODIMP GetEmbeddedFragmentRoots(SAFEARRAY** roots) override
    {
        *roots = nullptr;
        return S_OK;
    }
    // Focus, not a press: UIA asks for it before Invoke, and Narrator as it
    // moves, and a tap here pressed every button it passed (twice on Invoke).
    // The node is reported focused until the next frame publishes the tree.
    IFACEMETHODIMP SetFocus() override
    {
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        const int i = at(s);
        if (i < 0)
            return UIA_E_ELEMENTNOTAVAILABLE;
        s.focused = i;
        // A slider takes no Invoke (a click in its middle moved it); it
        // takes the keyboard instead, so Narrator's user steps it with the
        // arrows, as a Win32 trackbar.
        if (s.nodes[(size_t)i].adjustable)
            s.focus_items.push_back(s.nodes[(size_t)i].item);
        // The frame that publishes the real focus again, for an idle app.
        if (s.hwnd)
            ::PostMessageW(s.hwnd, WM_NULL, 0, 0);
        return S_OK;
    }
    IFACEMETHODIMP get_FragmentRoot(IRawElementProviderFragmentRoot** root) override
    {
        if (!w_->root)
            return UIA_E_ELEMENTNOTAVAILABLE;
        return w_->root->QueryInterface(IID_PPV_ARGS(root));
    }

    // IInvokeProvider
    IFACEMETHODIMP Invoke() override { return tap(); }

    // IToggleProvider
    IFACEMETHODIMP Toggle() override { return tap(); }
    IFACEMETHODIMP get_ToggleState(ToggleState* state) override
    {
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        const int i = at(s);
        if (i < 0)
            return UIA_E_ELEMENTNOTAVAILABLE;
        *state = s.nodes[(size_t)i].checked ? ToggleState_On : ToggleState_Off;
        return S_OK;
    }

    // ISelectionItemProvider (a radio button: selecting it is tapping it)
    IFACEMETHODIMP Select() override { return tap(); }
    IFACEMETHODIMP AddToSelection() override { return tap(); }
    IFACEMETHODIMP RemoveFromSelection() override { return S_OK; }
    IFACEMETHODIMP get_IsSelected(BOOL* selected) override
    {
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        const int i = at(s);
        if (i < 0)
            return UIA_E_ELEMENTNOTAVAILABLE;
        *selected = s.nodes[(size_t)i].checked;
        return S_OK;
    }
    IFACEMETHODIMP get_SelectionContainer(IRawElementProviderSimple** container) override
    {
        *container = nullptr;
        return S_OK;
    }

    // IValueProvider: read out, not written -- the text is typed with the
    // keyboard, a slider stepped with the arrows (SetFocus above).
    IFACEMETHODIMP SetValue(LPCWSTR) override { return UIA_E_NOTSUPPORTED; }
    IFACEMETHODIMP get_Value(BSTR* out) override
    {
        *out = nullptr;
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        const int i = at(s);
        if (i < 0)
            return UIA_E_ELEMENTNOTAVAILABLE;
        const std::wstring w = widen(value_of(s.nodes[(size_t)i]));
        *out = ::SysAllocStringLen(w.data(), (UINT)w.size());
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    IFACEMETHODIMP get_IsReadOnly(BOOL* ro) override
    {
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        const int i = at(s);
        if (i < 0)
            return UIA_E_ELEMENTNOTAVAILABLE;
        *ro = read_only(s.nodes[(size_t)i]) ? TRUE : FALSE;
        return S_OK;
    }

    // IExpandCollapseProvider (a ComboBox: its list opens and closes on a tap)
    IFACEMETHODIMP Expand() override { return tap_unless(true); }
    IFACEMETHODIMP Collapse() override { return tap_unless(false); }
    IFACEMETHODIMP get_ExpandCollapseState(ExpandCollapseState* st) override
    {
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        const int i = at(s);
        if (i < 0)
            return UIA_E_ELEMENTNOTAVAILABLE;
        *st = expanded(s.nodes, (size_t)i) ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
        return S_OK;
    }

private:
    // Where the element is now, -1 when it is gone: the index it was last at
    // if it is still there, else a look through the tree. Under s.mu.
    int at(Shared& s) const
    {
        if (hint_ >= 0 && (size_t)hint_ < s.ids.size() && s.ids[(size_t)hint_] == id_)
            return hint_;
        for (size_t i = 0; i < s.ids.size(); ++i)
            if (s.ids[i] == id_)
            {
                hint_ = (int)i;
                return hint_;
            }
        return -1;
    }

    // A text field is written with the keyboard; the rest only show a value.
    static bool read_only(const a11y::Node& n)
    {
        return n.role != AccessibleRole::EditableText || !n.enabled;
    }

    // A tap at the node's centre, performed by the frame thread.
    HRESULT tap()
    {
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        return tap_locked(s, at(s));
    }

    // Expand when collapsed, collapse when expanded: one tap either way.
    HRESULT tap_unless(bool want_open)
    {
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        const int i = at(s);
        if (i >= 0 && expanded(s.nodes, (size_t)i) == want_open)
            return S_OK;
        return tap_locked(s, i);
    }

    HRESULT tap_locked(Shared& s, int i)
    {
        if (i < 0)
            return UIA_E_ELEMENTNOTAVAILABLE;
        const a11y::Node& n = s.nodes[(size_t)i];
        if (!n.enabled)
            return UIA_E_ELEMENTNOTENABLED;
        s.taps.push_back(Vec2(n.bounds.x + n.bounds.w * 0.5f, n.bounds.y + n.bounds.h * 0.5f));
        // The frame thread sleeps until something wakes it.
        if (s.hwnd)
            ::PostMessageW(s.hwnd, WM_NULL, 0, 0);
        return S_OK;
    }

    Win*        w_    = nullptr;
    mutable int hint_ = -1;
    int         id_   = 0;
};

ComPtr<IRawElementProviderFragment> node_provider(Win* w, int index)
{
    if (index < 0 || (size_t)index >= w->s.ids.size())
        return nullptr;
    ComPtr<NodeProv> n;
    if (FAILED(Microsoft::WRL::MakeAndInitialize<NodeProv>(&n, w, index, w->s.ids[(size_t)index])))
        return nullptr;
    ComPtr<IRawElementProviderFragment> f;
    n.As(&f);
    return f;
}

} // namespace

//-----------------------------------------------------------------------------
// The host's side
//-----------------------------------------------------------------------------

void attach(HWND hwnd, const wchar_t* title)
{
    // Narrator's moves onto a slider reach it (SetFocus above).
    a11y::enable_adjust();
    if (Win* w = win_of(hwnd))
    {
        std::lock_guard<std::mutex> hold(w->s.mu);
        w->s.title = title ? title : L"";
        return;
    }
    Win* w     = new Win;   // never freed: see Win
    w->s.hwnd  = hwnd;
    w->s.title = title ? title : L"";
    std::lock_guard<std::mutex> hold(wins_mu());
    wins().push_back(w);
}

void detach(HWND hwnd)
{
    Win* w = win_of(hwnd);
    if (!w)
        return;
    if (w->s.asked.load())
    {
        ::UiaReturnRawElementProvider(hwnd, 0, 0, nullptr);
        if (w->root)
        {
            ComPtr<IRawElementProviderSimple> simple;
            w->root.As(&simple);
            ::UiaDisconnectProvider(simple.Get());
        }
    }
    {
        std::lock_guard<std::mutex> hold(w->s.mu);
        w->s.hwnd = nullptr;
        // Let go of the memory too, not only the contents: the Win itself stays
        // (see Win), and each closed window kept its whole tree twice.
        std::vector<a11y::Node>().swap(w->s.nodes);
        std::vector<int>().swap(w->s.ids);
        std::vector<int>().swap(w->s.top);
        w->s.focused = -1;
        std::vector<Vec2>().swap(w->s.taps);
        std::vector<const void*>().swap(w->s.focus_items);
    }
    // The frame thread's own copies (this runs on it).
    std::vector<a11y::Node>().swap(w->work);
    std::unordered_map<const void*, int>().swap(w->id_of);
    w->last_focus = -1;
}

LRESULT on_getobject(HWND hwnd, WPARAM wp, LPARAM lp, bool& handled)
{
    handled = false;
    if ((LONG)lp != (LONG)UiaRootObjectId)
        return 0;
    Win* w = win_of(hwnd);
    if (!w)
        return 0;
    // The first ask: an idle app draws no frames, so one is wanted to publish the tree.
    if (!w->s.asked.exchange(true))
        ::PostMessageW(hwnd, WM_NULL, 0, 0);
    if (!w->root)
        Microsoft::WRL::MakeAndInitialize<RootProv>(&w->root, w);
    ComPtr<IRawElementProviderSimple> simple;
    w->root.As(&simple);
    handled = true;
    return ::UiaReturnRawElementProvider(hwnd, wp, lp, simple.Get());
}

bool active()
{
    std::lock_guard<std::mutex> hold(wins_mu());
    for (Win* w : wins())
        if (w->s.hwnd && w->s.asked.load())
            return true;
    return false;
}

int node_count(HWND hwnd)
{
    Win* w = hwnd ? win_of(hwnd) : main_win();
    if (!w)
        return 0;
    std::lock_guard<std::mutex> hold(w->s.mu);
    return (int)w->s.nodes.size();
}

std::vector<Vec2> take_taps(HWND hwnd)
{
    std::vector<Vec2> out;
    Win*              w = hwnd ? win_of(hwnd) : main_win();
    if (!w)
        return out;
    std::lock_guard<std::mutex> hold(w->s.mu);
    out.swap(w->s.taps);
    return out;
}

namespace {

// A property change to raise once the lock is let go: UIA may call the
// provider back on this thread, and s.mu is not recursive.
struct PropEvent
{
    ComPtr<IRawElementProviderFragment> f;
    PROPERTYID                          id = 0;
    VARIANT                             before, after;
};

VARIANT v_text(const std::string& s) { return v_str(widen(s)); }

} // namespace

void update(Item& root, HWND hwnd)
{
    Win* const win = hwnd ? win_of(hwnd) : main_win();
    if (!win)
        return;
    Shared& s = win->s;
    if (!s.asked.load())
        return;

    // Rebuilt into one vector kept for it: dil::a11y remembers by it which
    // panes were open, to say which opened or closed.
    std::vector<a11y::Node>& work = win->work;
    {
        std::vector<const void*> focus_items;
        {
            std::lock_guard<std::mutex> hold(s.mu);
            focus_items.swap(s.focus_items);
        }
        for (const void* it : focus_items)
            input::adjust(it, 0, 0.0);
    }
    a11y::Change change;
    const bool   changed = a11y::rebuild(root, work, change);
    int          focus   = -1;
    for (size_t i = 0; i < work.size(); ++i)
        if (work[i].focused)
            focus = (int)i;
    // A pane that opened takes focus unless the keyboard's is in it already;
    // one that closed gives it back to its opener. Narrator follows the focus
    // event below.
    if (change.focus >= 0 && (change.closed || focus < 0 || work[(size_t)focus].layer != work[(size_t)change.focus].layer))
        focus = change.focus;

    // What was published. Only this thread writes it, so it is read here
    // without the lock.
    const std::vector<a11y::Node>& was = s.nodes;
    bool same_items = work.size() == was.size();
    for (size_t i = 0; same_items && i < work.size(); ++i)
        same_items = work[i].item == was[i].item;

    // Nothing to tell anyone (review 2026-11-21b A3): no copy of the tree,
    // no comparing it. A focus a client set (SetFocus) is the keyboard's again.
    if (!changed && same_items && focus == win->last_focus)
    {
        std::lock_guard<std::mutex> hold(s.mu);
        s.focused = focus;
        return;
    }

    std::vector<a11y::Node> fresh = work;
    if (focus >= 0 && !fresh[(size_t)focus].focused)
    {
        for (a11y::Node& n : fresh)
            n.focused = false;
        fresh[(size_t)focus].focused = true;
    }

    // Each item keeps its element id while it stays in the tree; one that
    // left and came back, or a new item at a freed one's address a frame
    // later, is a new element.
    std::vector<int>                     ids(fresh.size());
    std::unordered_map<const void*, int> id_of;
    id_of.reserve(fresh.size());
    for (size_t i = 0; i < fresh.size(); ++i)
    {
        const auto it = win->id_of.find(fresh[i].item);
        const int  id = it != win->id_of.end() ? it->second : win->next_id++;
        ids[i]        = id;
        id_of[fresh[i].item] = id;
    }
    win->id_of.swap(id_of);

    // What differs from what was published, for the events. Bounds alone are
    // not a change: they move with every scroll. A name or a value that
    // changed is that node's property (U2), not the whole tree's: a ticking
    // label invalidated the root every second, and Narrator read it all again.
    bool structure = !same_items;
    std::vector<int> toggled, named, valued, opened;
    for (size_t i = 0; i < fresh.size() && i < was.size(); ++i)
    {
        const a11y::Node &a = fresh[i], &b = was[i];
        if (a.parent != b.parent || a.role != b.role || a.children != b.children)
            structure = true;
        if (a.item != b.item || a.role != b.role)
            continue;
        if (a.checkable && a.checked != b.checked)
            toggled.push_back((int)i);
        if (name_of(a) != name_of(b))
            named.push_back((int)i);
        if (has_value(a.role) && value_of(a) != value_of(b))
            valued.push_back((int)i);
        if (a.role == AccessibleRole::ComboBox && expanded(fresh, i) != expanded(was, i))
            opened.push_back((int)i);
    }

    std::vector<PropEvent>              props;
    ComPtr<IRawElementProviderFragment> focused;
    const bool                          listening = ::UiaClientsAreListening() != FALSE;
    {
        std::lock_guard<std::mutex> hold(s.mu);
        if (listening)
        {
            // The values before, from what is still published.
            auto add = [&](int, PROPERTYID id, VARIANT before) {
                props.emplace_back();
                props.back().id     = id;
                props.back().before = before;
                VariantInit(&props.back().after);
            };
            for (int i : toggled)
                add(i, UIA_ToggleToggleStatePropertyId, v_int(was[(size_t)i].checked ? ToggleState_On : ToggleState_Off));
            for (int i : named)
                add(i, UIA_NamePropertyId, v_text(name_of(was[(size_t)i])));
            for (int i : valued)
                add(i, UIA_ValueValuePropertyId, v_text(value_of(was[(size_t)i])));
            for (int i : opened)
                add(i, UIA_ExpandCollapseExpandCollapseStatePropertyId,
                    v_int(expanded(was, (size_t)i) ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed));
        }
        s.nodes.swap(fresh);
        s.ids.swap(ids);
        s.top.clear();
        for (size_t i = 0; i < s.nodes.size(); ++i)
            if (s.nodes[i].parent < 0)
                s.top.push_back((int)i);
        s.focused = focus;
        if (listening)
        {
            // The values after, and the providers, from what is published now.
            size_t k = 0;
            auto fill = [&](int i, VARIANT after) {
                props[k].f     = node_provider(win, i);
                props[k].after = after;
                ++k;
            };
            const std::vector<a11y::Node>& now = s.nodes;
            for (int i : toggled)
                fill(i, v_int(now[(size_t)i].checked ? ToggleState_On : ToggleState_Off));
            for (int i : named)
                fill(i, v_text(name_of(now[(size_t)i])));
            for (int i : valued)
                fill(i, v_text(value_of(now[(size_t)i])));
            for (int i : opened)
                fill(i, v_int(expanded(now, (size_t)i) ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed));
            if (focus >= 0 && focus != win->last_focus)
                focused = node_provider(win, focus);
        }
    }
    std::vector<a11y::Node>().swap(fresh);   // what was published before

    if (listening)
    {
        if (structure && win->root)
        {
            ComPtr<IRawElementProviderSimple> simple;
            win->root.As(&simple);
            ::UiaRaiseStructureChangedEvent(simple.Get(), StructureChangeType_ChildrenInvalidated, nullptr, 0);
        }
        for (PropEvent& e : props)
        {
            ComPtr<IRawElementProviderSimple> simple;
            if (e.f && SUCCEEDED(e.f.As(&simple)))
                ::UiaRaiseAutomationPropertyChangedEvent(simple.Get(), e.id, e.before, e.after);
            ::VariantClear(&e.before);
            ::VariantClear(&e.after);
        }
        if (focused)
        {
            ComPtr<IRawElementProviderSimple> simple;
            if (SUCCEEDED(focused.As(&simple)))
                ::UiaRaiseAutomationEvent(simple.Get(), UIA_AutomationFocusChangedEventId);
        }
        // An AlertMessage that appeared or changed (a toast): Narrator says it
        // without moving. UiaRaiseNotificationEvent is Windows 10 1709's, so it
        // is looked up rather than linked (and the SDK's target may not
        // declare it); without it nothing is said.
        if (!change.announce.empty() && win->root)
        {
            using Notify = HRESULT(WINAPI*)(IRawElementProviderSimple*, int, int, BSTR, BSTR);
            static const Notify notify = []() -> Notify {
                HMODULE m = ::GetModuleHandleW(L"uiautomationcore.dll");
                return m ? reinterpret_cast<Notify>(::GetProcAddress(m, "UiaRaiseNotificationEvent")) : nullptr;
            }();
            ComPtr<IRawElementProviderSimple> simple;
            if (notify && SUCCEEDED(win->root.As(&simple)))
            {
                const int    n  = ::MultiByteToWideChar(CP_UTF8, 0, change.announce.c_str(), -1, nullptr, 0);
                std::wstring w(n > 0 ? (size_t)n : 0, L'\0');
                if (n > 0)
                    ::MultiByteToWideChar(CP_UTF8, 0, change.announce.c_str(), -1, &w[0], n);
                BSTR text = ::SysAllocString(w.c_str());
                BSTR id   = ::SysAllocString(L"dil.alert");
                // NotificationKind_Other (4), NotificationProcessing_ImportantMostRecent (1).
                notify(simple.Get(), 4, 1, text, id);
                ::SysFreeString(text);
                ::SysFreeString(id);
            }
        }
    }
    win->last_focus = focus;
}

} // namespace uia
} // namespace win32
} // namespace desktop
} // namespace dil

#endif // _WIN32
