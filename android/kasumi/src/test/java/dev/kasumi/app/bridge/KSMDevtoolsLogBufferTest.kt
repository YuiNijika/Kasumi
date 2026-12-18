package dev.kasumi.app.bridge

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class KSMDevtoolsLogBufferTest {
    @Test
    fun keepsEntriesInOrder() {
        val buffer = KSMDevtoolsLogBuffer(4)
        buffer.add("LOG", "first")
        buffer.add("ERR", "second")
        assertEquals("[LOG] first\n[ERR] second", buffer.snapshot())
    }

    @Test
    fun trimsOldestEntriesAtLimit() {
        val buffer = KSMDevtoolsLogBuffer(2)
        buffer.add("LOG", "one")
        buffer.add("LOG", "two")
        buffer.add("LOG", "three")
        assertEquals(2, buffer.size())
        assertEquals("[LOG] two\n[LOG] three", buffer.snapshot())
    }

    @Test
    fun clearRemovesEntries() {
        val buffer = KSMDevtoolsLogBuffer(4)
        buffer.add("LOG", "one")
        buffer.clear()
        assertTrue(buffer.snapshot().isEmpty())
        assertEquals(0, buffer.size())
    }
}
