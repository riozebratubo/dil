// qt2dil - the C++ body rewriter; see qt2dil_rewrite.h.
#include "qt2dil_rewrite.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <regex>
#include <set>

#include "qt2dil_cxx.h"

namespace qt2dil {

namespace {

//-----------------------------------------------------------------------------
// The maps
//-----------------------------------------------------------------------------

// Qt type and function names that become something else wherever they stand as an identifier.
const std::map<std::string, std::string>& type_map()
{
    static const std::map<std::string, std::string> m = {
        { "QString", "std::string" },
        { "QStringList", "std::vector<std::string>" },
        { "QByteArray", "std::string" },
        { "QUrl", "std::string" },
        { "QChar", "char" },
        { "QLatin1String", "std::string" },
        { "QLatin1Char", "char" },
        { "QStringView", "std::string" },
        { "QStringLiteral", "std::string" },
        { "QByteArrayLiteral", "std::string" },
        { "QList", "std::vector" },
        { "QVector", "std::vector" },
        { "QMap", "dil_compat::Map" },
        { "QMultiMap", "std::multimap" },
        { "QHash", "dil_compat::Hash" },
        { "QSet", "std::unordered_set" },
        { "QPair", "std::pair" },
        { "QObject", "dil_compat::Object" },
        { "QTimer", "dil_compat::Timer" },
        { "QMutex", "dil_compat::Mutex" },
        { "QRecursiveMutex", "dil_compat::Mutex" },
        { "QMutexLocker", "dil_compat::MutexLocker" },
        { "QColor", "dil::Color" },
        { "QPainter", "dil::Painter" },
        { "QPointer", "dil_compat::Pointer" },
        { "QElapsedTimer", "dil_compat::ElapsedTimer" },
        { "QVariant", "dil_compat::Variant" },
        { "QVariantList", "dil_compat::VariantList" },
        { "QVariantMap", "dil_compat::VariantMap" },
        { "QSqlDatabase", "dil_compat::SqlDatabase" },
        { "QSqlQuery", "dil_compat::SqlQuery" },
        { "QSqlError", "dil_compat::SqlError" },
        { "QLocalServer", "dil_compat::LocalServer" },
        { "QLocalSocket", "dil_compat::LocalSocket" },
        { "QQmlEngine", "dil_compat::QmlEngine" },
        { "QSysInfo", "dil_compat::SysInfo" },
        { "QStandardPaths", "dil_compat::StandardPaths" },
        { "QFile", "dil_compat::File" },
        { "QFileInfo", "dil_compat::FileInfo" },
        { "QDir", "dil_compat::Dir" },
        { "QIODevice", "dil_compat::IODevice" },
    };
    return m;
}

struct MethodRule
{
    const char* from;
    const char* to;
    int         min_args, max_args;
};

const std::map<std::string, MethodRule>& method_map()
{
    static const MethodRule rules[] = {
        { "toInt", "to_int", 0, 2 },           { "toUInt", "to_uint", 0, 2 },       { "toLongLong", "to_longlong", 0, 2 },
        { "toULongLong", "to_ulonglong", 0, 2 }, { "toDouble", "to_double", 0, 1 },   { "toFloat", "to_float", 0, 1 },
        { "toLower", "to_lower", 0, 0 },       { "toUpper", "to_upper", 0, 0 },     { "trimmed", "trimmed", 0, 0 },
        { "simplified", "simplified", 0, 0 },  { "startsWith", "starts_with", 1, 2 }, { "endsWith", "ends_with", 1, 2 },
        { "mid", "mid", 1, 2 },                { "left", "left", 1, 1 },            { "right", "right", 1, 1 },
        { "indexOf", "index_of", 1, 2 },       { "lastIndexOf", "last_index_of", 1, 2 }, { "split", "split", 1, 3 },
        { "join", "join", 0, 1 },              { "replace", "replace_in_place", 2, 3 }, { "arg", "arg", 1, 4 },
        { "isEmpty", "is_empty", 0, 0 },       { "isNull", "is_empty", 0, 0 },      { "size", "len", 0, 0 },
        { "length", "len", 0, 0 },             { "count", "len", 0, 0 },            { "contains", "contains", 1, 2 },
        { "append", "append", 1, 1 },          { "prepend", "prepend", 1, 1 },      { "first", "first", 0, 0 },
        { "last", "last", 0, 0 },              { "value", "value", 1, 2 },          { "insert", "insert", 1, 3 },
        { "remove", "remove", 1, 2 },          { "removeAt", "remove_at", 1, 1 },   { "removeAll", "remove_all", 1, 1 },
        { "takeFirst", "take_first", 0, 0 },   { "takeLast", "take_last", 0, 0 },   { "removeFirst", "remove_first", 0, 0 },
        { "removeLast", "remove_last", 0, 0 }, { "keys", "keys", 0, 0 },            { "values", "values", 0, 0 },
        { "toStdString", "to_std", 0, 0 },     { "toUtf8", "to_utf8", 0, 0 },       { "toLatin1", "to_latin1", 0, 0 },
        { "toLocal8Bit", "to_utf8", 0, 0 },
    };
    static std::map<std::string, MethodRule> m;
    if (m.empty())
        for (const MethodRule& r : rules)
            m[r.from] = r;
    return m;
}

// Static calls: `QString::number(` -> `qt2dil::number(`
const std::map<std::string, std::string>& static_map()
{
    static const std::map<std::string, std::string> m = {
        { "QString::number", "dil_compat::number" },
        { "QString::fromUtf8", "dil_compat::from_utf8" },
        { "QString::fromStdString", "dil_compat::from_std" },
        { "QString::fromLatin1", "dil_compat::from_latin1" },
        { "QString::fromLocal8Bit", "dil_compat::from_utf8" },
        { "QByteArray::fromStdString", "dil_compat::from_std" },
        { "QObject::tr", "dil_compat::tr" },
        { "QTimer::singleShot", "dil_compat::Timer::singleShot" },
    };
    return m;
}

// Qt headers that the compat header and the standard library already cover.
bool covered_include(const std::string& name)
{
    static const std::set<std::string> s = {
        "QString", "QStringList", "QByteArray", "QUrl", "QChar", "QLatin1String", "QLatin1Char", "QStringView",
        "QList", "QVector", "QMap", "QMultiMap", "QHash", "QSet", "QPair", "QObject", "QtGlobal", "QtMath",
        "QtSystemDetection", "QtCore", "QMetaType", "QDebug", "QTimer", "QMutex", "QMutexLocker", "QtDebug",
        "QRecursiveMutex", "QStringLiteral", "QPointer", "QElapsedTimer", "QByteArrayView", "qglobal.h",
        "QVariant", "QVariantList", "QVariantMap", "QLocalServer", "QLocalSocket", "QQmlEngine",
        "qmath.h", "qcompilerdetection.h", "qsystemdetection.h", "QSysInfo", "QStandardPaths", "QFile", "QFileInfo", "QDir",
        "QIODevice" };
    return s.count(name) != 0;
}

// Names the compat header defines or the macros stand for: not flagged.
bool compat_known(const std::string& n)
{
    static const std::set<std::string> s = {
        "qDebug", "qWarning", "qInfo", "qCritical", "qFatal", "qBound", "qMax", "qMin", "qAbs", "qRound", "qRound64",
        "qFuzzyCompare", "qFuzzyIsNull", "qIsNaN", "qIsInf", "qint8", "quint8", "qint16", "quint16", "qint32",
        "quint32", "qint64", "quint64", "qreal", "qsizetype", "Q_OBJECT", "Q_GADGET", "Q_PROPERTY", "Q_INVOKABLE",
        "Q_ENUM", "Q_UNUSED", "Q_DISABLE_COPY", "Q_DISABLE_COPY_MOVE", "Q_EMIT", "Q_SLOTS", "Q_SIGNALS", "Q_OS_ANDROID",
        "Q_OS_WIN", "Q_OS_WINDOWS", "Q_OS_LINUX", "Q_OS_MACOS", "Q_OS_UNIX", "Q_OS_IOS", "Q_FOREACH", "Q_ASSERT",
        "Q_ASSERT_X", "QT_BEGIN_NAMESPACE", "QT_END_NAMESPACE", "Q_DECL_EXPORT", "Q_DECL_IMPORT", "Q_DECL_OVERRIDE",
        "Q_DECL_FINAL", "Q_DECL_NOEXCEPT", "Q_REQUIRED_RESULT", "Q_UNREACHABLE", "Q_NAMESPACE", "Q_ENUMS", "Q_FLAG",
        "Q_FLAGS", "Q_DECLARE_METATYPE", "Q_DECLARE_FLAGS", "Q_DECLARE_OPERATORS_FOR_FLAGS", "Q_DECLARE_PRIVATE",
        "Q_DECLARE_PUBLIC", "Q_DECLARE_INTERFACE", "Q_INTERFACES", "Q_CLASSINFO", "Q_REVISION", "QML_ELEMENT",
        "QML_SINGLETON", "QML_ANONYMOUS", "QML_NAMED_ELEMENT", "QML_UNCREATABLE", "QML_ADDED_IN_VERSION",
        "QML_EXTENDED", "QML_FOREIGN" };
    return s.count(n) != 0;
}

bool looks_qt(const std::string& n)
{
    if (n.size() < 3)
        return false;
    if (n[0] == 'Q' && std::isupper((unsigned char)n[1]))
        return true;
    if (n[0] == 'q' && std::isupper((unsigned char)n[1]))
        return true;
    return false;
}

// A macro the converter removes with its argument group.
bool strip_macro(const std::string& n)
{
    static const std::set<std::string> s = { "Q_PROPERTY", "Q_ENUM", "Q_ENUMS", "Q_FLAG", "Q_FLAGS", "Q_DECLARE_METATYPE",
                                             "Q_DECLARE_FLAGS", "Q_DECLARE_OPERATORS_FOR_FLAGS", "Q_INTERFACES",
                                             "Q_CLASSINFO", "QML_NAMED_ELEMENT", "QML_UNCREATABLE", "QML_ADDED_IN_VERSION",
                                             "QML_EXTENDED", "QML_FOREIGN", "Q_REVISION", "Q_DECLARE_INTERFACE" };
    return s.count(n) != 0;
}

bool strip_bare(const std::string& n)
{
    static const std::set<std::string> s = { "Q_OBJECT", "Q_GADGET", "Q_NAMESPACE", "Q_INVOKABLE", "QML_ELEMENT",
                                             "QML_SINGLETON", "QML_ANONYMOUS", "emit", "Q_EMIT" };
    return s.count(n) != 0;
}

//-----------------------------------------------------------------------------
// The rewriter for one file
//-----------------------------------------------------------------------------

// The DIL way, for a Qt name the rewriter leaves flagged.
std::string advice(const std::string& n)
{
    struct A { const char* prefix; const char* text; };
    static const A table[] = {
        { "QSql", "dil::sql (and .qry for the queries)" },
        { "QNetworkAccessManager", "dil::net (and .req for declared requests)" },
        { "QNetwork", "dil::net" },
        { "QJson", "dil::json" },
        { "QVariantMap", "a typed struct, map<K,V> or dil::json::Value" },
        { "QVariantList", "list<T> or dil::json::Value" },
        { "QVariant", "a typed struct or dil::json::Value" },
        { "QThread", "std::thread + dil::post, or dil::SerialWorker" },
        { "QtConcurrent", "std::thread + dil::post" },
        { "QRunnable", "std::thread + dil::post" },
        { "QSettings", "persist property, Settings {} or dil::settings" },
        { "QDateTime", "std::chrono, or date in a .dil" },
        { "QDate", "std::chrono, or date in a .dil" },
        { "QTime", "std::chrono" },
        { "QPainterPath", "dil::Painter's path calls" },
        { "QPainter", "dil::Painter (a QPainter subset)" },
        { "QPen", "dil::Painter's stroke calls" },
        { "QBrush", "dil::Painter's fill calls" },
        { "QFont", "dil::Font / font in a .dil" },
        { "QImage", "dil's PNG/JPEG/GIF decoders; dil::Image in a .dil" },
        { "QPixmap", "dil's PNG/JPEG/GIF decoders" },
        { "QXml", "dil::xml::Reader" },
        { "QRegularExpression", "RegExp (compiled; no lookbehind or named groups)" },
        { "QRegExp", "RegExp" },
        { "QTranslator", ".po catalogs, dil::i18n or dil::dyntr" },
        { "QBluetooth", "dil::bt" },
        { "QLowEnergy", "dil::bt" },
        { "QJni", "dil::platform, or your own JNI" },
        { "QAndroid", "dil::platform, or your own JNI" },
        { "QCoreApplication", "dil::Application / Application in a .dil" },
        { "QGuiApplication", "dil::Application / Application in a .dil" },
        { "QQml", "nothing: the QML engine is DIL itself (drop it)" },
        { "QJS", "nothing: DIL compiles the script" },
        { "QQuick", "a native element / dil::PaintedItem" },
        { "QAbstractListModel", "dil::Model<T>" },
        { "QAbstractItemModel", "dil::Model<T>, dil::TableModel<T> or dil::TreeModel<T>" },
        { "QModelIndex", "a row index (dil::Model<T>)" },
        { "QLocalServer", "nothing: an activity is a single instance already" },
        { "QLocalSocket", "nothing: an activity is a single instance already" },
        { "QTcpSocket", "dil::net (TCP)" },
        { "QUdpSocket", "dil::net (UDP)" },
        { "QAbstractSocket", "dil::net" },
        { "QHostAddress", "dil::net" },
        { "QUuid", "your own" },
        { "QCryptographicHash", "dil::digest, or your own" },
        { "QLocale", "dil::i18n" },
        { "QFontDatabase", "FONTS in CMakeLists.txt" },
        { "QIcon", "icon.source in a .dil" },
        { "QMetaObject", "a direct call, or dil::post" },
        { "QReadLocker", "std::shared_lock" },
        { "QWriteLocker", "std::unique_lock" },
        { "QReadWriteLock", "std::shared_mutex" },
        { "QSemaphore", "std::counting_semaphore" },
        { "QWaitCondition", "std::condition_variable" },
        { "QSize", "dil::Size" },
        { "QPoint", "dil::Vec2" },
        { "QRect", "dil::Rect" },
        { "Qt::", "std or dil equivalents (a Qt:: constant)" },
    };
    for (const A& a : table)
        if (starts_with(n, a.prefix))
            return a.text;
    return "";
}


struct Site
{
    size_t r_b = 0;      // first token of the receiver
    size_t dot = 0;      // the `.` or `->`
    size_t name = 0;     // the method name token
    size_t open = 0;     // `(`
    size_t close = 0;    // matching `)`
    std::vector<std::pair<size_t, size_t>> args;   // token ranges [b, e) of each argument
    const MethodRule* rule = nullptr;
    bool        special_key = false;    // `.key()` -> `->first`
    bool        special_val = false;    // `.value()` -> `->second`
    bool        rename_only = false;
    std::string rename_to;
};

class Rewriter
{
public:
    Rewriter(const std::string& rel, const std::string& text, const std::vector<CClass>& classes, Report& rep, bool want_flags)
        : rel_(rel), s_(text), t_(lex_cxx(text)), classes_(classes), rep_(rep), want_flags_(want_flags)
    {
    }

    std::string run()
    {
        find_painter_params();
        prescan_flags();
        find_sites();
        find_signal_decls();
        std::string out = render(0, t_.size() - 1) + gap(t_.size() - 1);
        // the compat include, once, when the file needs it and has not been given it
        if (needs_compat_ && !compat_included_)
        {
            const size_t at = out.find("#include");
            const std::string inc = "#include \"dil_compat.h\"\n";
            if (at == std::string::npos)
                out = inc + out;
            else
                out.insert(at, inc);
        }
        return out;
    }

    int  rewrites = 0;
    int  flags    = 0;
    bool uses_sql = false;

private:
    const std::string&       rel_;
    const std::string&       s_;
    std::vector<CTok>        t_;
    const std::vector<CClass>& classes_;
    Report&                  rep_;
    bool                     want_flags_;

    bool needs_compat_    = false;
    bool compat_included_ = false;
    bool sql_included_    = false;
    bool swallow_blanks_  = false;

    std::map<size_t, Site>   sites_;                // by the receiver's first token; the outermost wins per start
    std::multimap<size_t, Site> by_start_;
    std::map<size_t, std::string> signal_decls_;    // decl_b -> replacement
    std::map<size_t, size_t>      signal_end_;      // decl_b -> decl_e
    std::map<int, std::set<std::string>> unmapped_; // line -> Qt names left over
    // `QPainter* painter` parameters: the `*` goes, and `painter->` in the body is `painter.`
    struct PainterFn { std::string name; size_t body_b, body_e; };
    std::vector<PainterFn> painter_fns_;
    std::set<size_t>       painter_star_;
    std::set<int>                flagged_lines_;

    const CTok& at(size_t i) const { return t_[std::min(i, t_.size() - 1)]; }
    bool        punct(size_t i, const char* p) const { return at(i).kind == CK::Punct && at(i).text == p; }
    bool        ident(size_t i) const { return at(i).kind == CK::Ident; }

    std::string gap(size_t i) const
    {
        if (i == 0)
            return s_.substr(0, at(0).off);
        return s_.substr(at(i - 1).end, at(i).off - at(i - 1).end);
    }

    // The index after the group opened at `i` (`(`, `[`, `{`).
    size_t skip_group(size_t i) const
    {
        const std::string open  = at(i).text;
        const std::string close = open == "(" ? ")" : open == "[" ? "]" : "}";
        int               d     = 0;
        for (size_t k = i; k < t_.size(); ++k)
        {
            if (at(k).kind != CK::Punct)
                continue;
            if (at(k).text == open)
                ++d;
            else if (at(k).text == close && --d == 0)
                return k + 1;
        }
        return t_.size() - 1;
    }

    // The index of the opener of the group closed at `i`; npos when unbalanced.
    size_t match_back(size_t i) const
    {
        const std::string close = at(i).text;
        const std::string open  = close == ")" ? "(" : close == "]" ? "[" : "{";
        int               d     = 0;
        for (size_t k = i + 1; k-- > 0;)
        {
            if (at(k).kind != CK::Punct)
                continue;
            if (at(k).text == close)
                ++d;
            else if (at(k).text == open && --d == 0)
                return k;
        }
        return std::string::npos;
    }

    size_t match_back_angle(size_t i) const
    {
        int d = 0;
        for (size_t k = i + 1; k-- > 0;)
        {
            if (at(k).kind != CK::Punct)
                continue;
            if (at(k).text == ">")
                ++d;
            else if (at(k).text == ">>")
                d += 2;
            else if (at(k).text == "<" && (d -= 1) <= 0)
                return d == 0 ? k : std::string::npos;
            else if (at(k).text == ";" || at(k).text == "{" || at(k).text == "}")
                return std::string::npos;
        }
        return std::string::npos;
    }

    // The first token of the postfix expression that ends just before `dot` (a `.` or `->`).
    size_t receiver_start(size_t dot) const
    {
        size_t k = dot;   // the receiver is [start, k)
        for (;;)
        {
            if (k == 0)
                return std::string::npos;
            const size_t last = k - 1;
            const CTok&  x    = at(last);
            if (x.kind == CK::Punct && (x.text == ")" || x.text == "]" || x.text == "}"))
            {
                const size_t open = match_back(last);
                if (open == std::string::npos)
                    return std::string::npos;
                k = open;
                // a call or a subscript needs something before it; a bare group is a parenthesized expression
                if (k > 0 && ident(k - 1))
                {
                    k = k - 1;
                }
                else if (k > 0 && punct(k - 1, ">"))
                {
                    const size_t lt = match_back_angle(k - 1);
                    if (lt == std::string::npos)
                        return std::string::npos;
                    k = lt;
                    if (k > 0 && ident(k - 1))
                        k = k - 1;
                }
                else if (x.text == "}")
                    return std::string::npos;   // a block, not a temporary
                else if (k > 0 && (punct(k - 1, ")") || punct(k - 1, "]")))
                    continue;   // f(a)(b), a[i](...): keep consuming
                else if (x.text == "]" && k > 0)
                    continue;
                else
                    return k;   // `(a + b).toInt()`: the receiver starts at the group
            }
            else if (x.kind == CK::Ident || x.kind == CK::String || x.kind == CK::Number || x.kind == CK::Char)
                k = last;
            else
                return std::string::npos;
            // qualifiers before what was consumed
            if (k > 0 && (punct(k - 1, ".") || punct(k - 1, "->") || punct(k - 1, "::")))
            {
                k = k - 1;
                continue;
            }
            return k;
        }
    }

    void find_sites()
    {
        const auto& mm = method_map();
        for (size_t i = 1; i + 2 < t_.size(); ++i)
        {
            if (!(punct(i, ".") || punct(i, "->")) || !ident(i + 1) || !punct(i + 2, "("))
                continue;
            const std::string& name = at(i + 1).text;
            const bool is_arrow = punct(i, "->");
            const auto it = mm.find(name);
            const bool key_val = (name == "key" || name == "value") && at(i + 3).kind == CK::Punct && at(i + 3).text == ")";
            const bool rename = name == "constData";
            if (it == mm.end() && !key_val && !rename)
                continue;
            if (is_arrow && !key_val)
                continue;   // a pointer to a container: not rewritten
            Site st;
            st.dot   = i;
            st.name  = i + 1;
            st.open  = i + 2;
            st.close = skip_group(st.open) - 1;
            // arguments
            {
                size_t b = st.open + 1;
                int    d = 0;
                for (size_t k = st.open + 1; k <= st.close; ++k)
                {
                    if (k == st.close || (d == 0 && punct(k, ",")))
                    {
                        if (k > b)
                            st.args.push_back({ b, k });
                        b = k + 1;
                        continue;
                    }
                    if (punct(k, "(") || punct(k, "[") || punct(k, "{"))
                        ++d;
                    else if (punct(k, ")") || punct(k, "]") || punct(k, "}"))
                        --d;
                }
            }
            const int nargs = (int)st.args.size();
            if (key_val && nargs == 0)
            {
                st.special_key = name == "key";
                st.special_val = name == "value";
            }
            else if (rename)
            {
                st.rename_only = true;
                st.rename_to   = "c_str";
            }
            else
            {
                if (nargs < it->second.min_args || nargs > it->second.max_args)
                    continue;
                // a template call `.value<int>()` has `<` after the name: not ours
                st.rule = &it->second;
            }
            st.r_b = receiver_start(i);
            if (st.r_b == std::string::npos && !st.rename_only)
                continue;
            by_start_.insert({ st.rename_only ? st.name : st.r_b, st });
        }
    }

    // The outermost call whose receiver starts at token `i` and ends at or before `limit`.
    const Site* site_at(size_t i, size_t limit) const
    {
        const Site* best = nullptr;
        const auto  range = by_start_.equal_range(i);
        for (auto it = range.first; it != range.second; ++it)
        {
            const Site& st = it->second;
            if (st.close + 1 > limit)
                continue;
            if (!best || st.close > best->close)
                best = &st;
        }
        return best;
    }

    //--- signals ------------------------------------------------------------------

    std::string type_text(std::string ty)
    {
        // value type: drop const and &, then the type map
        ty = collapse_ws(ty);
        for (const char* q : { "const ", "volatile " })
        {
            size_t at2;
            while ((at2 = ty.find(q)) != std::string::npos)
                ty.erase(at2, std::strlen(q));
        }
        while (!ty.empty() && ty.back() == '&')
            ty.pop_back();
        ty = trim(ty);
        if (ends_with(ty, " const"))
            ty = trim(ty.substr(0, ty.size() - 6));
        // rewrite identifiers
        const std::vector<CTok> tt = lex_cxx(ty);
        std::string             out;
        for (size_t i = 0; i + 1 < tt.size(); ++i)
        {
            const CTok& x = tt[i];
            std::string txt = x.text;
            if (x.kind == CK::Ident)
            {
                const auto it = type_map().find(txt);
                if (it != type_map().end())
                    txt = it->second;
            }
            if (!out.empty() && tt[i - 1].end != x.off)
                out += ' ';
            out += txt;
        }
        return out;
    }

    static std::string collapse_ws(const std::string& s)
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

    void find_signal_decls()
    {
        for (const CClass& c : classes_)
            for (const CMethod& m : c.methods)
            {
                if (!m.is_signal || m.decl_e <= m.decl_b)
                    continue;
                std::string args;
                for (size_t i = 0; i < m.params.size(); ++i)
                    args += (i ? ", " : "") + type_text(m.params[i].type);
                signal_decls_[m.decl_b] = "dil_compat::Signal<" + args + "> " + m.name + ";";
                signal_end_[m.decl_b]   = m.decl_e;
                needs_compat_           = true;
            }
    }

    //--- flags --------------------------------------------------------------------

    void find_painter_params()
    {
        for (size_t i = 0; i + 3 < t_.size(); ++i)
        {
            if (!(ident(i) && at(i).text == "QPainter" && punct(i + 1, "*") && ident(i + 2) &&
                  (punct(i + 3, ",") || punct(i + 3, ")") || punct(i + 3, "="))))
                continue;
            painter_star_.insert(i + 1);
            // the end of the parameter list, then the body if there is one
            size_t j = i + 3;
            int    d = 0;
            for (; j < t_.size(); ++j)
            {
                if (punct(j, "(")) ++d;
                else if (punct(j, ")") && d-- == 0) break;
            }
            ++j;
            while (j < t_.size() && !punct(j, "{") && !punct(j, ";") && !punct(j, ","))
                ++j;
            if (j < t_.size() && punct(j, "{"))
                painter_fns_.push_back({ at(i + 2).text, j, skip_group(j) });
        }
    }

    void prescan_flags()
    {
        for (size_t i = 0; i < t_.size(); ++i)
        {
            const CTok& x = t_[i];
            if (x.kind != CK::Ident)
                continue;
            if (i > 0 && (punct(i - 1, ".") || punct(i - 1, "->")))
                continue;
            if (x.text == "Qt" && punct(i + 1, "::"))
            {
                const std::string c = ident(i + 2) ? at(i + 2).text : std::string();
                static const std::set<std::string> provided = { "SkipEmptyParts", "KeepEmptyParts", "UserRole", "DisplayRole", "EditRole",
                                                                "DecorationRole", "ToolTipRole", "StatusTipRole", "WhatsThisRole",
                                                                "CaseInsensitive", "CaseSensitive", "AutoConnection", "DirectConnection",
                                                                "QueuedConnection", "BlockingQueuedConnection", "UniqueConnection",
                                                                "SingleShotConnection", "TextDate", "ISODate", "ISODateWithMs", "RFC2822Date" };
                if (!provided.count(c))   // the compat header has these (or the rewriter turns them into a value)
                    unmapped_[x.line].insert("Qt::" + c);
                continue;
            }
            if (looks_qt(x.text) && !type_map().count(x.text) && !compat_known(x.text) && !static_map().count(x.text))
            {
                // QString::number and the like are handled
                if (punct(i + 1, "::") && ident(i + 2) && static_map().count(x.text + "::" + at(i + 2).text))
                    continue;
                if (x.text == "QList" || x.text == "QVector")
                    continue;
                unmapped_[x.line].insert(x.text);
            }
        }
        // Qt includes with nothing behind them
        for (const CTok& x : t_)
        {
            if (x.kind != CK::Preproc)
                continue;
            std::string name;
            if (include_name(x.text, name) && is_qt_include(name) && !covered_include(base_name(name)))
                unmapped_[x.line].insert("#include <" + name + ">");
        }
    }

    static bool include_name(const std::string& pp, std::string& name)
    {
        size_t k = pp.find("include");
        if (k == std::string::npos || pp.find('#') > k)
            return false;
        const size_t b = pp.find_first_of("<\"", k);
        if (b == std::string::npos)
            return false;
        const char   close = pp[b] == '<' ? '>' : '"';
        const size_t e     = pp.find(close, b + 1);
        if (e == std::string::npos)
            return false;
        name = pp.substr(b + 1, e - b - 1);
        return true;
    }

    static std::string base_name(const std::string& n)
    {
        const size_t sl = n.find_last_of('/');
        return sl == std::string::npos ? n : n.substr(sl + 1);
    }

    static bool is_qt_include(const std::string& n)
    {
        const std::string b = base_name(n);
        if (starts_with(n, "Qt") && n.find('/') != std::string::npos)
            return true;
        if (b.size() > 2 && b[0] == 'Q' && b[1] == 't' && std::isupper((unsigned char)b[2]) && b.find('.') == std::string::npos)
            return true;   // QtCore, QtGlobal, QtSystemDetection
        if (n.find('/') != std::string::npos && !starts_with(n, "Qt"))
            return false;
        return (b.size() > 2 && b[0] == 'Q' && std::isupper((unsigned char)b[1]) && b.find('.') == std::string::npos) ||
               starts_with(b, "qt") || starts_with(b, "private/q");
    }

    // The inline marker for the first Qt leftover on a line; one report entry per line.
    std::string flag_for_line(int line)
    {
        if (!want_flags_)
            return "";
        const auto it = unmapped_.find(line);
        if (it == unmapped_.end() || flagged_lines_.count(line))
            return "";
        flagged_lines_.insert(line);
        std::string names;
        for (const std::string& n : it->second)
        {
            const std::string adv = advice(n);
            names += (names.empty() ? "" : ", ") + n + (adv.empty() ? "" : " (-> " + adv + ")");
        }
        const int id = rep_.todo("B", "cxx-qt", rel_, line, "Qt with no DIL counterpart here: " + names, "");
        ++flags;
        return "/*TODO(convert:" + std::to_string(id) + ")*/ ";
    }

    //--- rendering ----------------------------------------------------------------

    std::string tok_text(size_t i) const { return at(i).text; }

    // Splits `s` into its arguments' rendered texts for a connect().
    std::vector<std::string> render_args(const Site& st)
    {
        std::vector<std::string> out;
        for (const auto& a : st.args)
            out.push_back(trim(render(a.first, a.second)));
        return out;
    }

    // `connect(`...`)`: the index after the call, or `i` when this is not a Qt connect we understand.
    size_t try_connect(size_t i, std::string& out)
    {
        // QObject::connect( or connect(
        size_t call = i;
        if (ident(i) && at(i).text == "QObject" && punct(i + 1, "::") && ident(i + 2) && at(i + 2).text == "connect")
            call = i + 2;
        else if (ident(i) && at(i).text == "connect" && !(i > 0 && (punct(i - 1, ".") || punct(i - 1, "->") || punct(i - 1, "::"))))
            call = i;
        else
            return i;
        if (!punct(call + 1, "("))
            return i;
        const size_t close = skip_group(call + 1) - 1;
        std::vector<std::pair<size_t, size_t>> args;
        {
            size_t b = call + 2;
            int    d = 0;
            for (size_t k = call + 2; k <= close; ++k)
            {
                if (k == close || (d == 0 && punct(k, ",")))
                {
                    if (k > b)
                        args.push_back({ b, k });
                    b = k + 1;
                    continue;
                }
                if (punct(k, "(") || punct(k, "[") || punct(k, "{"))
                    ++d;
                else if (punct(k, ")") || punct(k, "]") || punct(k, "}"))
                    --d;
            }
        }
        if (args.size() < 3)
            return i;
        const auto raw = [&](size_t a) { return trim(s_.substr(at(args[a].first).off, at(args[a].second - 1).end - at(args[a].first).off)); };
        const std::string sigtext = raw(1);
        if (sigtext.find("SIGNAL") != std::string::npos || raw(2).find("SLOT") != std::string::npos ||
            (args.size() > 3 && raw(3).find("SLOT") != std::string::npos))
        {
            flag_text("string-based connect(SIGNAL(), SLOT()) is not rewritten", at(i).line);
            return i;
        }
        // the signal name: the identifier after the last `::` of `&Class::signal`
        static const std::regex sig_re("^&\\s*(?:[A-Za-z_]\\w*\\s*::\\s*)+([A-Za-z_]\\w*)$");
        std::smatch             m;
        if (sigtext.find("qOverload") != std::string::npos || sigtext.find("QOverload") != std::string::npos ||
            !std::regex_match(sigtext, m, sig_re))
        {
            flag_text("connect() with an overloaded or computed signal is not rewritten", at(i).line);
            return i;
        }
        const std::string signal = m[1];
        std::string       sender = trim(render(args[0].first, args[0].second));
        std::string       sig_expr;
        if (!sender.empty() && sender[0] == '&')
            sig_expr = "(" + trim(sender.substr(1)) + ")." + signal;
        else
            sig_expr = "(" + sender + ")->" + signal;
        bool queued = false;
        if (args.size() >= 5)
            queued = raw(4).find("Queued") != std::string::npos;
        else if (args.size() == 4 && raw(3).find("Qt::") != std::string::npos)
            queued = raw(3).find("Queued") != std::string::npos;
        std::string call_name = queued ? "dil_compat::connect_queued" : "dil_compat::connect";
        std::string recv, fn;
        if (args.size() == 3)
            fn = trim(render(args[2].first, args[2].second));
        else
        {
            recv = trim(render(args[2].first, args[2].second));
            fn   = trim(render(args[3].first, args[3].second));
            if (args.size() == 4 && raw(3).find("Qt::") != std::string::npos)
            {
                // (sender, signal, lambda, connectionType)
                fn   = recv;
                recv = "";
            }
        }
        const bool pmf = !fn.empty() && fn[0] == '&';
        if (queued && pmf)
        {
            flag_text("a queued connection to a member function: connect_queued takes a lambda", at(i).line);
            return i;
        }
        // A queued connection keeps its context object: connect_queued drops a call whose context is gone by
        // the time it runs, as Qt does (review 2026-11-04: it ran on a destroyed object).
        needs_compat_ = true;
        ++rewrites;
        out = call_name + "(" + sig_expr + (recv.empty() ? "" : ", " + recv) + ", " + fn + ")";
        rep_.rewrite(rel_, at(i).line, "connect(" + signal + ")" + (queued ? " queued (dil::post)" : ""));
        if (queued)
            flag_text("queued connection: the listener now runs through dil::post at the top of the next frame", at(i).line);
        return close + 1;
    }

    void flag_text(const std::string& msg, int line)
    {
        if (!want_flags_)
            return;
        rep_.todo("B", "cxx-rewrite", rel_, line, msg, "");
        ++flags;
    }

    std::string render(size_t b, size_t e)
    {
        std::string out;
        size_t      i = b;
        while (i < e)
        {
            const CTok& x = t_[i];
            std::string g = gap(i);   // what lay before the token: whitespace and comments
            if (swallow_blanks_)
            {
                swallow_blanks_ = false;
                if (g.find('\n') == std::string::npos && trim(g).empty())
                    g.clear();
            }

            // signal declarations in a class body
            {
                const auto sd = signal_decls_.find(x.off);
                if (sd != signal_decls_.end())
                {
                    out += g + sd->second;
                    const size_t end_off = signal_end_[x.off];
                    size_t       j       = i;
                    while (j < e && t_[j].end <= end_off)
                        ++j;
                    ++rewrites;
                    rep_.rewrite(rel_, x.line, "signal " + sd->second);
                    i = j;
                    continue;
                }
            }

            if (x.kind == CK::Preproc)
            {
                std::string name;
                if (include_name(x.text, name) && is_qt_include(name))
                {
                    const std::string bn = base_name(name);
                    if (covered_include(bn))
                    {
                        // the standard library has it, compat covers the rest
                        if (!compat_included_)
                        {
                            out += g + "#include \"dil_compat.h\"";
                            compat_included_ = true;
                        }
                        else
                            out += g + "// convert: " + x.text + " (covered by dil_compat.h)";
                        needs_compat_ = true;
                        ++rewrites;
                        ++i;
                        continue;
                    }
                    if (bn == "QSqlDatabase" || bn == "QSqlQuery" || bn == "QSqlError")
                    {
                        if (!sql_included_)
                        {
                            out += g + "#include \"dil_compat_sql.h\"";
                            sql_included_ = true;
                            uses_sql      = true;
                        }
                        else
                            out += g + "// convert: " + x.text + " (covered by dil_compat_sql.h)";
                        needs_compat_ = true;
                        ++rewrites;
                        ++i;
                        continue;
                    }
                    if (bn == "QColor" || bn == "QPainter" || bn == "QPainterPath" || bn == "QPen" || bn == "QBrush")
                    {
                        const char* repl = bn == "QColor" ? "#include \"dil/runtime/dil.h\"" : "#include \"dil/runtime/dil_painted.h\"";
                        out += g + repl + "    // convert: was " + x.text;
                        ++rewrites;
                        ++i;
                        continue;
                    }
                    // no counterpart: the line goes, the uses are flagged
                    out += g + "// convert: " + x.text + "  (no counterpart; see the TODO at its uses)";
                    const std::string fl = flag_for_line(x.line);
                    if (!fl.empty())
                        out += "  " + fl;
                    ++i;
                    continue;
                }
                out += g + x.text;
                ++i;
                continue;
            }

            if (x.kind == CK::Ident)
            {
                const std::string& n = x.text;

                // a member call that becomes a free function, or `.key()` / `.value()` of an iterator
                if (const Site* st = site_at(i, e))
                {
                    if (st->rename_only)
                    {
                        // `x.constData()`: the site is keyed at the name, so the
                        // receiver and the `.` were already emitted as plain
                        // tokens; only the method is renamed.
                        out += g + st->rename_to + "()";
                        ++rewrites;
                        rep_.rewrite(rel_, x.line, ".constData() -> ." + st->rename_to);
                        i = st->close + 1;
                        continue;
                    }
                    std::string recv = render(st->r_b, st->dot);
                    if (st->special_key || st->special_val)
                        out += g + "(" + trim(recv) + ")->" + (st->special_key ? "first" : "second");
                    else
                    {
                        std::string args;
                        for (size_t k = 0; k < st->args.size(); ++k)
                            args += ", " + trim(render(st->args[k].first, st->args[k].second));
                        out += g + "dil_compat::" + st->rule->to + "(" + trim(recv) + args + ")";
                        needs_compat_ = true;
                        ++rewrites;
                        rep_.rewrite(rel_, x.line, std::string(".") + st->rule->from + "() -> dil_compat::" + st->rule->to);
                    }
                    i = st->close + 1;
                    continue;
                }

                // connect()
                {
                    std::string call;
                    const size_t next = try_connect(i, call);
                    if (next > i)
                    {
                        out += g + call;
                        i = next;
                        continue;
                    }
                }

                // static helpers: QString::number( ...
                if (punct(i + 1, "::") && ident(i + 2))
                {
                    const auto sm = static_map().find(n + "::" + at(i + 2).text);
                    if (sm != static_map().end())
                    {
                        out += g + sm->second;
                        needs_compat_ = true;
                        ++rewrites;
                        rep_.rewrite(rel_, x.line, sm->first + " -> " + sm->second);
                        i += 3;
                        continue;
                    }
                }
                // Qt::SkipEmptyParts / Qt::KeepEmptyParts
                if (n == "Qt" && punct(i + 1, "::") && ident(i + 2))
                {
                    const std::string& c = at(i + 2).text;
                    if (c == "SkipEmptyParts" || c == "KeepEmptyParts")
                    {
                        out += g + (c == "SkipEmptyParts" ? "false" : "true");
                        ++rewrites;
                        i += 3;
                        continue;
                    }
                }
                // tr("...") not as a member
                if (n == "tr" && punct(i + 1, "(") && at(i + 2).kind == CK::String && !(i > 0 && (punct(i - 1, ".") || punct(i - 1, "->") || punct(i - 1, "::"))))
                {
                    out += g + "dil_compat::tr";
                    needs_compat_ = true;
                    ++rewrites;
                    ++i;
                    continue;
                }

                // macros that go with their argument group, bare macros that just go
                if (strip_macro(n))
                {
                    size_t j = i + 1;
                    if (punct(j, "("))
                        j = skip_group(j);
                    if (punct(j, ";"))
                        ++j;
                    ++rewrites;
                    i = j;
                    out += g;
                    swallow_blanks_ = true;
                    continue;
                }
                if (strip_bare(n))
                {
                    ++rewrites;
                    ++i;
                    // the token goes; the line structure around it stays
                    out += g;
                    swallow_blanks_ = true;
                    continue;
                }
                // `signals:` / `slots:` sections
                if ((n == "signals" || n == "Q_SIGNALS") && punct(i + 1, ":"))
                {
                    out += g + "public";
                    ++rewrites;
                    ++i;
                    continue;
                }
                if ((n == "slots" || n == "Q_SLOTS") && punct(i + 1, ":"))
                {
                    out += g;
                    ++rewrites;
                    ++i;
                    continue;
                }

                if (n == "QPainter" && painter_star_.count(i + 1))
                {
                    out += g + "dil::Painter&";
                    ++rewrites;
                    needs_compat_ = true;
                    i += 2;
                    continue;
                }
                // types
                const bool member = i > 0 && (punct(i - 1, ".") || punct(i - 1, "->"));
                if (!member)
                {
                    const auto tm = type_map().find(n);
                    if (tm != type_map().end())
                    {
                        std::string fl = flag_for_line(x.line);
                        out += g + fl + tm->second;
                        needs_compat_ = true;
                        ++rewrites;
                        // QMutexLocker<QMutex> -> qt2dil::MutexLocker
                        if (n == "QMutexLocker" && punct(i + 1, "<"))
                        {
                            size_t j = i + 2;
                            int    d = 1;
                            while (j < e && d > 0)
                            {
                                if (punct(j, "<")) ++d;
                                else if (punct(j, ">")) --d;
                                ++j;
                            }
                            i = j;
                            continue;
                        }
                        ++i;
                        continue;
                    }
                    if (n == "QReadLocker" || n == "QWriteLocker" || n == "QReadWriteLock")
                    {
                        // handled as unmapped below
                    }
                    if (n == "Qt" || looks_qt(n))
                    {
                        const std::string fl = flag_for_line(x.line);
                        if (!fl.empty())
                        {
                            out += g + fl + n;
                            ++i;
                            continue;
                        }
                    }
                }
                out += g + n;
                ++i;
                continue;
            }

            if (x.kind == CK::Punct && x.text == "->" && i > 0 && ident(i - 1))
            {
                bool painter = false;
                for (const PainterFn& pf : painter_fns_)
                    painter = painter || (pf.name == at(i - 1).text && i > pf.body_b && i < pf.body_e);
                if (painter)
                {
                    out += g + ".";
                    ++i;
                    continue;
                }
            }
            out += g + x.text;
            ++i;
        }
        return out;
    }
};

} // namespace

//-----------------------------------------------------------------------------
// The files
//-----------------------------------------------------------------------------

CxxResult convert_cxx(Project& p, const Options& opt, Report& rep)
{
    CxxResult res;
    std::map<std::string, const CFileSurface*> surf;
    for (const CFileSurface& s : p.surfaces)
        surf[s.file] = &s;
    static const std::vector<CClass> none;
    for (const std::string& f : p.cpp_files)
    {
        // main() is written again, for DIL, by the skeleton: what it did is reported there
        if (p.main.found && f == p.main.path)
            continue;
        std::string text;
        if (!read_text(p.in_dir / f, text))
            continue;
        const auto   it      = surf.find(f);
        const std::vector<CClass>& classes = it != surf.end() ? it->second->classes : none;
        Rewriter     rw(f, text, classes, rep, true);
        const std::string out = rw.run();
        FileRec&          r   = rep.file(f);
        r.dst                 = f;
        const bool is_src     = ends_with(f, ".cpp") || ends_with(f, ".cc") || ends_with(f, ".cxx");
        r.kind                = is_src ? "source" : "header";
        r.lines               = (int)split_lines(text).size();
        res.uses_sql          = res.uses_sql || rw.uses_sql;
        r.flags               = rw.flags;
        r.rewrites            = opt.cpp_rewrite ? rw.rewrites : 0;
        write_text(opt.out_dir / f, opt.cpp_rewrite ? dil_names(out) : text);
        (is_src ? res.sources : res.headers).push_back(f);
    }
    return res;
}

} // namespace qt2dil
