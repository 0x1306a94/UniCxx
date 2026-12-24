package io.libunicxx

object UniCxx {
    init {
        System.loadLibrary("unicxx")
    }

    fun ensureLoaded() = Unit
}
