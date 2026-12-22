// DIL - HEIC on Android, through ImageDecoder. See dil_heic.h.
//
// The bytes go to DilHeic.java (dil/runtime/android, embedded as a dex of its
// own: kHeicDex), which hands back a Bitmap; its pixels are read here through
// jnigraphics, so a 12-megapixel photo is never an int[] on the Java heap.
// Runs on whichever thread decodes -- usually a decode worker, which
// jni_thread() attaches.

#include "dil/runtime/dil_heic.h"
#include "dil/support/dil_android.h"

#include <android/bitmap.h>
#include <jni.h>
#include <string.h>

#include <mutex>

namespace dil {

namespace image {
extern const unsigned char kHeicDex[];
extern const unsigned int  kHeicDexSize;
} // namespace image

namespace {

std::mutex g_lock;           // the decode workers may all arrive at once
jclass     g_cls     = nullptr;
jmethodID  g_decode  = nullptr;
jmethodID  g_recycle = nullptr;
bool       g_tried   = false;

bool load(JNIEnv* env)
{
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_tried)
        return g_cls != nullptr;
    g_tried = true;
    if (image::kHeicDexSize == 0)
        return false;
    jclass cls = android::dex_class(env, "dil.DilHeic", image::kHeicDex, image::kHeicDexSize);
    if (!cls)
        return false;
    g_decode = env->GetStaticMethodID(cls, "decode", "([B)Landroid/graphics/Bitmap;");
    jclass bitmap = env->FindClass("android/graphics/Bitmap");
    g_recycle = bitmap ? env->GetMethodID(bitmap, "recycle", "()V") : nullptr;
    if (env->ExceptionCheck() || !g_decode || !g_recycle)
    {
        env->ExceptionClear();
        return false;
    }
    g_cls = cls;
    return true;
}

} // namespace

bool decode_heic(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba, int& width,
                 int& height, std::string& error)
{
    rgba.clear();
    width = height = 0;
    const int sdk = android::sdk_version();
    if (sdk > 0 && sdk < 28)
    {
        error = "a HEIC needs Android 9 (API 28) or later";
        return false;
    }
    JNIEnv* env = android::jni_thread();
    if (!env)
    {
        error = "a HEIC needs the app running to decode it";
        return false;
    }
    if (!load(env))
    {
        error = "this build has no HEIC decoder (DilHeic.java: no JDK when it was built?)";
        return false;
    }
    if (!data || size == 0 || size > 0x7FFFFFFFu)
    {
        error = "an empty HEIC";
        return false;
    }

    if (env->PushLocalFrame(8) != 0)
    {
        env->ExceptionClear();
        error = "no room to decode a HEIC";
        return false;
    }
    bool ok = false;
    jbyteArray bytes = env->NewByteArray((jsize)size);
    if (bytes)
    {
        env->SetByteArrayRegion(bytes, 0, (jsize)size, (const jbyte*)data);
        jobject bmp = env->CallStaticObjectMethod(g_cls, g_decode, bytes);
        if (env->ExceptionCheck())
        {
            env->ExceptionClear();
            bmp = nullptr;
        }
        AndroidBitmapInfo info;
        void* px = nullptr;
        if (!bmp)
        {
            error = "Android could not decode the HEIC";
        }
        else if (AndroidBitmap_getInfo(env, bmp, &info) != ANDROID_BITMAP_RESULT_SUCCESS ||
                 info.format != ANDROID_BITMAP_FORMAT_RGBA_8888 || info.width == 0 || info.height == 0)
        {
            error = "Android decoded the HEIC into something DIL cannot read";
        }
        else if (AndroidBitmap_lockPixels(env, bmp, &px) != ANDROID_BITMAP_RESULT_SUCCESS || !px)
        {
            error = "the decoded HEIC's pixels could not be read";
        }
        else
        {
            width  = (int)info.width;
            height = (int)info.height;
            rgba.resize((size_t)width * height * 4);
            for (int y = 0; y < height; ++y)
                memcpy(&rgba[(size_t)y * width * 4], (const uint8_t*)px + (size_t)y * info.stride,
                       (size_t)width * 4);
            AndroidBitmap_unlockPixels(env, bmp);
            // Straight colour was asked for; should a bitmap still come back
            // premultiplied, divide it out.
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
        if (bmp)
        {
            env->CallVoidMethod(bmp, g_recycle);
            if (env->ExceptionCheck())
                env->ExceptionClear();
        }
    }
    else
    {
        env->ExceptionClear();
        error = "no room to hand a HEIC to Android";
    }
    env->PopLocalFrame(nullptr);
    if (!ok)
    {
        rgba.clear();
        width = height = 0;
    }
    return ok;
}

} // namespace dil
