#define UTIL_EXTERN
#include "jni_utils.h"

#include <jni.h>
#include <stdlib.h>

bool acquire_jni_env(JavaVM *vm, JNIEnv **env)
{
    int ret = vm->GetEnv((void**) env, JNI_VERSION_1_6);
    if (ret == JNI_EDETACHED)
        return vm->AttachCurrentThread(env, NULL) == 0;
    else
        return ret == JNI_OK;
}

static jclass find_global_class(JNIEnv *env, const char *name)
{
    jclass local = env->FindClass(name);
    if (!local)
        return NULL;
    jclass global = reinterpret_cast<jclass>(env->NewGlobalRef(local));
    env->DeleteLocalRef(local);
    return global;
}

// Apparently it's considered slow to FindClass and GetMethodID every time we need them,
// so let's have a nice cache here.
// Caller must synchronize access (called under env_init_mutex in prepare_environment).
void init_methods_cache(JNIEnv *env)
{
    static bool methods_initialized = false;
    if (methods_initialized)
        return;

    java_Integer = find_global_class(env, "java/lang/Integer");
    java_Integer_init = env->GetMethodID(java_Integer, "<init>", "(I)V");
    java_Double = find_global_class(env, "java/lang/Double");
    java_Double_init = env->GetMethodID(java_Double, "<init>", "(D)V");
    java_Double_valueOf = env->GetStaticMethodID(java_Double, "valueOf", "(D)Ljava/lang/Double;");
    java_Boolean = find_global_class(env, "java/lang/Boolean");
    java_Boolean_init = env->GetMethodID(java_Boolean, "<init>", "(Z)V");
    java_Boolean_valueOf = env->GetStaticMethodID(java_Boolean, "valueOf", "(Z)Ljava/lang/Boolean;");
    java_Long = find_global_class(env, "java/lang/Long");
    java_Long_valueOf = env->GetStaticMethodID(java_Long, "valueOf", "(J)Ljava/lang/Long;");

    java_HashMap = find_global_class(env, "java/util/HashMap");
    java_HashMap_init = env->GetMethodID(java_HashMap, "<init>", "()V");
    java_HashMap_put = env->GetMethodID(java_HashMap, "put", "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;");
    java_ArrayList = find_global_class(env, "java/util/ArrayList");
    java_ArrayList_init = env->GetMethodID(java_ArrayList, "<init>", "()V");
    java_ArrayList_add = env->GetMethodID(java_ArrayList, "add", "(Ljava/lang/Object;)Z");

    android_graphics_Bitmap = find_global_class(env, "android/graphics/Bitmap");
    // createBitmap(int[], int, int, android.graphics.Bitmap$Config)
    android_graphics_Bitmap_createBitmap = env->GetStaticMethodID(android_graphics_Bitmap, "createBitmap", "([IIILandroid/graphics/Bitmap$Config;)Landroid/graphics/Bitmap;");
    android_graphics_Bitmap_Config = find_global_class(env, "android/graphics/Bitmap$Config");
    // static final android.graphics.Bitmap$Config ARGB_8888
    android_graphics_Bitmap_Config_ARGB_8888 = env->GetStaticFieldID(android_graphics_Bitmap_Config, "ARGB_8888", "Landroid/graphics/Bitmap$Config;");

    mpv_MPVLib = find_global_class(env, "is/xyz/mpv/MPVLib");
    mpv_MPVLib_eventProperty_S  = env->GetMethodID(mpv_MPVLib, "eventProperty", "(Ljava/lang/String;)V");
    mpv_MPVLib_eventProperty_Sb = env->GetMethodID(mpv_MPVLib, "eventProperty", "(Ljava/lang/String;Z)V");
    mpv_MPVLib_eventProperty_Sl = env->GetMethodID(mpv_MPVLib, "eventProperty", "(Ljava/lang/String;J)V");
    mpv_MPVLib_eventProperty_Sd = env->GetMethodID(mpv_MPVLib, "eventProperty", "(Ljava/lang/String;D)V");
    mpv_MPVLib_eventProperty_SS = env->GetMethodID(mpv_MPVLib, "eventProperty", "(Ljava/lang/String;Ljava/lang/String;)V");
    mpv_MPVLib_eventProperty_SN = env->GetMethodID(mpv_MPVLib, "eventNodeProperty", "(Ljava/lang/String;Ljava/lang/Object;)V");
    mpv_MPVLib_event = env->GetMethodID(mpv_MPVLib, "event", "(I)V");
    mpv_MPVLib_endEvent = env->GetMethodID(mpv_MPVLib, "endEvent", "(II)V");
    mpv_MPVLib_logMessage_SiS = env->GetMethodID(mpv_MPVLib, "logMessage", "(Ljava/lang/String;ILjava/lang/String;)V");

    methods_initialized = true;
}
