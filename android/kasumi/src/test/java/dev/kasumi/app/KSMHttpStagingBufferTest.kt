package dev.kasumi.app

import java.io.ByteArrayOutputStream
import java.io.OutputStream
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class KSMHttpStagingBufferTest {
    @Test
    fun keepsSmallResponseInline() {
        val staged = ByteArrayOutputStream()
        val buffer = KSMHttpStagingBuffer(16) { staged }
        val payload = "0123456789".toByteArray()
        buffer.append(payload, payload.size)
        buffer.close()

        assertFalse(buffer.isStaged)
        assertEquals(10L, buffer.totalBytes)
        assertEquals("0123456789", buffer.inlineText())
        assertEquals(0, staged.size())
    }

    @Test
    fun stagesCrossingChunkAndAllFollowingChunks() {
        val staged = ByteArrayOutputStream()
        val buffer = KSMHttpStagingBuffer(10) { staged }

        // 模拟 60KB 阈值后继续追加多个 8KB 块的真实读取循环
        val chunks = listOf(
            "0123456789ab".toByteArray(),
            "cdefghijklmn".toByteArray(),
            "opqrstuvwxyz".toByteArray(),
            "0123456789ab".toByteArray()
        )
        for (chunk in chunks) {
            buffer.append(chunk, chunk.size)
        }
        buffer.close()

        assertTrue(buffer.isStaged)
        assertEquals(chunks.sumOf { it.size }.toLong(), buffer.totalBytes)
        assertEquals("", buffer.inlineText())
        assertArrayEquals(
            chunks.reduce { acc, bytes -> acc + bytes },
            staged.toByteArray()
        )
    }

    @Test
    fun stagesEveryByteWhenResponseExactlyExceedsThreshold() {
        val staged = ByteArrayOutputStream()
        val buffer = KSMHttpStagingBuffer(8) { staged }
        repeat(3) { index ->
            val chunk = ByteArray(4) { (index * 4 + it).toByte() }
            buffer.append(chunk, chunk.size)
        }
        buffer.close()

        assertTrue(buffer.isStaged)
        val expected = ByteArray(12) { it.toByte() }
        assertArrayEquals(expected, staged.toByteArray())
    }
}
