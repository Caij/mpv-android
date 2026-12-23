package `is`.xyz.mpv

import android.content.Context
import android.graphics.Bitmap
import android.view.Surface
import java.util.concurrent.CopyOnWriteArrayList

// Wrapper for native library (multi-instance)

@Suppress("unused")
class MPVLib {
    companion object {
        init {
            val libs = arrayOf("mpv", "player")
            for (lib in libs) {
                System.loadLibrary(lib)
            }
        }
    }

    private val lifecycleLock = Any()

    @Volatile
    private var nativeHandle: Long = 0L

    @Volatile
    private var initialized: Boolean = false

    @Volatile
    private var destroyed: Boolean = false

    val isCreated: Boolean
        get() = nativeHandle != 0L

    val isDestroyed: Boolean
        get() = destroyed

    private external fun nativeCreate(appctx: Context): Long
    private external fun nativeInit(handle: Long): Int
    private external fun nativeDestroy(handle: Long)
    private external fun nativeAttachSurface(handle: Long, surface: Surface)
    private external fun nativeDetachSurface(handle: Long)

    private external fun nativeCommand(handle: Long, cmd: Array<out String>)

    private external fun nativeSetOptionString(handle: Long, name: String, value: String): Int

    private external fun nativeGrabThumbnail(handle: Long, dimension: Int): Bitmap?

    private external fun nativeGetPropertyInt(handle: Long, property: String): Int?
    private external fun nativeSetPropertyInt(handle: Long, property: String, value: Int)
    private external fun nativeGetPropertyDouble(handle: Long, property: String): Double?
    private external fun nativeSetPropertyDouble(handle: Long, property: String, value: Double)
    private external fun nativeGetPropertyBoolean(handle: Long, property: String): Boolean?
    private external fun nativeSetPropertyBoolean(handle: Long, property: String, value: Boolean)
    private external fun nativeGetPropertyString(handle: Long, property: String): String?
    private external fun nativeSetPropertyString(handle: Long, property: String, value: String)

    private external fun nativeObserveProperty(handle: Long, property: String, format: Int)

    fun create(appctx: Context) {
        synchronized(lifecycleLock) {
            check(!destroyed) { "MPVLib instance has been destroyed; create a new MPVLib() instead" }
            check(nativeHandle == 0L) { "mpv is already created" }
            val handle = nativeCreate(appctx.applicationContext ?: appctx)
            check(handle != 0L) { "mpv context init failed" }
            nativeHandle = handle
        }
    }

    fun init() {
        val failedRet: Int = synchronized(lifecycleLock) {
            check(!destroyed) { "MPVLib instance has been destroyed; create a new MPVLib() instead" }
            val handle = nativeHandle
            check(handle != 0L) { "mpv is not created" }
            check(!initialized) { "mpv is already initialized" }
            val ret = nativeInit(handle)
            if (ret < 0) {
                destroyed = true
                nativeHandle = 0L
                ret
            } else {
                initialized = true
                0
            }
        }
        if (failedRet < 0) {
            observers.clear()
            logObservers.clear()
            throw IllegalStateException("mpv init failed: $failedRet")
        }
    }

    fun destroy() {
        val handle = synchronized(lifecycleLock) {
            destroyed = true
            val h = nativeHandle
            nativeHandle = 0L
            h
        }
        if (handle != 0L) {
            nativeDestroy(handle)
        }
        observers.clear()
        logObservers.clear()
    }

    fun attachSurface(surface: Surface) {
        val handle = nativeHandle
        if (handle != 0L) nativeAttachSurface(handle, surface)
    }

    fun detachSurface() {
        val handle = nativeHandle
        if (handle != 0L) nativeDetachSurface(handle)
    }

    fun command(cmd: Array<out String>) {
        val handle = nativeHandle
        if (handle != 0L) nativeCommand(handle, cmd)
    }

    fun setOptionString(name: String, value: String): Int {
        val handle = nativeHandle
        return if (handle != 0L) nativeSetOptionString(handle, name, value) else MpvError.MPV_ERROR_UNINITIALIZED
    }

    fun grabThumbnail(dimension: Int): Bitmap? {
        val handle = nativeHandle
        return if (handle != 0L) nativeGrabThumbnail(handle, dimension) else null
    }

    fun getPropertyInt(property: String): Int? {
        val handle = nativeHandle
        return if (handle != 0L) nativeGetPropertyInt(handle, property) else null
    }

    fun setPropertyInt(property: String, value: Int) {
        val handle = nativeHandle
        if (handle != 0L) nativeSetPropertyInt(handle, property, value)
    }

    fun getPropertyDouble(property: String): Double? {
        val handle = nativeHandle
        return if (handle != 0L) nativeGetPropertyDouble(handle, property) else null
    }

    fun setPropertyDouble(property: String, value: Double) {
        val handle = nativeHandle
        if (handle != 0L) nativeSetPropertyDouble(handle, property, value)
    }

    fun getPropertyBoolean(property: String): Boolean? {
        val handle = nativeHandle
        return if (handle != 0L) nativeGetPropertyBoolean(handle, property) else null
    }

    fun setPropertyBoolean(property: String, value: Boolean) {
        val handle = nativeHandle
        if (handle != 0L) nativeSetPropertyBoolean(handle, property, value)
    }

    fun getPropertyString(property: String): String? {
        val handle = nativeHandle
        return if (handle != 0L) nativeGetPropertyString(handle, property) else null
    }

    fun setPropertyString(property: String, value: String) {
        val handle = nativeHandle
        if (handle != 0L) nativeSetPropertyString(handle, property, value)
    }

    fun observeProperty(property: String, format: Int) {
        val handle = nativeHandle
        if (handle != 0L) nativeObserveProperty(handle, property, format)
    }

    private val observers = CopyOnWriteArrayList<EventObserver>()

    fun addObserver(o: EventObserver) {
        if (destroyed) return
        observers.add(o)
        if (destroyed) observers.remove(o)
    }

    fun removeObserver(o: EventObserver) {
        observers.remove(o)
    }

    private inline fun dispatchEvent(action: (EventObserver) -> Unit) {
        for (o in observers) {
            if (destroyed) return
            action(o)
        }
    }

    fun eventProperty(property: String, value: Long) {
        dispatchEvent { it.eventProperty(property, value) }
    }

    fun eventProperty(property: String, value: Boolean) {
        dispatchEvent { it.eventProperty(property, value) }
    }

    fun eventProperty(property: String, value: Double) {
        dispatchEvent { it.eventProperty(property, value) }
    }

    fun eventProperty(property: String, value: String) {
        dispatchEvent { it.eventProperty(property, value) }
    }

    fun eventProperty(property: String) {
        dispatchEvent { it.eventProperty(property) }
    }

    fun eventNodeProperty(property: String, value: Any) {
        dispatchEvent { it.eventNodeProperty(property, value) }
    }

    fun event(eventId: Int) {
        dispatchEvent { it.event(eventId) }
    }

    fun endEvent(reason: Int, error: Int) {
        dispatchEvent { it.endEvent(reason, error) }
    }

    private val logObservers = CopyOnWriteArrayList<LogObserver>()

    fun addLogObserver(o: LogObserver) {
        if (destroyed) return
        logObservers.add(o)
        if (destroyed) logObservers.remove(o)
    }

    fun removeLogObserver(o: LogObserver) {
        logObservers.remove(o)
    }

    fun logMessage(prefix: String, level: Int, text: String) {
        for (o in logObservers) {
            if (destroyed) return
            o.logMessage(prefix, level, text)
        }
    }

    interface EventObserver {
        fun eventProperty(property: String)
        fun eventProperty(property: String, value: Long)
        fun eventProperty(property: String, value: Boolean)
        fun eventProperty(property: String, value: String)
        fun eventProperty(property: String, value: Double)
        fun eventNodeProperty(property: String, value: Any)
        fun endEvent(reason: Int, error: Int)
        fun event(eventId: Int)
    }

    interface LogObserver {
        fun logMessage(prefix: String, level: Int, text: String)
    }

    object MpvFormat {
        const val MPV_FORMAT_NONE: Int = 0
        const val MPV_FORMAT_STRING: Int = 1
        const val MPV_FORMAT_OSD_STRING: Int = 2
        const val MPV_FORMAT_FLAG: Int = 3
        const val MPV_FORMAT_INT64: Int = 4
        const val MPV_FORMAT_DOUBLE: Int = 5
        const val MPV_FORMAT_NODE: Int = 6
        const val MPV_FORMAT_NODE_ARRAY: Int = 7
        const val MPV_FORMAT_NODE_MAP: Int = 8
        const val MPV_FORMAT_BYTE_ARRAY: Int = 9
    }

    object MpvEvent {
        const val MPV_EVENT_NONE: Int = 0
        const val MPV_EVENT_SHUTDOWN: Int = 1
        const val MPV_EVENT_LOG_MESSAGE: Int = 2
        const val MPV_EVENT_GET_PROPERTY_REPLY: Int = 3
        const val MPV_EVENT_SET_PROPERTY_REPLY: Int = 4
        const val MPV_EVENT_COMMAND_REPLY: Int = 5
        const val MPV_EVENT_START_FILE: Int = 6
        const val MPV_EVENT_END_FILE: Int = 7
        const val MPV_EVENT_FILE_LOADED: Int = 8
        @Deprecated("")
        const val MPV_EVENT_IDLE: Int = 11
        @Deprecated("")
        const val MPV_EVENT_TICK: Int = 14
        const val MPV_EVENT_CLIENT_MESSAGE: Int = 16
        const val MPV_EVENT_VIDEO_RECONFIG: Int = 17
        const val MPV_EVENT_AUDIO_RECONFIG: Int = 18
        const val MPV_EVENT_SEEK: Int = 20
        const val MPV_EVENT_PLAYBACK_RESTART: Int = 21
        const val MPV_EVENT_PROPERTY_CHANGE: Int = 22
        const val MPV_EVENT_QUEUE_OVERFLOW: Int = 24
        const val MPV_EVENT_HOOK: Int = 25
    }

    object MpvLogLevel {
        const val MPV_LOG_LEVEL_NONE: Int = 0
        const val MPV_LOG_LEVEL_FATAL: Int = 10
        const val MPV_LOG_LEVEL_ERROR: Int = 20
        const val MPV_LOG_LEVEL_WARN: Int = 30
        const val MPV_LOG_LEVEL_INFO: Int = 40
        const val MPV_LOG_LEVEL_V: Int = 50
        const val MPV_LOG_LEVEL_DEBUG: Int = 60
        const val MPV_LOG_LEVEL_TRACE: Int = 70
    }

    object MpvEndFileReason {
        /**
         * The end of file was reached. Sometimes this may also happen on
         * incomplete or corrupted files, or if the network connection was
         * interrupted when playing a remote file. It also happens if the
         * playback range was restricted with --end or --frames or similar.
         */
        const val MPV_END_FILE_REASON_EOF = 0

        /**
         * Playback was stopped by an external action (e.g. playlist controls).
         */
        const val MPV_END_FILE_REASON_STOP = 2

        /**
         * Playback was stopped by the quit command or player shutdown.
         */
        const val MPV_END_FILE_REASON_QUIT = 3

        /**
         * Some kind of error happened that lead to playback abort. Does not
         * necessarily happen on incomplete or broken files (in these cases, both
         * MPV_END_FILE_REASON_ERROR or MPV_END_FILE_REASON_EOF are possible).
         *
         * mpv_event_end_file.error will be set.
         */
        const val MPV_END_FILE_REASON_ERROR = 4

        /**
         * The file was a playlist or similar. When the playlist is read, its
         * entries will be appended to the playlist after the entry of the current
         * file, the entry of the current file is removed, and a MPV_EVENT_END_FILE
         * event is sent with reason set to MPV_END_FILE_REASON_REDIRECT. Then
         * playback continues with the playlist contents.
         * Since API version 1.18.
         */
        const val MPV_END_FILE_REASON_REDIRECT = 5
    }

    object MpvError {
        const val MPV_ERROR_SUCCESS = 0                 // 没有错误
        const val MPV_ERROR_EVENT_QUEUE_FULL = -1       // 事件队列满
        const val MPV_ERROR_NOMEM = -2                  // 内存不足
        const val MPV_ERROR_UNINITIALIZED = -3          // mpv 未初始化或已销毁
        const val MPV_ERROR_INVALID_PARAMETER = -4      // 参数无效
        const val MPV_ERROR_OPTION_NOT_FOUND = -5       // 找不到选项
        const val MPV_ERROR_OPTION_FORMAT = -6          // 选项格式错误
        const val MPV_ERROR_OPTION_ERROR = -7           // 设置选项失败
        const val MPV_ERROR_PROPERTY_NOT_FOUND = -8     // 属性不存在
        const val MPV_ERROR_PROPERTY_FORMAT = -9        // 属性格式错误
        const val MPV_ERROR_PROPERTY_UNAVAILABLE = -10  // 属性不可用
        const val MPV_ERROR_PROPERTY_ERROR = -11        // 获取/设置属性失败
        const val MPV_ERROR_COMMAND = -12               // 命令执行失败
        const val MPV_ERROR_LOADING_FAILED = -13        // 加载文件失败
        const val MPV_ERROR_AO_INIT_FAILED = -14        // 音频输出初始化失败
        const val MPV_ERROR_VO_INIT_FAILED = -15        // 视频输出初始化失败
        const val MPV_ERROR_NOTHING_TO_PLAY = -16       // 播放列表为空
        const val MPV_ERROR_UNKNOWN_FORMAT = -17        // 未知的文件格式
        const val MPV_ERROR_UNSUPPORTED = -18           // 不支持的操作或系统要求
        const val MPV_ERROR_NOT_IMPLEMENTED = -19       // 未实现
        const val MPV_ERROR_GENERIC = -20               // 通用错误
    }
}
