package dev.kasumi.app.media

import androidx.media3.common.C
import androidx.media3.common.audio.AudioProcessor
import androidx.media3.common.audio.BaseAudioProcessor
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.pow
import kotlin.math.roundToInt
import kotlin.math.sin

class KSMAudioEqualizerProcessor : BaseAudioProcessor() {
    private class FilterState {
        var x1 = 0.0
        var x2 = 0.0
        var y1 = 0.0
        var y2 = 0.0

        fun reset() {
            x1 = 0.0
            x2 = 0.0
            y1 = 0.0
            y2 = 0.0
        }
    }

    private class Biquad(
        private val b0: Double,
        private val b1: Double,
        private val b2: Double,
        private val a1: Double,
        private val a2: Double
    ) {
        fun process(sample: Double, state: FilterState): Double {
            val output = b0 * sample +
                b1 * state.x1 +
                b2 * state.x2 -
                a1 * state.y1 -
                a2 * state.y2
            state.x2 = state.x1
            state.x1 = sample
            state.y2 = state.y1
            state.y1 = output
            return output
        }
    }

    @Volatile
    private var gainsDb: DoubleArray = DoubleArray(0)

    @Volatile
    private var generation: Long = 0L

    private var appliedGeneration: Long = -1L
    private var sampleRate: Int = 0
    private var channelCount: Int = 0
    private var filters: List<Biquad> = emptyList()
    private var states: Array<Array<FilterState>> = emptyArray()

    fun setGains(gains: List<Double>): Boolean {
        if (gains.size > MAX_BANDS) {
            return false
        }
        if (gains.any { !it.isFinite() }) {
            return false
        }
        gainsDb = DoubleArray(gains.size) { index ->
            gains[index].coerceIn(-MAX_GAIN_DB, MAX_GAIN_DB)
        }
        generation += 1
        return true
    }

    override fun onConfigure(
        inputAudioFormat: AudioProcessor.AudioFormat
    ): AudioProcessor.AudioFormat {
        if (inputAudioFormat.encoding != C.ENCODING_PCM_16BIT) {
            throw AudioProcessor.UnhandledAudioFormatException(inputAudioFormat)
        }
        sampleRate = inputAudioFormat.sampleRate
        channelCount = inputAudioFormat.channelCount
        appliedGeneration = -1L
        resetFilters()
        return inputAudioFormat
    }

    override fun onFlush(streamMetadata: AudioProcessor.StreamMetadata) {
        resetFilters()
        appliedGeneration = -1L
    }

    override fun onReset() {
        sampleRate = 0
        channelCount = 0
        filters = emptyList()
        states = emptyArray()
        appliedGeneration = -1L
    }

    override fun queueInput(inputBuffer: ByteBuffer) {
        val remaining = inputBuffer.remaining()
        if (remaining == 0) {
            return
        }
        if (
            channelCount <= 0 ||
            sampleRate <= 0 ||
            appliedGeneration != generation
        ) {
            rebuildFilters()
        }
        val input = inputBuffer.duplicate().order(ByteOrder.nativeOrder())
        val output = replaceOutputBuffer(remaining)
        val frameSize = channelCount * 2
        if (filters.isEmpty()) {
            output.put(input)
            output.flip()
            return
        }
        val bandCount = filters.size
        while (input.remaining() >= frameSize) {
            for (channel in 0 until channelCount) {
                var sample = input.short.toDouble()
                val channelState = states[channel]
                for (band in 0 until bandCount) {
                    sample = filters[band].process(sample, channelState[band])
                }
                val clamped = sample.roundToInt().coerceIn(
                    Short.MIN_VALUE.toInt(),
                    Short.MAX_VALUE.toInt()
                )
                output.putShort(clamped.toShort())
            }
        }
        output.flip()
    }

    private fun rebuildFilters() {
        val gains = gainsDb
        val rate = sampleRate.coerceAtLeast(1)
        val bands = gains.size
        val built = mutableListOf<Biquad>()
        for (index in 0 until bands) {
            val gainDb = gains[index]
            if (abs(gainDb) < MIN_GAIN_DB) {
                continue
            }
            val frequency = bandFrequency(index, bands)
                .coerceAtMost(rate * 0.45)
            if (frequency <= MIN_FREQUENCY_HZ) {
                continue
            }
            built.add(peakingFilter(rate.toDouble(), frequency, gainDb))
        }
        filters = built
        states = Array(channelCount) {
            Array(built.size) { FilterState() }
        }
        appliedGeneration = generation
    }

    private fun resetFilters() {
        for (channel in states) {
            for (state in channel) {
                state.reset()
            }
        }
    }

    private fun bandFrequency(index: Int, bands: Int): Double {
        if (bands <= 1) {
            return 1000.0
        }
        val ratio = index.toDouble() / (bands - 1).toDouble()
        return MIN_FREQUENCY_HZ *
            (MAX_FREQUENCY_HZ / MIN_FREQUENCY_HZ).pow(ratio)
    }

    private fun peakingFilter(
        rate: Double,
        frequency: Double,
        gainDb: Double
    ): Biquad {
        val amplitude = 10.0.pow(gainDb / 40.0)
        val omega = 2.0 * Math.PI * frequency / rate
        val alpha = sin(omega) / (2.0 * Q_FACTOR)
        val cosOmega = cos(omega)
        val a0 = 1.0 + alpha / amplitude
        return Biquad(
            b0 = (1.0 + alpha * amplitude) / a0,
            b1 = (-2.0 * cosOmega) / a0,
            b2 = (1.0 - alpha * amplitude) / a0,
            a1 = (-2.0 * cosOmega) / a0,
            a2 = (1.0 - alpha / amplitude) / a0
        )
    }

    private companion object {
        const val MAX_BANDS = 32
        const val MAX_GAIN_DB = 24.0
        const val MIN_GAIN_DB = 0.05
        const val MIN_FREQUENCY_HZ = 20.0
        const val MAX_FREQUENCY_HZ = 16000.0
        const val Q_FACTOR = 1.4
    }
}
