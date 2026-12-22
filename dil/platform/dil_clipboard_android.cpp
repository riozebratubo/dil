// The clipboard beyond text on Android -- the platform half
// of dil/runtime/dil_clipboard_rich.h, over ClipboardManager through JNI.
//
// A picture or a file on Android's clipboard is a content:// URI. Reading
// one copies it (a picture into memory, a file into the cache, as a share's
// files are); writing one copies the file under files/dil_clipboard/ and hands
// out DIL's FileProvider URI for it -- dil_app() merges the provider into the
// manifest when a screen calls Clipboard.setImage or setFiles. The system
// grants whoever pastes it read access.

#include "dil/runtime/dil_clipboard_rich.h"

#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_log.h"
#include "dil/support/dil_android.h"

#include <dirent.h>
#include <jni.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <set>

#include <stdarg.h>
#include <stdio.h>

#include <string>
#include <vector>

namespace dil {
namespace platform {
namespace clip {
namespace {

bool failed(JNIEnv* env)
{
    if (!env->ExceptionCheck())
        return false;
    env->ExceptionDescribe();
    env->ExceptionClear();
    return true;
}

std::string cstr(JNIEnv* env, jstring s)
{
    return android::utf8_string(env, s);   // real UTF-8, not modified
}

// The env, the Context, the ClipboardManager and the ContentResolver, as
// local references dropped at the end of the call.
struct Jni
{
    JNIEnv* env = nullptr;
    jobject ctx = nullptr;
    jobject cm  = nullptr;
    jobject cr  = nullptr;

    Jni()
    {
        env = dil::android::jni_thread();
        ctx = dil::android::context();
        if (!env || !ctx)
            return;
        env->PushLocalFrame(64);
        jclass cc = env->GetObjectClass(ctx);
        jmethodID svc = env->GetMethodID(cc, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
        jstring name = env->NewStringUTF("clipboard");
        cm = env->CallObjectMethod(ctx, svc, name);
        jmethodID gcr = env->GetMethodID(cc, "getContentResolver", "()Landroid/content/ContentResolver;");
        cr = env->CallObjectMethod(ctx, gcr);
        if (failed(env))
            cm = cr = nullptr;
    }
    ~Jni()
    {
        if (env && ctx)
            env->PopLocalFrame(nullptr);
    }
    explicit operator bool() const { return cm && cr; }

    jobject call(jobject o, const char* cls, const char* name, const char* sig, ...)
    {
        jclass c = env->FindClass(cls);
        jmethodID m = c ? env->GetMethodID(c, name, sig) : nullptr;
        if (!m)
        {
            failed(env);
            return nullptr;
        }
        va_list a;
        va_start(a, sig);
        jobject r = env->CallObjectMethodV(o, m, a);
        va_end(a);
        // The class reference is not kept: a loop over a clip's items made one per call, and
        // ART aborts the app at 512 local references.
        env->DeleteLocalRef(c);
        return failed(env) ? nullptr : r;
    }

    // The primary clip's items' URIs, with their types.
    void uris(std::vector<jobject>& out, std::vector<std::string>& types)
    {
        jobject clip = call(cm, "android/content/ClipboardManager", "getPrimaryClip", "()Landroid/content/ClipData;");
        if (!clip)
            return;
        jclass cd = env->FindClass("android/content/ClipData");
        const jint n = env->CallIntMethod(clip, env->GetMethodID(cd, "getItemCount", "()I"));
        // At most this many items: each URI stays a local reference until the call ends, and a
        // clip of hundreds of files (a Files app's select-all) would overrun the table of 512.
        constexpr jint kMaxItems = 200;
        for (jint i = 0; i < n && i < kMaxItems; ++i)
        {
            jobject item = env->CallObjectMethod(clip, env->GetMethodID(cd, "getItemAt", "(I)Landroid/content/ClipData$Item;"), i);
            jobject uri = item ? call(item, "android/content/ClipData$Item", "getUri", "()Landroid/net/Uri;") : nullptr;
            if (item)
                env->DeleteLocalRef(item);
            if (!uri)
                continue;
            jstring t = (jstring)call(cr, "android/content/ContentResolver", "getType", "(Landroid/net/Uri;)Ljava/lang/String;", uri);
            out.push_back(uri);
            types.push_back(cstr(env, t));
            if (t)
                env->DeleteLocalRef(t);
        }
    }

    // A URI's bytes: into `out`, or -- with `sink` -- straight into that file, so
    // a big one (a video a Files app copied) is never held in memory. Into memory
    // it stops at kMaxInMemory and says no: a clip's picture or text is a few
    // megabytes, and an app that asked for the bytes would otherwise be taken
    // down by a clip of a gigabyte. (The call is still synchronous, as the
    // clipboard API is: a slow provider holds the frame, as it did.)
    static constexpr size_t kMaxInMemory = 64u * 1024u * 1024u;

    bool read(jobject uri, std::vector<uint8_t>& out, FILE* sink = nullptr)
    {
        jobject in = call(cr, "android/content/ContentResolver", "openInputStream",
                          "(Landroid/net/Uri;)Ljava/io/InputStream;", uri);
        if (!in)
            return false;
        jclass is = env->FindClass("java/io/InputStream");
        jmethodID rd = env->GetMethodID(is, "read", "([B)I");
        jbyteArray buf = env->NewByteArray(65536);
        uint8_t chunk[65536];
        size_t  total = 0;
        bool    ok    = true;
        for (;;)
        {
            const jint k = env->CallIntMethod(in, rd, buf);
            if (failed(env) || k <= 0)
                break;
            env->GetByteArrayRegion(buf, 0, k, (jbyte*)chunk);
            total += (size_t)k;
            if (sink)
            {
                if (fwrite(chunk, 1, (size_t)k, sink) != (size_t)k)
                {
                    ok = false;
                    break;
                }
            }
            else
            {
                if (total > kMaxInMemory)
                {
                    out.clear();
                    out.shrink_to_fit();
                    ok = false;
                    break;
                }
                out.insert(out.end(), chunk, chunk + k);
            }
        }
        env->CallVoidMethod(in, env->GetMethodID(is, "close", "()V"));
        failed(env);
        return ok && total > 0;
    }

    jobject parse(const std::string& s)
    {
        jclass u = env->FindClass("android/net/Uri");
        jmethodID p = env->GetStaticMethodID(u, "parse", "(Ljava/lang/String;)Landroid/net/Uri;");
        jobject r = env->CallStaticObjectMethod(u, p, android::java_string(env, s));
        return failed(env) ? nullptr : r;
    }

    // URIs onto the clipboard, as one clip.
    bool put(const std::vector<std::string>& uris, const char* label)
    {
        if (uris.empty())
            return false;
        jclass cd = env->FindClass("android/content/ClipData");
        jmethodID new_uri = env->GetStaticMethodID(
            cd, "newUri", "(Landroid/content/ContentResolver;Ljava/lang/CharSequence;Landroid/net/Uri;)Landroid/content/ClipData;");
        jobject clip = env->CallStaticObjectMethod(cd, new_uri, cr, env->NewStringUTF(label), parse(uris[0]));
        if (failed(env) || !clip)
            return false;
        jclass it = env->FindClass("android/content/ClipData$Item");
        jmethodID mk = env->GetMethodID(it, "<init>", "(Landroid/net/Uri;)V");
        jmethodID add = env->GetMethodID(cd, "addItem", "(Landroid/content/ContentResolver;Landroid/content/ClipData$Item;)V");
        for (size_t i = 1; i < uris.size(); ++i)
        {
            // parse() leaves a class, a string and a Uri behind, and the item is a fourth: a
            // clip of ~130 files would overrun ART's table of 512 local references.
            env->PushLocalFrame(8);
            jobject item = env->NewObject(it, mk, parse(uris[i]));
            if (item && add)
                env->CallVoidMethod(clip, add, cr, item);
            failed(env);
            env->PopLocalFrame(nullptr);
        }
        jclass cmc = env->FindClass("android/content/ClipboardManager");
        env->CallVoidMethod(cm, env->GetMethodID(cmc, "setPrimaryClip", "(Landroid/content/ClipData;)V"), clip);
        return !failed(env);
    }
};

std::string base_name(const std::string& p)
{
    const size_t s = p.find_last_of('/');
    return s == std::string::npos ? p : p.substr(s + 1);
}

bool copy_file(const std::string& from, const std::string& to)
{
    FILE* in = fopen(from.c_str(), "rb");
    if (!in)
        return false;
    FILE* out = fopen(to.c_str(), "wb");
    if (!out)
    {
        fclose(in);
        return false;
    }
    char buf[65536];
    bool ok = true;
    for (size_t n; (n = fread(buf, 1, sizeof buf, in)) > 0;)
        ok = ok && fwrite(buf, 1, n, out) == n;
    fclose(in);
    return (fclose(out) == 0) && ok;
}

// A file put where the FileProvider serves it: files/dil_clipboard/<name>.
//
// Two files of one name from different folders must not share a URI: the second would
// overwrite the first, and the clip would hand out the same bytes twice. `slot` is the
// file's place in the clip; every file after the first goes under its own folder.
// Everything under files/dil_clipboard/ that is not in `keep` (paths relative to
// it), and the folders left empty: a new clip replaces the old one, so what the
// old one pointed at is not wanted -- nothing ever removed those copies, and a
// run of different files filled the app's storage. Called once the new clip is on.
void prune_dir(const std::string& base, const std::string& rel, const std::set<std::string>& keep)
{
    const std::string here = rel.empty() ? base : base + "/" + rel;
    DIR* d = opendir(here.c_str());
    if (!d)
        return;
    std::vector<std::string> names;
    while (dirent* e = readdir(d))
        if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0)
            names.push_back(e->d_name);
    closedir(d);
    for (const std::string& n : names)
    {
        const std::string r = rel.empty() ? n : rel + "/" + n;
        struct stat st;
        if (stat((base + "/" + r).c_str(), &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode))
        {
            prune_dir(base, r, keep);
            rmdir((base + "/" + r).c_str());   // only if it came out empty
        }
        else if (keep.find(r) == keep.end())
            unlink((base + "/" + r).c_str());
    }
}

// `under` entries ("dil_clipboard/..." relative to the files directory) kept.
void prune_clip_dir(const std::vector<std::string>& unders)
{
    static const std::string prefix = "dil_clipboard/";
    std::set<std::string>    keep;
    for (const std::string& u : unders)
        if (u.compare(0, prefix.size(), prefix) == 0)
            keep.insert(u.substr(prefix.size()));
    const std::string files = dil::platform::files_dir();
    if (!files.empty())
        prune_dir(files + "/dil_clipboard", std::string(), keep);
}

std::string provided_uri(const std::string& path, size_t slot = 0, std::string* under_out = nullptr)
{
    const std::string files = dil::platform::files_dir();
    std::string under;
    if (path.compare(0, files.size() + 1, files + "/") == 0)
        under = path.substr(files.size() + 1);
    else
    {
        mkdir((files + "/dil_clipboard").c_str(), 0700);
        under = "dil_clipboard/";
        if (slot > 0)
        {
            under += std::to_string(slot) + "/";
            mkdir((files + "/" + under).c_str(), 0700);
        }
        under += base_name(path);
        if (!copy_file(path, files + "/" + under))
            return {};
    }
    if (under_out)
        *under_out = under;
    return dil::android::content_uri_for(under);
}

} // namespace

bool has_image()
{
    Jni j;
    if (!j)
        return false;
    // The description, not the clip: reading that does not show Android 12's "pasted from" toast.
    jobject d = j.call(j.cm, "android/content/ClipboardManager", "getPrimaryClipDescription",
                       "()Landroid/content/ClipDescription;");
    if (!d)
        return false;
    jclass dc = j.env->FindClass("android/content/ClipDescription");
    const jint n = j.env->CallIntMethod(d, j.env->GetMethodID(dc, "getMimeTypeCount", "()I"));
    for (jint i = 0; i < n; ++i)
    {
        jstring t = (jstring)j.env->CallObjectMethod(d, j.env->GetMethodID(dc, "getMimeType", "(I)Ljava/lang/String;"), i);
        if (cstr(j.env, t).compare(0, 6, "image/") == 0)
            return true;
    }
    failed(j.env);
    return false;
}

bool read_image(std::vector<uint8_t>& bytes, bool& rgba, int& w, int& h)
{
    (void)w;
    (void)h;
    Jni j;
    if (!j)
        return false;
    std::vector<jobject>     uris;
    std::vector<std::string> types;
    j.uris(uris, types);
    for (size_t i = 0; i < uris.size(); ++i)
        if (types[i].compare(0, 6, "image/") == 0 && j.read(uris[i], bytes))
        {
            rgba = false;
            return true;
        }
    return false;
}

bool write_image(const std::string& path, const std::vector<uint8_t>&, const std::vector<uint8_t>&, int, int)
{
    Jni j;
    if (!j)
        return false;
    std::string       under;
    const std::string uri = provided_uri(path, 0, &under);
    if (uri.empty())
    {
        log_warning("dil", "Clipboard.setImage: no FileProvider URI for %s", path.c_str());
        return false;
    }
    if (!j.put({ uri }, "image"))
        return false;
    prune_clip_dir({ under });
    return true;
}

bool read_files(std::vector<std::string>& paths)
{
    Jni j;
    if (!j)
        return false;
    std::vector<jobject>     uris;
    std::vector<std::string> types;
    j.uris(uris, types);
    if (uris.empty())
        return false;
    const std::string dir = dil::platform::cache_dir() + "/dil_clipboard";
    mkdir(dir.c_str(), 0700);
    // Copies an earlier read left, an hour old or more (a script may still hold
    // the paths of a recent one): the cache is the system's to clear, but not
    // before it needs to.
    if (DIR* d = opendir(dir.c_str()))
    {
        std::vector<std::string> old;
        const time_t             now = time(nullptr);
        while (dirent* e = readdir(d))
        {
            struct stat st;
            const std::string p = dir + "/" + e->d_name;
            if (e->d_name[0] != '.' && stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode) && now - st.st_mtime > 3600)
                old.push_back(p);
        }
        closedir(d);
        for (const std::string& p : old)
            unlink(p.c_str());
    }
    for (size_t i = 0; i < uris.size(); ++i)
    {
        // Each file's references (its name, its stream, the buffer) are dropped with the frame.
        j.env->PushLocalFrame(16);
        jstring seg = (jstring)j.call(uris[i], "android/net/Uri", "getLastPathSegment", "()Ljava/lang/String;");
        std::string name = cstr(j.env, seg);
        for (char& c : name)
            if (c == '/' || c == ':')
                c = '_';
        if (name.empty())
            name = "item" + std::to_string(i + 1);
        // Straight to the file, in chunks: a clip of videos is not held in memory.
        const std::string    to = dir + "/" + std::to_string(i + 1) + "_" + name;
        std::vector<uint8_t> unused;
        FILE*                f   = fopen(to.c_str(), "wb");
        bool                 got = f && j.read(uris[i], unused, f);
        if (f && fclose(f) != 0)
            got = false;
        j.env->PopLocalFrame(nullptr);
        if (got)
            paths.push_back(to);
        else if (f)
            unlink(to.c_str());
    }
    return true;
}

bool write_files(const std::vector<std::string>& paths)
{
    Jni j;
    if (!j)
        return false;
    std::vector<std::string> uris, unders;
    for (const std::string& p : paths)
    {
        std::string       under;
        const std::string u = provided_uri(p, uris.size(), &under);
        if (!u.empty())
        {
            uris.push_back(u);
            unders.push_back(under);
        }
    }
    if (!j.put(uris, "files"))
        return false;
    prune_clip_dir(unders);
    return true;
}

//-----------------------------------------------------------------------------
// HTML and any MIME type
//-----------------------------------------------------------------------------
//
// HTML is the clip's own HTML text (ClipData.newHtmlText, Item.getHtmlText);
// text/plain is its text. Any other type travels as Android's clipboard carries
// everything that is not text: a content:// URI, here a file under
// files/dil_clipboard/ served by DIL's FileProvider, in a clip whose
// description names the type; read back from an item whose URI has it.

namespace {

// The primary clip's first item, or null.
jobject first_item(Jni& j)
{
    jobject clip = j.call(j.cm, "android/content/ClipboardManager", "getPrimaryClip", "()Landroid/content/ClipData;");
    if (!clip)
        return nullptr;
    jclass cd = j.env->FindClass("android/content/ClipData");
    if (j.env->CallIntMethod(clip, j.env->GetMethodID(cd, "getItemCount", "()I")) <= 0)
        return nullptr;
    jobject item = j.env->CallObjectMethod(clip, j.env->GetMethodID(cd, "getItemAt", "(I)Landroid/content/ClipData$Item;"), 0);
    return failed(j.env) ? nullptr : item;
}

bool set_clip(Jni& j, jobject clip)
{
    if (!clip)
        return false;
    jclass cmc = j.env->FindClass("android/content/ClipboardManager");
    j.env->CallVoidMethod(j.cm, j.env->GetMethodID(cmc, "setPrimaryClip", "(Landroid/content/ClipData;)V"), clip);
    return !failed(j.env);
}

} // namespace

bool read_html(std::string& out)
{
    Jni j;
    if (!j)
        return false;
    jobject item = first_item(j);
    if (!item)
        return false;
    jstring h = (jstring)j.call(item, "android/content/ClipData$Item", "getHtmlText", "()Ljava/lang/String;");
    if (!h)
        return false;
    out = cstr(j.env, h);
    return true;
}

bool write_html(const std::string& html, const std::string& plain)
{
    Jni j;
    if (!j)
        return false;
    jclass cd = j.env->FindClass("android/content/ClipData");
    jmethodID mk = j.env->GetStaticMethodID(
        cd, "newHtmlText", "(Ljava/lang/CharSequence;Ljava/lang/CharSequence;Ljava/lang/String;)Landroid/content/ClipData;");
    jobject clip = j.env->CallStaticObjectMethod(cd, mk, j.env->NewStringUTF("html"),
                                                 android::java_string(j.env, plain.empty() ? html : plain),
                                                 android::java_string(j.env, html));
    if (failed(j.env) || !set_clip(j, clip))
        return false;
    prune_clip_dir({});   // a clip of text: no file of an earlier one is wanted
    return true;
}

void formats(std::vector<std::string>& out)
{
    Jni j;
    if (!j)
        return;
    // The description: reading it shows no "pasted from" toast.
    jobject d = j.call(j.cm, "android/content/ClipboardManager", "getPrimaryClipDescription",
                       "()Landroid/content/ClipDescription;");
    if (!d)
        return;
    jclass dc = j.env->FindClass("android/content/ClipDescription");
    const jint n = j.env->CallIntMethod(d, j.env->GetMethodID(dc, "getMimeTypeCount", "()I"));
    for (jint i = 0; i < n; ++i)
    {
        jstring t = (jstring)j.env->CallObjectMethod(d, j.env->GetMethodID(dc, "getMimeType", "(I)Ljava/lang/String;"), i);
        const std::string m = cstr(j.env, t);
        if (!m.empty())
            out.push_back(m);
    }
    failed(j.env);
}

bool read_data(const std::string& mime, std::string& out)
{
    if (mime == "text/html")
        return read_html(out);
    Jni j;
    if (!j)
        return false;
    if (mime == "text/plain")
    {
        jobject item = first_item(j);
        jobject cs = item ? j.call(item, "android/content/ClipData$Item", "coerceToText",
                                   "(Landroid/content/Context;)Ljava/lang/CharSequence;", j.ctx)
                          : nullptr;
        jstring s = cs ? (jstring)j.call(cs, "java/lang/Object", "toString", "()Ljava/lang/String;") : nullptr;
        if (!s)
            return false;
        out = cstr(j.env, s);
        return true;
    }
    // An item whose URI the resolver types so, or -- when the clip's own
    // description names the type, as setData's does -- its first URI: a file
    // the provider serves is typed by its name, not by what the clip says.
    std::vector<jobject>     uris;
    std::vector<std::string> types;
    j.uris(uris, types);
    std::vector<std::string> named;
    formats(named);
    bool described = false;
    for (const std::string& m : named)
        described = described || m == mime;
    for (size_t i = 0; i < uris.size(); ++i)
        if (types[i] == mime || (described && i == 0))
        {
            std::vector<uint8_t> b;
            if (!j.read(uris[i], b))
                return false;
            out.assign(b.begin(), b.end());
            return true;
        }
    return false;
}

bool write_data(const std::string& mime, const std::string& bytes)
{
    if (mime == "text/html")
        return write_html(bytes, std::string());
    Jni j;
    if (!j)
        return false;
    if (mime == "text/plain")
    {
        jclass cd = j.env->FindClass("android/content/ClipData");
        jmethodID mk = j.env->GetStaticMethodID(cd, "newPlainText",
                                                "(Ljava/lang/CharSequence;Ljava/lang/CharSequence;)Landroid/content/ClipData;");
        jobject clip = j.env->CallStaticObjectMethod(cd, mk, j.env->NewStringUTF("text"), android::java_string(j.env, bytes));
        if (failed(j.env) || !set_clip(j, clip))
            return false;
        prune_clip_dir({});
        return true;
    }
    // The bytes into a file the FileProvider serves, named for the type.
    const std::string files = dil::platform::files_dir();
    mkdir((files + "/dil_clipboard").c_str(), 0700);
    std::string name = "data_" + mime;
    for (char& c : name)
        if (c == '/' || c == '+' || c == ';' || c == ' ')
            c = '_';
    const std::string path = files + "/dil_clipboard/" + name;
    FILE* f = fopen(path.c_str(), "wb");
    if (!f)
        return false;
    const bool wrote = fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    if (fclose(f) != 0 || !wrote)
        return false;
    const std::string uri = dil::android::content_uri_for("dil_clipboard/" + name);
    if (uri.empty())
    {
        log_warning("dil", "Clipboard.setData: no FileProvider URI for %s", path.c_str());
        return false;
    }
    // A clip whose description names the type: new ClipData(new ClipDescription(label, { mime }), new Item(uri)).
    jclass dc = j.env->FindClass("android/content/ClipDescription");
    jclass sc = j.env->FindClass("java/lang/String");
    // The MIME type is a script's text: real UTF-8 (NewStringUTF takes modified UTF-8 and aborts under CheckJNI on anything else).
    jobjectArray types = j.env->NewObjectArray(1, sc, android::java_string(j.env, mime));
    jobject desc = j.env->NewObject(dc, j.env->GetMethodID(dc, "<init>", "(Ljava/lang/CharSequence;[Ljava/lang/String;)V"),
                                    j.env->NewStringUTF("data"), types);
    jclass ic = j.env->FindClass("android/content/ClipData$Item");
    jobject item = j.env->NewObject(ic, j.env->GetMethodID(ic, "<init>", "(Landroid/net/Uri;)V"), j.parse(uri));
    jclass cd = j.env->FindClass("android/content/ClipData");
    jobject clip = j.env->NewObject(
        cd, j.env->GetMethodID(cd, "<init>", "(Landroid/content/ClipDescription;Landroid/content/ClipData$Item;)V"), desc, item);
    if (failed(j.env) || !set_clip(j, clip))
        return false;
    prune_clip_dir({ "dil_clipboard/" + name });
    return true;
}

} // namespace clip
} // namespace platform
} // namespace dil
