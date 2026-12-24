package io.libunicxx.android_shell

import io.libunicxx.UniCxxHttpCall
import io.libunicxx.UniCxxHttpClient
import io.libunicxx.UniCxxHttpRequest
import io.libunicxx.UniCxxHttpResponse
import okhttp3.Call
import okhttp3.Callback
import okhttp3.MediaType.Companion.toMediaTypeOrNull
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody.Companion.toRequestBody
import okhttp3.Response
import java.io.IOException
import java.util.concurrent.TimeUnit

class OkHttpUniCxxClient(
    private val baseClient: OkHttpClient = OkHttpClient(),
) : UniCxxHttpClient {
    override fun send(
        request: UniCxxHttpRequest,
        callback: (UniCxxHttpResponse) -> Unit,
    ): UniCxxHttpCall {
        val client = if (request.timeoutMs > 0) {
            val timeout = request.timeoutMs.toLong()
            baseClient.newBuilder()
                .connectTimeout(timeout, TimeUnit.MILLISECONDS)
                .readTimeout(timeout, TimeUnit.MILLISECONDS)
                .callTimeout(timeout, TimeUnit.MILLISECONDS)
                .build()
        } else {
            baseClient
        }

        val method = request.method.ifEmpty { "GET" }.uppercase()
        val contentType = request.headers.entries
            .firstOrNull { it.key.equals("Content-Type", ignoreCase = true) }
            ?.value
            ?.toMediaTypeOrNull()

        val requestBody = when {
            method == "GET" || method == "HEAD" -> null
            else -> (request.body ?: ByteArray(0)).toRequestBody(contentType)
        }

        val requestBuilder = Request.Builder()
            .url(request.url)
            .method(method, requestBody)
        request.headers.forEach { (key, value) ->
            if (!(requestBody != null && contentType != null && key.equals("Content-Type", ignoreCase = true))) {
                requestBuilder.header(key, value)
            }
        }

        val call = client.newCall(requestBuilder.build())
        call.enqueue(object : Callback {
            override fun onFailure(call: Call, e: IOException) {
                if (!call.isCanceled()) {
                    val message = e.message?.takeIf { it.isNotBlank() } ?: e.javaClass.simpleName
                    callback(UniCxxHttpResponse(transportError = message))
                }
            }

            override fun onResponse(call: Call, response: Response) {
                response.use { res ->
                    val responseHeaders = LinkedHashMap<String, String>()
                    res.headers.toMultimap().forEach { (key, values) ->
                        if (key.isNotEmpty() && values.isNotEmpty()) {
                            responseHeaders[key] = values.joinToString(", ")
                        }
                    }
                    callback(
                        UniCxxHttpResponse(
                            statusCode = res.code,
                            headers = responseHeaders,
                            body = res.body?.bytes() ?: ByteArray(0),
                        ),
                    )
                }
            }
        })

        return UniCxxHttpCall { call.cancel() }
    }
}
