// dil::audio's focus on Android: DilAudioFocus.java (embedded), its listener
// calling back here on the main thread, and the front end in dil_audio.cpp
// posting each change to the frame thread.

#include "dil/audio/dil_audio_backend.h"
#include "dil/support/dil_android.h"

#include <android/log.h>
#include <jni.h>

#define DIL_AU_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "dil.audio", __VA_ARGS__)

namespace dil {
namespace audio {

extern const unsigned char kAudioFocusDex[];
extern const unsigned int  kAudioFocusDexSize;

namespace detail {
namespace {

void (*g_notify)(int) = nullptr;
jclass    g_cls       = nullptr;
jmethodID g_request   = nullptr;
jmethodID g_abandon   = nullptr;
bool      g_tried     = false;

// AudioManager's numbers into focus::Change.
void JNICALL n_focus(JNIEnv*, jclass, jint change)
{
    int c;
    switch (change)
    {
    case 1:  c = (int)focus::Change::Gained; break;                 // AUDIOFOCUS_GAIN
    case -1: c = (int)focus::Change::Lost; break;                   // AUDIOFOCUS_LOSS
    case -2: c = (int)focus::Change::LostTransient; break;          // AUDIOFOCUS_LOSS_TRANSIENT
    case -3: c = (int)focus::Change::LostTransientCanDuck; break;   // ..._CAN_DUCK
    default: return;
    }
    if (g_notify)
        g_notify(c);
}

bool load(JNIEnv* env)
{
    if (g_tried)
        return g_cls != nullptr;
    g_tried = true;
    if (kAudioFocusDexSize == 0)
    {
        DIL_AU_LOGE("no DilAudioFocus dex in this build (no JDK when it was built): focus is not asked for");
        return false;
    }
    jclass cls = android::dex_class(env, "dil.DilAudioFocus", kAudioFocusDex, kAudioFocusDexSize);
    if (!cls)
    {
        DIL_AU_LOGE("could not load dil.DilAudioFocus");
        return false;
    }
    static const JNINativeMethod kNatives[] = { { "nativeFocus", "(I)V", (void*)&n_focus } };
    if (env->RegisterNatives(cls, kNatives, (jint)(sizeof kNatives / sizeof kNatives[0])) != 0)
    {
        env->ExceptionClear();
        DIL_AU_LOGE("RegisterNatives failed for DilAudioFocus");
        return false;
    }
    g_request = env->GetStaticMethodID(cls, "request", "(Landroid/content/Context;I)Z");
    g_abandon = env->GetStaticMethodID(cls, "abandon", "(Landroid/content/Context;)V");
    if (env->ExceptionCheck() || !g_request || !g_abandon)
    {
        env->ExceptionClear();
        return false;
    }
    g_cls = cls;
    return true;
}

} // namespace

bool focus_request(void (*notify)(int), int usage)
{
    g_notify     = notify;
    JNIEnv* env  = android::jni_thread();
    jobject ctx  = android::context();
    if (!env || !ctx || !load(env))
        return true;   // no way to ask: play on, as a desktop does
    const jboolean ok = env->CallStaticBooleanMethod(g_cls, g_request, ctx, (jint)usage);
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        return true;
    }
    return ok == JNI_TRUE;
}

void focus_abandon()
{
    JNIEnv* env = android::jni_thread();
    jobject ctx = android::context();
    if (!env || !ctx || !g_cls)
        return;
    env->CallStaticVoidMethod(g_cls, g_abandon, ctx);
    if (env->ExceptionCheck())
        env->ExceptionClear();
}

} // namespace detail
} // namespace audio
} // namespace dil
