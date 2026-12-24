package io.libunicxx

import java.io.ByteArrayOutputStream
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URL
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.Future
import java.util.concurrent.atomic.AtomicBoolean

object AndroidHttpBridge {
    private class ActiveCall(
        @Volatile var connection: HttpURLConnection? = null,
        @Volatile var future: Future<*>? = null,
        val cancelled: AtomicBoolean = AtomicBoolean(false),
    )

    private val executor = Executors.newCachedThreadPool { runnable ->
        Thread(runnable, "unicxx-http").apply { isDaemon = true }
    }
    private val inFlight = ConcurrentHashMap<Long, ActiveCall>()

    @JvmStatic
    fun send(
        requestId: Long,
        method: String,
        url: String,
        headerKeys: Array<String>,
        headerValues: Array<String>,
        body: ByteArray?,
        timeoutMs: Int,
    ) {
        val activeCall = ActiveCall()
        inFlight[requestId] = activeCall
        activeCall.future = executor.submit {
            var connection: HttpURLConnection? = null
            try {
                if (activeCall.cancelled.get()) {
                    return@submit
                }
                val conn = (URL(url).openConnection() as HttpURLConnection).apply {
                    requestMethod = method.ifEmpty { "GET" }
                    instanceFollowRedirects = true
                    if (timeoutMs > 0) {
                        connectTimeout = timeoutMs
                        readTimeout = timeoutMs
                    }
                    val count = minOf(headerKeys.size, headerValues.size)
                    for (i in 0 until count) {
                        setRequestProperty(headerKeys[i], headerValues[i])
                    }
                    if (body != null && body.isNotEmpty() &&
                        requestMethod != "GET" && requestMethod != "HEAD"
                    ) {
                        doOutput = true
                        setFixedLengthStreamingMode(body.size)
                        outputStream.use { out ->
                            out.write(body)
                            out.flush()
                        }
                    }
                }
                connection = conn
                activeCall.connection = conn
                if (activeCall.cancelled.get()) {
                    return@submit
                }

                val statusCode = conn.responseCode
                val respKeys = ArrayList<String>()
                val respValues = ArrayList<String>()
                conn.headerFields?.forEach { (key, values) ->
                    if (!key.isNullOrEmpty() && !values.isNullOrEmpty()) {
                        respKeys.add(key)
                        respValues.add(values.joinToString(", "))
                    }
                }

                val stream: InputStream? = if (statusCode in 200..399) {
                    conn.inputStream
                } else {
                    conn.errorStream ?: runCatching { conn.inputStream }.getOrNull()
                }
                val respBytes = stream?.use { readAllBytes(it) } ?: ByteArray(0)
                if (!activeCall.cancelled.get()) {
                    nativeOnResponse(
                        requestId,
                        statusCode,
                        respKeys.toTypedArray(),
                        respValues.toTypedArray(),
                        respBytes,
                        null,
                    )
                }
            } catch (t: Throwable) {
                if (!activeCall.cancelled.get()) {
                    val errorMsg = t.message?.takeIf { it.isNotBlank() } ?: t.javaClass.simpleName
                    nativeOnResponse(
                        requestId,
                        0,
                        emptyArray(),
                        emptyArray(),
                        ByteArray(0),
                        errorMsg,
                    )
                }
            } finally {
                inFlight.remove(requestId, activeCall)
                runCatching { connection?.disconnect() }
            }
        }
    }

    @JvmStatic
    fun cancel(requestId: Long) {
        val activeCall = inFlight.remove(requestId) ?: return
        activeCall.cancelled.set(true)
        activeCall.future?.cancel(true)
        runCatching { activeCall.connection?.disconnect() }
    }

    @JvmStatic
    private external fun nativeOnResponse(
        requestId: Long,
        statusCode: Int,
        headerKeys: Array<String>,
        headerValues: Array<String>,
        body: ByteArray,
        transportError: String?,
    )

    private fun readAllBytes(input: InputStream): ByteArray {
        val output = ByteArrayOutputStream()
        val buffer = ByteArray(8192)
        while (true) {
            val read = input.read(buffer)
            if (read <= 0) break
            output.write(buffer, 0, read)
        }
        return output.toByteArray()
    }
}
