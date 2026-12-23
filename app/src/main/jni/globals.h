#pragma once

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <pthread.h>

#include <jni.h>
#include <mpv/client.h>

extern JavaVM *g_vm;
extern thread_local bool g_in_event_thread;

struct MpvInstance {
    mpv_handle *mpv = nullptr;
    pthread_t event_thread_id{};
    bool initialized = false;
    bool event_thread_started = false;
    bool event_thread_done = false;
    bool pending_async_destroy = false;
    bool async_destroy_queued = false;
    std::shared_ptr<MpvInstance> self_for_async_destroy;
    std::atomic<bool> event_thread_request_exit{false};

    std::mutex surface_mutex;
    jobject surface = nullptr;

    jobject java_instance = nullptr;

    std::mutex call_mutex;
    std::condition_variable call_cv;
    int active_calls = 0;

    std::mutex start_mutex;
    std::condition_variable start_cv;
    int event_thread_start_state = 0; // 0 = pending, 1 = ready, -1 = failed
};

class ScopedMpvCall {
public:
    explicit ScopedMpvCall(jlong handle);
    ~ScopedMpvCall();

    ScopedMpvCall(const ScopedMpvCall &) = delete;
    ScopedMpvCall &operator=(const ScopedMpvCall &) = delete;

    MpvInstance *instance() const { return inst_.get(); }
    const std::shared_ptr<MpvInstance> &shared() const { return inst_; }
    mpv_handle *mpv() const { return inst_ ? inst_->mpv : nullptr; }
    explicit operator bool() const { return inst_ && inst_->mpv; }

private:
    std::shared_ptr<MpvInstance> inst_;
};

void on_event_thread_exit(const std::shared_ptr<MpvInstance> &inst);
