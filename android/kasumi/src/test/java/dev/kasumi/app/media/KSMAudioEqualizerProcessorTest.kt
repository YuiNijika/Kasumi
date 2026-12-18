package dev.kasumi.app.media

import androidx.media3.common.C
import androidx.media3.common.audio.AudioProcessor
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.abs
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class KSMAudioEqualizerProcessorTest {
    @Test
    fun invalidGainsAreRejected() {
        val processor = KSMAudioEqualizerProcessor()
        assertFalse(processor.setGains(List(33) { 0.0 }))
        assertFalse(processor.setGains(listOf(Double.NaN)))
        assertTrue(processor.setGains(List(5) { 0.0 }))
    }

    @Test
    fun flatGainsPassPcmThroughUnchanged() {
        val processor = KSMAudioEqualizerProcessor()
        assertTrue(processor.setGains(listOf(0.0, 0.0, 0.0)))
        val format = AudioProcessor.AudioFormat(
            48000,
            2,
            C.ENCODING_PCM_16BIT
        )
        processor.configure(format)
        val samples = shortArrayOf(0, 100, -100, 32767, 1234, -1234)
        val input = ByteBuffer.allocateDirect(samples.size * 2)
            .order(ByteOrder.nativeOrder())
        samples.forEach(input::putShort)
        input.flip()
        processor.queueInput(input)
        val output = processor.output
        val actual = ShortArray(output.remaining() / 2)
        output.order(ByteOrder.nativeOrder()).asShortBuffer().get(actual)
        assertArrayEquals(samples, actual)
    }

    @Test
    fun boostGainsAmplifyPcmOutput() {
        val processor = KSMAudioEqualizerProcessor()
        assertTrue(processor.setGains(listOf(6.0, 6.0, 6.0)))
        val format = AudioProcessor.AudioFormat(
            48000,
            1,
            C.ENCODING_PCM_16BIT
        )
        processor.configure(format)
        val input = ByteBuffer.allocateDirect(4)
            .order(ByteOrder.nativeOrder())
        input.putShort(1000)
        input.putShort(-1000)
        input.flip()
        processor.queueInput(input)
        val output = processor.output.order(ByteOrder.nativeOrder())
        assertTrue(output.remaining() == 4)
        assertTrue(abs(output.getShort().toInt()) > 1000)
    }
}
