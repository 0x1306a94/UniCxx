package io.libunicxx

import android.os.Handler
import android.os.Looper

object AndroidMainDispatcher {
    private val mainHandler = Handler(Looper.getMainLooper())

    @JvmStatic
    fun post(taskPtr: Long): Boolean {
        return mainHandler.post {
            nativeRunTask(taskPtr)
        }
    }

    @JvmStatic
    fun isMainThread(): Boolean {
        return Looper.myLooper() === Looper.getMainLooper()
    }

    @JvmStatic
    private external fun nativeRunTask(taskPtr: Long)
}
