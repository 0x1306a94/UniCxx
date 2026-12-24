package io.libunicxx

class UniCxxHttpRequest(
    val method: String,
    val url: String,
    val headers: Map<String, String> = emptyMap(),
    val body: ByteArray? = null,
    val timeoutMs: Int = 15000,
)

class UniCxxHttpResponse(
    val statusCode: Int = 0,
    val headers: Map<String, String> = emptyMap(),
    val body: ByteArray = ByteArray(0),
    val transportError: String? = null,
)

fun interface UniCxxHttpCall {
    fun cancel()
}

interface UniCxxHttpClient {
    fun send(
        request: UniCxxHttpRequest,
        callback: (UniCxxHttpResponse) -> Unit,
    ): UniCxxHttpCall
}
