#include <jni.h>
#include <mutex>

#include <mpv/client.h>

#include "jni_utils.h"
#include "log.h"
#include "globals.h"

extern "C" {
    jni_func(void, nativeAttachSurface, jlong handle, jobject surface_);
    jni_func(void, nativeDetachSurface, jlong handle);
};

jni_func(void, nativeAttachSurface, jlong handle, jobject surface_) {
    ScopedMpvCall call(handle);
    if (!call)
        return;

    jobject new_surface = surface_ ? env->NewGlobalRef(surface_) : nullptr;
    if (!new_surface) {
        ALOGE("invalid surface provided");
        return;
    }

    MpvInstance *inst = call.instance();
    jobject ref_to_delete = nullptr;
    {
        std::lock_guard<std::mutex> lock(inst->surface_mutex);
        int64_t wid = reinterpret_cast<intptr_t>(new_surface);
        int result = mpv_set_option(call.mpv(), "wid", MPV_FORMAT_INT64, &wid);
        if (result < 0) {
            ALOGE("mpv_set_option(wid) returned error %s", mpv_error_string(result));
            ref_to_delete = new_surface;
        } else {
            ref_to_delete = inst->surface;
            inst->surface = new_surface;
        }
    }

    if (ref_to_delete)
        env->DeleteGlobalRef(ref_to_delete);
}

jni_func(void, nativeDetachSurface, jlong handle) {
    ScopedMpvCall call(handle);
    if (!call)
        return;

    MpvInstance *inst = call.instance();
    jobject old_surface = nullptr;
    {
        std::lock_guard<std::mutex> lock(inst->surface_mutex);
        int64_t wid = 0;
        int result = mpv_set_option(call.mpv(), "wid", MPV_FORMAT_INT64, &wid);
        if (result < 0) {
            ALOGE("mpv_set_option(wid) returned error %s", mpv_error_string(result));
        } else {
            old_surface = inst->surface;
            inst->surface = nullptr;
        }
    }

    if (old_surface)
        env->DeleteGlobalRef(old_surface);
}
