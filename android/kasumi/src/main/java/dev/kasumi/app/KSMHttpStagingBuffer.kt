package dev.kasumi.app

import java.io.ByteArrayOutputStream
import java.io.OutputStream

/**
 * 大响应分流缓冲：总大小不超过 maxInlineBytes 时保留在内存；
 * 一旦超过阈值，就把已有内容和后续所有字节按顺序写入 stage 流。
 * 开始 staging 后不能再回写内存，否则 stage 文件会丢失阈值之后的响应数据。
 */
internal class KSMHttpStagingBuffer(
    private val maxInlineBytes: Int,
    private val openStaged: () -> OutputStream
) {
    private val inline = ByteArrayOutputStream()
    private var staged: OutputStream? = null

    var totalBytes: Long = 0L
        private set

    val isStaged: Boolean
        get() = staged != null

    fun append(chunk: ByteArray, length: Int) {
        totalBytes += length
        val existing = staged
        if (existing == null && inline.size() + length <= maxInlineBytes) {
            inline.write(chunk, 0, length)
            return
        }
        val target = existing ?: openStaged().also { stream ->
            stream.write(inline.toByteArray())
            inline.reset()
            staged = stream
        }
        target.write(chunk, 0, length)
    }

    fun inlineText(): String =
        if (staged == null) inline.toString(Charsets.UTF_8.name()) else ""

    fun close() {
        staged?.close()
    }
}
