
package com.winlator.cmod.widget.gpu

/**
 * KGSL monitoring is disabled on the MediaTek Mali target.
 * Public API is retained for HUD compatibility.
 */
object KgslBusy {
    const val MODE_RINGBUFFER = 1
    const val MODE_CONTEXTS = 2

    @Volatile
    var status = "disabled: unsupported Qualcomm KGSL interface"
        private set

    class Reader internal constructor() : AutoCloseable {
        fun run(on: Boolean) = Unit

        val mode: Int = 0

        fun counts(): LongArray? = null

        override fun close() = Unit
    }

    fun open(): Reader? {
        status = "disabled: unsupported Qualcomm KGSL interface"
        return null
    }
}
