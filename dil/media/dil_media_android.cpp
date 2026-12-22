// dil::media on Android: MediaStore, through DilMedia.java (a dex of its own,
// kMediaDex, embedded by dil_app(... MEDIA_LIBRARY)). See dil_media.h.
//
// Lists cross JNI as one packed byte[] (DilMedia.java's header says how) and are
// unpacked here. Bitmaps are read through jnigraphics, as dil_heic_android.cpp
// reads its own, so a photo decoded for the screen is never an int[] on the
// Java heap. Any thread: jni_thread() attaches whichever one asks.

#include "dil/media/dil_media.h"

#include "dil/support/dil_android.h"

#include <android/bitmap.h>
#include <android/log.h>
#include <jni.h>
#include <string.h>

#include <mutex>

#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "dil", __VA_ARGS__)

namespace dil {
namespace media {

extern const unsigned char kMediaDex[];
extern const unsigned int  kMediaDexSize;

namespace {

std::mutex g_lock;
jclass     g_cls   = nullptr;
bool       g_tried = false;

struct Methods
{
    jmethodID last_error, access, request, items, ids, folder_path, scan, item, albums, generation, version, uri, open, thumbnail, decode,
        trash, remove, move, share, recycle;
} g_m;

bool load(JNIEnv* env)
{
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_tried)
        return g_cls != nullptr;
    g_tried = true;
    if (kMediaDexSize == 0)
        return false;
    jclass cls = android::dex_class(env, "dil.DilMedia", kMediaDex, kMediaDexSize);
    if (!cls)
        return false;
    const char* ctx = "(Landroid/content/Context;";
    // A lookup that fails throws NoSuchMethodError; no JNI call may follow
    // with it pending, so once one has failed the rest are not asked.
    auto        sm  = [&](const char* name, const std::string& sig) -> jmethodID {
        return env->ExceptionCheck() ? nullptr : env->GetStaticMethodID(cls, name, sig.c_str());
    };
    g_m.last_error = sm("lastError", "()Ljava/lang/String;");
    g_m.access     = sm("access", std::string(ctx) + ")I");
    g_m.request    = sm("requestAccess", std::string(ctx) + ")Z");
    g_m.items      = sm("items", std::string(ctx) + "Ljava/lang/String;IZZJIIZ)[B");
    g_m.ids        = sm("ids", std::string(ctx) + ")[J");
    g_m.folder_path = sm("folderPath", "(Ljava/lang/String;)Ljava/lang/String;");
    g_m.scan       = sm("scanWait", std::string(ctx) + "[Ljava/lang/String;)Z");
    g_m.item       = sm("item", std::string(ctx) + "IJ)[B");
    g_m.albums     = sm("albums", std::string(ctx) + ")[B");
    g_m.generation = sm("generation", std::string(ctx) + ")J");
    g_m.version    = sm("version", std::string(ctx) + ")Ljava/lang/String;");
    g_m.uri        = sm("uri", "(IJ)Ljava/lang/String;");
    g_m.open       = sm("openExternal", std::string(ctx) + "IJLjava/lang/String;)Z");
    g_m.thumbnail  = sm("thumbnail", std::string(ctx) + "IJII)Landroid/graphics/Bitmap;");
    g_m.decode     = sm("decode", std::string(ctx) + "IJII)Landroid/graphics/Bitmap;");
    g_m.trash      = sm("trash", std::string(ctx) + "[I[JZ)I");
    g_m.remove     = sm("remove", std::string(ctx) + "[I[J[Ljava/lang/String;)I");
    g_m.move       = sm("move", std::string(ctx) + "[I[J[Ljava/lang/String;[Ljava/lang/String;Ljava/lang/String;)I");
    g_m.share      = sm("share", std::string(ctx) + "[I[JLjava/lang/String;)Z");
    jclass bitmap  = env->ExceptionCheck() ? nullptr : env->FindClass("android/graphics/Bitmap");
    g_m.recycle    = bitmap && !env->ExceptionCheck() ? env->GetMethodID(bitmap, "recycle", "()V") : nullptr;
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        return false;
    }
    const jmethodID* all = &g_m.last_error;
    for (size_t i = 0; i < sizeof(Methods) / sizeof(jmethodID); ++i)
        if (!all[i])
            return false;
    g_cls = cls;
    return true;
}

// The env and the class, or null with `*error` saying why.
JNIEnv* ready(std::string* error)
{
    JNIEnv* env = android::jni_thread();
    if (!env || !android::context())
    {
        if (error)
            *error = "no app context yet";
        return nullptr;
    }
    if (!load(env))
    {
        if (error)
            *error = "this build has no media library (MEDIA_LIBRARY in dil_app(), and a JDK when it was built)";
        return nullptr;
    }
    return env;
}

std::string to_string(JNIEnv* env, jstring s)
{
    if (!s)
        return std::string();
    return android::utf8_string(env, s);   // an album name may hold an emoji
}

jstring utf(JNIEnv* env, const std::string& s)
{
    // NewStringUTF wants modified UTF-8, and under CheckJNI a string that is
    // not -- a character past U+FFFF, a NUL, or bytes that are not UTF-8 at
    // all (a name cut in the middle of a character) -- aborts the app. Plain
    // ASCII is the same in both; anything else goes through String(bytes,
    // "UTF-8"), which takes whatever it is given.
    for (unsigned char c : s)
        if (c >= 0x80 || c == 0)
            return android::java_string(env, s);
    return env->NewStringUTF(s.c_str());
}

// After a call: an exception cleared, and Java's own error picked up.
void after(JNIEnv* env, std::string* error)
{
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        if (error && error->empty())
            *error = "MediaStore threw";
    }
    jstring e = (jstring)env->CallStaticObjectMethod(g_cls, g_m.last_error);
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        return;
    }
    const std::string why = to_string(env, e);
    if (e)
        env->DeleteLocalRef(e);
    if (!why.empty())
    {
        LOGW("media: %s", why.c_str());
        if (error && error->empty())
            *error = why;
    }
}

// The packed byte[], big-endian.
struct Reader
{
    const uint8_t* p;
    const uint8_t* end;
    bool           ok = true;

    bool need(size_t n)
    {
        if ((size_t)(end - p) < n)
            ok = false;
        return ok;
    }
    uint8_t u8()
    {
        if (!need(1))
            return 0;
        return *p++;
    }
    int32_t i32()
    {
        if (!need(4))
            return 0;
        const uint32_t v = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
        p += 4;
        return (int32_t)v;
    }
    int64_t i64()
    {
        const uint64_t hi = (uint32_t)i32();
        const uint64_t lo = (uint32_t)i32();
        return (int64_t)((hi << 32) | lo);
    }
    std::string str()
    {
        const int32_t n = i32();
        if (n < 0 || !need((size_t)n))
            return std::string();
        std::string s((const char*)p, (size_t)n);
        p += n;
        return s;
    }
};

bool read_item(Reader& r, Item& it)
{
    it.id          = r.i64();
    it.kind        = r.u8() == 1 ? Kind::Video : Kind::Image;
    it.size        = r.i64();
    it.taken_ms    = r.i64();
    it.modified_ms = r.i64();
    it.width       = r.i32();
    it.height      = r.i32();
    it.orientation = r.i32();
    it.duration_ms = r.i64();
    it.generation  = r.i64();
    it.trashed     = r.u8() != 0;
    it.expires_ms  = r.i64();
    it.name        = r.str();
    it.folder      = r.str();
    it.path        = r.str();
    it.mime        = r.str();
    return r.ok;
}

std::vector<Item> unpack_items(JNIEnv* env, jbyteArray a)
{
    std::vector<Item> out;
    if (!a)
        return out;
    const jsize n     = env->GetArrayLength(a);
    jbyte*      bytes = env->GetByteArrayElements(a, nullptr);
    if (!bytes)
        return out;
    Reader        r{ (const uint8_t*)bytes, (const uint8_t*)bytes + n };
    const int32_t count = r.i32();
    if (count > 0)
        out.reserve((size_t)count);
    for (int32_t i = 0; i < count && r.ok; ++i)
    {
        Item it;
        if (read_item(r, it))
            out.push_back(std::move(it));
    }
    env->ReleaseByteArrayElements(a, bytes, JNI_ABORT);
    return out;
}

// A Bitmap (ARGB_8888, software) into straight RGBA; recycles it.
bool take_bitmap(JNIEnv* env, jobject bmp, std::vector<uint8_t>& rgba, int& w, int& h, std::string* error)
{
    rgba.clear();
    w = h = 0;
    if (!bmp)
        return false;
    AndroidBitmapInfo info;
    void*             px = nullptr;
    bool              ok = false;
    if (AndroidBitmap_getInfo(env, bmp, &info) != ANDROID_BITMAP_RESULT_SUCCESS ||
        info.format != ANDROID_BITMAP_FORMAT_RGBA_8888 || info.width == 0 || info.height == 0)
    {
        if (error)
            *error = "a bitmap DIL cannot read";
    }
    else if (AndroidBitmap_lockPixels(env, bmp, &px) != ANDROID_BITMAP_RESULT_SUCCESS || !px)
    {
        if (error)
            *error = "the bitmap's pixels could not be read";
    }
    else
    {
        w = (int)info.width;
        h = (int)info.height;
        rgba.resize((size_t)w * h * 4);
        for (int y = 0; y < h; ++y)
            memcpy(&rgba[(size_t)y * w * 4], (const uint8_t*)px + (size_t)y * info.stride, (size_t)w * 4);
        AndroidBitmap_unlockPixels(env, bmp);
        if (!(info.flags & ANDROID_BITMAP_FLAGS_ALPHA_UNPREMUL))
            for (size_t i = 0; i < rgba.size(); i += 4)
            {
                const int a = rgba[i + 3];
                if (a == 0 || a == 255)
                    continue;
                for (int k = 0; k < 3; ++k)
                {
                    const int v = (rgba[i + k] * 255 + a / 2) / a;
                    rgba[i + k] = (uint8_t)(v > 255 ? 255 : v);
                }
            }
        ok = true;
    }
    env->CallVoidMethod(bmp, g_m.recycle);
    if (env->ExceptionCheck())
        env->ExceptionClear();
    return ok;
}

// The batch's kinds and ids as Java arrays (and paths and names, when asked).
struct Batch
{
    jintArray    kinds = nullptr;
    jlongArray   ids   = nullptr;
    jobjectArray paths = nullptr;
    jobjectArray names = nullptr;
};

Batch make_batch(JNIEnv* env, const std::vector<Item>& items, bool with_paths, bool with_names)
{
    Batch       b;
    const jsize n = (jsize)items.size();
    b.kinds       = env->NewIntArray(n);
    b.ids         = env->NewLongArray(n);
    std::vector<jint>  k((size_t)n);
    std::vector<jlong> d((size_t)n);
    for (jsize i = 0; i < n; ++i)
    {
        k[(size_t)i] = items[(size_t)i].kind == Kind::Video ? 1 : 0;
        d[(size_t)i] = (jlong)items[(size_t)i].id;
    }
    if (n > 0)
    {
        env->SetIntArrayRegion(b.kinds, 0, n, k.data());
        env->SetLongArrayRegion(b.ids, 0, n, d.data());
    }
    jclass str = env->FindClass("java/lang/String");
    if (with_paths)
    {
        b.paths = env->NewObjectArray(n, str, nullptr);
        for (jsize i = 0; i < n; ++i)
        {
            jstring s = utf(env, items[(size_t)i].path);
            env->SetObjectArrayElement(b.paths, i, s);
            env->DeleteLocalRef(s);
        }
    }
    if (with_names)
    {
        b.names = env->NewObjectArray(n, str, nullptr);
        for (jsize i = 0; i < n; ++i)
        {
            jstring s = utf(env, items[(size_t)i].name);
            env->SetObjectArrayElement(b.names, i, s);
            env->DeleteLocalRef(s);
        }
    }
    env->DeleteLocalRef(str);
    return b;
}

} // namespace

Access access()
{
    JNIEnv* env = ready(nullptr);
    if (!env)
        return Access::None;
    const jint a = env->CallStaticIntMethod(g_cls, g_m.access, android::context());
    after(env, nullptr);
    return a == 2 ? Access::All : a == 1 ? Access::Read : Access::None;
}

bool request_access()
{
    JNIEnv* env = ready(nullptr);
    if (!env)
        return false;
    const bool ok = env->CallStaticBooleanMethod(g_cls, g_m.request, android::context()) != 0;
    after(env, nullptr);
    return ok;
}

std::vector<Album> albums(std::string* error)
{
    std::vector<Album> out;
    JNIEnv*            env = ready(error);
    if (!env)
        return out;
    if (env->PushLocalFrame(8) != 0)
    {
        env->ExceptionClear();
        return out;
    }
    jbyteArray a = (jbyteArray)env->CallStaticObjectMethod(g_cls, g_m.albums, android::context());
    after(env, error);
    if (a)
    {
        const jsize n     = env->GetArrayLength(a);
        jbyte*      bytes = env->GetByteArrayElements(a, nullptr);
        if (bytes)
        {
            Reader        r{ (const uint8_t*)bytes, (const uint8_t*)bytes + n };
            const int32_t count = r.i32();
            for (int32_t i = 0; i < count && r.ok; ++i)
            {
                Album al;
                al.folder            = r.str();
                al.name              = r.str();
                al.count             = r.i32();
                al.videos            = r.i32();
                al.cover_id          = r.i64();
                al.cover_kind        = r.u8() == 1 ? Kind::Video : Kind::Image;
                al.cover_modified_ms = r.i64();
                al.latest_ms         = r.i64();
                al.bytes             = r.i64();
                if (r.ok)
                    out.push_back(std::move(al));
            }
            env->ReleaseByteArrayElements(a, bytes, JNI_ABORT);
        }
    }
    env->PopLocalFrame(nullptr);
    return out;
}

std::vector<Item> items(const Query& q, std::string* error)
{
    std::vector<Item> out;
    JNIEnv*           env = ready(error);
    if (!env)
        return out;
    if (env->PushLocalFrame(8) != 0)
    {
        env->ExceptionClear();
        return out;
    }
    jstring    folder = utf(env, q.folder);
    jbyteArray a      = (jbyteArray)env->CallStaticObjectMethod(
        g_cls, g_m.items, android::context(), folder, (jint)(q.trashed ? 1 : 0), (jboolean)q.images,
        (jboolean)q.videos, (jlong)q.since_generation, (jint)q.limit, (jint)q.offset, (jboolean)q.oldest_first);
    after(env, error);
    out = unpack_items(env, a);
    env->PopLocalFrame(nullptr);
    return out;
}

bool item(Kind kind, int64_t id, Item& out, std::string* error)
{
    JNIEnv* env = ready(error);
    if (!env)
        return false;
    if (env->PushLocalFrame(8) != 0)
    {
        env->ExceptionClear();
        return false;
    }
    jbyteArray a = (jbyteArray)env->CallStaticObjectMethod(g_cls, g_m.item, android::context(),
                                                           (jint)(kind == Kind::Video ? 1 : 0), (jlong)id);
    after(env, error);
    std::vector<Item> v = unpack_items(env, a);
    env->PopLocalFrame(nullptr);
    if (v.empty())
    {
        if (error && error->empty())
            *error = "no such item";
        return false;
    }
    out = std::move(v[0]);
    return true;
}

std::string folder_path(const std::string& folder)
{
    JNIEnv* env = ready(nullptr);
    if (!env)
        return std::string();
    if (env->PushLocalFrame(4) != 0)
    {
        env->ExceptionClear();
        return std::string();
    }
    jstring     s   = (jstring)env->CallStaticObjectMethod(g_cls, g_m.folder_path, utf(env, folder));
    after(env, nullptr);
    std::string out = to_string(env, s);
    env->PopLocalFrame(nullptr);
    return out;
}

bool scan(const std::vector<std::string>& paths, std::string* error)
{
    if (paths.empty())
        return true;
    JNIEnv* env = ready(error);
    if (!env)
        return false;
    // A small frame: each path's string is let go as it goes into the array. A
    // frame of paths.size() + 8 asked ART for more references than its table of
    // 512 has once a batch passed ~500 paths, and the whole scan failed.
    if (env->PushLocalFrame(16) != 0)
    {
        env->ExceptionClear();
        return false;
    }
    jclass const str_cls = env->FindClass("java/lang/String");
    jobjectArray arr     = env->NewObjectArray((jsize)paths.size(), str_cls, nullptr);
    env->DeleteLocalRef(str_cls);
    if (!arr)
    {
        env->ExceptionClear();
        env->PopLocalFrame(nullptr);
        return false;
    }
    for (size_t i = 0; i < paths.size(); ++i)
    {
        jstring const s = utf(env, paths[i]);
        env->SetObjectArrayElement(arr, (jsize)i, s);
        if (s)
            env->DeleteLocalRef(s);
    }
    const jboolean ok = env->CallStaticBooleanMethod(g_cls, g_m.scan, android::context(), arr);
    after(env, error);
    env->PopLocalFrame(nullptr);
    return ok != JNI_FALSE;
}

std::vector<ItemId> ids(std::string* error)
{
    std::vector<ItemId> out;
    JNIEnv*             env = ready(error);
    if (!env)
        return out;
    if (env->PushLocalFrame(4) != 0)
    {
        env->ExceptionClear();
        return out;
    }
    jlongArray a = (jlongArray)env->CallStaticObjectMethod(g_cls, g_m.ids, android::context());
    after(env, error);
    if (a)
    {
        const jsize n = env->GetArrayLength(a);
        if (jlong* v = env->GetLongArrayElements(a, nullptr))
        {
            out.reserve((size_t)n);
            for (jsize i = 0; i < n; ++i)
                out.push_back(ItemId{ (v[i] & 1) ? Kind::Video : Kind::Image, (int64_t)((uint64_t)v[i] >> 1) });
            env->ReleaseLongArrayElements(a, v, JNI_ABORT);
        }
    }
    env->PopLocalFrame(nullptr);
    return out;
}

int64_t generation()
{
    JNIEnv* env = ready(nullptr);
    if (!env)
        return 0;
    const jlong g = env->CallStaticLongMethod(g_cls, g_m.generation, android::context());
    after(env, nullptr);
    return (int64_t)g;
}

std::string version()
{
    JNIEnv* env = ready(nullptr);
    if (!env)
        return std::string();
    jstring           s = (jstring)env->CallStaticObjectMethod(g_cls, g_m.version, android::context());
    after(env, nullptr);
    const std::string v = to_string(env, s);
    if (s)
        env->DeleteLocalRef(s);
    return v;
}

std::string uri(Kind kind, int64_t id)
{
    JNIEnv* env = ready(nullptr);
    if (!env)
        return std::string();
    jstring s = (jstring)env->CallStaticObjectMethod(g_cls, g_m.uri, (jint)(kind == Kind::Video ? 1 : 0), (jlong)id);
    after(env, nullptr);
    const std::string v = to_string(env, s);
    if (s)
        env->DeleteLocalRef(s);
    return v;
}

bool open_external(Kind kind, int64_t id)
{
    JNIEnv* env = ready(nullptr);
    if (!env)
        return false;
    Item        it;
    std::string mime;
    if (item(kind, id, it, nullptr))
        mime = it.mime;
    jstring    m  = utf(env, mime);
    const bool ok = env->CallStaticBooleanMethod(g_cls, g_m.open, android::context(),
                                                 (jint)(kind == Kind::Video ? 1 : 0), (jlong)id, m) != 0;
    env->DeleteLocalRef(m);
    after(env, nullptr);
    return ok;
}

bool thumbnail(Kind kind, int64_t id, int w, int h, std::vector<uint8_t>& rgba, int& out_w, int& out_h,
               std::string* error)
{
    JNIEnv* env = ready(error);
    if (!env)
        return false;
    if (env->PushLocalFrame(8) != 0)
    {
        env->ExceptionClear();
        return false;
    }
    jobject bmp = env->CallStaticObjectMethod(g_cls, g_m.thumbnail, android::context(),
                                              (jint)(kind == Kind::Video ? 1 : 0), (jlong)id, (jint)w, (jint)h);
    after(env, error);
    const bool ok = take_bitmap(env, bmp, rgba, out_w, out_h, error);
    env->PopLocalFrame(nullptr);
    return ok;
}

bool decode(Kind kind, int64_t id, int max_w, int max_h, std::vector<uint8_t>& rgba, int& out_w, int& out_h,
            std::string* error)
{
    JNIEnv* env = ready(error);
    if (!env)
        return false;
    if (env->PushLocalFrame(8) != 0)
    {
        env->ExceptionClear();
        return false;
    }
    jobject bmp = env->CallStaticObjectMethod(g_cls, g_m.decode, android::context(),
                                              (jint)(kind == Kind::Video ? 1 : 0), (jlong)id, (jint)max_w,
                                              (jint)max_h);
    after(env, error);
    const bool ok = take_bitmap(env, bmp, rgba, out_w, out_h, error);
    env->PopLocalFrame(nullptr);
    return ok;
}

int trash(const std::vector<Item>& list, bool trashed, std::string* error)
{
    JNIEnv* env = ready(error);
    if (!env || list.empty())
        return 0;
    if (env->PushLocalFrame(16) != 0)
    {
        env->ExceptionClear();
        return 0;
    }
    Batch      b = make_batch(env, list, false, false);
    const jint n = env->CallStaticIntMethod(g_cls, g_m.trash, android::context(), b.kinds, b.ids, (jboolean)trashed);
    after(env, error);
    env->PopLocalFrame(nullptr);
    return (int)n;
}

int remove(const std::vector<Item>& list, std::string* error)
{
    JNIEnv* env = ready(error);
    if (!env || list.empty())
        return 0;
    if (env->PushLocalFrame(16) != 0)
    {
        env->ExceptionClear();
        return 0;
    }
    Batch      b = make_batch(env, list, true, false);
    const jint n = env->CallStaticIntMethod(g_cls, g_m.remove, android::context(), b.kinds, b.ids, b.paths);
    after(env, error);
    env->PopLocalFrame(nullptr);
    return (int)n;
}

int move(const std::vector<Item>& list, const std::string& folder, std::string* error)
{
    JNIEnv* env = ready(error);
    if (!env || list.empty())
        return 0;
    if (env->PushLocalFrame(16) != 0)
    {
        env->ExceptionClear();
        return 0;
    }
    std::vector<Item> todo;
    std::string       f = folder;
    if (!f.empty() && f.back() != '/')
        f += '/';
    for (const Item& it : list)
        if (it.folder != f && !it.trashed)
            todo.push_back(it);
    jint n = 0;
    if (!todo.empty())
    {
        Batch   b  = make_batch(env, todo, true, true);
        jstring fs = utf(env, f);
        n = env->CallStaticIntMethod(g_cls, g_m.move, android::context(), b.kinds, b.ids, b.paths, b.names, fs);
        after(env, error);
    }
    env->PopLocalFrame(nullptr);
    return (int)n;
}

bool share(const std::vector<Item>& list, const std::string& title)
{
    JNIEnv* env = ready(nullptr);
    if (!env || list.empty())
        return false;
    if (env->PushLocalFrame(16) != 0)
    {
        env->ExceptionClear();
        return false;
    }
    Batch      b  = make_batch(env, list, false, false);
    jstring    t  = utf(env, title);
    const bool ok = env->CallStaticBooleanMethod(g_cls, g_m.share, android::context(), b.kinds, b.ids, t) != 0;
    after(env, nullptr);
    env->PopLocalFrame(nullptr);
    return ok;
}

void        set_desktop_root(const std::string&) {}
std::string desktop_root() { return std::string(); }

std::vector<std::string> watch_uris()
{
    return { "content://media/external/images/media", "content://media/external/video/media" };
}

} // namespace media
} // namespace dil
