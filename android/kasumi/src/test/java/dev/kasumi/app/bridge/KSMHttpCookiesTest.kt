package dev.kasumi.app.bridge

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class KSMHttpCookiesTest {
    @Test
    fun parseSetCookieReadsAttributes() {
        val cookie = KSMHttpCookies.parseSetCookie(
            "MUSIC_U=token; Path=/api; Domain=.music.163.com; Secure; HttpOnly",
            "https://interface.music.163.com/weapi/login"
        )
        assertEquals("MUSIC_U", cookie?.name)
        assertEquals("token", cookie?.value)
        assertEquals("music.163.com", cookie?.domain)
        assertEquals("/api", cookie?.path)
        assertTrue(cookie?.secure == true)
        assertTrue(cookie?.httpOnly == true)
    }

    @Test
    fun parseSetCookieDefaultsToRequestHostAndRootPath() {
        val cookie = KSMHttpCookies.parseSetCookie(
            "sid=session; path=/",
            "https://api.qishui.com/luna/pc/me"
        )
        assertEquals("api.qishui.com", cookie?.domain)
        assertEquals("/", cookie?.path)
        assertFalse(cookie?.secure == true)
        assertFalse(cookie?.httpOnly == true)
        assertNull(KSMHttpCookies.parseSetCookie("invalid", "https://api.qishui.com"))
    }

    @Test
    fun mergeCookiesReplacesSameNameDomainAndPath() {
        val cookies = mutableListOf(
            KSMCookie("sid", "old", "api.qishui.com", "/"),
            KSMCookie("token", "keep", "api.qishui.com", "/")
        )
        KSMHttpCookies.mergeCookies(
            cookies,
            listOf(KSMCookie("sid", "new", "api.qishui.com", "/"))
        )
        assertEquals(2, cookies.size)
        assertEquals("new", cookies.first { it.name == "sid" }.value)
    }

    @Test
    fun requestHeaderMergesJarAndExplicitCookies() {
        val cookies = listOf(
            KSMCookie("a", "1"),
            KSMCookie("b", "2")
        )
        assertEquals(
            "a=1; b=2; c=3",
            KSMHttpCookies.requestHeader(cookies, "c=3")
        )
        assertNull(KSMHttpCookies.requestHeader(cookies, "bad\r\nCookie: x"))
    }
}
