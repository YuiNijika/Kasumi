package dev.kasumi.app.bridge

internal class KSMDevtoolsLogBuffer(private val limit: Int = 400) {
    private val entries = ArrayDeque<String>()

    @Synchronized
    fun add(level: String, message: String): String {
        val line = "[$level] $message"
        entries.addLast(line)
        while (entries.size > limit) {
            entries.removeFirst()
        }
        return line
    }

    @Synchronized
    fun snapshot(): String = entries.joinToString("\n")

    @Synchronized
    fun clear() {
        entries.clear()
    }

    @Synchronized
    fun size(): Int = entries.size
}
