// JNI_OnLoad, for an app whose Java calls into libmain.so.
//
// NativeActivity loads libmain.so without JNI_OnLoad; a JobService, an FCM
// service or the alarm clock's service with no activity loads it with
// System.loadLibrary(), which calls this. It registers the natives of
// whichever of DIL's classes this APK has (DilWorkService, DilFcm,
// DilAlarmService) -- each module says whether its class was there.
//
// Compiled into `main` only when dil_app() was given BACKGROUND_WORK, PUSH,
// ALARMS or KEEP_ALIVE, and exported through dil/app/dil_exports_jni.map; any other app
// exports ANativeActivity_onCreate alone, as before.

#include <jni.h>

#include "dil/runtime/dil_log.h"

namespace dil {
#if DIL_FEATURE_WORK
namespace work {
namespace android_natives {
bool register_natives(JNIEnv* env);
}
} // namespace work
#endif
#if DIL_FEATURE_PUSH
namespace push {
namespace android_natives {
bool register_natives(JNIEnv* env);
}
} // namespace push
#endif
#if DIL_FEATURE_ALARMS
namespace alarm {
namespace android_natives {
bool register_natives(JNIEnv* env);
}
} // namespace alarm
#endif
#if DIL_FEATURE_KEEPALIVE
namespace keepalive {
namespace android_natives {
bool register_natives(JNIEnv* env);
}
} // namespace keepalive
#endif
} // namespace dil

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*)
{
    JNIEnv* env = nullptr;
    if (vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK || !env)
        return JNI_ERR;
#if DIL_FEATURE_WORK
    if (!dil::work::android_natives::register_natives(env))
        dil::log_error("dil", "JNI_OnLoad: no dil.DilWorkService natives registered");
#endif
#if DIL_FEATURE_PUSH
    if (!dil::push::android_natives::register_natives(env))
        dil::log_error("dil", "JNI_OnLoad: no dil.DilFcm natives registered");
#endif
#if DIL_FEATURE_ALARMS
    if (!dil::alarm::android_natives::register_natives(env))
        dil::log_error("dil", "JNI_OnLoad: no dil.DilAlarmService natives registered");
#endif
#if DIL_FEATURE_KEEPALIVE
    if (!dil::keepalive::android_natives::register_natives(env))
        dil::log_error("dil", "JNI_OnLoad: no dil.DilKeepAlive natives registered");
#endif
    return JNI_VERSION_1_6;
}
