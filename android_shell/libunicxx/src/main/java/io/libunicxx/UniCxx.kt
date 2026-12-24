package io.libunicxx

object UniCxx {
    init {
        System.loadLibrary("unicxx")
    }

    fun ensureLoaded() = Unit

    fun setHttpClient(client: UniCxxHttpClient?) {
        AndroidHttpBridge.setHttpClient(client)
    }
}
