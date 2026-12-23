#include <jni.h>
#include <memory>

#include <mpv/client.h>

#include "globals.h"
#include "jni_utils.h"
#include "log.h"

static void check_and_clear_exception(JNIEnv *env) {
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
}

// 辅助函数，递归地将 mpv_node 转换为 Java 对象
static jobject convert_node_to_java_object(JNIEnv *env, mpv_node *node) {
    if (!node) {
        ALOGV("node is null: return null");
        return NULL;
    }

    switch (node->format) {
        case MPV_FORMAT_STRING:
            return env->NewStringUTF(node->u.string);
        case MPV_FORMAT_FLAG:
            return env->CallStaticObjectMethod(java_Boolean, java_Boolean_valueOf, (jboolean)(node->u.flag != 0));
        case MPV_FORMAT_INT64:
            return env->CallStaticObjectMethod(java_Long, java_Long_valueOf, (jlong)node->u.int64);
        case MPV_FORMAT_DOUBLE:
            return env->CallStaticObjectMethod(java_Double, java_Double_valueOf, (jdouble)node->u.double_);
        case MPV_FORMAT_NODE_MAP: {
            jobject mapObj = env->NewObject(java_HashMap, java_HashMap_init);
            if (!mapObj)
                return NULL;

            mpv_node_list *list = node->u.list;
            for (int i = 0; i < list->num; i++) {
                jstring key = env->NewStringUTF(list->keys[i]);
                jobject value = convert_node_to_java_object(env, &list->values[i]);
                if (value) {
                    jobject prev = env->CallObjectMethod(mapObj, java_HashMap_put, key, value);
                    if (prev)
                        env->DeleteLocalRef(prev);
                    env->DeleteLocalRef(value);
                }
                if (key)
                    env->DeleteLocalRef(key);
            }
            return mapObj;
        }
        case MPV_FORMAT_NODE_ARRAY: {
            jobject listObj = env->NewObject(java_ArrayList, java_ArrayList_init);
            if (!listObj)
                return NULL;

            mpv_node_list *list = node->u.list;
            for (int i = 0; i < list->num; i++) {
                jobject element = convert_node_to_java_object(env, &list->values[i]);
                if (element) {
                    env->CallBooleanMethod(listObj, java_ArrayList_add, element);
                    env->DeleteLocalRef(element);
                }
            }
            return listObj;
        }
        case MPV_FORMAT_BYTE_ARRAY: {
            mpv_byte_array *b = node->u.ba;
            if (!b) return NULL;
            jbyteArray byteArray = env->NewByteArray(static_cast<jsize>(b->size));
            if (byteArray)
                env->SetByteArrayRegion(byteArray, 0, static_cast<jsize>(b->size), (const jbyte*)b->data);
            return byteArray;
        }
        default:
            return NULL;
    }
}

static void sendPropertyUpdateToJava(JNIEnv *env, jobject java_instance, mpv_event_property *prop)
{
    jstring jprop = env->NewStringUTF(prop->name);
    jstring jvalue = NULL;
    switch (prop->format) {
    case MPV_FORMAT_NONE:
        env->CallVoidMethod(java_instance, mpv_MPVLib_eventProperty_S, jprop);
        break;
    case MPV_FORMAT_FLAG:
        env->CallVoidMethod(java_instance, mpv_MPVLib_eventProperty_Sb, jprop,
            (jboolean) (*(int*)prop->data != 0));
        break;
    case MPV_FORMAT_INT64:
        env->CallVoidMethod(java_instance, mpv_MPVLib_eventProperty_Sl, jprop,
            (jlong) *(int64_t*)prop->data);
        break;
    case MPV_FORMAT_DOUBLE:
        env->CallVoidMethod(java_instance, mpv_MPVLib_eventProperty_Sd, jprop,
            (jdouble) *(double*)prop->data);
        break;
    case MPV_FORMAT_STRING:
        jvalue = env->NewStringUTF(*(const char**)prop->data);
        env->CallVoidMethod(java_instance, mpv_MPVLib_eventProperty_SS, jprop, jvalue);
        break;
    case MPV_FORMAT_NODE: {
        mpv_node *node = (mpv_node*)prop->data;
        jobject jobj = convert_node_to_java_object(env, node);
        if (jobj) {
            env->CallVoidMethod(java_instance, mpv_MPVLib_eventProperty_SN, jprop, jobj);
            env->DeleteLocalRef(jobj);
        } else {
            ALOGV("sendPropertyUpdateToJava: MPV_FORMAT_NODE value null: %s %d !", prop->name, node->format);
        }
        break;
    }
    default:
        ALOGV("sendPropertyUpdateToJava: Unknown property update format received in callback: %d!", prop->format);
        break;
    }
    check_and_clear_exception(env);
    if (jprop)
        env->DeleteLocalRef(jprop);
    if (jvalue)
        env->DeleteLocalRef(jvalue);
}

static void sendEventToJava(JNIEnv *env, jobject java_instance, int event)
{
    env->CallVoidMethod(java_instance, mpv_MPVLib_event, event);
    check_and_clear_exception(env);
}

static void sendEndEventToJava(JNIEnv *env, jobject java_instance, int reason, int error)
{
    env->CallVoidMethod(java_instance, mpv_MPVLib_endEvent, reason, error);
    check_and_clear_exception(env);
}

static void sendLogMessageToJava(JNIEnv *env, jobject java_instance, mpv_event_log_message *msg)
{
    // filter the most obvious cases of invalid utf-8, since Java would choke on it
    const auto invalid_utf8 = [] (unsigned char c) {
        return c == 0xc0 || c == 0xc1 || c >= 0xf5;
    };
    for (int i = 0; msg->text[i]; i++) {
        if (invalid_utf8(static_cast<unsigned char>(msg->text[i])))
            return;
    }

    jstring jprefix = env->NewStringUTF(msg->prefix);
    jstring jtext = env->NewStringUTF(msg->text);

    env->CallVoidMethod(java_instance, mpv_MPVLib_logMessage_SiS,
        jprefix, (jint) msg->log_level, jtext);
    check_and_clear_exception(env);

    if (jprefix)
        env->DeleteLocalRef(jprefix);
    if (jtext)
        env->DeleteLocalRef(jtext);
}

thread_local bool g_in_event_thread = false;

void *event_thread(void *arg)
{
    g_in_event_thread = true;
    std::unique_ptr<std::shared_ptr<MpvInstance>> holder(static_cast<std::shared_ptr<MpvInstance>*>(arg));
    std::shared_ptr<MpvInstance> inst = *holder;
    holder.reset();

    JNIEnv *env = NULL;
    bool attached = acquire_jni_env(g_vm, &env) && env != NULL;
    {
        std::lock_guard<std::mutex> lock(inst->start_mutex);
        inst->event_thread_start_state = attached ? 1 : -1;
    }
    inst->start_cv.notify_all();

    if (!attached) {
        ALOGE("failed to acquire java env in event_thread");
        on_event_thread_exit(inst);
        return NULL;
    }

    while (!inst->event_thread_request_exit) {
        mpv_event *mp_event;
        mpv_event_property *mp_property = NULL;
        mpv_event_log_message *msg = NULL;
        mpv_event_end_file *info = NULL;

        mp_event = mpv_wait_event(inst->mpv, -1.0);

        if (inst->event_thread_request_exit)
            break;

        if (mp_event->event_id == MPV_EVENT_NONE)
            continue;

        jobject java_instance = inst->java_instance;
        if (!java_instance)
            break;

        switch (mp_event->event_id) {
            case MPV_EVENT_LOG_MESSAGE:
                msg = (mpv_event_log_message*)mp_event->data;
                ALOGV("[%s:%s] %s", msg->prefix, msg->level, msg->text);
                sendLogMessageToJava(env, java_instance, msg);
                break;
            case MPV_EVENT_PROPERTY_CHANGE:
                mp_property = (mpv_event_property*)mp_event->data;
                sendPropertyUpdateToJava(env, java_instance, mp_property);
                break;
            case MPV_EVENT_END_FILE:
                info = (mpv_event_end_file*)mp_event->data;
                sendEndEventToJava(env, java_instance, info->reason, info->error);
                break;
            default:
                ALOGV("event: %s %d\n", mpv_event_name(mp_event->event_id), mp_event->error);
                sendEventToJava(env, java_instance, mp_event->event_id);
                break;
        }
    }

    g_vm->DetachCurrentThread();
    on_event_thread_exit(inst);

    return NULL;
}
