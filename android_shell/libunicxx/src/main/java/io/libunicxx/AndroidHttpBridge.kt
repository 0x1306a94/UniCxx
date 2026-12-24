package io.libunicxx

import java.io.ByteArrayOutputStream
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URL
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.Future
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference

object AndroidHttpBridge {
    private class ActiveRequest {
        @Volatile
        var handle: UniCxxHttpCall? = null
        val cancelled = AtomicBoolean(false)
        val completed = AtomicBoolean(false)
    }

    private val defaultClient: UniCxxHttpClient = UrlConnectionHttpClient()

    @Volatile
    private var currentClient: UniCxxHttpClient = defaultClient

    private val inFlight = ConcurrentHashMap<Long, ActiveRequest>()

    fun setHttpClient(client: UniCxxHttpClient?) {
        currentClient = client ?: defaultClient
    }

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
        val headers = LinkedHashMap<String, String>()
        val count = minOf(headerKeys.size, headerValues.size)
        for (i in 0 until count) {
            headers[headerKeys[i]] = headerValues[i]
        }
        val request = UniCxxHttpRequest(
            method = method.ifEmpty { "GET" },
            url = url,
            headers = headers,
            body = body,
            timeoutMs = timeoutMs,
        )

        val active = ActiveRequest()
        inFlight[requestId] = active

        try {
            val handle = currentClient.send(request) { response ->
                completeOnce(requestId, active, response)
            }
            active.handle = handle
            if (active.cancelled.get()) {
                runCatching { handle.cancel() }
            }
        } catch (t: Throwable) {
            val errorMsg = t.message?.takeIf { it.isNotBlank() } ?: t.javaClass.simpleName
            completeOnce(requestId, active, UniCxxHttpResponse(transportError = errorMsg))
        }
    }

    @JvmStatic
    fun cancel(requestId: Long) {
        val active = inFlight.remove(requestId) ?: return
        active.cancelled.set(true)
        active.completed.set(true)
        runCatching { active.handle?.cancel() }
    }

    private fun completeOnce(
        requestId: Long,
        active: ActiveRequest,
        response: UniCxxHttpResponse,
    ) {
        if (!active.completed.compareAndSet(false, true)) {
            return
        }
        inFlight.remove(requestId, active)

        val keys = ArrayList<String>(response.headers.size)
        val values = ArrayList<String>(response.headers.size)
        response.headers.forEach { (key, value) ->
            keys.add(key)
            values.add(value)
        }
        nativeOnResponse(
            requestId,
            response.statusCode,
            keys.toTypedArray(),
            values.toTypedArray(),
            response.body,
            response.transportError,
        )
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
}

private class UrlConnectionHttpClient : UniCxxHttpClient {
    private val executor by lazy {
        Executors.newCachedThreadPool { runnable ->
            Thread(runnable, "unicxx-http").apply { isDaemon = true }
        }
    }

    override fun send(
        request: UniCxxHttpRequest,
        callback: (UniCxxHttpResponse) -> Unit,
    ): UniCxxHttpCall {
        val cancelled = AtomicBoolean(false)
        val connectionRef = AtomicReference<HttpURLConnection?>()
        val future: Future<*> = executor.submit {
            try {
                if (cancelled.get()) {
                    return@submit
                }
                val conn = (URL(request.url).openConnection() as HttpURLConnection).apply {
                    requestMethod = request.method.ifEmpty { "GET" }
                    instanceFollowRedirects = true
                    if (request.timeoutMs > 0) {
                        connectTimeout = request.timeoutMs
                        readTimeout = request.timeoutMs
                    }
                    request.headers.forEach { (key, value) ->
                        setRequestProperty(key, value)
                    }
                    val body = request.body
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
                connectionRef.set(conn)
                if (cancelled.get()) {
                    return@submit
                }

                val statusCode = conn.responseCode
                val respHeaders = LinkedHashMap<String, String>()
                conn.headerFields?.forEach { (key, values) ->
                    if (!key.isNullOrEmpty() && !values.isNullOrEmpty()) {
                        respHeaders[key] = values.joinToString(", ")
                    }
                }

                val stream: InputStream? = if (statusCode in 200..399) {
                    conn.inputStream
                } else {
                    conn.errorStream ?: runCatching { conn.inputStream }.getOrNull()
                }
                val respBytes = stream?.use { readAllBytes(it) } ?: ByteArray(0)
                if (!cancelled.get()) {
                    callback(
                        UniCxxHttpResponse(
                            statusCode = statusCode,
                            headers = respHeaders,
                            body = respBytes,
                        ),
                    )
                }
            } catch (t: Throwable) {
                if (!cancelled.get()) {
                    val errorMsg = t.message?.takeIf { it.isNotBlank() } ?: t.javaClass.simpleName
                    callback(UniCxxHttpResponse(transportError = errorMsg))
                }
            } finally {
                runCatching { connectionRef.getAndSet(null)?.disconnect() }
            }
        }

        return UniCxxHttpCall {
            cancelled.set(true)
            future.cancel(true)
            runCatching { connectionRef.getAndSet(null)?.disconnect() }
        }
    }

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
