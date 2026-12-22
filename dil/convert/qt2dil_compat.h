// dil_compat.h -- written by qt2dil into each converted project (src/dil_compat.h).
//
// The Qt vocabulary the converted C++ still uses, as plain C++ with no Qt behind it: the macros moc used to
// consume, signals as dil::Signal, QObject as a small base, a QTimer over dil::every/after, and
// the QString/QList/QMap methods the converter rewrote to free functions (dil_compat::to_int(s), dil_compat::contains(c, x)
// ...) that pick their implementation from the argument's real C++ type -- so the rewriter never has to know
// types. Everything here is ordinary C++17. Delete what you no longer use once the code is hand-cleaned.
//
// It lives in this file once and is the same for every app; only DIL_COMPAT_LOG_TAG differs.
#pragma once

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_case.h"
#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_signal.h"
#include "dil/runtime/dil.h"

#ifndef DIL_COMPAT_LOG_TAG
#define DIL_COMPAT_LOG_TAG "@DIL_COMPAT_LOG_TAG@"
#endif

//-----------------------------------------------------------------------------
// Platform macros (QtSystemDetection)
//-----------------------------------------------------------------------------

#if defined(__ANDROID__) && !defined(Q_OS_ANDROID)
#define Q_OS_ANDROID 1
#endif
#if defined(_WIN32) && !defined(Q_OS_WIN)
#define Q_OS_WIN 1
#define Q_OS_WINDOWS 1
#endif
#if defined(__linux__) && !defined(__ANDROID__) && !defined(Q_OS_LINUX)
#define Q_OS_LINUX 1
#endif
#if defined(__APPLE__) && !defined(Q_OS_MACOS)
#define Q_OS_MACOS 1
#endif
#if (defined(__ANDROID__) || defined(__linux__) || defined(__APPLE__)) && !defined(Q_OS_UNIX)
#define Q_OS_UNIX 1
#endif

//-----------------------------------------------------------------------------
// What moc consumed
//-----------------------------------------------------------------------------

#define Q_OBJECT
#define Q_GADGET
#define Q_NAMESPACE
#define Q_PROPERTY(...)
#define Q_INVOKABLE
#define Q_ENUM(...)
#define Q_ENUMS(...)
#define Q_FLAG(...)
#define Q_FLAGS(...)
#define Q_DECLARE_METATYPE(...)
#define Q_DECLARE_FLAGS(...)
#define Q_DECLARE_OPERATORS_FOR_FLAGS(...)
#define Q_DECLARE_PRIVATE(...)
#define Q_DECLARE_PUBLIC(...)
#define Q_DECLARE_INTERFACE(...)
#define Q_INTERFACES(...)
#define Q_CLASSINFO(...)
#define Q_REVISION(...)
#define QML_ELEMENT
#define QML_SINGLETON
#define QML_ANONYMOUS
#define QML_NAMED_ELEMENT(...)
#define QML_UNCREATABLE(...)
#define QML_ADDED_IN_VERSION(...)
#define QML_EXTENDED(...)
#define QML_FOREIGN(...)
#define Q_DISABLE_COPY(Class)                                                                                         \
    Class(const Class&)            = delete;                                                                          \
    Class& operator=(const Class&) = delete;
#define Q_DISABLE_COPY_MOVE(Class)                                                                                    \
    Class(const Class&)            = delete;                                                                          \
    Class& operator=(const Class&) = delete;                                                                          \
    Class(Class&&)                 = delete;                                                                          \
    Class& operator=(Class&&)      = delete;
#define Q_UNUSED(x) (void)(x)
#define Q_UNREACHABLE() __builtin_unreachable()
#define Q_ASSERT(c) ((void)0)
#define Q_ASSERT_X(c, w, m) ((void)0)
#define QT_BEGIN_NAMESPACE
#define QT_END_NAMESPACE
#define Q_DECL_EXPORT
#define Q_DECL_IMPORT
#define Q_DECL_OVERRIDE override
#define Q_DECL_FINAL final
#define Q_DECL_NOEXCEPT noexcept
#define Q_REQUIRED_RESULT
#define Q_EMIT
#define Q_SLOTS
#define Q_SIGNALS public
// (no `emit`, `signals`, `slots` or `foreach` macros: they collide with other headers' names, and the rewriter has
// already taken them out of the converted files.)
#define Q_FOREACH(var, c) for (var : c)

namespace dil_compat {

//-----------------------------------------------------------------------------
// Signals and objects
//-----------------------------------------------------------------------------

// A signal: a member `Signal<int, std::string> changed;` that `changed(1, "x")` raises and `connect(changed, fn)`
// listens to; several listeners, called in the order they connected. It is dil::Signal (dil_signal.h), with the
// argument types decayed as Qt's signal declarations write them (`const std::string&` is a std::string): 8 bytes,
// a listener taking the first few arguments, a receiver going drops its connections, and an emit on another
// thread is delivered on the frame thread (Qt's AutoConnection to an object of the main thread). It is also the
// shape DIL's `native object` signals expect.
template <class... A>
using Signal = dil::Signal<std::remove_cv_t<std::remove_reference_t<A>>...>;

// What QObject was to these classes: a base with a parent and deleteLater(). A dil::Receiver: what is connected
// to it, as a receiver or a context, is disconnected when it goes (review 2026-11-04: a raw pointer kept called
// into a destroyed page).
class Object : public dil::Receiver
{
public:
    Object() = default;
    explicit Object(Object* parent) : parent_(parent) {}
    Object(const Object&)            = delete;
    Object& operator=(const Object&) = delete;
    virtual ~Object() = default;

    Object*     parent() const { return parent_; }
    void        setParent(Object* p) { parent_ = p; }
    // Not twice: an object deleted some other way first is not deleted again (Qt forgets a pending
    // deleteLater() with the object).
    void        deleteLater()
    {
        std::weak_ptr<void> alive = life();
        dil::post([this, alive] {
            if (!alive.expired())
                delete this;
        });
    }
    std::string objectName() const { return name_; }
    void        setObjectName(const std::string& n) { name_ = n; }

    // Expires when the object is destroyed: what a single-shot timer or a deleteLater() that names this object
    // watches, so neither reaches it afterwards.
    std::weak_ptr<void> life() const
    {
        if (!life_)
            life_ = std::make_shared<char>('\0');
        return life_;
    }

private:
    Object*                       parent_ = nullptr;
    std::string                   name_;
    mutable std::shared_ptr<char> life_;
};

// connect(sender.signal, listener): a lambda or function taking the signal's arguments, or the first few of them.
template <class... A, class F>
dil::Connection connect(dil::Signal<A...>& s, F f)
{
    return s.connect(std::move(f));
}

// connect(sender.signal, &receiver, &Receiver::slot): an Object receiver's slot is not called once it is gone.
template <class... A, class Obj, class M, class = std::enable_if_t<std::is_member_function_pointer_v<M>>>
dil::Connection connect(dil::Signal<A...>& s, Obj* receiver, M slot)
{
    return s.connect(receiver, slot);
}

// connect(sender.signal, context, lambda): the connection lasts as long as an Object context does, as in Qt.
template <class... A, class Obj, class F, class = std::enable_if_t<!std::is_member_function_pointer_v<F>>,
          class = void>
dil::Connection connect(dil::Signal<A...>& s, Obj* context, F f)
{
    return s.connect(context, std::move(f));
}

// signal to signal
template <class... A, class... B>
dil::Connection connect(dil::Signal<A...>& s, dil::Signal<B...>& t)
{
    return s.connect(t);
}

// Dil::QueuedConnection: the listener runs on the frame thread at the top of the next frame.
template <class... A, class F>
dil::Connection connect_queued(dil::Signal<A...>& s, F f)
{
    return s.connect(std::move(f), dil::queued);
}
// ... with a context: an Object context gone by the time the posted call runs drops it, as in Qt.
template <class... A, class Obj, class F, class = std::enable_if_t<!std::is_member_function_pointer_v<F>>>
dil::Connection connect_queued(dil::Signal<A...>& s, Obj* context, F f)
{
    return s.connect(context, std::move(f), dil::queued);
}

//-----------------------------------------------------------------------------
// QTimer
//-----------------------------------------------------------------------------

class Timer : public Object
{
public:
    Signal<> timeout;

    Timer() = default;
    explicit Timer(Object* parent) : Object(parent) {}
    ~Timer() override { stop(); }

    void setInterval(int ms)
    {
        interval_ = ms < 0 ? 0 : ms;
        if (isActive())
            start();
    }
    int  interval() const { return interval_; }
    void setSingleShot(bool on) { single_ = on; }
    bool isSingleShot() const { return single_; }
    bool isActive() const { return h_.active(); }

    void start(int ms)
    {
        interval_ = ms < 0 ? 0 : ms;
        start();
    }
    void start()
    {
        stop();
        if (single_)
            h_ = dil::after(interval_, [this] { timeout(); });
        else
            h_ = dil::every(interval_ < 1 ? 1 : interval_, [this] { timeout(); });
    }
    void stop() { h_.cancel(); }

    // QTimer::singleShot(ms, fn) and (ms, receiver, fn or &Receiver::slot): not called when an Object
    // receiver is gone by then, as in Qt.
    static void singleShot(int ms, std::function<void()> fn) { dil::after(ms, std::move(fn)); }
    template <class Obj, class F>
    static void singleShot(int ms, Obj* receiver, F f)
    {
        std::function<void()> call;
        if constexpr (std::is_member_function_pointer_v<F>)
            call = [receiver, f] { (receiver->*f)(); };
        else
            call = std::function<void()>(std::move(f));
        if constexpr (std::is_base_of_v<Object, Obj>)
        {
            if (receiver)
            {
                const std::weak_ptr<void> alive = receiver->life();
                call = [alive, inner = std::move(call)] {
                    if (!alive.expired())
                        inner();
                };
            }
        }
        dil::after(ms, std::move(call));
    }

private:
    dil::TimerHandle h_;
    int              interval_ = 0;
    bool             single_   = false;
};

//-----------------------------------------------------------------------------
// QMap, QHash, QMultiMap: std containers with Qt's const operator[] (the value, or a default for a missing key)
//-----------------------------------------------------------------------------

template <class K, class V>
class Map : public std::map<K, V>
{
public:
    using std::map<K, V>::map;
    using std::map<K, V>::operator[];
    V operator[](const K& k) const
    {
        const auto it = this->find(k);
        return it == this->end() ? V() : it->second;
    }
};

template <class K, class V>
class Hash : public std::unordered_map<K, V>
{
public:
    using std::unordered_map<K, V>::unordered_map;
    using std::unordered_map<K, V>::operator[];
    V operator[](const K& k) const
    {
        const auto it = this->find(k);
        return it == this->end() ? V() : it->second;
    }
};

//-----------------------------------------------------------------------------
// QVariant, QVariantList, QVariantMap
//-----------------------------------------------------------------------------

class Variant;
using VariantList = std::vector<Variant>;
using VariantMap  = Map<std::string, Variant>;

class Variant
{
public:
    enum class Kind { None, Bool, Int, Real, String, List, Map };

    Variant() = default;
    Variant(std::nullptr_t) {}
    Variant(bool v) : k_(Kind::Bool), i_(v ? 1 : 0) {}
    Variant(int v) : k_(Kind::Int), i_(v) {}
    Variant(unsigned v) : k_(Kind::Int), i_((long long)v) {}
    Variant(long v) : k_(Kind::Int), i_(v) {}
    Variant(unsigned long v) : k_(Kind::Int), i_((long long)v) {}
    Variant(long long v) : k_(Kind::Int), i_(v) {}
    Variant(unsigned long long v) : k_(Kind::Int), i_((long long)v) {}
    Variant(double v) : k_(Kind::Real), d_(v) {}
    Variant(float v) : k_(Kind::Real), d_(v) {}
    Variant(const std::string& s) : k_(Kind::String), s_(s) {}
    Variant(const char* s) : k_(Kind::String), s_(s ? s : "") {}
    Variant(const VariantList& l) : k_(Kind::List), list_(std::make_shared<VariantList>(l)) {}
    Variant(const VariantMap& m) : k_(Kind::Map), map_(std::make_shared<VariantMap>(m)) {}
    Variant(const std::vector<std::string>& l) : k_(Kind::List), list_(std::make_shared<VariantList>())
    {
        for (const std::string& s : l)
            list_->push_back(Variant(s));
    }

    bool isNull() const { return k_ == Kind::None; }
    bool isValid() const { return k_ != Kind::None; }
    bool is_int() const { return k_ == Kind::Int; }
    bool is_real() const { return k_ == Kind::Real; }
    bool is_bool() const { return k_ == Kind::Bool; }
    bool is_string() const { return k_ == Kind::String; }
    bool is_list() const { return k_ == Kind::List; }
    bool is_map() const { return k_ == Kind::Map; }

    std::string toString() const
    {
        switch (k_)
        {
        case Kind::Bool: return i_ ? "true" : "false";
        case Kind::Int: return std::to_string(i_);
        case Kind::Real:
        {
            // The fewest digits that read back as this number, as Qt's
            // FloatingPointShortest: 15 lost 1/3's last and 0.1 + 0.2's.
            char buf[64];
            for (int digits = 15; digits <= 17; ++digits)
            {
                std::snprintf(buf, sizeof buf, "%.*g", digits, d_);
                if (std::strtod(buf, nullptr) == d_ || d_ != d_)
                    break;
            }
            return buf;
        }
        case Kind::String: return s_;
        default: return std::string();
        }
    }
    std::string toByteArray() const { return toString(); }
    long long   toLongLong(bool* ok = nullptr) const
    {
        if (ok)
            *ok = k_ != Kind::None && k_ != Kind::List && k_ != Kind::Map;
        switch (k_)
        {
        case Kind::Bool:
        case Kind::Int: return i_;
        case Kind::Real:
            // As QMetaType converts a double to an integer: rounded half away
            // from zero (QVariant(2.7).toInt() is 3, not 2), saturated at the
            // ends, and NaN is 0 with *ok false (qIntegerConversionFromFPHelper).
            if (std::isnan(d_))
            {
                if (ok)
                    *ok = false;
                return 0;
            }
            if (d_ >= 9223372036854775807.0)
                return INT64_MAX;
            if (d_ <= -9223372036854775808.0)
                return INT64_MIN;
            return (long long)std::round(d_);
        case Kind::String:
        {
            // As QString::toLongLong: space round it is fine, and past the
            // range is 0 with *ok false (strtoll's LLONG_MAX read as good).
            size_t b = 0, e = s_.size();
            while (b < e && std::isspace((unsigned char)s_[b]))
                ++b;
            while (e > b && std::isspace((unsigned char)s_[e - 1]))
                --e;
            const std::string t = s_.substr(b, e - b);
            char*             end = nullptr;
            errno                 = 0;
            const long long   v = std::strtoll(t.c_str(), &end, 10);
            const bool        good = !t.empty() && end && *end == '\0' && errno != ERANGE;
            if (ok)
                *ok = good;
            return good ? v : 0;
        }
        default: return 0;
        }
    }
    int      toInt(bool* ok = nullptr) const { return (int)toLongLong(ok); }
    unsigned toUInt(bool* ok = nullptr) const { return (unsigned)toLongLong(ok); }
    double   toDouble(bool* ok = nullptr) const
    {
        if (k_ == Kind::Real)
        {
            if (ok)
                *ok = true;
            return d_;
        }
        if (k_ == Kind::String)
        {
            size_t b = 0, e = s_.size();
            while (b < e && std::isspace((unsigned char)s_[b]))
                ++b;
            while (e > b && std::isspace((unsigned char)s_[e - 1]))
                --e;
            const std::string t = s_.substr(b, e - b);
            char*        end = nullptr;
            const double v = std::strtod(t.c_str(), &end);
            const bool   good = !t.empty() && end && *end == '\0';
            if (ok)
                *ok = good;
            return good ? v : 0.0;
        }
        return (double)toLongLong(ok);
    }
    float toFloat(bool* ok = nullptr) const { return (float)toDouble(ok); }
    bool  toBool() const
    {
        switch (k_)
        {
        case Kind::Bool:
        case Kind::Int: return i_ != 0;
        case Kind::Real: return d_ != 0.0;
        case Kind::String: return !(s_.empty() || s_ == "0" || to_lower_str(s_) == "false");
        case Kind::List: return !list_->empty();
        case Kind::Map: return !map_->empty();
        default: return false;
        }
    }
    VariantList toList() const { return k_ == Kind::List ? *list_ : VariantList(); }
    VariantMap  toMap() const { return k_ == Kind::Map ? *map_ : VariantMap(); }
    std::vector<std::string> toStringList() const
    {
        std::vector<std::string> o;
        if (k_ == Kind::List)
            for (const Variant& v : *list_)
                o.push_back(v.toString());
        return o;
    }
    template <class T>
    T value() const
    {
        if constexpr (std::is_same_v<T, std::string>)
            return toString();
        else if constexpr (std::is_same_v<T, bool>)
            return toBool();
        else if constexpr (std::is_integral_v<T>)
            return (T)toLongLong();
        else if constexpr (std::is_floating_point_v<T>)
            return (T)toDouble();
        else if constexpr (std::is_same_v<T, VariantList>)
            return toList();
        else if constexpr (std::is_same_v<T, VariantMap>)
            return toMap();
        else
            return T();
    }
    bool operator==(const Variant& o) const
    {
        if (k_ != o.k_)
            return toString() == o.toString() && k_ != Kind::None && o.k_ != Kind::None;
        switch (k_)
        {
        case Kind::None: return true;
        case Kind::Bool:
        case Kind::Int: return i_ == o.i_;
        case Kind::Real: return d_ == o.d_;
        case Kind::String: return s_ == o.s_;
        // Element by element, as Qt compares a QVariantList or a QVariantMap (two equal lists were unequal).
        case Kind::List: return list_ == o.list_ || *list_ == *o.list_;
        case Kind::Map: return map_ == o.map_ || *map_ == *o.map_;
        default: return false;
        }
    }
    bool operator!=(const Variant& o) const { return !(*this == o); }
    friend std::ostream& operator<<(std::ostream& os, const Variant& v) { return os << v.toString(); }

private:
    static std::string to_lower_str(std::string s)
    {
        for (char& c : s)
            c = (char)std::tolower((unsigned char)c);
        return s;
    }
    Kind                         k_ = Kind::None;
    long long                    i_ = 0;
    double                       d_ = 0;
    std::string                  s_;
    std::shared_ptr<VariantList> list_;
    std::shared_ptr<VariantMap>  map_;
};

//-----------------------------------------------------------------------------
// QMutex, QPointer, QElapsedTimer
//-----------------------------------------------------------------------------

class Mutex
{
public:
    void lock() { m_.lock(); }
    void unlock() { m_.unlock(); }
    bool tryLock() { return m_.try_lock(); }

private:
    std::mutex m_;
};

class MutexLocker
{
public:
    explicit MutexLocker(Mutex* m) : m_(m)
    {
        if (m_)
            m_->lock();
    }
    MutexLocker(const MutexLocker&)            = delete;
    MutexLocker& operator=(const MutexLocker&) = delete;
    ~MutexLocker() { unlock(); }
    void unlock()
    {
        if (m_)
        {
            m_->unlock();
            m_ = nullptr;
        }
    }

private:
    Mutex* m_;
};

// QPointer: null once the Object it points at is destroyed, as Qt's is (review 2026-11-04: it kept the dangling
// pointer, so the `if (p)` a Qt app guards with passed). One to what is not an Object is a plain pointer.
template <class T>
class Pointer
{
public:
    Pointer() = default;
    Pointer(T* p) { set(p); }
    Pointer& operator=(T* p)
    {
        set(p);
        return *this;
    }
    T*   data() const { return tracked_ && life_.expired() ? nullptr : p_; }
    bool isNull() const { return data() == nullptr; }
    T*   operator->() const { return data(); }
    T&   operator*() const { return *data(); }
    operator T*() const { return data(); }
    void clear() { set(nullptr); }

private:
    void set(T* p)
    {
        p_ = p;
        tracked_ = false;
        life_.reset();
        if constexpr (std::is_base_of_v<Object, T>)
            if (p)
            {
                life_    = p->life();
                tracked_ = true;
            }
    }
    T*                  p_ = nullptr;
    std::weak_ptr<void> life_;
    bool                tracked_ = false;
};

class ElapsedTimer
{
public:
    void start() { t0_ = std::chrono::steady_clock::now(); valid_ = true; }
    long long restart()
    {
        const long long e = elapsed();
        start();
        return e;
    }
    long long elapsed() const
    {
        return valid_ ? (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0_).count() : 0;
    }
    bool isValid() const { return valid_; }
    bool hasExpired(long long ms) const { return elapsed() > ms; }

private:
    std::chrono::steady_clock::time_point t0_{};
    bool                                  valid_ = false;
};

//-----------------------------------------------------------------------------
// QSysInfo, QStandardPaths, QFile, QDir, QFileInfo: the common calls, over <filesystem> and dil::platform
//-----------------------------------------------------------------------------

struct SysInfo
{
    static std::string productType()
    {
#if defined(Q_OS_ANDROID)
        return "android";
#elif defined(Q_OS_WIN)
        return "windows";
#elif defined(Q_OS_MACOS)
        return "macos";
#elif defined(Q_OS_LINUX)
        return "linux";
#else
        return "unknown";
#endif
    }
    static std::string kernelType()
    {
#if defined(Q_OS_WIN)
        return "winnt";
#elif defined(Q_OS_MACOS)
        return "darwin";
#else
        return "linux";
#endif
    }
    static std::string prettyProductName() { return productType(); }
    static std::string productVersion() { return ""; }
    static std::string currentCpuArchitecture()
    {
#if defined(__aarch64__)
        return "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
        return "x86_64";
#else
        return "unknown";
#endif
    }
};

struct StandardPaths
{
    enum StandardLocation
    {
        DesktopLocation, DocumentsLocation, FontsLocation, ApplicationsLocation, MusicLocation, MoviesLocation,
        PicturesLocation, TempLocation, HomeLocation, AppLocalDataLocation, CacheLocation, GenericDataLocation,
        RuntimeLocation, ConfigLocation, DownloadLocation, GenericCacheLocation, GenericConfigLocation,
        AppDataLocation, AppConfigLocation, PublicShareLocation, TemplatesLocation
    };
    static std::string writableLocation(StandardLocation l)
    {
        switch (l)
        {
        case TempLocation:
        case CacheLocation:
        case GenericCacheLocation:
            return dil::platform::cache_dir();
        case DocumentsLocation:
        case DownloadLocation:
        case PicturesLocation:
        case MusicLocation:
        case MoviesLocation:
        case DesktopLocation:
            return dil::platform::external_dir();
        default:
            return dil::platform::files_dir();
        }
    }
    static std::vector<std::string> standardLocations(StandardLocation l) { return { writableLocation(l) }; }
};

struct IODevice
{
    enum OpenModeFlag { NotOpen = 0, ReadOnly = 1, WriteOnly = 2, ReadWrite = 3, Append = 4, Truncate = 8, Text = 16 };
};

// A QString is UTF-8 here, and a std::filesystem::path made from a std::string reads it in the ANSI code page on
// Windows and hands it back in that page: a file under C:/Users/Jos\u00e9 was not found, and a name the page cannot
// spell threw. Every path below goes through these two.
inline std::filesystem::path path_of(const std::string& utf8)
{
#if defined(__cpp_char8_t)
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
#else
    return std::filesystem::u8path(utf8);
#endif
}
inline std::string text_of(const std::filesystem::path& p)
{
#if defined(__cpp_char8_t)
    const std::u8string s = p.generic_u8string();
    return std::string(s.begin(), s.end());
#else
    return p.generic_u8string();
#endif
}

class File : public Object, public IODevice
{
public:
    File() = default;
    explicit File(const std::string& name) : name_(name) {}
    static bool exists(const std::string& p)
    {
        std::error_code ec;
        return std::filesystem::exists(path_of(p), ec);
    }
    static bool remove(const std::string& p)
    {
        std::error_code ec;
        return std::filesystem::remove(path_of(p), ec);
    }
    static bool copy(const std::string& from, const std::string& to)
    {
        std::error_code ec;
        std::filesystem::copy_file(path_of(from), path_of(to), std::filesystem::copy_options::none, ec);
        return !ec;
    }
    static bool rename(const std::string& a, const std::string& b)
    {
        std::error_code ec;
        std::filesystem::rename(path_of(a), path_of(b), ec);
        return !ec;
    }
    bool exists() const { return exists(name_); }
    bool remove() { return remove(name_); }
    bool copy(const std::string& to) { return copy(name_, to); }
    bool rename(const std::string& to)
    {
        const bool ok = rename(name_, to);
        if (ok)
            name_ = to;
        return ok;
    }
    void        setFileName(const std::string& n) { name_ = n; }
    std::string fileName() const { return name_; }
    long long   size() const
    {
        std::error_code ec;
        const auto      n = std::filesystem::file_size(path_of(name_), ec);
        return ec ? 0 : (long long)n;
    }

    // As QFile::open: WriteOnly alone truncates; ReadWrite keeps what is there (it truncated, losing the file a
    // Qt app opened to update); Append writes at the end; a file to write that is not there is made.
    bool open(int mode)
    {
        close();
        if (mode & Append)
            mode |= WriteOnly;
        std::ios::openmode m = std::ios::binary;
        if (mode & ReadOnly)
            m |= std::ios::in;
        if (mode & WriteOnly)
        {
            m |= std::ios::out;
            if (mode & Append)
                m |= std::ios::app;
            else if ((mode & Truncate) || !(mode & ReadOnly))
                m |= std::ios::trunc;
            else if (!exists())
                std::ofstream(path_of(name_), std::ios::binary).close();   // in|out opens only a file that exists
        }
        f_.open(path_of(name_), m);
        return f_.is_open();
    }
    bool isOpen() const { return f_.is_open(); }
    void close()
    {
        if (f_.is_open())
            f_.close();
    }
    bool        flush() { f_.flush(); return f_.good(); }
    bool        atEnd() { return f_.peek() == std::char_traits<char>::eof(); }
    std::string readAll()
    {
        std::ostringstream ss;
        ss << f_.rdbuf();
        return ss.str();
    }
    std::string readLine()
    {
        std::string l;
        if (std::getline(f_, l) && !f_.eof())   // the last line keeps no '\n' it did not have
            l += '\n';
        return l;
    }
    long long write(const std::string& s)
    {
        f_.write(s.data(), (std::streamsize)s.size());
        return f_.good() ? (long long)s.size() : -1;   // as QIODevice::write
    }
    long long write(const char* s, long long n)
    {
        f_.write(s, (std::streamsize)n);
        return f_.good() ? n : -1;
    }
    ~File() override { close(); }

private:
    std::string   name_;
    std::fstream  f_;
};

class FileInfo
{
public:
    FileInfo() = default;
    explicit FileInfo(const std::string& p) : p_(path_of(p)) {}
    bool        exists() const { std::error_code ec; return std::filesystem::exists(p_, ec); }
    bool        isDir() const { std::error_code ec; return std::filesystem::is_directory(p_, ec); }
    bool        isFile() const { std::error_code ec; return std::filesystem::is_regular_file(p_, ec); }
    std::string fileName() const { return text_of(p_.filename()); }
    std::string baseName() const
    {
        const std::string n = fileName();
        const size_t      d = n.find('.');
        return d == std::string::npos ? n : n.substr(0, d);
    }
    std::string completeBaseName() const { return text_of(p_.stem()); }
    std::string suffix() const
    {
        const std::string e = text_of(p_.extension());
        return e.empty() ? e : e.substr(1);
    }
    std::string absoluteFilePath() const { std::error_code ec; return text_of(std::filesystem::absolute(p_, ec)); }
    std::string absolutePath() const { std::error_code ec; return text_of(std::filesystem::absolute(p_, ec).parent_path()); }
    std::string filePath() const { return text_of(p_); }
    std::string path() const { return text_of(p_.parent_path()); }
    long long   size() const { std::error_code ec; const auto n = std::filesystem::file_size(p_, ec); return ec ? 0 : (long long)n; }

private:
    std::filesystem::path p_;
};

class Dir
{
public:
    Dir() = default;
    explicit Dir(const std::string& p) : p_(path_of(p)) {}
    bool        exists() const { std::error_code ec; return std::filesystem::is_directory(p_, ec); }
    static bool exists(const std::string& p) { std::error_code ec; return std::filesystem::is_directory(path_of(p), ec); }
    // Under this directory, as QDir's are (a relative one was made under the working directory instead).
    bool        mkpath(const std::string& p) const { std::error_code ec; std::filesystem::create_directories(p_ / path_of(p), ec); return !ec; }
    bool        mkdir(const std::string& p) const { std::error_code ec; return std::filesystem::create_directory(p_ / path_of(p), ec); }
    bool        mkpath() const { std::error_code ec; std::filesystem::create_directories(p_, ec); return !ec; }
    bool        removeRecursively() const { std::error_code ec; std::filesystem::remove_all(p_, ec); return !ec; }
    std::string path() const { return text_of(p_); }
    std::string absolutePath() const { std::error_code ec; return text_of(std::filesystem::absolute(p_, ec)); }
    std::string filePath(const std::string& name) const { return text_of(p_ / path_of(name)); }
    std::string absoluteFilePath(const std::string& name) const { std::error_code ec; return text_of(std::filesystem::absolute(p_ / path_of(name), ec)); }
    static char separator() { return '/'; }
    // No slash left at the end but a root's, as QDir::cleanPath ("a/b/" is "a/b").
    static std::string cleanPath(const std::string& p)
    {
        std::string o = text_of(path_of(p).lexically_normal());
        while (o.size() > 1 && o.back() == '/' && !(o.size() == 3 && o[1] == ':'))
            o.pop_back();
        return o;
    }
    static std::string toNativeSeparators(const std::string& p) { return p; }
    static std::string fromNativeSeparators(const std::string& p)
    {
        std::string o = p;
        std::replace(o.begin(), o.end(), '\\', '/');
        return o;
    }
    static std::string homePath() { return dil::platform::files_dir(); }
    static std::string tempPath() { return dil::platform::cache_dir(); }
    static std::string currentPath() { std::error_code ec; return text_of(std::filesystem::current_path(ec)); }

private:
    std::filesystem::path p_;
};

//-----------------------------------------------------------------------------
// Single instance and the QML engine: nothing for DIL to do, so nothing here does it
//-----------------------------------------------------------------------------

// QLocalServer / QLocalSocket as a Qt app uses them to keep one instance running: an Android activity is a single
// instance already (launchMode singleTop), so there is never a previous one to find.
class LocalServer : public Object
{
public:
    Signal<> newConnection;
    static bool removeServer(const std::string&) { return true; }
    bool        listen(const std::string&) { return true; }
    void        close() {}
    bool        isListening() const { return false; }
};

class LocalSocket : public Object
{
public:
    enum OpenModeFlag { NotOpen = 0, ReadOnly = 1, WriteOnly = 2, ReadWrite = 3 };
    void connectToServer(const std::string&, int = ReadWrite) {}
    bool waitForConnected(int = 30000) { return false; }
    void close() {}
};

// QQmlEngine*: held by some classes that gave QML a handle on themselves; there is no engine to hold.
struct QmlEngine
{
};

//-----------------------------------------------------------------------------
// qDebug() and friends: a line in the log (logcat on the phone, stderr on the desktop)
//-----------------------------------------------------------------------------

class LogStream
{
public:
    explicit LogStream(dil::LogLevel level) : level_(level) {}
    LogStream(const LogStream&)            = delete;
    LogStream& operator=(const LogStream&) = delete;
    ~LogStream()
    {
        std::string s = ss_.str();
        if (!s.empty() && s.back() == ' ')
            s.pop_back();
        dil::log_text(level_, DIL_COMPAT_LOG_TAG, s.c_str());
    }
    template <class T>
    LogStream& operator<<(const T& v)
    {
        ss_ << v << ' ';
        return *this;
    }
    template <class T>
    LogStream& operator<<(const std::vector<T>& v)
    {
        ss_ << '(';
        for (size_t i = 0; i < v.size(); ++i)
            ss_ << (i ? ", " : "") << v[i];
        ss_ << ") ";
        return *this;
    }
    LogStream& noquote() { return *this; }
    LogStream& nospace() { return *this; }
    LogStream& quote() { return *this; }

private:
    dil::LogLevel      level_;
    std::ostringstream ss_;
};

} // namespace dil_compat

// QList's `list << a << b`
template <class T, class V>
std::vector<T>& operator<<(std::vector<T>& v, V&& x)
{
    v.push_back(std::forward<V>(x));
    return v;
}

#define qDebug() ::dil_compat::LogStream(::dil::LogLevel::Debug)
#define qInfo() ::dil_compat::LogStream(::dil::LogLevel::Info)
#define qWarning() ::dil_compat::LogStream(::dil::LogLevel::Warning)
#define qCritical() ::dil_compat::LogStream(::dil::LogLevel::Error)
#define qFatal(...) (::dil::log_error(DIL_COMPAT_LOG_TAG, __VA_ARGS__), std::abort())

// The Dil:: constants the converted classes name (item roles, case, connection types, date formats).
namespace Dil {
enum ItemDataRole { DisplayRole = 0, DecorationRole = 1, EditRole = 2, ToolTipRole = 3, StatusTipRole = 4, WhatsThisRole = 5, UserRole = 0x0100 };
enum CaseSensitivity { CaseInsensitive = 0, CaseSensitive = 1 };
enum ConnectionType { AutoConnection = 0, DirectConnection = 1, QueuedConnection = 2, BlockingQueuedConnection = 3, UniqueConnection = 0x80, SingleShotConnection = 0x100 };
enum DateFormat { TextDate = 0, ISODate = 1, ISODateWithMs = 9, RFC2822Date = 8 };
enum SplitBehaviorFlags { KeepEmptyParts = 0, SkipEmptyParts = 1 };
} // namespace Dil

template <class C>
void qDeleteAll(const C& c)
{
    for (auto* p : c)
        delete p;
}
template <class It>
void qDeleteAll(It b, It e)
{
    for (; b != e; ++b)
        delete *b;
}

//-----------------------------------------------------------------------------
// Numbers
//-----------------------------------------------------------------------------

template <class T>
constexpr T qBound(T lo, T v, T hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}
template <class A, class B>
constexpr auto qMax(A a, B b) -> std::common_type_t<A, B>
{
    return a < b ? b : a;
}
template <class A, class B>
constexpr auto qMin(A a, B b) -> std::common_type_t<A, B>
{
    return b < a ? b : a;
}
template <class T>
constexpr T qAbs(T v)
{
    return v < 0 ? -v : v;
}
inline int qRound(double d)
{
    return (int)(d >= 0.0 ? d + 0.5 : d - 0.5);
}
inline long long qRound64(double d)
{
    return (long long)(d >= 0.0 ? d + 0.5 : d - 0.5);
}
inline bool qFuzzyCompare(double a, double b)
{
    return std::abs(a - b) * 1000000000000. <= std::min(std::abs(a), std::abs(b));
}
inline bool qFuzzyIsNull(double d)
{
    return std::abs(d) <= 0.000000000001;
}
inline bool qIsNaN(double d)
{
    return std::isnan(d);
}
inline bool qIsInf(double d)
{
    return std::isinf(d);
}

using qint8   = std::int8_t;
using quint8  = std::uint8_t;
using qint16  = std::int16_t;
using quint16 = std::uint16_t;
using qint32  = std::int32_t;
using quint32 = std::uint32_t;
using qint64  = std::int64_t;
using quint64 = std::uint64_t;
using qreal   = double;
using uint    = unsigned int;
using qsizetype = std::ptrdiff_t;

//-----------------------------------------------------------------------------
// Qt's methods as free functions; each picks its implementation from the argument's real type
//-----------------------------------------------------------------------------

namespace dil_compat {

template <int N>
struct prio : prio<N - 1>
{
};
template <>
struct prio<0>
{
};

// ---- size ------------------------------------------------------------------

template <class T>
auto len_(const T& x, prio<1>) -> decltype(static_cast<int>(x.size()))
{
    return static_cast<int>(x.size());
}
template <class T>
auto len_(const T& x, prio<0>) -> decltype(x.length())
{
    return x.length();
}
// Qt's size(), count() and length() are signed: `s.size() - 1` is -1 for an empty string.
template <class T>
auto len(const T& x) -> decltype(len_(x, prio<1>()))
{
    return len_(x, prio<1>());
}

template <class T>
auto is_empty_(const T& x, prio<2>) -> decltype(x.empty())
{
    return x.empty();
}
template <class T>
auto is_empty_(const T& x, prio<1>) -> decltype(x.isEmpty())
{
    return x.isEmpty();
}
template <class T>
auto is_empty_(const T& x, prio<0>) -> decltype(x.isNull())
{
    return x.isNull();
}
template <class T>
bool is_empty(const T& x)
{
    return is_empty_(x, prio<2>());
}

// ---- strings -----------------------------------------------------------------

inline std::string to_std(const std::string& s)
{
    return s;
}
inline std::string from_std(const std::string& s)
{
    return s;
}
inline std::string from_utf8(const std::string& s)
{
    return s;
}
inline std::string from_latin1(const std::string& s)
{
    return s;
}
inline std::string from_utf8(const char* s)
{
    return s ? std::string(s) : std::string();
}
inline std::string from_utf8(const char* s, int n)
{
    return s ? std::string(s, n < 0 ? std::strlen(s) : (size_t)n) : std::string();
}
inline std::string to_utf8(const std::string& s)
{
    return s;
}
inline const std::string& to_latin1(const std::string& s)
{
    return s;
}

// QString's toLower and toUpper are the whole of Unicode ("A\u00c7\u00c3O" and "a\u00e7\u00e3o"); these went byte by byte.
inline std::string to_lower(const std::string& s)
{
    return dil::ucase::lower(s);
}
inline std::string to_upper(const std::string& s)
{
    return dil::ucase::upper(s);
}
inline std::string trimmed(const std::string& s)
{
    size_t b = 0, e = s.size();
    while (b < e && std::isspace((unsigned char)s[b]))
        ++b;
    while (e > b && std::isspace((unsigned char)s[e - 1]))
        --e;
    return s.substr(b, e - b);
}
inline std::string simplified(const std::string& s)
{
    std::string o;
    bool        sp = false;
    for (const char c : s)
    {
        if (std::isspace((unsigned char)c))
        {
            sp = true;
            continue;
        }
        if (sp && !o.empty())
            o += ' ';
        sp = false;
        o += c;
    }
    return o;
}

// A number past the type's range is 0 with *ok false, as QString::toInt says (strtol's LONG_MAX, or a long cut
// down to an int, came back as a good value).
inline long long to_longlong(const std::string& s, bool* ok = nullptr, int base = 10)
{
    const std::string t = trimmed(s);
    char*             end = nullptr;
    errno                 = 0;
    const long long   v    = std::strtoll(t.c_str(), &end, base);
    const bool        good = !t.empty() && end && *end == '\0' && errno != ERANGE;
    if (ok)
        *ok = good;
    return good ? v : 0;
}
// QString::toULongLong: the whole unsigned range, and a sign-led "-1" is 0 with *ok false (strtoull wraps it).
inline unsigned long long to_ulonglong(const std::string& s, bool* ok = nullptr, int base = 10)
{
    const std::string t = trimmed(s);
    char*             end = nullptr;
    errno                 = 0;
    const unsigned long long v = std::strtoull(t.c_str(), &end, base);
    const bool good = !t.empty() && t[0] != '-' && end && *end == '\0' && errno != ERANGE;
    if (ok)
        *ok = good;
    return good ? v : 0;
}
inline int to_int(const std::string& s, bool* ok = nullptr, int base = 10)
{
    bool            good = false;
    const long long v    = to_longlong(s, &good, base);
    good                 = good && v >= INT32_MIN && v <= INT32_MAX;
    if (ok)
        *ok = good;
    return good ? (int)v : 0;
}
inline unsigned to_uint(const std::string& s, bool* ok = nullptr, int base = 10)
{
    bool            good = false;
    const long long v    = to_longlong(s, &good, base);
    good                 = good && v >= 0 && v <= (long long)UINT32_MAX;
    if (ok)
        *ok = good;
    return good ? (unsigned)v : 0u;
}
inline double to_double(const std::string& s, bool* ok = nullptr)
{
    const std::string t = trimmed(s);
    char*             end = nullptr;
    const double      v = std::strtod(t.c_str(), &end);
    const bool        good = !t.empty() && end && *end == '\0';
    if (ok)
        *ok = good;
    return good ? v : 0.0;
}
inline float to_float(const std::string& s, bool* ok = nullptr)
{
    return (float)to_double(s, ok);
}

// the Variant conversions (templates that take a Variant and nothing convertible to one: a "3.5" is a string's)
template <class V, class = std::enable_if_t<std::is_same_v<V, Variant>>>
int to_int(const V& v, bool* ok = nullptr, int = 10)
{
    return v.toInt(ok);
}
template <class V, class = std::enable_if_t<std::is_same_v<V, Variant>>>
long long to_longlong(const V& v, bool* ok = nullptr, int = 10)
{
    return v.toLongLong(ok);
}
template <class V, class = std::enable_if_t<std::is_same_v<V, Variant>>>
unsigned long long to_ulonglong(const V& v, bool* ok = nullptr, int = 10)
{
    return (unsigned long long)v.toLongLong(ok);
}
template <class V, class = std::enable_if_t<std::is_same_v<V, Variant>>>
unsigned to_uint(const V& v, bool* ok = nullptr, int = 10)
{
    return v.toUInt(ok);
}
template <class V, class = std::enable_if_t<std::is_same_v<V, Variant>>>
double to_double(const V& v, bool* ok = nullptr)
{
    return v.toDouble(ok);
}
template <class V, class = std::enable_if_t<std::is_same_v<V, Variant>>>
float to_float(const V& v, bool* ok = nullptr)
{
    return v.toFloat(ok);
}

// QString::number(...)
inline std::string number(int v)
{
    return std::to_string(v);
}
inline std::string number(unsigned v)
{
    return std::to_string(v);
}
inline std::string number(long v)
{
    return std::to_string(v);
}
inline std::string number(long long v)
{
    return std::to_string(v);
}
inline std::string number(unsigned long long v)
{
    return std::to_string(v);
}
inline std::string number(unsigned long v)   // size_t on Linux and macOS: every other overload was as good a match
{
    return std::to_string(v);
}
inline std::string number(double v, char fmt = 'g', int prec = 6)
{
    // Qt's formats; anything else is 'g' -- a %x or %s handed a double was
    // undefined. And as long as it comes out: into 64 bytes, 1e70 in 'f' (or
    // 'g' at a precision of 80) was cut short without a word (review
    // 2026-11-06).
    if (fmt != 'e' && fmt != 'E' && fmt != 'f' && fmt != 'F' && fmt != 'g' && fmt != 'G')
        fmt = 'g';
    if (prec < 0)
        prec = 6;
    if (prec > 1000)
        prec = 1000;
    const char f[8] = { '%', '.', '*', fmt, 0 };
    char       buf[64];
    const int  n = std::snprintf(buf, sizeof buf, f, prec, v);
    if (n < (int)sizeof buf)
        return n > 0 ? std::string(buf, (size_t)n) : std::string();
    std::string out((size_t)n + 1, '\0');
    std::snprintf(&out[0], out.size(), f, prec, v);
    out.resize((size_t)n);
    return out;
}
inline std::string number(float v, char fmt = 'g', int prec = 6)
{
    return number((double)v, fmt, prec);
}
inline std::string number(long long v, int base)
{
    // Qt takes a base outside 2..36 as 10 (with a warning); here base 0
    // divided by zero and base 1 never finished (review 2026-11-06).
    if (base < 2 || base > 36 || base == 10)
        return std::to_string(v);
    std::string o;
    bool        neg = v < 0;
    unsigned long long u = neg ? 0ull - (unsigned long long)v : (unsigned long long)v;
    do
    {
        const int d = (int)(u % (unsigned)base);
        o += (char)(d < 10 ? '0' + d : 'a' + d - 10);
        u /= (unsigned)base;
    } while (u);
    if (neg)
        o += '-';
    std::reverse(o.begin(), o.end());
    return o;
}
inline std::string number(int v, int base)
{
    return number((long long)v, base);
}

// QString::arg: replaces the lowest %N with the value.
// %L1 is the same escape, asking for the locale's digit grouping (Qt's); the value goes in as it is, rather than the
// escape staying on the screen.
inline std::string arg_str(const std::string& fmt, const std::string& v)
{
    const auto digits_at = [&fmt](size_t i) {
        if (fmt[i] != '%')
            return (size_t)0;
        return i + 1 < fmt.size() && fmt[i + 1] == 'L' ? i + 2 : i + 1;
    };
    int lowest = 100;
    for (size_t i = 0; i + 1 < fmt.size(); ++i)
    {
        const size_t d = digits_at(i);
        if (d && d < fmt.size() && std::isdigit((unsigned char)fmt[d]))
        {
            int n = fmt[d] - '0';
            if (d + 1 < fmt.size() && std::isdigit((unsigned char)fmt[d + 1]))
                n = n * 10 + (fmt[d + 1] - '0');
            lowest = std::min(lowest, n);
        }
    }
    if (lowest == 100)
        return fmt;
    const std::string key = std::to_string(lowest);
    std::string       o;
    for (size_t i = 0; i < fmt.size();)
    {
        const size_t d = digits_at(i);
        if (d && d < fmt.size() && fmt.compare(d, key.size(), key) == 0 &&
            !(d + key.size() < fmt.size() && std::isdigit((unsigned char)fmt[d + key.size()])))
        {
            o += v;
            i = d + key.size();
        }
        else
            o += fmt[i++];
    }
    return o;
}
// QString::arg's field width: positive pads on the left, negative on the
// right (replaceArgEscapes); a number filled with '0' keeps its sign in front
// of the zeros (QLocaleData::ZeroPadded): arg(-5, 4, 10, '0') is "-005".
inline std::string arg_pad(std::string v, int width, char fill, bool number)
{
    const size_t w = (size_t)(width < 0 ? -(long long)width : width);
    if (v.size() >= w)
        return v;
    const size_t n = w - v.size();
    if (width < 0)
        return v + std::string(n, fill);
    if (number && fill == '0' && !v.empty() && (v[0] == '-' || v[0] == '+'))
        return v.substr(0, 1) + std::string(n, '0') + v.substr(1);
    return std::string(n, fill) + v;
}
inline std::string arg(const std::string& fmt, const std::string& v, int width = 0, char fill = ' ')
{
    return arg_str(fmt, arg_pad(v, width, fill, false));
}
inline std::string arg(const std::string& fmt, const char* v)
{
    return arg_str(fmt, v ? v : "");
}
inline std::string arg(const std::string& fmt, long long v, int width = 0, int base = 10, char fill = ' ')
{
    return arg_str(fmt, arg_pad(number(v, base), width, fill, true));
}
inline std::string arg(const std::string& fmt, int v, int width = 0, int base = 10, char fill = ' ')
{
    return arg(fmt, (long long)v, width, base, fill);
}
// Not through int: a long is 64 bits on Linux and macOS, and an unsigned past
// INT_MAX came out negative.
inline std::string arg(const std::string& fmt, long v, int width = 0, int base = 10, char fill = ' ')
{
    return arg(fmt, (long long)v, width, base, fill);
}
inline std::string arg(const std::string& fmt, unsigned v, int width = 0, int base = 10, char fill = ' ')
{
    return arg(fmt, (long long)v, width, base, fill);
}
// quint64 and size_t: every other overload was as good a match, so `.arg(n)` did not compile. Base 10 only past the
// range of a long long, whose digits to_string has.
inline std::string arg(const std::string& fmt, unsigned long long v, int width = 0, int base = 10, char fill = ' ')
{
    return arg_str(fmt, arg_pad(base == 10 ? std::to_string(v) : number((long long)v, base), width, fill, true));
}
inline std::string arg(const std::string& fmt, unsigned long v, int width = 0, int base = 10, char fill = ' ')
{
    return arg(fmt, (unsigned long long)v, width, base, fill);
}
inline std::string arg(const std::string& fmt, double v, int width = 0, char f = 'g', int prec = -1, char fill = ' ')
{
    return arg_str(fmt, arg_pad(number(v, f, prec < 0 ? 6 : prec), width, fill, true));
}
inline std::string arg(const std::string& fmt, bool v)
{
    return arg_str(fmt, v ? "true" : "false");
}
inline std::string arg(const std::string& fmt, char v)
{
    return arg_str(fmt, std::string(1, v));
}

inline bool starts_with(const std::string& s, const std::string& p)
{
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}
inline bool starts_with(const std::string& s, const char* p)
{
    return starts_with(s, std::string(p));
}
inline bool starts_with(const std::string& s, char c)
{
    return !s.empty() && s[0] == c;
}
inline bool ends_with(const std::string& s, const std::string& p)
{
    return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}
inline bool ends_with(const std::string& s, const char* p)
{
    return ends_with(s, std::string(p));
}
inline bool ends_with(const std::string& s, char c)
{
    return !s.empty() && s.back() == c;
}

inline std::string mid(const std::string& s, int pos, int n = -1)
{
    if (pos > 0 && (size_t)pos > s.size())
        return std::string();
    // Before the start: what is left of the span, as QContainerImplHelper::mid (n < 0 is the rest, so the whole).
    if (pos < 0)
    {
        if (n < 0 || (long long)n + pos >= (long long)s.size())
            return s;
        if ((long long)n + pos <= 0)
            return std::string();
        n += pos;
        pos = 0;
    }
    return n < 0 ? s.substr((size_t)pos) : s.substr((size_t)pos, (size_t)n);
}
inline std::string left(const std::string& s, int n)
{
    return n < 0 ? s : s.substr(0, (size_t)n);
}
inline std::string right(const std::string& s, int n)
{
    return n < 0 || (size_t)n >= s.size() ? s : s.substr(s.size() - (size_t)n);
}

// A negative `from` counts from the end, as QString::indexOf's does (-1: the last character).
inline size_t index_from(const std::string& s, int from)
{
    if (from >= 0)
        return (size_t)from;
    const long long f = (long long)s.size() + from;
    return f < 0 ? 0 : (size_t)f;
}
inline int index_of(const std::string& s, const std::string& sub, int from = 0)
{
    const size_t at = s.find(sub, index_from(s, from));
    return at == std::string::npos ? -1 : (int)at;
}
inline int index_of(const std::string& s, char c, int from = 0)
{
    const size_t at = s.find(c, index_from(s, from));
    return at == std::string::npos ? -1 : (int)at;
}
inline int index_of(const std::string& s, const char* sub, int from = 0)
{
    return index_of(s, std::string(sub), from);
}
inline int last_index_of(const std::string& s, const std::string& sub)
{
    const size_t at = s.rfind(sub);
    return at == std::string::npos ? -1 : (int)at;
}
inline int last_index_of(const std::string& s, char c)
{
    const size_t at = s.rfind(c);
    return at == std::string::npos ? -1 : (int)at;
}
inline int last_index_of(const std::string& s, const char* sub)
{
    return last_index_of(s, std::string(sub));
}

// QString::split(sep, behavior = KeepEmptyParts)
inline std::vector<std::string> split(const std::string& s, const std::string& sep, bool keep_empty = true)
{
    std::vector<std::string> out;
    if (sep.empty())
    {
        for (const char c : s)
            out.push_back(std::string(1, c));
        return out;
    }
    size_t b = 0;
    for (;;)
    {
        const size_t e = s.find(sep, b);
        const std::string part = s.substr(b, e == std::string::npos ? std::string::npos : e - b);
        if (keep_empty || !part.empty())
            out.push_back(part);
        if (e == std::string::npos)
            return out;
        b = e + sep.size();
    }
}
inline std::vector<std::string> split(const std::string& s, char sep, bool keep_empty = true)
{
    return split(s, std::string(1, sep), keep_empty);
}
inline std::vector<std::string> split(const std::string& s, const char* sep, bool keep_empty = true)
{
    return split(s, std::string(sep), keep_empty);
}
inline std::string join(const std::vector<std::string>& v, const std::string& sep = std::string())
{
    std::string o;
    for (size_t i = 0; i < v.size(); ++i)
        o += (i ? sep : std::string()) + v[i];
    return o;
}

// QString::replace(a, b): in place, and the string back
inline std::string& replace_in_place(std::string& s, const std::string& a, const std::string& b)
{
    if (a.empty())
        return s;
    size_t at = 0;
    while ((at = s.find(a, at)) != std::string::npos)
    {
        s.replace(at, a.size(), b);
        at += b.size();
    }
    return s;
}
inline std::string& replace_in_place(std::string& s, const char* a, const char* b)
{
    return replace_in_place(s, std::string(a), std::string(b));
}
inline std::string& replace_in_place(std::string& s, char a, char b)
{
    std::replace(s.begin(), s.end(), a, b);
    return s;
}
inline std::string& replace_in_place(std::string& s, const std::string& a, const char* b)
{
    return replace_in_place(s, a, std::string(b));
}
inline std::string& replace_in_place(std::string& s, const char* a, const std::string& b)
{
    return replace_in_place(s, std::string(a), b);
}
// QString::replace(pos, n, after): a position past the end changes nothing (std::string's threw), and what
// runs past the end, or a negative n, stops at the end.
inline std::string& replace_in_place(std::string& s, int pos, int n, const std::string& b)
{
    if (pos < 0 || (size_t)pos > s.size())
        return s;
    const size_t rest = s.size() - (size_t)pos;
    s.replace((size_t)pos, n < 0 || (size_t)n > rest ? rest : (size_t)n, b);
    return s;
}

// ---- containers --------------------------------------------------------------

template <class T, class V>
auto append_(T& c, V&& v, prio<3>) -> decltype(c.push_back(std::forward<V>(v)), c)
{
    c.push_back(std::forward<V>(v));
    return c;
}
template <class T, class V>
auto append_(T& c, V&& v, prio<2>) -> decltype(c.insert(std::forward<V>(v)), c)
{
    c.insert(std::forward<V>(v));
    return c;
}
template <class T, class V>
auto append_(T& c, V&& v, prio<1>) -> decltype(c.append(std::forward<V>(v)), c)
{
    c.append(std::forward<V>(v));
    return c;
}
inline std::string& append(std::string& s, const std::string& v)
{
    s += v;
    return s;
}
inline std::string& append(std::string& s, const char* v)
{
    s += v;
    return s;
}
inline std::string& append(std::string& s, char v)
{
    s += v;
    return s;
}
template <class T, class V>
auto append(T& c, V&& v) -> decltype(append_(c, std::forward<V>(v), prio<3>()))
{
    return append_(c, std::forward<V>(v), prio<3>());
}
template <class T>
std::vector<T>& append(std::vector<T>& c, const std::vector<T>& more)
{
    c.insert(c.end(), more.begin(), more.end());
    return c;
}
template <class T, class V>
auto prepend(std::vector<T>& c, V&& v) -> std::vector<T>&
{
    c.insert(c.begin(), std::forward<V>(v));
    return c;
}
inline std::string& prepend(std::string& s, const std::string& v)
{
    s.insert(0, v);
    return s;
}

template <class T>
auto first(const T& c) -> decltype(c.front())
{
    return c.front();
}
template <class T>
auto last(const T& c) -> decltype(c.back())
{
    return c.back();
}

// contains: strings (substring), vectors (element), sets and maps (key)
inline bool contains(const std::string& s, const std::string& sub)
{
    return s.find(sub) != std::string::npos;
}
inline bool contains(const std::string& s, const char* sub)
{
    return s.find(sub) != std::string::npos;
}
inline bool contains(const std::string& s, char c)
{
    return s.find(c) != std::string::npos;
}
template <class T, class V>
bool contains(const std::vector<T>& c, const V& v)
{
    return std::find(c.begin(), c.end(), v) != c.end();
}
template <class K, class C, class A, class V>
auto contains(const std::set<K, C, A>& c, const V& v) -> decltype(c.count(v) != 0)
{
    return c.count(v) != 0;
}
template <class K, class V, class C, class A, class Q>
bool contains(const std::map<K, V, C, A>& c, const Q& k)
{
    return c.count(k) != 0;
}
template <class K, class V, class Q>
bool contains(const Map<K, V>& c, const Q& k)
{
    return c.count(k) != 0;
}
template <class K, class V, class Q>
bool contains(const Hash<K, V>& c, const Q& k)
{
    return c.count(k) != 0;
}
template <class K, class V, class H, class E, class A, class Q>
bool contains(const std::unordered_map<K, V, H, E, A>& c, const Q& k)
{
    return c.count(k) != 0;
}
template <class K, class H, class E, class A, class Q>
bool contains(const std::unordered_set<K, H, E, A>& c, const Q& k)
{
    return c.count(k) != 0;
}

template <class T, class V>
int index_of(const std::vector<T>& c, const V& v, int from = 0)
{
    for (size_t i = from < 0 ? 0 : (size_t)from; i < c.size(); ++i)
        if (c[i] == v)
            return (int)i;
    return -1;
}
template <class T, class V>
int last_index_of(const std::vector<T>& c, const V& v)
{
    for (size_t i = c.size(); i > 0; --i)
        if (c[i - 1] == v)
            return (int)(i - 1);
    return -1;
}

// value(key[, default]) of a map; value(i[, default]) of a list
template <class K, class V, class C, class A, class Q>
V value(const std::map<K, V, C, A>& m, const Q& k, const V& def = V())
{
    const auto it = m.find(k);
    return it == m.end() ? def : it->second;
}
template <class K, class V, class H, class E, class A, class Q>
V value(const std::unordered_map<K, V, H, E, A>& m, const Q& k, const V& def = V())
{
    const auto it = m.find(k);
    return it == m.end() ? def : it->second;
}
template <class K, class V, class Q>
V value(const Map<K, V>& m, const Q& k, const V& def = V())
{
    const auto it = m.find(k);
    return it == m.end() ? def : it->second;
}
template <class K, class V, class Q>
V value(const Hash<K, V>& m, const Q& k, const V& def = V())
{
    const auto it = m.find(k);
    return it == m.end() ? def : it->second;
}
template <class T>
T value(const std::vector<T>& v, int i, const T& def = T())
{
    return i >= 0 && (size_t)i < v.size() ? v[(size_t)i] : def;
}

// insert(i, v) of a list; insert(key, value) of a map; insert(v) of a set
template <class T>
auto insert(std::vector<T>& c, int i, const T& v) -> std::vector<T>&
{
    c.insert(c.begin() + (i < 0 ? 0 : std::min<size_t>((size_t)i, c.size())), v);
    return c;
}
template <class K, class V, class C, class A, class Q>
auto insert(std::map<K, V, C, A>& m, const Q& k, const V& v) -> std::map<K, V, C, A>&
{
    m[k] = v;
    return m;
}
template <class K, class V, class H, class E, class A, class Q>
auto insert(std::unordered_map<K, V, H, E, A>& m, const Q& k, const V& v) -> std::unordered_map<K, V, H, E, A>&
{
    m[k] = v;
    return m;
}
template <class K, class V, class Q>
Map<K, V>& insert(Map<K, V>& m, const Q& k, const V& v)
{
    m[k] = v;
    return m;
}
template <class K, class V, class Q>
Hash<K, V>& insert(Hash<K, V>& m, const Q& k, const V& v)
{
    m[k] = v;
    return m;
}
template <class K, class C, class A, class V>
auto insert(std::set<K, C, A>& s, const V& v) -> std::set<K, C, A>&
{
    s.insert(v);
    return s;
}
// QString::insert: a position past the end pads with spaces up to it; std::string's threw (an abort here, built
// without exceptions), and so did a negative one, which changes nothing in Qt (review 2026-11-06b).
inline std::string& insert(std::string& s, int pos, const std::string& v)
{
    if (pos < 0)
        return s;
    if ((size_t)pos > s.size())
        s.resize((size_t)pos, ' ');
    s.insert((size_t)pos, v);
    return s;
}
inline std::string& insert(std::string& s, int pos, const char* v)
{
    return insert(s, pos, std::string(v ? v : ""));
}
inline std::string& insert(std::string& s, int pos, char c)
{
    return insert(s, pos, std::string(1, c));
}

// remove(key) of a map or set; remove(pos, n) of a string; remove(value) of a list removes every one
template <class K, class V, class C, class A, class Q>
bool remove(std::map<K, V, C, A>& m, const Q& k)
{
    return m.erase(k) != 0;
}
template <class K, class V, class H, class E, class A, class Q>
bool remove(std::unordered_map<K, V, H, E, A>& m, const Q& k)
{
    return m.erase(k) != 0;
}
template <class K, class V, class Q>
bool remove(Map<K, V>& m, const Q& k)
{
    return m.erase(k) != 0;
}
template <class K, class V, class Q>
bool remove(Hash<K, V>& m, const Q& k)
{
    return m.erase(k) != 0;
}
template <class K, class C, class A, class Q>
bool remove(std::set<K, C, A>& s, const Q& k)
{
    return s.erase(k) != 0;
}
inline std::string& remove(std::string& s, int pos, int n)
{
    if (pos >= 0 && (size_t)pos < s.size())
        s.erase((size_t)pos, n < 0 ? std::string::npos : (size_t)n);
    return s;
}
inline std::string& remove(std::string& s, const std::string& sub)
{
    return replace_in_place(s, sub, std::string());
}
template <class T>
std::vector<T>& remove_at(std::vector<T>& c, int i)
{
    if (i >= 0 && (size_t)i < c.size())
        c.erase(c.begin() + i);
    return c;
}
template <class T, class V>
int remove_all(std::vector<T>& c, const V& v)
{
    const size_t before = c.size();
    c.erase(std::remove(c.begin(), c.end(), v), c.end());
    return (int)(before - c.size());
}
template <class T>
T take_first(std::vector<T>& c)
{
    T v = std::move(c.front());
    c.erase(c.begin());
    return v;
}
template <class T>
T take_last(std::vector<T>& c)
{
    T v = std::move(c.back());
    c.pop_back();
    return v;
}
template <class T>
void remove_first(std::vector<T>& c)
{
    if (!c.empty())
        c.erase(c.begin());
}
template <class T>
void remove_last(std::vector<T>& c)
{
    if (!c.empty())
        c.pop_back();
}

// keys() / values() of a map
template <class K, class V, class C, class A>
std::vector<K> keys(const std::map<K, V, C, A>& m)
{
    std::vector<K> o;
    for (const auto& kv : m)
        o.push_back(kv.first);
    return o;
}
template <class K, class V, class H, class E, class A>
std::vector<K> keys(const std::unordered_map<K, V, H, E, A>& m)
{
    std::vector<K> o;
    for (const auto& kv : m)
        o.push_back(kv.first);
    return o;
}
template <class K, class V>
std::vector<K> keys(const Map<K, V>& m)
{
    std::vector<K> o;
    for (const auto& kv : m)
        o.push_back(kv.first);
    return o;
}
template <class K, class V>
std::vector<K> keys(const Hash<K, V>& m)
{
    std::vector<K> o;
    for (const auto& kv : m)
        o.push_back(kv.first);
    return o;
}
template <class K, class V>
std::vector<V> values(const Map<K, V>& m)
{
    std::vector<V> o;
    for (const auto& kv : m)
        o.push_back(kv.second);
    return o;
}
template <class K, class V>
std::vector<V> values(const Hash<K, V>& m)
{
    std::vector<V> o;
    for (const auto& kv : m)
        o.push_back(kv.second);
    return o;
}
template <class K, class V, class C, class A>
std::vector<V> values(const std::map<K, V, C, A>& m)
{
    std::vector<V> o;
    for (const auto& kv : m)
        o.push_back(kv.second);
    return o;
}
template <class K, class V, class H, class E, class A>
std::vector<V> values(const std::unordered_map<K, V, H, E, A>& m)
{
    std::vector<V> o;
    for (const auto& kv : m)
        o.push_back(kv.second);
    return o;
}

// Where the receiver is not a Qt container but has the member already, the call goes to the member.
// Not a string's insert at a position (QString::insert(i, ...)): a temporary or a literal bound better here
// than to the QString overloads above, and std::string::insert threw where QString's pads (review
// 2026-11-06b). An insert at an iterator still goes to the member.
template <class C, class... A>
struct string_pos_insert_ : std::false_type
{
};
template <class A0, class... A>
struct string_pos_insert_<std::string, A0, A...> : std::is_integral<typename std::decay<A0>::type>
{
};
template <class C, class... A,
          class = typename std::enable_if<!string_pos_insert_<typename std::decay<C>::type, A...>::value>::type>
auto insert(C& c, A&&... a) -> decltype(c.insert(std::forward<A>(a)...))
{
    return c.insert(std::forward<A>(a)...);
}
template <class C, class... A>
auto remove(C& c, A&&... a) -> decltype(c.remove(std::forward<A>(a)...))
{
    return c.remove(std::forward<A>(a)...);
}
template <class C, class... A>
auto value(const C& c, A&&... a) -> decltype(c.value(std::forward<A>(a)...))
{
    return c.value(std::forward<A>(a)...);
}
template <class C, class... A>
auto contains(const C& c, A&&... a) -> decltype(c.contains(std::forward<A>(a)...))
{
    return c.contains(std::forward<A>(a)...);
}

// tr("text", "disambiguation", n): the active catalog's translation (a .po compiled with dilc --compile-catalog and
// dil::i18n::set_language()), the source text when there is none.
inline std::string tr(const char* s, const char* disambiguation = nullptr, int n = -1)
{
    return dil::i18n::tr("", disambiguation ? disambiguation : "", s ? s : "", n);
}

} // namespace dil_compat
