package dev.kasumi.app.bridge

import java.util.Locale

object KSMHttpCookies {
    fun parseSetCookie(value: String, url: String): KSMCookie? {
        val parsed = KSMHttpPolicy.parseHttpUrl(url, httpsOnly = true) ?: return null
        val parts = value.split(';')
        val pair = parts.firstOrNull()?.trim().orEmpty()
        val separator = pair.indexOf('=')
        if (separator <= 0) {
            return null
        }
        val name = pair.substring(0, separator).trim()
        if (name.isEmpty()) {
            return null
        }
        var domain = parsed.host.lowercase(Locale.ROOT)
        var path = "/"
        var secure = false
        var httpOnly = false
        val cookieValue = pair.substring(separator + 1).trim()
        for (index in 1 until parts.size) {
            val token = parts[index].trim()
            if (token.isEmpty()) {
                continue
            }
            val equals = token.indexOf('=')
            if (equals < 0) {
                when (token.lowercase(Locale.ROOT)) {
                    "secure" -> secure = true
                    "httponly" -> httpOnly = true
                }
                continue
            }
            val key = token.substring(0, equals).trim().lowercase(Locale.ROOT)
            val attribute = token.substring(equals + 1).trim()
            when (key) {
                "domain" -> {
                    val normalized = attribute.lowercase(Locale.ROOT)
                        .trimStart('.')
                    if (normalized.isNotEmpty()) {
                        domain = normalized
                    }
                }
                "path" -> if (attribute.isNotEmpty()) {
                    path = attribute
                }
                "secure" -> secure = true
                "httponly" -> httpOnly = true
            }
        }
        return KSMCookie(
            name = name,
            value = cookieValue,
            domain = domain,
            path = path,
            secure = secure,
            httpOnly = httpOnly
        )
    }

    fun mergeCookies(
        cookies: MutableList<KSMCookie>,
        incoming: List<KSMCookie>
    ) {
        for (cookie in incoming) {
            val existing = cookies.indexOfFirst {
                it.name == cookie.name &&
                    it.domain == cookie.domain &&
                    it.path == cookie.path
            }
            if (existing >= 0) {
                cookies[existing] = cookie
            } else {
                cookies.add(cookie)
            }
        }
    }

    fun requestHeader(
        cookies: List<KSMCookie>,
        explicitCookie: String?
    ): String? {
        if (
            explicitCookie != null &&
            (explicitCookie.contains('\r') || explicitCookie.contains('\n'))
        ) {
            return null
        }
        val values = mutableListOf<String>()
        if (cookies.isNotEmpty()) {
            values.add(
                cookies.joinToString("; ") { cookie ->
                    "${cookie.name}=${cookie.value}"
                }
            )
        }
        if (!explicitCookie.isNullOrEmpty()) {
            values.add(explicitCookie)
        }
        return values.joinToString("; ")
    }
}
