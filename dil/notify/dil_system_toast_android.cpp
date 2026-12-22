// dil::toast::system_show() on Android:
// android.widget.Toast, through DilSystemToast.java, which is embedded in
// libmain.so as a dex of its own (kSystemToastDex, generated) -- linked only
// when something names system_show(). With no JDK at build time the dex is
// empty and this is DIL's drawn toast.

#include "dil/notify/dil_notify.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_log.h"
#include "dil/support/dil_android.h"

#include <jni.h>

namespace dil {
namespace notify {
extern const unsigned char kSystemToastDex[];
extern const unsigned int  kSystemToastDexSize;
} // namespace notify

namespace toast {

void system_show(const std::string& text, int duration)
{
    if (text.empty())
        return;
    JNIEnv* const env = dil::android::jni_thread();
    jobject const ctx = dil::android::context();
    jclass const  cls = env && ctx && dil::notify::kSystemToastDexSize > 1
                            ? dil::android::dex_class(env, "dil.DilSystemToast", dil::notify::kSystemToastDex,
                                                      dil::notify::kSystemToastDexSize)
                            : nullptr;
    jmethodID const m = cls ? env->GetStaticMethodID(cls, "show", "(Landroid/content/Context;Ljava/lang/String;Z)V")
                            : nullptr;
    if (!m)
    {
        if (env && env->ExceptionCheck())
            env->ExceptionClear();
        show(text, duration);   // DIL's own
        return;
    }
    jstring const s = android::java_string(env, text);   // an emoji aborted NewStringUTF
    env->CallStaticVoidMethod(cls, m, ctx, s, (jboolean)(duration == Long));
    env->DeleteLocalRef(s);
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        show(text, duration);
    }
}

} // namespace toast
} // namespace dil
