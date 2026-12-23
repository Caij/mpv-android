#include <jni.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <locale.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <queue>
#include <unordered_map>

#include <mpv/client.h>

#include <pthread.h>

extern "C" {
    #include <libavcodec/jni.h>
}

#include "globals.h"
#include "log.h"
#include "jni_utils.h"
#include "event.h"

#define ARRAYLEN(a) (sizeof(a)/sizeof(a[0]))

extern "C" {
    jni_func(jlong, nativeCreate, jobject appctx);
    jni_func(jint, nativeInit, jlong handle);
    jni_func(void, nativeDestroy, jlong handle);

    jni_func(void, nativeCommand, jlong handle, jobjectArray jarray);
};

JavaVM *g_vm = nullptr;

static std::mutex g_env_mutex;
static bool g_env_initialized = false;
static jobject g_appctx = nullptr;

static std::mutex g_instances_mutex;
static std::unordered_map<jlong, std::shared_ptr<MpvInstance>> g_instances;
static std::atomic<jlong> g_next_handle(1);

static std::mutex g_destroy_queue_mutex;
static std::condition_variable g_destroy_queue_cv;
static std::queue<std::shared_ptr<MpvInstance>> g_destroy_queue;
static bool g_destroy_worker_started = false;

static bool is_ready_for_destroy_locked(const MpvInstance &inst) {
    return inst.active_calls == 0 && (!inst.event_thread_started || inst.event_thread_done);
}

static void finalize_destroy(JNIEnv *env, const std::shared_ptr<MpvInstance> &inst) {
    bool join_event_thread = false;
    // Wait for any in-flight native calls to finish
    {
        std::unique_lock<std::mutex> call_lock(inst->call_mutex);
        inst->call_cv.wait(call_lock, [&inst]() {
            return inst->active_calls == 0;
        });
        join_event_thread = inst->event_thread_started;
        inst->event_thread_started = false;
    }

    if (join_event_thread) {
        if (inst->mpv)
            mpv_wakeup(inst->mpv);
        pthread_join(inst->event_thread_id, NULL);
    }

    if (inst->mpv) {
        mpv_terminate_destroy(inst->mpv);
        inst->mpv = nullptr;
    }

    {
        std::lock_guard<std::mutex> surface_lock(inst->surface_mutex);
        if (inst->surface) {
            if (env)
                env->DeleteGlobalRef(inst->surface);
            inst->surface = nullptr;
        }
    }

    if (inst->java_instance) {
        if (env)
            env->DeleteGlobalRef(inst->java_instance);
        inst->java_instance = nullptr;
    }
}

struct DestroyWorkerStartup {
    std::mutex mutex;
    std::condition_variable cv;
    int state = 0; // 0 = pending, 1 = ready, -1 = failed
};

static void *destroy_worker_thread(void *arg) {
    std::unique_ptr<std::shared_ptr<DestroyWorkerStartup>> holder(
        static_cast<std::shared_ptr<DestroyWorkerStartup> *>(arg));
    std::shared_ptr<DestroyWorkerStartup> startup = *holder;
    holder.reset();

    JNIEnv *env = NULL;
    bool attached = acquire_jni_env(g_vm, &env) && env != NULL;
    {
        std::lock_guard<std::mutex> lock(startup->mutex);
        startup->state = attached ? 1 : -1;
    }
    startup->cv.notify_all();
    startup.reset();

    if (!attached) {
        ALOGE("failed to acquire java env in destroy_worker_thread");
        return NULL;
    }

    while (true) {
        std::shared_ptr<MpvInstance> inst;
        {
            std::unique_lock<std::mutex> lock(g_destroy_queue_mutex);
            g_destroy_queue_cv.wait(lock, []() {
                return !g_destroy_queue.empty();
            });
            inst = std::move(g_destroy_queue.front());
            g_destroy_queue.pop();
        }

        finalize_destroy(env, inst);
    }
    return NULL;
}

static bool ensure_destroy_worker_locked() {
    if (g_destroy_worker_started)
        return true;

    auto startup = std::make_shared<DestroyWorkerStartup>();
    auto *startup_arg = new std::shared_ptr<DestroyWorkerStartup>(startup);
    pthread_t worker_id;
    if (pthread_create(&worker_id, NULL, destroy_worker_thread, startup_arg) != 0) {
        delete startup_arg;
        ALOGE("failed to create destroy worker thread");
        return false;
    }
    pthread_setname_np(worker_id, "mpv_destroy");

    int state = 0;
    {
        std::unique_lock<std::mutex> lock(startup->mutex);
        startup->cv.wait(lock, [&startup]() {
            return startup->state != 0;
        });
        state = startup->state;
    }

    if (state < 0) {
        pthread_join(worker_id, NULL);
        return false;
    }

    pthread_detach(worker_id);
    g_destroy_worker_started = true;
    return true;
}

static void enqueue_ready_destroy(std::shared_ptr<MpvInstance> inst) {
    if (!inst)
        return;
    {
        std::lock_guard<std::mutex> lock(g_destroy_queue_mutex);
        if (!ensure_destroy_worker_locked()) {
            ALOGE("cannot schedule async destroy; dropping instance");
            return;
        }
        g_destroy_queue.push(std::move(inst));
    }
    g_destroy_queue_cv.notify_one();
}

static void schedule_async_destroy(std::shared_ptr<MpvInstance> inst) {
    std::shared_ptr<MpvInstance> ready;
    {
        std::lock_guard<std::mutex> lock(inst->call_mutex);
        inst->pending_async_destroy = true;
        if (!inst->async_destroy_queued && is_ready_for_destroy_locked(*inst)) {
            inst->async_destroy_queued = true;
            ready = std::move(inst);
        } else if (!inst->async_destroy_queued) {
            inst->self_for_async_destroy = std::move(inst);
        }
    }
    if (ready)
        enqueue_ready_destroy(std::move(ready));
}

void on_event_thread_exit(const std::shared_ptr<MpvInstance> &inst) {
    if (!inst)
        return;
    std::shared_ptr<MpvInstance> ready;
    {
        std::lock_guard<std::mutex> lock(inst->call_mutex);
        inst->event_thread_done = true;
        if (inst->pending_async_destroy && !inst->async_destroy_queued && is_ready_for_destroy_locked(*inst)) {
            inst->async_destroy_queued = true;
            ready = std::move(inst->self_for_async_destroy);
        }
    }
    if (ready)
        enqueue_ready_destroy(std::move(ready));
}

ScopedMpvCall::ScopedMpvCall(jlong handle) {
    if (handle == 0)
        return;
    std::lock_guard<std::mutex> lock(g_instances_mutex);
    auto it = g_instances.find(handle);
    if (it == g_instances.end())
        return;
    inst_ = it->second;
    std::lock_guard<std::mutex> call_lock(inst_->call_mutex);
    inst_->active_calls++;
}

ScopedMpvCall::~ScopedMpvCall() {
    if (!inst_)
        return;
    bool notify = false;
    std::shared_ptr<MpvInstance> ready;
    {
        std::lock_guard<std::mutex> call_lock(inst_->call_mutex);
        inst_->active_calls--;
        notify = (inst_->active_calls == 0);
        if (inst_->pending_async_destroy && !inst_->async_destroy_queued && is_ready_for_destroy_locked(*inst_)) {
            inst_->async_destroy_queued = true;
            ready = std::move(inst_->self_for_async_destroy);
        }
    }
    if (notify)
        inst_->call_cv.notify_all();
    if (ready)
        enqueue_ready_destroy(std::move(ready));
}

static bool prepare_environment(JNIEnv *env, jobject appctx) {
    std::lock_guard<std::mutex> lock(g_env_mutex);
    if (g_env_initialized)
        return true;

    setlocale(LC_NUMERIC, "C");

    JavaVM *vm = nullptr;
    env->GetJavaVM(&vm);
    if (!vm) {
        ALOGE("failed to get jvm");
        return false;
    }
    g_vm = vm;
    av_jni_set_java_vm(g_vm, NULL);

    init_methods_cache(env);

    {
        std::lock_guard<std::mutex> worker_lock(g_destroy_queue_mutex);
        if (!ensure_destroy_worker_locked())
            return false;
    }

    if (appctx && !g_appctx) {
        jobject ctx_ref = env->NewGlobalRef(appctx);
        if (!ctx_ref) {
            ALOGE("failed to create global ref for appctx");
            return false;
        }
        int ret = av_jni_set_android_app_ctx(ctx_ref, NULL);
        if (ret < 0) {
            ALOGE("av_jni_set_android_app_ctx failed: %d", ret);
            env->DeleteGlobalRef(ctx_ref);
            return false;
        }
        g_appctx = ctx_ref;
    }

    g_env_initialized = true;
    return true;
}

jni_func(jlong, nativeCreate, jobject appctx) {
    if (!prepare_environment(env, appctx))
        return 0;

    mpv_handle *mpv = mpv_create();
    if (!mpv) {
        ALOGE("mpv context init failed");
        return 0;
    }

    // use terminal log level but request verbose messages
    // this way --msg-level can be used to adjust later
    mpv_request_log_messages(mpv, "terminal-default");
    mpv_set_option_string(mpv, "msg-level", "all=v");

    jobject java_ref = env->NewGlobalRef(obj);
    if (!java_ref) {
        ALOGE("failed to create global ref for MPVLib instance");
        mpv_terminate_destroy(mpv);
        return 0;
    }

    auto inst = std::make_shared<MpvInstance>();
    inst->mpv = mpv;
    inst->java_instance = java_ref;

    jlong handle = g_next_handle.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(g_instances_mutex);
        g_instances[handle] = inst;
    }

    return handle;
}

static void destroy_instance(JNIEnv *env, jlong handle) {
    std::shared_ptr<MpvInstance> inst;
    {
        std::lock_guard<std::mutex> lock(g_instances_mutex);
        auto it = g_instances.find(handle);
        if (it == g_instances.end()) {
            ALOGV("mpv destroy called but handle=%lld is already destroyed", (long long)handle);
            return;
        }
        inst = std::move(it->second);
        g_instances.erase(it);
    }

    // Signal event thread to stop immediately
    inst->event_thread_request_exit = true;
    if (inst->mpv)
        mpv_wakeup(inst->mpv);

    // Never synchronously wait/join from any mpv event thread to avoid self-join
    // or cross-instance A<->B event thread deadlocks.
    // Defer enqueueing until this instance's in-flight calls and event thread have
    // finished so one slow instance never head-of-line blocks destroying others.
    if (g_in_event_thread) {
        schedule_async_destroy(std::move(inst));
        return;
    }

    finalize_destroy(env, inst);
}

jni_func(jint, nativeInit, jlong handle) {
    int err = MPV_ERROR_SUCCESS;
    bool should_destroy = false;
    {
        ScopedMpvCall call(handle);
        if (!call) {
            ALOGE("mpv is not created (handle=%lld)", (long long)handle);
            return MPV_ERROR_UNINITIALIZED;
        }

        MpvInstance *inst = call.instance();
        {
            std::lock_guard<std::mutex> lock(inst->call_mutex);
            if (inst->initialized) {
                ALOGE("mpv is already initialized (handle=%lld)", (long long)handle);
                return MPV_ERROR_INVALID_PARAMETER;
            }
            inst->initialized = true;
        }

        err = mpv_initialize(inst->mpv);
        if (err < 0) {
            ALOGE("mpv_initialize failed (handle=%lld): %s", (long long)handle, mpv_error_string(err));
            should_destroy = true;
        } else if (inst->event_thread_request_exit) {
            // Instance is already being destroyed concurrently
            return MPV_ERROR_GENERIC;
        } else {
            auto *thread_arg = new std::shared_ptr<MpvInstance>(call.shared());
            if (pthread_create(&inst->event_thread_id, NULL, event_thread, thread_arg) != 0) {
                delete thread_arg;
                ALOGE("event thread create failed (handle=%lld)", (long long)handle);
                err = MPV_ERROR_GENERIC;
                should_destroy = true;
            } else {
                {
                    std::lock_guard<std::mutex> lock(inst->call_mutex);
                    inst->event_thread_started = true;
                }
                char thread_name[16];
                snprintf(thread_name, sizeof(thread_name), "mpv_evt_%lld", (long long)handle);
                pthread_setname_np(inst->event_thread_id, thread_name);

                int start_state = 0;
                {
                    std::unique_lock<std::mutex> start_lock(inst->start_mutex);
                    inst->start_cv.wait(start_lock, [&inst]() {
                        return inst->event_thread_start_state != 0;
                    });
                    start_state = inst->event_thread_start_state;
                }
                if (start_state < 0) {
                    ALOGE("event thread failed to attach JNIEnv (handle=%lld)", (long long)handle);
                    err = MPV_ERROR_GENERIC;
                    should_destroy = true;
                }
            }
        }
    }

    if (should_destroy) {
        destroy_instance(env, handle);
    }

    return err;
}

jni_func(void, nativeDestroy, jlong handle) {
    destroy_instance(env, handle);
}

jni_func(void, nativeCommand, jlong handle, jobjectArray jarray) {
    ScopedMpvCall call(handle);
    if (!call || !jarray)
        return;

    jstring strings[64] = {0};
    const char *arguments[64] = {0};
    jsize len = env->GetArrayLength(jarray);
    if (len >= static_cast<jsize>(ARRAYLEN(arguments))) { // null-terminated
        ALOGE("too many command arguments: %d", (int)len);
        return;
    }

    for (jsize i = 0; i < len; ++i) {
        strings[i] = (jstring)env->GetObjectArrayElement(jarray, i);
        arguments[i] = env->GetStringUTFChars(strings[i], NULL);
    }

    mpv_command(call.mpv(), arguments);

    for (jsize i = 0; i < len; ++i) {
        env->ReleaseStringUTFChars(strings[i], arguments[i]);
        env->DeleteLocalRef(strings[i]);
    }
}
