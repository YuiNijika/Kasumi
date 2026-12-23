#include "ksm_windows_host_services.h"

#include <commdlg.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <winhttp.h>
#include <winternl.h>
#include <windns.h>
#include <wrl/client.h>
#include <shobjidl_core.h>
#include <propkey.h>
#include <propvarutil.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../commands/ksm_filesystem.h"
#include <nlohmann/json.hpp>
#include "../platform/ksm_virtual_path.h"
#include "ksm_odbc_sql_driver.h"
#include "ksm_window_frame.h"
#include "ksm_window_registry.h"
#include "ksm_sqlite_driver.h"

namespace {

constexpr std::size_t kMaxDownloadBytes = 100 * 1024 * 1024;
constexpr std::size_t kDownloadBufferBytes = 64 * 1024;
constexpr int kDownloadTimeoutMs = 120000;
constexpr int kDownloadIoTimeoutMs = 15000;
constexpr int kMaxRedirects = 5;
constexpr int kMinWindowWidth = 320;
constexpr int kMinWindowHeight = 240;
constexpr std::size_t kMaxInlineResponseBytes = 60 * 1024;
constexpr std::size_t kMaxRequestResponseBytes = 100 * 1024 * 1024;
constexpr DWORD kTrayCallbackMessage = WM_APP + 0x4C;
constexpr UINT kFirstHotkeyId = 0x4B60;
constexpr UINT kLastHotkeyId = 0xBFFF;
constexpr wchar_t kAudioAlias[] = L"kasumi_audio";
constexpr int kApplicationIconResource = 101;
constexpr int kTrayIconResource = 102;

HICON LoadSharedIconResource(HMODULE module, int resource_id) {
    return static_cast<HICON>(LoadImageW(
        module,
        MAKEINTRESOURCEW(resource_id),
        IMAGE_ICON,
        0,
        0,
        LR_DEFAULTCOLOR | LR_SHARED
    ));
}

HICON LoadTrayIcon() {
    const HMODULE module = GetModuleHandleW(nullptr);
    if (HICON icon = LoadSharedIconResource(module, kTrayIconResource)) {
        return icon;
    }
    if (HICON icon = LoadSharedIconResource(module, kApplicationIconResource)) {
        return icon;
    }
    return LoadIconW(nullptr, IDI_APPLICATION);
}

std::atomic<std::uint64_t> next_download_part{1};

std::string ToUtf8(const std::wstring& value);
std::optional<std::wstring> QueryRequestHeader(
    HINTERNET request,
    DWORD header
);

HWND ResolveHotkeyTargetWindow(HWND window) {
    const HWND root = window
        ? GetAncestor(window, GA_ROOTOWNER)
        : nullptr;
    return root ? root : window;
}

std::wstring ToWide(const std::string& value) {
    if (value.empty()) {
        return {};
    }
    const int size = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        value.data(),
        static_cast<int>(value.size()),
        nullptr,
        0
    );
    if (size <= 0) {
        return {};
    }
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        value.data(),
        static_cast<int>(value.size()),
        result.data(),
        size
    );
    return result;
}

bool MciCommand(const std::wstring& command) {
    return mciSendStringW(command.c_str(), nullptr, 0, nullptr) == 0;
}

std::optional<std::int64_t> MciStatusMilliseconds(
    const wchar_t* status
) {
    wchar_t buffer[64]{};
    if (
        mciSendStringW(
            (std::wstring(L"status kasumi_audio ") + status).c_str(),
            buffer,
            ARRAYSIZE(buffer),
            nullptr
        ) != 0
    ) {
        return std::nullopt;
    }
    wchar_t* end = nullptr;
    const long long value = std::wcstoll(buffer, &end, 10);
    if (end == buffer) {
        return std::nullopt;
    }
    return value;
}

std::string LowerAscii(std::string value) {
    std::transform(
        value.begin(),
        value.end(),
        value.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        }
    );
    return value;
}

bool IsForbiddenHeader(const std::string& name) {
    static const std::set<std::string> blocked = {
        "cookie",
        "host",
        "proxy-authorization",
        "set-cookie"
    };
    return blocked.contains(LowerAscii(name));
}

std::optional<std::wstring> BuildRequestHeaders(
    const std::vector<KSMHttpHeader>& headers,
    const std::optional<std::string>& user_agent,
    const std::optional<std::string>& referer,
    const std::string& cookie_header
) {
    std::wstring result;
    const auto append = [&result](
        const std::string& name,
        const std::string& value
    ) {
        if (
            name.empty() ||
            IsForbiddenHeader(name) ||
            value.find('\r') != std::string::npos ||
            value.find('\n') != std::string::npos
        ) {
            return false;
        }
        result += ToWide(name) + L": " + ToWide(value) + L"\r\n";
        return true;
    };
    if (user_agent && !append("User-Agent", *user_agent)) {
        return std::nullopt;
    }
    if (referer && !append("Referer", *referer)) {
        return std::nullopt;
    }
    for (const auto& header : headers) {
        const std::string name = LowerAscii(header.name);
        if (
            name == "user-agent" ||
            name == "referer" ||
            !append(header.name, header.value)
        ) {
            return std::nullopt;
        }
    }
    if (!cookie_header.empty()) {
        result += L"Cookie: " + ToWide(cookie_header) + L"\r\n";
    }
    return result;
}

std::string CookieHeader(
    const std::vector<KSMCookie>& cookies
) {
    std::string result;
    for (const auto& cookie : cookies) {
        if (!result.empty()) {
            result += "; ";
        }
        result += cookie.name + "=" + cookie.value;
    }
    return result;
}

std::optional<std::string> MergeCookieHeaders(
    const std::string& jar_cookie,
    const std::optional<std::string>& explicit_cookie
) {
    std::string result = jar_cookie;
    if (explicit_cookie && !explicit_cookie->empty()) {
        if (
            explicit_cookie->find('\r') != std::string::npos ||
            explicit_cookie->find('\n') != std::string::npos
        ) {
            return std::nullopt;
        }
        if (!result.empty()) {
            result += "; ";
        }
        result += *explicit_cookie;
    }
    return result;
}

std::optional<std::string> QueryHeader(
    HINTERNET request,
    DWORD header
) {
    const auto value = QueryRequestHeader(request, header);
    if (!value) {
        return std::nullopt;
    }
    const std::string utf8 = ToUtf8(*value);
    return utf8.empty() ? std::nullopt : std::optional<std::string>(utf8);
}

std::vector<std::string> ExtractSetCookies(HINTERNET request) {
    std::vector<std::string> result;
    DWORD size = 0;
    WinHttpQueryHeaders(
        request,
        WINHTTP_QUERY_RAW_HEADERS_CRLF,
        WINHTTP_HEADER_NAME_BY_INDEX,
        nullptr,
        &size,
        WINHTTP_NO_HEADER_INDEX
    );
    if (size == 0) {
        return result;
    }
    std::wstring buffer(size / sizeof(wchar_t) + 1, L'\0');
    if (!WinHttpQueryHeaders(
            request,
            WINHTTP_QUERY_RAW_HEADERS_CRLF,
            WINHTTP_HEADER_NAME_BY_INDEX,
            buffer.data(),
            &size,
            WINHTTP_NO_HEADER_INDEX
        )) {
        return result;
    }
    const std::string raw = ToUtf8(std::wstring(buffer.data()));
    std::size_t position = 0;
    while (position < raw.size()) {
        const std::size_t end =
            raw.find("\r\n", position);
        const std::string line = raw.substr(
            position,
            end == std::string::npos ? std::string::npos : end - position
        );
        const std::string lower = LowerAscii(line);
        if (lower.starts_with("set-cookie:")) {
            std::string value = line.substr(11);
            while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) {
                value.erase(value.begin());
            }
            if (!value.empty()) {
                result.push_back(std::move(value));
            }
        }
        if (end == std::string::npos) {
            break;
        }
        position = end + 2;
    }
    return result;
}

KSMCookie ParseSetCookie(const std::string& value, const std::string& url) {
    const auto trim = [](const std::string& input) {
        const auto begin = input.find_first_not_of(" \t\r\n");
        if (begin == std::string::npos) return std::string();
        const auto finish = input.find_last_not_of(" \t\r\n");
        return input.substr(begin, finish - begin + 1);
    };
    const auto parsed = KSMUrlPolicy::ParseHttpUrl(url, true);
    KSMCookie cookie;
    cookie.domain = parsed ? LowerAscii(parsed->origin.host) : "";
    cookie.path = "/";
    std::size_t start = 0;
    bool first = true;
    while (start <= value.size()) {
        const std::size_t separator = value.find(';', start);
        const std::string part = value.substr(
            start,
            separator == std::string::npos ? std::string::npos : separator - start
        );
        const std::string trimmed = trim(part);
        if (first) {
            first = false;
            const auto equals = trimmed.find('=');
            if (equals != std::string::npos) {
                cookie.name = trimmed.substr(0, equals);
                cookie.value = trimmed.substr(equals + 1);
            }
        } else {
            const auto equals = trimmed.find('=');
            if (equals != std::string::npos) {
                const std::string key = LowerAscii(trimmed.substr(0, equals));
                const std::string attr = trimmed.substr(equals + 1);
                if (key == "domain" && !attr.empty()) {
                    std::string domain = LowerAscii(attr);
                    while (!domain.empty() && domain.front() == '.') {
                        domain.erase(domain.begin());
                    }
                    if (!domain.empty()) cookie.domain = domain;
                } else if (key == "path" && !attr.empty()) {
                    cookie.path = attr;
                }
            }
        }
        if (separator == std::string::npos) break;
        start = separator + 1;
    }
    const std::string lower = LowerAscii(value);
    cookie.http_only = lower.find("httponly") != std::string::npos;
    cookie.secure = lower.find("secure") != std::string::npos;
    return cookie;
}

std::optional<std::filesystem::path> ResolveScopeTarget(
    const std::filesystem::path& root,
    const std::string& virtual_path
) {
    const std::string prefix = "app://scope/";
    if (!virtual_path.starts_with(prefix)) {
        return std::nullopt;
    }
    const std::string remainder = virtual_path.substr(prefix.size());
    const auto slash = remainder.find('/');
    if (slash == std::string::npos || slash + 1 >= remainder.size()) {
        return std::nullopt;
    }
    const std::string relative = remainder.substr(slash + 1);
    if (
        relative.empty() ||
        relative.find("..") != std::string::npos ||
        relative.find('\0') != std::string::npos ||
        relative.find('\\') != std::string::npos ||
        relative.find(':') != std::string::npos ||
        relative.starts_with('/')
    ) {
        return std::nullopt;
    }
    std::error_code error;
    const auto canonical_root = std::filesystem::weakly_canonical(root, error);
    if (error) {
        return std::nullopt;
    }
    const auto target = std::filesystem::weakly_canonical(
        root / std::filesystem::path(relative),
        error
    );
    if (error) {
        return std::nullopt;
    }
    const auto root_text = canonical_root.generic_u8string();
    const auto target_text = target.generic_u8string();
    if (
        target_text.size() < root_text.size() ||
        target_text.compare(0, root_text.size(), root_text) != 0
    ) {
        return std::nullopt;
    }
    return target;
}

std::optional<UINT> ParseFunctionKey(const std::string& normalized) {
    if (normalized.size() < 2 || normalized[0] != 'f') {
        return std::nullopt;
    }
    UINT number = 0;
    for (const char character : normalized.substr(1)) {
        if (character < '0' || character > '9') {
            return std::nullopt;
        }
        number = number * 10 + static_cast<UINT>(character - '0');
    }
    if (number < 1 || number > 24) {
        return std::nullopt;
    }
    return static_cast<UINT>(VK_F1 + number - 1);
}

std::optional<std::pair<UINT, UINT>> ParseHotkey(
    const std::string& shortcut
) {
    static const std::unordered_map<std::string, UINT> modifiers = {
        {"ctrl", MOD_CONTROL},
        {"control", MOD_CONTROL},
        {"alt", MOD_ALT},
        {"shift", MOD_SHIFT},
        {"win", MOD_WIN},
        {"super", MOD_WIN},
        {"meta", MOD_WIN}
    };
    static const std::unordered_map<std::string, UINT> keys = {
        {"space", VK_SPACE},
        {"left", VK_LEFT},
        {"right", VK_RIGHT},
        {"up", VK_UP},
        {"down", VK_DOWN},
        {"home", VK_HOME},
        {"end", VK_END},
        {"pageup", VK_PRIOR},
        {"pagedown", VK_NEXT},
        {"insert", VK_INSERT},
        {"delete", VK_DELETE},
        {"backspace", VK_BACK},
        {"tab", VK_TAB},
        {"enter", VK_RETURN},
        {"esc", VK_ESCAPE},
        {"escape", VK_ESCAPE}
    };
    static const std::unordered_map<char, UINT> punctuation = {
        {'`', VK_OEM_3},
        {'-', VK_OEM_MINUS},
        {'=', VK_OEM_PLUS},
        {'[', VK_OEM_4},
        {']', VK_OEM_6},
        {'\\', VK_OEM_5},
        {';', VK_OEM_1},
        {'\'', VK_OEM_7},
        {',', VK_OEM_COMMA},
        {'.', VK_OEM_PERIOD},
        {'/', VK_OEM_2}
    };
    UINT modifier_value = 0;
    std::optional<UINT> key;
    std::istringstream stream(shortcut);
    std::string token;
    while (std::getline(stream, token, '+')) {
        const std::string normalized = LowerAscii(token);
        const auto modifier = modifiers.find(normalized);
        if (modifier != modifiers.end()) {
            modifier_value |= modifier->second;
            continue;
        }
        if (key || token.empty()) {
            return std::nullopt;
        }
        const auto named = keys.find(normalized);
        if (named != keys.end()) {
            key = named->second;
            continue;
        }
        if (token.size() == 1) {
            const char character = static_cast<char>(
                std::toupper(static_cast<unsigned char>(token[0]))
            );
            if (
                (character >= 'A' && character <= 'Z') ||
                (character >= '0' && character <= '9')
            ) {
                key = static_cast<UINT>(character);
                continue;
            }
            const auto symbol = punctuation.find(token[0]);
            if (symbol != punctuation.end()) {
                key = symbol->second;
                continue;
            }
        }
        if (const auto function = ParseFunctionKey(normalized)) {
            key = function;
            continue;
        }
        return std::nullopt;
    }
    if (!key) {
        return std::nullopt;
    }
    const bool function_key = *key >= VK_F1 && *key <= VK_F24;
    if (modifier_value == 0 && !function_key) {
        return std::nullopt;
    }
    return std::make_pair(modifier_value, *key);
}

bool IsPublicIpv4(const unsigned char* bytes) {
    const unsigned int first = bytes[0];
    const unsigned int second = bytes[1];
    return first != 0 &&
        first != 10 &&
        first != 127 &&
        !(first == 169 && second == 254) &&
        !(first == 172 && second >= 16 && second <= 31) &&
        !(first == 192 && second == 168) &&
        !(first == 100 && second >= 64 && second <= 127) &&
        first < 224;
}

bool IsPublicIpv6(const unsigned char* bytes) {
    const bool is_ipv4_mapped =
        std::all_of(bytes, bytes + 10, [](unsigned char byte) {
            return byte == 0;
        }) &&
        bytes[10] == 0xff &&
        bytes[11] == 0xff;
    if (is_ipv4_mapped) {
        return IsPublicIpv4(bytes + 12);
    }
    const bool is_unspecified = std::all_of(
        bytes,
        bytes + 16,
        [](unsigned char byte) { return byte == 0; }
    );
    const bool is_loopback = std::all_of(
        bytes,
        bytes + 15,
        [](unsigned char byte) { return byte == 0; }
    ) && bytes[15] == 1;
    return !is_unspecified &&
        !is_loopback &&
        (bytes[0] & 0xfe) != 0xfc &&
        !(bytes[0] == 0xfe && (bytes[1] & 0xc0) == 0x80) &&
        (bytes[0] & 0xf0) != 0xf0;
}

bool IsPublicHost(const std::string& host) {
    const std::wstring wide_host = ToWide(host);
    bool has_address = false;
    bool is_public = true;
    for (const WORD type : {DNS_TYPE_A, DNS_TYPE_AAAA}) {
        PDNS_RECORD records = nullptr;
        const DNS_STATUS status = DnsQuery_W(
            wide_host.c_str(),
            type,
            DNS_QUERY_STANDARD,
            nullptr,
            &records,
            nullptr
        );
        if (status != ERROR_SUCCESS || !records) {
            if (records) {
                DnsRecordListFree(records, DnsFreeRecordList);
            }
            continue;
        }
        for (const DNS_RECORD* current = records; current && is_public;
             current = current->pNext) {
            if (type == DNS_TYPE_A && current->wType == DNS_TYPE_A) {
                has_address = true;
                is_public = IsPublicIpv4(
                    reinterpret_cast<const unsigned char*>(
                        &current->Data.A.IpAddress
                    )
                );
            } else if (
                type == DNS_TYPE_AAAA &&
                current->wType == DNS_TYPE_AAAA
            ) {
                has_address = true;
                is_public = IsPublicIpv6(
                    reinterpret_cast<const unsigned char*>(
                        &current->Data.AAAA.Ip6Address
                    )
                );
            }
        }
        DnsRecordListFree(records, DnsFreeRecordList);
    }
    return has_address && is_public;
}

std::string ToUtf8(const std::wstring& value) {
    if (value.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(
        CP_UTF8,
        0,
        value.data(),
        static_cast<int>(value.size()),
        nullptr,
        0,
        nullptr,
        nullptr
    );
    if (size <= 0) {
        return {};
    }
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(
        CP_UTF8,
        0,
        value.data(),
        static_cast<int>(value.size()),
        result.data(),
        size,
        nullptr,
        nullptr
    );
    return result;
}

std::wstring BuildFilter(const std::vector<std::string>& filters) {
    const std::wstring all_files = L"All Files";
    const std::wstring all_patterns = L"*.*";
    if (filters.empty()) {
        return all_files + L'\0' + all_patterns + L'\0' + L'\0';
    }

    auto trim = [](const std::wstring& value) {
        const auto first = value.find_first_not_of(L" \t\r\n");
        if (first == std::wstring::npos) {
            return std::wstring();
        }
        const auto last = value.find_last_not_of(L" \t\r\n");
        return value.substr(first, last - first + 1);
    };
    auto pattern_for = [&trim](const std::wstring& raw) {
        const std::wstring value = trim(raw);
        if (value.empty() || value == L"*" || value == L"*.*") {
            return std::wstring(L"*.*");
        }
        if (
            value.find(L'*') != std::wstring::npos ||
            value.find(L'?') != std::wstring::npos
        ) {
            return value;
        }
        std::wstring pattern;
        std::size_t start = 0;
        while (start <= value.size()) {
            const std::size_t end = value.find_first_of(L";,", start);
            std::wstring extension = trim(value.substr(
                start,
                end == std::wstring::npos ? std::wstring::npos : end - start
            ));
            if (!extension.empty()) {
                if (extension.front() == L'.') {
                    extension.erase(extension.begin());
                }
                if (!extension.empty()) {
                    if (!pattern.empty()) {
                        pattern.push_back(L';');
                    }
                    pattern.append(L"*.");
                    pattern.append(extension);
                }
            }
            if (end == std::wstring::npos) {
                break;
            }
            start = end + 1;
        }
        return pattern.empty() ? std::wstring(L"*.*") : pattern;
    };

    std::wstring result;
    for (const auto& filter : filters) {
        const std::wstring wide_filter = trim(ToWide(filter));
        if (wide_filter.empty()) {
            continue;
        }
        const std::wstring pattern = pattern_for(wide_filter);
        result.append(wide_filter);
        result.push_back(L'\0');
        result.append(pattern);
        result.push_back(L'\0');
    }
    result.append(all_files);
    result.push_back(L'\0');
    result.append(all_patterns);
    result.push_back(L'\0');
    result.push_back(L'\0');
    if (result.size() == 1) {
        return all_files + L'\0' + all_patterns + L'\0' + L'\0';
    }
    return result;
}

bool IsRegularFile(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::is_regular_file(path, error) && !error;
}

bool IsDirectory(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::is_directory(path, error) && !error;
}

std::string HttpErrorText(const char* operation) {
    return std::string(operation) + " failed with WinHTTP error " +
        std::to_string(GetLastError()) + ".";
}

std::optional<std::wstring> QueryRequestHeader(
    HINTERNET request,
    DWORD header
) {
    DWORD size = 0;
    if (
        WinHttpQueryHeaders(
            request,
            header,
            WINHTTP_HEADER_NAME_BY_INDEX,
            nullptr,
            &size,
            WINHTTP_NO_HEADER_INDEX
        ) ||
        GetLastError() != ERROR_INSUFFICIENT_BUFFER
    ) {
        return std::nullopt;
    }
    std::wstring value(
        (size / sizeof(wchar_t)) + 1,
        L'\0'
    );
    if (!WinHttpQueryHeaders(
        request,
        header,
        WINHTTP_HEADER_NAME_BY_INDEX,
        value.data(),
        &size,
        WINHTTP_NO_HEADER_INDEX
    )) {
        return std::nullopt;
    }
    value.resize(wcsnlen(value.c_str(), value.size()));
    return value;
}

bool IsFullscreenWindow(HWND window) {
    RECT window_rect{};
    if (!GetWindowRect(window, &window_rect)) {
        return false;
    }
    const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) {
        return false;
    }
    return KSMWindowFrame::IsFrameless(window) &&
        window_rect.left <= info.rcMonitor.left &&
        window_rect.top <= info.rcMonitor.top &&
        window_rect.right >= info.rcMonitor.right &&
        window_rect.bottom >= info.rcMonitor.bottom;
}

}

#if defined(KASUMI_ENABLE_TEST_HOOKS)
std::optional<std::pair<UINT, UINT>>
KSMWindowsHostServices::ParseHotkeyForTest(const std::string& shortcut) {
    return ParseHotkey(shortcut);
}
#endif

KSMWindowsHostServices::KSMWindowsHostServices(
    HWND window,
    std::vector<std::string> allowed_external_origins,
    std::shared_ptr<KSMFileSystem> file_system,
    std::string app_version,
    std::string app_id,
    std::shared_ptr<KSMWindowRegistry> window_registry
)
    : KSMWindowsHostServices(
          window,
          std::move(allowed_external_origins),
          {},
          std::move(file_system),
          std::move(app_version),
          std::move(app_id),
          std::move(window_registry)
      ) {}

KSMWindowsHostServices::KSMWindowsHostServices(
    HWND window,
    std::vector<std::string> allowed_external_origins,
    std::vector<std::string> allowed_http_origins,
    std::shared_ptr<KSMFileSystem> file_system,
    std::string app_version,
    std::string app_id,
    std::shared_ptr<KSMWindowRegistry> window_registry
)
    : window_(window),
      window_registry_(std::move(window_registry)),
      file_system_(std::move(file_system)),
      app_version_(std::move(app_version)),
      app_id_(std::move(app_id)),
      allowed_external_origins_(
          KSMUrlPolicy::NormalizeOrigins(allowed_external_origins)
      ),
      allowed_http_origins_(
          KSMUrlPolicy::NormalizeOrigins(allowed_http_origins)
      ) {
    RegisterSqlDriver(std::make_shared<KSMSqliteDriver>(file_system_));
    for (auto& driver : KSMOdbcSqlDriver::Discover()) {
        RegisterSqlDriver(std::move(driver));
    }
}

KSMWindowsHostServices::~KSMWindowsHostServices() {
    ShutdownHotkeys();
    std::lock_guard lock(audio_mutex_);
    MciCommand(L"close kasumi_audio");
}

void KSMWindowsHostServices::ShutdownHotkeys() {
    const HWND hotkey_target = ResolveHotkeyTargetWindow(window_);
    if (hotkey_target && IsWindow(hotkey_target)) {
        const DWORD target_thread = GetWindowThreadProcessId(
            hotkey_target,
            nullptr
        );
        if (target_thread == GetCurrentThreadId()) {
            std::lock_guard lock(capability_mutex_);
            UnregisterAllHotkeysOnUiThread();
        } else if (ui_thread_runner_) {
            (void)ui_thread_runner_([this] {
                std::lock_guard lock(capability_mutex_);
                UnregisterAllHotkeysOnUiThread();
            });
        }
    }
}

void KSMWindowsHostServices::SetUiThreadRunner(
    std::function<bool(std::function<void()>)> runner
) {
    std::lock_guard lock(capability_mutex_);
    ui_thread_runner_ = std::move(runner);
}

bool KSMWindowsHostServices::RunOnWindowUiThread(
    const std::function<void()>& task
) {
    if (!window_ || !task) {
        return false;
    }
    if (
        GetCurrentThreadId() ==
        GetWindowThreadProcessId(window_, nullptr)
    ) {
        task();
        return true;
    }
    std::function<bool(std::function<void()>)> runner;
    {
        std::lock_guard lock(capability_mutex_);
        runner = ui_thread_runner_;
    }
    bool executed = false;
    if (runner) {
        if (!runner([&task, &executed] {
                task();
                executed = true;
            })) {
            return false;
        }
        return executed;
    }
    task();
    return true;
}

void KSMWindowsHostServices::SetEventDispatcher(
    std::function<void(const std::string&, const std::string&)> dispatcher
) {
    std::lock_guard lock(capability_mutex_);
    event_dispatcher_ = std::move(dispatcher);
}

void KSMWindowsHostServices::PushDeepLink(const std::string& url) {
    std::function<void(const std::string&, const std::string&)> dispatcher;
    {
        std::lock_guard lock(capability_mutex_);
        pending_deep_links_.push_back(url);
        dispatcher = event_dispatcher_;
    }
    if (dispatcher) {
        dispatcher(
            "app.deepLink.received",
            nlohmann::json{{"url", url}}.dump()
        );
    }
}

void KSMWindowsHostServices::DispatchCapabilityEvent(
    const std::string& event,
    const std::string& payload
) {
    std::function<void(const std::string&, const std::string&)> dispatcher;
    {
        std::lock_guard lock(capability_mutex_);
        dispatcher = event_dispatcher_;
    }
    if (dispatcher) {
        dispatcher(event, payload);
    }
}

void KSMWindowsHostServices::CloseTransferHandles(
    const std::shared_ptr<TransferState>& state
) {
    std::lock_guard lock(state->mutex);
    if (state->request) {
        WinHttpCloseHandle(state->request);
        state->request = nullptr;
    }
    if (state->connect) {
        WinHttpCloseHandle(state->connect);
        state->connect = nullptr;
    }
    if (state->session) {
        WinHttpCloseHandle(state->session);
        state->session = nullptr;
    }
}

std::optional<KSMHttpResponse> KSMWindowsHostServices::HttpRequest(
    const KSMHttpRequestSpec& request,
    const std::string& request_id
) {
    if (
        (request.jar_id && !IsHttpRequestUrlAllowed(request.url)) ||
        (request.method != "GET" && request.method != "POST" &&
         request.method != "DELETE") ||
        !KSMUrlPolicy::ParseHttpUrl(request.url, true)
    ) {
        throw KSMHostException(
            "PERMISSION_DENIED",
            "The request URL or method is not allowed."
        );
    }
    const std::string jar_key = request.jar_id.value_or("");
    std::vector<KSMCookie> cookies;
    if (!jar_key.empty()) {
        std::lock_guard lock(capability_mutex_);
        const auto iterator = cookie_jars_.find(jar_key);
        if (iterator != cookie_jars_.end()) {
            cookies = iterator->second;
        }
    }
    const auto cookie_header = MergeCookieHeaders(
        CookieHeader(cookies),
        request.cookie_header
    );
    auto headers_value = cookie_header
        ? BuildRequestHeaders(
        request.headers,
        request.user_agent,
        request.referer,
        *cookie_header
    )
        : std::optional<std::wstring>(L"");
    if (!headers_value) {
        throw KSMHostException(
            "INVALID_ARGS",
            "The request headers are invalid."
        );
    }
    auto state = std::make_shared<TransferState>();
    state->request_id = request_id;
    std::string current_url = request.url;
    const auto parsed = KSMUrlPolicy::ParseHttpUrl(current_url, true);
    if (!parsed) {
        throw KSMHostException("INVALID_ARGS", "url must use HTTPS.");
    }
    if (!IsPublicHost(parsed->origin.host)) {
        throw KSMHostException(
            "PERMISSION_DENIED",
            "The request host is not a public network address."
        );
    }
    std::string active_url = current_url;
    const auto active_parsed = KSMUrlPolicy::ParseHttpUrl(active_url, true);
    const std::wstring host = ToWide(active_parsed->origin.host);
    const std::wstring path_and_query = ToWide(
        active_parsed->path + active_parsed->query
    );
    const std::wstring verb = ToWide(request.method);
    HINTERNET session = WinHttpOpen(
        L"Kasumi/1.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    HINTERNET connect = nullptr;
    HINTERNET http_request = nullptr;
    if (session) {
        connect = WinHttpConnect(
            session,
            host.c_str(),
            static_cast<INTERNET_PORT>(parsed->origin.port),
            0
        );
    }
    if (connect) {
        http_request = WinHttpOpenRequest(
            connect,
            verb.c_str(),
            path_and_query.c_str(),
            nullptr,
            WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES,
            WINHTTP_FLAG_SECURE
        );
    }
    {
        std::lock_guard lock(state->mutex);
        state->session = session;
        state->connect = connect;
        state->request = http_request;
    }
    if (!http_request) {
        CloseTransferHandles(state);
        throw KSMHostException(
            "IO_ERROR",
            "The HTTPS request could not be opened."
        );
    }
    DWORD disable_redirects = WINHTTP_DISABLE_REDIRECTS;
    WinHttpSetOption(
        http_request,
        WINHTTP_OPTION_DISABLE_FEATURE,
        &disable_redirects,
        sizeof(disable_redirects)
    );
    const DWORD body_size = static_cast<DWORD>(request.body.size());
    for (int redirects = 0; ; ++redirects) {
        const auto parsed_url = KSMUrlPolicy::ParseHttpUrl(current_url, true);
        if (!parsed_url || redirects > kMaxRedirects) {
            CloseTransferHandles(state);
            throw KSMHostException(
                "IO_ERROR",
                "The redirect target is invalid."
            );
        }
        if (
            !KSMUrlPolicy::IsAllowedDownloadUrl(
                current_url,
                allowed_http_origins_
            ) ||
            !IsPublicHost(parsed_url->origin.host)
        ) {
            CloseTransferHandles(state);
            throw KSMHostException(
                "PERMISSION_DENIED",
                "The redirect origin is not allowlisted."
            );
        }
        if (!WinHttpSendRequest(
                http_request,
                headers_value->empty() ? WINHTTP_NO_ADDITIONAL_HEADERS
                    : headers_value->c_str(),
                headers_value->empty() ? 0 : static_cast<DWORD>(-1),
                request.body.empty() ? WINHTTP_NO_REQUEST_DATA
                    : const_cast<char*>(request.body.data()),
                body_size,
                body_size,
                0
            ) ||
            !WinHttpReceiveResponse(http_request, nullptr)) {
            CloseTransferHandles(state);
            throw KSMHostException(
                "IO_ERROR",
                HttpErrorText("The HTTPS request")
            );
        }
        // 重定向响应里的 Set-Cookie 也必须吸收，否则登录回调后的 session Cookie 会丢失
        for (const auto& set_cookie : ExtractSetCookies(http_request)) {
            auto cookie = ParseSetCookie(set_cookie, current_url);
            if (cookie.name.empty()) continue;
            const auto existing = std::find_if(
                cookies.begin(),
                cookies.end(),
                [&cookie](const KSMCookie& value) {
                    return value.name == cookie.name &&
                        value.domain == cookie.domain &&
                        value.path == cookie.path;
                }
            );
            if (existing != cookies.end()) {
                *existing = std::move(cookie);
            } else {
                cookies.push_back(std::move(cookie));
            }
        }
        if (const auto merged = MergeCookieHeaders(
                CookieHeader(cookies),
                request.cookie_header)) {
            auto rebuilt = BuildRequestHeaders(
                request.headers,
                request.user_agent,
                request.referer,
                *merged
            );
            if (!rebuilt) {
                CloseTransferHandles(state);
                throw KSMHostException(
                    "INVALID_ARGS",
                    "The request headers are invalid."
                );
            }
            headers_value = std::move(rebuilt);
        }
        DWORD redirect_status = 0;
        DWORD redirect_status_size = sizeof(redirect_status);
        WinHttpQueryHeaders(
            http_request,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &redirect_status,
            &redirect_status_size,
            WINHTTP_NO_HEADER_INDEX
        );
        if (redirect_status < 300 || redirect_status > 399) {
            break;
        }
        const auto location = QueryRequestHeader(
            http_request,
            WINHTTP_QUERY_LOCATION
        );
        const auto resolved = location
            ? KSMUrlPolicy::ResolveHttpsRedirect(
                current_url,
                ToUtf8(*location)
            )
            : std::nullopt;
        if (!resolved) {
            CloseTransferHandles(state);
            throw KSMHostException(
                "IO_ERROR",
                "The redirect did not use HTTPS."
            );
        }
        current_url = *resolved;
        const auto redirect_parsed = KSMUrlPolicy::ParseHttpUrl(
            current_url,
            true
        );
        if (!redirect_parsed) {
            CloseTransferHandles(state);
            throw KSMHostException(
                "IO_ERROR",
                "The redirect target is invalid."
            );
        }
        const std::wstring redirect_host = ToWide(
            redirect_parsed->origin.host
        );
        const std::wstring redirect_path = ToWide(
            redirect_parsed->path + redirect_parsed->query
        );
        HINTERNET redirect_session = WinHttpOpen(
            L"Kasumi/1.0",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0
        );
        HINTERNET redirect_connect = redirect_session
            ? WinHttpConnect(
                redirect_session,
                redirect_host.c_str(),
                static_cast<INTERNET_PORT>(redirect_parsed->origin.port),
                0
            )
            : nullptr;
        HINTERNET redirect_request = redirect_connect
            ? WinHttpOpenRequest(
                redirect_connect,
                verb.c_str(),
                redirect_path.c_str(),
                nullptr,
                WINHTTP_NO_REFERER,
                WINHTTP_DEFAULT_ACCEPT_TYPES,
                WINHTTP_FLAG_SECURE
            )
            : nullptr;
        CloseTransferHandles(state);
        {
            std::lock_guard lock(state->mutex);
            state->session = redirect_session;
            state->connect = redirect_connect;
            state->request = redirect_request;
        }
        http_request = redirect_request;
        if (!http_request) {
            CloseTransferHandles(state);
            throw KSMHostException(
                "IO_ERROR",
                "The HTTPS request could not be opened."
            );
        }
        DWORD redirect_disable = WINHTTP_DISABLE_REDIRECTS;
        WinHttpSetOption(
            http_request,
            WINHTTP_OPTION_DISABLE_FEATURE,
            &redirect_disable,
            sizeof(redirect_disable)
        );
    }
    DWORD status = 0;
    DWORD status_size = sizeof(status);
    WinHttpQueryHeaders(
        http_request,
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &status,
        &status_size,
        WINHTTP_NO_HEADER_INDEX
    );
    for (const auto& set_cookie : ExtractSetCookies(http_request)) {
        auto cookie = ParseSetCookie(set_cookie, current_url);
        if (cookie.name.empty()) continue;
        const auto existing = std::find_if(
            cookies.begin(),
            cookies.end(),
            [&cookie](const KSMCookie& value) {
                return value.name == cookie.name &&
                    value.domain == cookie.domain &&
                    value.path == cookie.path;
            }
        );
        if (existing != cookies.end()) {
            *existing = std::move(cookie);
        } else {
            cookies.push_back(std::move(cookie));
        }
    }
    if (!jar_key.empty()) {
        std::lock_guard lock(capability_mutex_);
        cookie_jars_[jar_key] = cookies;
    }
    KSMHttpResponse response;
    response.status = static_cast<int>(status);
    const auto content_type = QueryHeader(
        http_request,
        WINHTTP_QUERY_CONTENT_TYPE
    );
    if (content_type) {
        response.headers.push_back(
            KSMHttpHeader{"content-type", *content_type}
        );
    }
    std::string body;
    std::uint64_t total = 0;
    std::vector<char> buffer(kDownloadBufferBytes);
    const std::string staged_path =
        "app://tmp/http-" + std::to_string(
            next_download_part.fetch_add(1)
        ) + ".bin";
    std::optional<std::filesystem::path> staged_target;
    std::unique_ptr<std::ofstream> staged_output;
    if (file_system_) {
        staged_target = file_system_->ResolveWritableFile(staged_path);
        if (staged_target) {
            staged_output = std::make_unique<std::ofstream>(
                *staged_target,
                std::ios::binary | std::ios::trunc
            );
            if (!*staged_output) {
                staged_output.reset();
            }
        }
    }
    std::string key = request_id.empty()
        ? "anonymous-http-" + std::to_string(
            next_download_part.fetch_add(1)
        )
        : request_id;
    {
        std::lock_guard lock(capability_mutex_);
        if (transfers_.contains(key)) {
            throw KSMHostException(
                "BUSY",
                "A request with this ID is already running."
            );
        }
        transfers_.emplace(key, state);
    }
    while (true) {
        if (state->cancelled.load()) {
            CloseTransferHandles(state);
            throw KSMHostException(
                "CANCELLED",
                "The request was cancelled."
            );
        }
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(http_request, &available)) {
            CloseTransferHandles(state);
            throw KSMHostException(
                "IO_ERROR",
                "The response could not be read."
            );
        }
        if (available == 0) {
            break;
        }
        DWORD read = 0;
        if (!WinHttpReadData(
                http_request,
                buffer.data(),
                static_cast<DWORD>(buffer.size()),
                &read
            )) {
            CloseTransferHandles(state);
            throw KSMHostException(
                "IO_ERROR",
                "The response could not be read."
            );
        }
        total += read;
        if (total > kMaxRequestResponseBytes) {
            CloseTransferHandles(state);
            throw KSMHostException(
                "RESOURCE_LIMIT",
                "The response exceeds the configured limit."
            );
        }
        if (body.size() + read <= kMaxInlineResponseBytes) {
            body.append(buffer.data(), read);
        } else {
            body.clear();
        }
        if (staged_output) {
            staged_output->write(buffer.data(), read);
            if (!*staged_output) {
                staged_output.reset();
            }
        }
    }
    response.bytes = total;
    if (total <= kMaxInlineResponseBytes) {
        response.body = std::move(body);
    }
    if (total > kMaxInlineResponseBytes && staged_output && staged_target) {
        staged_output->flush();
        if (*staged_output) {
            response.file = staged_path;
        }
    }
    if (!response.file && total > kMaxInlineResponseBytes) {
        CloseTransferHandles(state);
        throw KSMHostException(
            "RESOURCE_LIMIT",
            "The large response could not be staged."
        );
    }
    CloseTransferHandles(state);
    {
        std::lock_guard lock(capability_mutex_);
        transfers_.erase(key);
    }
    return response;
}

std::optional<KSMHttpTransferStart>
KSMWindowsHostServices::StartHttpTransfer(
    const KSMHttpTransferSpec& request,
    const std::string& request_id
) {
    std::string transfer_id;
    auto state = std::make_shared<TransferState>();
    {
        std::lock_guard lock(capability_mutex_);
        transfer_id = "transfer-" + std::to_string(next_capability_id_++);
        transfers_.emplace(transfer_id, state);
    }
    state->request_id = request_id;
    DispatchCapabilityEvent(
        "http.transfer.progress",
        nlohmann::json{
            {"transferId", transfer_id},
            {"bytes", 0}
        }.dump()
    );
    std::thread([this, request, request_id, state, transfer_id]() {
        try {
            const auto response = HttpRequest(
                KSMHttpRequestSpec{
                    request.url,
                    request.method,
                    request.headers,
                    request.body,
                    request.jar_id,
                    request.user_agent,
                    request.referer,
                    request.cookie_header
                },
                request_id
            );
            if (!response) {
                throw KSMHostException(
                    "NOT_SUPPORTED",
                    "The transfer is not implemented on this host."
                );
            }
            if (state->cancelled.load()) {
                throw KSMHostException(
                    "CANCELLED",
                    "The transfer was cancelled."
                );
            }
            if (!file_system_) {
                throw KSMHostException(
                    "NOT_SUPPORTED",
                    "The transfer file system is not configured."
                );
            }
            if (!request.overwrite && file_system_->Exists(request.path)) {
                throw KSMHostException(
                    "IO_ERROR",
                    "The transfer target already exists."
                );
            }
            bool written = false;
            if (response->file) {
                written = file_system_->Copy(*response->file, request.path);
            } else {
                written = file_system_->WriteBytes(
                    request.path,
                    std::vector<std::uint8_t>(
                        response->body.begin(),
                        response->body.end()
                    )
                );
            }
            if (!written) {
                throw KSMHostException(
                    "IO_ERROR",
                    "The transfer target could not be written."
                );
            }
            DispatchCapabilityEvent(
                "http.transfer.completed",
                nlohmann::json{
                    {"transferId", transfer_id},
                    {"status", response->status},
                    {"bytes", response->bytes},
                    {"file", request.path}
                }.dump()
            );
        } catch (const std::exception& error) {
            DispatchCapabilityEvent(
                "http.transfer.failed",
                nlohmann::json{
                    {"transferId", transfer_id},
                    {"message", error.what()}
                }.dump()
            );
        }
        std::lock_guard lock(capability_mutex_);
        transfers_.erase(transfer_id);
    }).detach();
    return KSMHttpTransferStart{transfer_id};
}

bool KSMWindowsHostServices::CancelHttpTransfer(
    const std::string& transfer_id
) {
    std::shared_ptr<TransferState> state;
    {
        std::lock_guard lock(capability_mutex_);
        const auto iterator = transfers_.find(transfer_id);
        if (iterator == transfers_.end()) {
            return false;
        }
        state = iterator->second;
    }
    state->cancelled.store(true);
    CloseTransferHandles(state);
    return true;
}

std::optional<std::vector<KSMCookie>>
KSMWindowsHostServices::GetCookies(
    const std::string& jar_id,
    const std::string& url
) {
    if (!IsHttpRequestUrlAllowed(url) || jar_id.empty()) {
        throw KSMHostException(
            "PERMISSION_DENIED",
            "The URL origin is not allowlisted."
        );
    }
    std::lock_guard lock(capability_mutex_);
    return cookie_jars_[jar_id];
}

bool KSMWindowsHostServices::SetCookies(
    const std::string& jar_id,
    const std::string& url,
    const std::vector<KSMCookie>& cookies
) {
    if (!IsHttpRequestUrlAllowed(url) || jar_id.empty()) {
        throw KSMHostException(
            "PERMISSION_DENIED",
            "The URL origin is not allowlisted."
        );
    }
    std::lock_guard lock(capability_mutex_);
    cookie_jars_[jar_id] = cookies;
    return true;
}

bool KSMWindowsHostServices::ClearCookies(
    const std::string& jar_id,
    const std::string& url
) {
    if (!IsHttpRequestUrlAllowed(url) || jar_id.empty()) {
        throw KSMHostException(
            "PERMISSION_DENIED",
            "The URL origin is not allowlisted."
        );
    }
    std::lock_guard lock(capability_mutex_);
    cookie_jars_.erase(jar_id);
    return true;
}

std::optional<KSMFileScope> KSMWindowsHostServices::OpenFolder(
    const std::vector<std::string>& filters
) {
    (void)filters;
    Microsoft::WRL::ComPtr<IFileDialog> dialog;
    if (
        FAILED(CoCreateInstance(
            CLSID_FileOpenDialog,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&dialog)
        )) || !dialog
    ) {
        return std::nullopt;
    }
    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options))) {
        dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    }
    if (FAILED(dialog->Show(window_))) {
        return std::nullopt;
    }
    Microsoft::WRL::ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(&item)) || !item) {
        return std::nullopt;
    }
    PWSTR path = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || !path) {
        return std::nullopt;
    }
    const std::filesystem::path root(path);
    CoTaskMemFree(path);
    std::error_code error;
    if (!std::filesystem::is_directory(root, error) || error) {
        return std::nullopt;
    }
    std::lock_guard lock(capability_mutex_);
    const std::string id = "scope-" +
        std::to_string(next_capability_id_++);
    scopes_.emplace(id, FileScopeState{root, {}});
    return KSMFileScope{
        id,
        "app://scope/" + id,
        {}
    };
}

std::optional<std::string> KSMWindowsHostServices::PickFilePath(
    const std::vector<std::string>& filters
) {
    const auto picked = OpenFile(filters);
    if (!picked) {
        return std::nullopt;
    }
    const auto resolved = ResolvePicked(*picked);
    if (!resolved) {
        return std::nullopt;
    }
    return ToUtf8(resolved->wstring());
}

std::optional<std::string> KSMWindowsHostServices::PickFolderPath() {
    const auto scope = OpenFolder({});
    if (!scope) {
        return std::nullopt;
    }
    const auto resolved = ResolveScope(scope->path);
    if (!resolved) {
        return std::nullopt;
    }
    return ToUtf8(resolved->root.wstring());
}

std::optional<KSMFileScope> KSMWindowsHostServices::OpenFiles(
    const std::vector<std::string>& filters
) {
    (void)filters;
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    if (
        FAILED(CoCreateInstance(
            CLSID_FileOpenDialog,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&dialog)
        )) || !dialog
    ) {
        return std::nullopt;
    }
    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options))) {
        dialog->SetOptions(options | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM);
    }
    if (FAILED(dialog->Show(window_))) {
        return std::nullopt;
    }
    Microsoft::WRL::ComPtr<IShellItemArray> items;
    if (FAILED(dialog->GetResults(&items)) || !items) {
        return std::nullopt;
    }
    DWORD count = 0;
    items->GetCount(&count);
    std::vector<std::filesystem::path> paths;
    for (DWORD index = 0; index < count; ++index) {
        Microsoft::WRL::ComPtr<IShellItem> item;
        if (FAILED(items->GetItemAt(index, &item)) || !item) {
            continue;
        }
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
            paths.emplace_back(path);
            CoTaskMemFree(path);
        }
    }
    if (paths.empty()) {
        return std::nullopt;
    }
    std::lock_guard lock(capability_mutex_);
    const std::string id = "scope-" +
        std::to_string(next_capability_id_++);
    const std::string root = "app://scope/" + id;
    std::vector<std::string> files;
    for (std::size_t index = 0; index < paths.size(); ++index) {
        files.push_back(root + "/file-" + std::to_string(index));
    }
    scopes_.emplace(id, FileScopeState{paths.front().parent_path(), paths});
    return KSMFileScope{id, root, files};
}

std::optional<KSMWindowsHostServices::FileScopeState>
KSMWindowsHostServices::ResolveScope(const std::string& path) const {
    const std::string prefix = "app://scope/";
    if (!path.starts_with(prefix)) {
        return std::nullopt;
    }
    const std::string remainder = path.substr(prefix.size());
    const std::string id = remainder.substr(0, remainder.find('/'));
    std::lock_guard lock(capability_mutex_);
    const auto iterator = scopes_.find(id);
    if (iterator == scopes_.end()) {
        return std::nullopt;
    }
    return iterator->second;
}

std::optional<std::filesystem::path>
KSMWindowsHostServices::ResolveScopeFile(const std::string& path) const {
    const auto scope = ResolveScope(path);
    if (!scope) {
        return std::nullopt;
    }
    const std::string prefix = "app://scope/";
    const std::string remainder = path.substr(prefix.size());
    const auto slash = remainder.find('/');
    if (slash == std::string::npos) {
        return ResolveScopeTarget(scope->root, path);
    }
    const std::string relative = remainder.substr(slash + 1);
    if (relative.starts_with("file-")) {
        const std::string suffix = relative.substr(5);
        if (
            suffix.empty() ||
            !std::all_of(suffix.begin(), suffix.end(), [](unsigned char value) {
                return std::isdigit(value) != 0;
            })
        ) {
            return std::nullopt;
        }
        std::size_t index = 0;
        try {
            index = static_cast<std::size_t>(std::stoull(suffix));
        } catch (const std::exception&) {
            return std::nullopt;
        }
        if (index >= scope->files.size()) {
            return std::nullopt;
        }
        return scope->files[index];
    }
    return ResolveScopeTarget(scope->root, path);
}

std::optional<std::vector<KSMWalkEntry>> KSMWindowsHostServices::Walk(
    const std::string& path,
    const std::string& request_id
) {
    (void)request_id;
    const auto scope = ResolveScope(path);
    if (!scope) {
        throw KSMHostException(
            "PERMISSION_DENIED",
            "The path is outside an active file scope."
        );
    }
    std::vector<KSMWalkEntry> entries;
    std::error_code error;
    if (!scope->files.empty()) {
        for (std::size_t index = 0; index < scope->files.size(); ++index) {
            const auto& file = scope->files[index];
            const auto size = std::filesystem::file_size(file, error);
            if (error) {
                continue;
            }
            entries.push_back(KSMWalkEntry{
            path + "/file-" + std::to_string(index),
                reinterpret_cast<const char*>(file.filename().u8string().c_str()),
                false,
                size,
                std::nullopt
            });
        }
        return entries;
    }
    for (std::filesystem::recursive_directory_iterator iterator(
             scope->root,
             std::filesystem::directory_options::skip_permission_denied,
             error
         ), end;
         iterator != end && !error;
         iterator.increment(error)) {
        const auto& entry = *iterator;
        std::error_code status_error;
        const auto status = entry.symlink_status(status_error);
        if (status_error || std::filesystem::is_symlink(status)) {
            continue;
        }
        const auto relative = std::filesystem::relative(
            entry.path(),
            scope->root,
            status_error
        );
        if (status_error) {
            continue;
        }
        const auto relative_text = relative.generic_u8string();
        const std::string name(
            reinterpret_cast<const char*>(relative_text.data()),
            relative_text.size()
        );
        const bool directory = std::filesystem::is_directory(status);
        const std::uint64_t size = directory
            ? 0
            : std::filesystem::file_size(entry.path(), status_error);
        const auto filename = entry.path().filename().u8string();
        const std::string filename_text(
            reinterpret_cast<const char*>(filename.data()),
            filename.size()
        );
        entries.push_back(KSMWalkEntry{
            path + "/" + name,
            filename_text,
            directory,
            status_error ? 0 : size,
            std::nullopt
        });
    }
    return entries;
}

bool KSMWindowsHostServices::ReleaseScope(const std::string& id) {
    std::lock_guard lock(capability_mutex_);
    return scopes_.erase(id) > 0;
}

std::optional<KSMMediaProbe> KSMWindowsHostServices::ProbeMedia(
    const std::string& path
) {
    const auto resolved = ResolveScopeFile(path);
    if (!resolved || !std::filesystem::is_regular_file(*resolved)) {
        return std::nullopt;
    }
    const auto extension = LowerAscii(resolved->extension().string());
    if (extension != ".mp3" && extension != ".flac" &&
        extension != ".m4a" && extension != ".wav" &&
        extension != ".ogg" && extension != ".opus") {
        return KSMMediaProbe{};
    }
    KSMMediaProbe probe;
    probe.title = resolved->stem().string();
    probe.format = extension.substr(1);
    Microsoft::WRL::ComPtr<IShellItem2> item;
    if (FAILED(SHCreateItemFromParsingName(
            resolved->c_str(),
            nullptr,
            IID_PPV_ARGS(&item)
        )) || !item) {
        return probe;
    }
    Microsoft::WRL::ComPtr<IPropertyStore> store;
    if (FAILED(item->GetPropertyStore(
            GPS_DEFAULT,
            IID_PPV_ARGS(&store)
        )) || !store) {
        return probe;
    }
    const auto read_string = [&store](
        REFPROPERTYKEY key
    ) -> std::optional<std::string> {
        PROPVARIANT value;
        PropVariantInit(&value);
        std::optional<std::string> text;
        if (
            SUCCEEDED(store->GetValue(key, &value)) &&
            value.vt == VT_LPWSTR &&
            value.pwszVal != nullptr
        ) {
            text = ToUtf8(value.pwszVal);
        }
        PropVariantClear(&value);
        return text;
    };
    if (const auto title = read_string(PKEY_Title); title && !title->empty()) {
        probe.title = *title;
    }
    if (const auto artist = read_string(PKEY_Music_Artist); artist && !artist->empty()) {
        probe.artist = *artist;
    }
    if (const auto album = read_string(PKEY_Music_AlbumTitle); album && !album->empty()) {
        probe.album = *album;
    }
    PROPVARIANT duration;
    PropVariantInit(&duration);
    if (SUCCEEDED(store->GetValue(PKEY_Media_Duration, &duration))) {
        if (duration.vt == VT_UI8) {
            probe.duration_ms = static_cast<int>(
                duration.uhVal.QuadPart / 10'000
            );
        } else if (duration.vt == VT_FILETIME) {
            ULARGE_INTEGER ticks{};
            ticks.LowPart = duration.filetime.dwLowDateTime;
            ticks.HighPart = duration.filetime.dwHighDateTime;
            probe.duration_ms = static_cast<int>(ticks.QuadPart / 10'000);
        }
    }
    PropVariantClear(&duration);
    return probe;
}

std::optional<KSMExternalTool>
KSMWindowsHostServices::DetectExternalTool(const std::string& name) {
    if (name != "ffmpeg" && name != "ffprobe") {
        return KSMExternalTool{"", "", false};
    }
    std::wstring configured;
    {
        std::lock_guard lock(capability_mutex_);
        const auto iterator = external_tools_.find(name);
        if (iterator != external_tools_.end()) {
            configured = ToWide(iterator->second);
        }
    }
    wchar_t buffer[MAX_PATH]{};
    const DWORD length = SearchPathW(
        nullptr,
        configured.empty() ? ToWide(name + ".exe").c_str() : configured.c_str(),
        nullptr,
        ARRAYSIZE(buffer),
        buffer,
        nullptr
    );
    if (length == 0 || length >= ARRAYSIZE(buffer)) {
        return KSMExternalTool{"", "", false};
    }
    return KSMExternalTool{ToUtf8(std::wstring(buffer, length)), "", true};
}

std::optional<KSMExternalTool>
KSMWindowsHostServices::ValidateExternalTool(const std::string& path) {
    const auto resolved = file_system_
        ? file_system_->ResolveReadableFile(path)
        : std::nullopt;
    if (resolved && std::filesystem::is_regular_file(*resolved)) {
        return KSMExternalTool{path, "", true};
    }
    return std::nullopt;
}

bool KSMWindowsHostServices::SetExternalToolPath(
    const std::string& name,
    const std::string& path
) {
    if (name.empty() || path.empty()) {
        return false;
    }
    std::lock_guard lock(capability_mutex_);
    external_tools_[name] = path;
    return true;
}

std::optional<std::string> KSMWindowsHostServices::PickExternalTool(
    const std::string& name
) {
    if (name != "ffmpeg" && name != "ffprobe") {
        return std::nullopt;
    }
    return OpenFile({".exe"});
}

std::string KSMWindowsHostServices::AppVersion() const {
    return app_version_;
}

std::string KSMWindowsHostServices::AppId() const {
    return app_id_;
}

std::string KSMWindowsHostServices::Language() const {
    wchar_t locale[LOCALE_NAME_MAX_LENGTH]{};
    if (GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH) == 0) {
        return "en-US";
    }
    return ToUtf8(locale);
}

bool KSMWindowsHostServices::ShowMessage(
    const std::string& title,
    const std::string& message
) {
    return MessageBoxW(
        window_,
        ToWide(message).c_str(),
        ToWide(title).c_str(),
        MB_OK | MB_ICONINFORMATION
    ) == IDOK;
}

bool KSMWindowsHostServices::Confirm(
    const std::string& title,
    const std::string& message
) {
    return MessageBoxW(
        window_,
        ToWide(message).c_str(),
        ToWide(title).c_str(),
        MB_OKCANCEL | MB_ICONQUESTION
    ) == IDOK;
}

std::optional<std::string> KSMWindowsHostServices::OpenFile(
    const std::vector<std::string>& filters
) {
    std::unique_lock picker_lock(picker_mutex_, std::try_to_lock);
    if (!picker_lock.owns_lock()) {
        throw KSMHostException(
            "BUSY",
            "A file picker is already active."
        );
    }
    const std::wstring filter = BuildFilter(filters);
    std::vector<wchar_t> buffer(32768, L'\0');
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = window_;
    dialog.lpstrFilter = filter.c_str();
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&dialog)) {
        return std::nullopt;
    }
    return RegisterPicked(std::filesystem::path(buffer.data()));
}

std::optional<std::string> KSMWindowsHostServices::SaveFile(
    const std::string& suggested_name
) {
    std::unique_lock picker_lock(picker_mutex_, std::try_to_lock);
    if (!picker_lock.owns_lock()) {
        throw KSMHostException(
            "BUSY",
            "A file picker is already active."
        );
    }
    std::vector<wchar_t> buffer(32768, L'\0');
    const std::wstring initial_name = ToWide(suggested_name);
    if (!initial_name.empty()) {
        wcsncpy_s(buffer.data(), buffer.size(), initial_name.c_str(), _TRUNCATE);
    }
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = window_;
    dialog.lpstrFilter = L"All Files\0*.*\0\0";
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&dialog)) {
        return std::nullopt;
    }
    return RegisterPicked(std::filesystem::path(buffer.data()));
}

std::optional<std::string> KSMWindowsHostServices::RegisterPicked(
    const std::filesystem::path& path
) {
    std::lock_guard lock(picked_mutex_);
    const std::string token = std::to_string(next_picked_id_++);
    const std::string virtual_path = KSMVirtualPath::PickedPath(token);
    picked_files_[virtual_path] = path;
    return virtual_path;
}

std::optional<std::filesystem::path> KSMWindowsHostServices::ResolvePicked(
    const std::string& path
) const {
    std::lock_guard lock(picked_mutex_);
    const auto iterator = picked_files_.find(path);
    if (iterator == picked_files_.end()) {
        return std::nullopt;
    }
    return iterator->second;
}

std::optional<std::string> KSMWindowsHostServices::ReadPickedText(
    const std::string& path
) {
    auto resolved = ResolvePicked(path);
    if (!resolved) {
        resolved = ResolveScopeFile(path);
    }
    if (!resolved || !std::filesystem::is_regular_file(*resolved)) {
        return std::nullopt;
    }
    std::error_code size_error;
    const auto size = std::filesystem::file_size(*resolved, size_error);
    if (size_error || size > KSMFileSystem::kMaxTextBytes) {
        return std::nullopt;
    }
    std::ifstream input(*resolved, std::ios::binary);
    if (!input) {
        return std::nullopt;
    }
    return std::string(
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>()
    );
}

std::optional<std::vector<std::uint8_t>>
KSMWindowsHostServices::ReadPickedBytes(const std::string& path) {
    auto resolved = ResolvePicked(path);
    if (!resolved) {
        resolved = ResolveScopeFile(path);
    }
    if (!resolved || !std::filesystem::is_regular_file(*resolved)) {
        return std::nullopt;
    }
    std::error_code size_error;
    const auto size = std::filesystem::file_size(*resolved, size_error);
    constexpr std::uintmax_t kMaxPickedBytes = 32 * 1024 * 1024;
    if (size_error || size > kMaxPickedBytes) {
        return std::nullopt;
    }
    std::ifstream input(*resolved, std::ios::binary);
    if (!input) {
        return std::nullopt;
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (size > 0 && !input.read(
            reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(size)
        )) {
        return std::nullopt;
    }
    return bytes;
}

bool KSMWindowsHostServices::WritePickedBytes(
    const std::string& path,
    const std::vector<std::uint8_t>& bytes
) {
    constexpr std::size_t kMaxPickedBytes = 256 * 1024 * 1024;
    if (bytes.size() > kMaxPickedBytes) {
        return false;
    }
    auto resolved = ResolvePicked(path);
    if (!resolved) {
        resolved = ResolveScopeFile(path);
    }
    if (!resolved || std::filesystem::is_symlink(*resolved)) {
        return false;
    }
    std::error_code error;
    const auto parent = resolved->parent_path();
    if (
        parent.empty() ||
        (!std::filesystem::exists(parent, error) &&
         !std::filesystem::create_directories(parent, error)) ||
        error
    ) {
        return false;
    }
    std::ofstream output(
        *resolved,
        std::ios::binary | std::ios::trunc
    );
    if (!output) {
        return false;
    }
    if (!bytes.empty()) {
        output.write(
            reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size())
        );
    }
    return output.good();
}

bool KSMWindowsHostServices::WritePickedText(
    const std::string& path,
    const std::string& content
) {
    if (content.size() > KSMFileSystem::kMaxTextBytes) {
        return false;
    }
    auto resolved = ResolvePicked(path);
    if (!resolved) {
        resolved = ResolveScopeFile(path);
    }
    if (!resolved) {
        return false;
    }
    std::ofstream output(*resolved, std::ios::binary | std::ios::trunc);
    if (!output) {
        return false;
    }
    output << content;
    return output.good();
}

bool KSMWindowsHostServices::PickedExists(const std::string& path) {
    auto resolved = ResolvePicked(path);
    if (!resolved) {
        resolved = ResolveScopeFile(path);
    }
    return resolved.has_value() && std::filesystem::exists(*resolved);
}

std::optional<KSMFileMetadata> KSMWindowsHostServices::PickedStat(
    const std::string& path
) {
    auto resolved = ResolvePicked(path);
    if (!resolved) {
        resolved = ResolveScopeFile(path);
    }
    if (!resolved) {
        return std::nullopt;
    }
    std::error_code error;
    const auto link_status = std::filesystem::symlink_status(*resolved, error);
    if (error || link_status.type() == std::filesystem::file_type::symlink) {
        return std::nullopt;
    }
    const auto status = std::filesystem::status(*resolved, error);
    if (error || !std::filesystem::exists(status)) {
        return std::nullopt;
    }
    std::optional<std::int64_t> modified_at;
    const auto timestamp = std::filesystem::last_write_time(*resolved, error);
    if (!error) {
        const auto system_timestamp =
            std::chrono::clock_cast<std::chrono::system_clock>(timestamp);
        modified_at = std::chrono::duration_cast<std::chrono::milliseconds>(
            system_timestamp.time_since_epoch()
        ).count();
    }
    if (std::filesystem::is_directory(status)) {
        return KSMFileMetadata{KSMFileKind::Directory, 0, modified_at};
    }
    if (!std::filesystem::is_regular_file(status)) {
        return std::nullopt;
    }
    const auto size = std::filesystem::file_size(*resolved, error);
    if (error) {
        return std::nullopt;
    }
    return KSMFileMetadata{KSMFileKind::File, size, modified_at};
}

bool KSMWindowsHostServices::RemovePicked(const std::string& path) {
    std::filesystem::path resolved;
    {
        std::lock_guard lock(picked_mutex_);
        const auto iterator = picked_files_.find(path);
        if (iterator == picked_files_.end()) {
            return false;
        }
        resolved = iterator->second;
        picked_files_.erase(iterator);
    }
    std::error_code error;
    return std::filesystem::remove(resolved, error) && !error;
}

std::optional<std::string> KSMWindowsHostServices::ReadClipboardText() {
    if (!OpenClipboard(window_)) {
        return std::nullopt;
    }
    const HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (!data) {
        CloseClipboard();
        return std::nullopt;
    }
    const auto* text = static_cast<const wchar_t*>(GlobalLock(data));
    if (!text) {
        CloseClipboard();
        return std::nullopt;
    }
    const std::string result = ToUtf8(text);
    GlobalUnlock(data);
    CloseClipboard();
    return result;
}

bool KSMWindowsHostServices::WriteClipboardText(const std::string& text) {
    if (!OpenClipboard(window_)) {
        return false;
    }
    if (!EmptyClipboard()) {
        CloseClipboard();
        return false;
    }
    const std::wstring wide_text = ToWide(text);
    const std::size_t bytes = (wide_text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) {
        CloseClipboard();
        return false;
    }
    auto* target = static_cast<wchar_t*>(GlobalLock(memory));
    if (!target) {
        GlobalFree(memory);
        CloseClipboard();
        return false;
    }
    std::memcpy(target, wide_text.c_str(), bytes);
    GlobalUnlock(memory);
    if (!SetClipboardData(CF_UNICODETEXT, memory)) {
        GlobalFree(memory);
        CloseClipboard();
        return false;
    }
    CloseClipboard();
    return true;
}

bool KSMWindowsHostServices::ShowNotification(
    const std::string& title,
    const std::string& body
) {
    if (!window_) {
        return false;
    }
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = window_;
    data.uID = 0x4B534D;
    data.uFlags = NIF_INFO | NIF_ICON | NIF_TIP;
    data.hIcon = LoadIconW(nullptr, IDI_INFORMATION);
    wcsncpy_s(data.szTip, L"Kasumi", _TRUNCATE);
    wcsncpy_s(data.szInfoTitle, ToWide(title).c_str(), _TRUNCATE);
    wcsncpy_s(data.szInfo, ToWide(body).c_str(), _TRUNCATE);
    data.dwInfoFlags = NIIF_INFO;
    BOOL shown = Shell_NotifyIconW(NIM_ADD, &data);
    if (!shown) {
        shown = Shell_NotifyIconW(NIM_MODIFY, &data);
    }
    return shown != FALSE;
}

bool KSMWindowsHostServices::SetWindowTitle(const std::string& title) {
    return window_ && SetWindowTextW(window_, ToWide(title).c_str()) != FALSE;
}

bool KSMWindowsHostServices::MinimizeWindow() {
    if (!window_) {
        return false;
    }
    return RunOnWindowUiThread([this] {
        ShowWindow(window_, SW_MINIMIZE);
    });
}

bool KSMWindowsHostServices::MaximizeWindow() {
    if (!window_) {
        return false;
    }
    return RunOnWindowUiThread([this] {
        ShowWindow(window_, SW_MAXIMIZE);
    });
}

bool KSMWindowsHostServices::RestoreWindow() {
    if (!window_) {
        return false;
    }
    return RunOnWindowUiThread([this] {
        ShowWindow(window_, SW_RESTORE);
    });
}

bool KSMWindowsHostServices::CloseWindow() {
    return window_ && PostMessageW(window_, WM_CLOSE, 0, 0) != FALSE;
}

bool KSMWindowsHostServices::ExitApp() {
    return window_ && PostMessageW(window_, WM_CLOSE, 0, 0) != FALSE;
}

void KSMWindowsHostServices::CloseDownloadHandles(
    const std::shared_ptr<DownloadState>& state
) {
    std::lock_guard lock(state->mutex);
    if (state->request) {
        WinHttpCloseHandle(state->request);
        state->request = nullptr;
    }
    if (state->connect) {
        WinHttpCloseHandle(state->connect);
        state->connect = nullptr;
    }
    if (state->session) {
        WinHttpCloseHandle(state->session);
        state->session = nullptr;
    }
}

void KSMWindowsHostServices::SetDownloadHandles(
    const std::shared_ptr<DownloadState>& state,
    HINTERNET session,
    HINTERNET connect,
    HINTERNET request
) {
    std::lock_guard lock(state->mutex);
    if (state->request) {
        WinHttpCloseHandle(state->request);
    }
    if (state->connect) {
        WinHttpCloseHandle(state->connect);
    }
    if (state->session) {
        WinHttpCloseHandle(state->session);
    }
    state->session = session;
    state->connect = connect;
    state->request = request;
}

bool KSMWindowsHostServices::IsDownloadCancelled(
    const std::shared_ptr<DownloadState>& state
) const {
    return state->cancelled.load();
}

std::optional<KSMHttpDownloadResult> KSMWindowsHostServices::Download(
    const std::string& url,
    const std::string& path,
    bool overwrite,
    const std::string& request_id
) {
    return DownloadInternal(url, path, overwrite, request_id, {}, {}, false);
}

std::optional<KSMHttpDownloadResult> KSMWindowsHostServices::DownloadTrusted(
    const std::string& url,
    const std::string& path,
    bool overwrite,
    const std::string& request_id,
    const std::vector<KSMHttpHeader>& headers,
    const std::vector<std::string>& allowed_hosts
) {
    return DownloadInternal(
        url,
        path,
        overwrite,
        request_id,
        headers,
        allowed_hosts,
        true
    );
}

std::optional<KSMHttpDownloadResult> KSMWindowsHostServices::DownloadInternal(
    const std::string& url,
    const std::string& path,
    bool overwrite,
    const std::string& request_id,
    const std::vector<KSMHttpHeader>& headers,
    const std::vector<std::string>& allowed_hosts,
    bool trusted
) {
    if (!file_system_) {
        throw KSMHostException(
            "NOT_SUPPORTED",
            "The download service is not configured."
        );
    }
    const auto host_allowed = [&](const std::string& candidate,
                                  const KSMUrlPolicy::ParsedUrl& parsed) {
        if (!trusted) {
            return KSMUrlPolicy::IsAllowedDownloadUrl(
                candidate,
                allowed_http_origins_
            );
        }
        const std::string host = LowerAscii(parsed.origin.host);
        for (const auto& entry : allowed_hosts) {
            const std::string suffix = LowerAscii(entry);
            if (host == suffix || host.ends_with("." + suffix)) {
                return true;
            }
        }
        return false;
    };
    std::wstring header_block;
    for (const auto& header : headers) {
        if (
            header.name.empty() ||
            header.name.find_first_of("\r\n") != std::string::npos ||
            header.value.find_first_of("\r\n") != std::string::npos
        ) {
            throw KSMHostException(
                "INVALID_ARGS",
                "The request headers are invalid."
            );
        }
        header_block += ToWide(
            header.name + ": " + header.value + "\r\n"
        );
    }
    const std::string key = request_id.empty()
        ? "anonymous-" + std::to_string(next_download_part.fetch_add(1))
        : request_id;
    auto state = std::make_shared<DownloadState>();
    {
        std::lock_guard lock(download_mutex_);
        if (downloads_.contains(key)) {
            throw KSMHostException(
                "BUSY",
                "A download with this request ID is already running."
            );
        }
        downloads_.emplace(key, state);
    }
    const auto release_reservation = [this, &key, &state]() {
        std::lock_guard lock(download_mutex_);
        const auto iterator = downloads_.find(key);
        if (iterator != downloads_.end() && iterator->second == state) {
            downloads_.erase(iterator);
        }
    };

    std::optional<std::filesystem::path> target;
    try {
#if defined(KASUMI_ENABLE_TEST_HOOKS)
        std::function<void()> test_gate;
        {
            std::lock_guard lock(download_test_gate_mutex_);
            test_gate = download_test_gate_;
        }
        if (test_gate) {
            test_gate();
        }
#endif
        const auto initial_url = KSMUrlPolicy::ParseHttpUrl(url, true);
        if (!initial_url) {
            throw KSMHostException("INVALID_ARGS", "url must use HTTPS.");
        }
        if (!host_allowed(url, *initial_url)) {
            throw KSMHostException(
                "PERMISSION_DENIED",
                "The URL origin is not allowlisted for downloads."
            );
        }
        if (!IsPublicHost(initial_url->origin.host)) {
            throw KSMHostException(
                "PERMISSION_DENIED",
                "The download host is not a public network address."
            );
        }

        target = file_system_->ResolveWritableFile(path);
        if (!target) {
            throw KSMHostException(
                "PERMISSION_DENIED",
                "path is outside the writable sandbox."
            );
        }
        if (IsDirectory(*target)) {
            throw KSMHostException("INVALID_ARGS", "path must name a file.");
        }
        if (std::filesystem::exists(*target) && !overwrite) {
            throw KSMHostException("IO_ERROR", "The target already exists.");
        }

        std::error_code directory_error;
        std::filesystem::create_directories(
            target->parent_path(),
            directory_error
        );
        if (directory_error) {
            throw KSMHostException(
                "IO_ERROR",
                "The target directory could not be created."
            );
        }
        target = file_system_->ResolveWritableFile(path);
        if (!target) {
            throw KSMHostException(
                "PERMISSION_DENIED",
                "path is outside the writable sandbox."
            );
        }
    } catch (...) {
        release_reservation();
        throw;
    }

    const std::filesystem::path part = target->parent_path() /
        (L"." + target->filename().wstring() + L"." +
            std::to_wstring(next_download_part.fetch_add(1)) + L".part");
    std::ofstream output(part, std::ios::binary | std::ios::trunc);
    if (!output) {
        {
            std::lock_guard lock(download_mutex_);
            downloads_.erase(key);
        }
        throw KSMHostException("IO_ERROR", "The temporary file could not be created.");
    }

    const auto cleanup = [this, &key, &part, &state]() {
        CloseDownloadHandles(state);
        {
            std::lock_guard lock(download_mutex_);
            const auto iterator = downloads_.find(key);
            if (iterator != downloads_.end() && iterator->second == state) {
                downloads_.erase(iterator);
            }
        }
        std::error_code error;
        std::filesystem::remove(part, error);
    };

    const auto deadline = std::chrono::steady_clock::now() +
        std::chrono::milliseconds(kDownloadTimeoutMs);
    std::string current_url = url;
    std::uint64_t total_bytes = 0;

    try {
        for (int redirects = 0; ; ++redirects) {
            if (IsDownloadCancelled(state)) {
                throw KSMHostException("CANCELLED", "The download was cancelled.");
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                throw KSMHostException("TIMEOUT", "The download timed out.");
            }

            const auto parsed = KSMUrlPolicy::ParseHttpUrl(current_url, true);
            if (!parsed) {
                throw KSMHostException("IO_ERROR", "The redirect target is invalid.");
            }
            if (!host_allowed(current_url, *parsed)) {
                throw KSMHostException(
                    "PERMISSION_DENIED",
                    "The redirect origin is not allowlisted for downloads."
                );
            }
            if (!IsPublicHost(parsed->origin.host)) {
                throw KSMHostException(
                    "PERMISSION_DENIED",
                    "The download host is not a public network address."
                );
            }
            HINTERNET session = WinHttpOpen(
                L"Kasumi/0.1",
                WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                WINHTTP_NO_PROXY_NAME,
                WINHTTP_NO_PROXY_BYPASS,
                0
            );
            if (!session) {
                throw KSMHostException(
                    "IO_ERROR",
                    HttpErrorText("Opening the HTTP session")
                );
            }
            if (!WinHttpSetTimeouts(
                session,
                kDownloadIoTimeoutMs,
                kDownloadIoTimeoutMs,
                kDownloadIoTimeoutMs,
                kDownloadIoTimeoutMs
            )) {
                SetDownloadHandles(state, session, nullptr, nullptr);
                throw KSMHostException(
                    "IO_ERROR",
                    HttpErrorText("Configuring HTTP timeouts")
                );
            }

            const std::wstring host = ToWide(parsed->origin.host);
            HINTERNET connect = WinHttpConnect(
                session,
                host.c_str(),
                static_cast<INTERNET_PORT>(parsed->origin.port),
                0
            );
            if (!connect) {
                SetDownloadHandles(state, session, nullptr, nullptr);
                throw KSMHostException(
                    "IO_ERROR",
                    HttpErrorText("Connecting to the server")
                );
            }

            const std::wstring request_path = ToWide(
                parsed->path + parsed->query
            );
            HINTERNET request = WinHttpOpenRequest(
                connect,
                L"GET",
                request_path.c_str(),
                nullptr,
                WINHTTP_NO_REFERER,
                WINHTTP_DEFAULT_ACCEPT_TYPES,
                WINHTTP_FLAG_SECURE
            );
            if (!request) {
                SetDownloadHandles(state, session, connect, nullptr);
                throw KSMHostException(
                    "IO_ERROR",
                    HttpErrorText("Opening the HTTP request")
                );
            }
            SetDownloadHandles(state, session, connect, request);
            if (IsDownloadCancelled(state)) {
                throw KSMHostException("CANCELLED", "The download was cancelled.");
            }

            DWORD disable_redirects = WINHTTP_DISABLE_REDIRECTS;
            if (!WinHttpSetOption(
                request,
                WINHTTP_OPTION_DISABLE_FEATURE,
                &disable_redirects,
                sizeof(disable_redirects)
            )) {
                throw KSMHostException(
                    "IO_ERROR",
                    HttpErrorText("Disabling automatic HTTP redirects")
                );
            }
            if (!WinHttpSendRequest(
                request,
                header_block.empty()
                    ? WINHTTP_NO_ADDITIONAL_HEADERS
                    : header_block.c_str(),
                header_block.empty()
                    ? 0
                    : static_cast<DWORD>(-1),
                WINHTTP_NO_REQUEST_DATA,
                0,
                0,
                0
            )) {
                if (IsDownloadCancelled(state)) {
                    throw KSMHostException("CANCELLED", "The download was cancelled.");
                }
                if (std::chrono::steady_clock::now() >= deadline) {
                    throw KSMHostException("TIMEOUT", "The download timed out.");
                }
                throw KSMHostException(
                    "IO_ERROR",
                    HttpErrorText("Sending the HTTP request")
                );
            }
            if (!WinHttpReceiveResponse(request, nullptr)) {
                if (IsDownloadCancelled(state)) {
                    throw KSMHostException("CANCELLED", "The download was cancelled.");
                }
                if (std::chrono::steady_clock::now() >= deadline) {
                    throw KSMHostException("TIMEOUT", "The download timed out.");
                }
                throw KSMHostException(
                    "IO_ERROR",
                    HttpErrorText("Receiving the HTTP response")
                );
            }

            DWORD status = 0;
            DWORD status_size = sizeof(status);
            if (!WinHttpQueryHeaders(
                request,
                WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX,
                &status,
                &status_size,
                WINHTTP_NO_HEADER_INDEX
            )) {
                throw KSMHostException(
                    "IO_ERROR",
                    HttpErrorText("Reading the HTTP status")
                );
            }

            if (status >= 300 && status < 400) {
                if (redirects >= kMaxRedirects) {
                    throw KSMHostException(
                        "IO_ERROR",
                        "The download exceeded the redirect limit."
                    );
                }
                const auto location = QueryRequestHeader(
                    request,
                    WINHTTP_QUERY_LOCATION
                );
                if (!location) {
                    throw KSMHostException(
                        "IO_ERROR",
                        "The redirect did not include a location."
                    );
                }
                const auto next = KSMUrlPolicy::ResolveHttpsRedirect(
                    current_url,
                    ToUtf8(*location)
                );
                if (!next) {
                    throw KSMHostException(
                        "IO_ERROR",
                        "The redirect did not use HTTPS."
                    );
                }
                const auto next_url = KSMUrlPolicy::ParseHttpUrl(*next, true);
                if (
                    !next_url ||
                    !host_allowed(*next, *next_url) ||
                    !IsPublicHost(next_url->origin.host)
                ) {
                    throw KSMHostException(
                        "PERMISSION_DENIED",
                        "The redirect target is not allowlisted for downloads."
                    );
                }
                CloseDownloadHandles(state);
                current_url = *next;
                continue;
            }
            if (status < 200 || status >= 300) {
                throw KSMHostException(
                    "IO_ERROR",
                    "The server returned HTTP " + std::to_string(status) + "."
                );
            }

            DWORD declared_length = 0;
            DWORD declared_size = sizeof(declared_length);
            if (WinHttpQueryHeaders(
                request,
                WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX,
                &declared_length,
                &declared_size,
                WINHTTP_NO_HEADER_INDEX
            ) && declared_length > kMaxDownloadBytes) {
                throw KSMHostException(
                    "IO_ERROR",
                    "The download exceeds the maximum size."
                );
            }

            std::vector<unsigned char> buffer(kDownloadBufferBytes);
            while (true) {
                if (IsDownloadCancelled(state)) {
                    throw KSMHostException("CANCELLED", "The download was cancelled.");
                }
                if (std::chrono::steady_clock::now() >= deadline) {
                    throw KSMHostException("TIMEOUT", "The download timed out.");
                }
                DWORD read = 0;
                if (!WinHttpReadData(
                    request,
                    buffer.data(),
                    static_cast<DWORD>(buffer.size()),
                    &read
                )) {
                    if (IsDownloadCancelled(state)) {
                        throw KSMHostException("CANCELLED", "The download was cancelled.");
                    }
                    if (std::chrono::steady_clock::now() >= deadline) {
                        throw KSMHostException("TIMEOUT", "The download timed out.");
                    }
                    throw KSMHostException(
                        "IO_ERROR",
                        HttpErrorText("Reading the HTTP response body")
                    );
                }
                if (read == 0) {
                    break;
                }
                total_bytes += read;
                if (total_bytes > kMaxDownloadBytes) {
                    throw KSMHostException(
                        "IO_ERROR",
                        "The download exceeds the maximum size."
                    );
                }
                output.write(
                    reinterpret_cast<const char*>(buffer.data()),
                    static_cast<std::streamsize>(read)
                );
                if (!output.good()) {
                    throw KSMHostException(
                        "IO_ERROR",
                        "The downloaded file could not be written."
                    );
                }
            }

            output.flush();
            if (!output.good()) {
                throw KSMHostException(
                    "IO_ERROR",
                    "The downloaded file could not be written."
                );
            }
            output.close();
            CloseDownloadHandles(state);

            if (std::filesystem::exists(*target) && !overwrite) {
                throw KSMHostException("IO_ERROR", "The target already exists.");
            }
            DWORD move_flags = MOVEFILE_WRITE_THROUGH;
            if (overwrite) {
                move_flags |= MOVEFILE_REPLACE_EXISTING;
            }
            if (!MoveFileExW(part.c_str(), target->c_str(), move_flags)) {
                throw KSMHostException(
                    "IO_ERROR",
                    "The downloaded file could not be committed."
                );
            }

            {
                std::lock_guard lock(download_mutex_);
                const auto iterator = downloads_.find(key);
                if (iterator != downloads_.end() && iterator->second == state) {
                    downloads_.erase(iterator);
                }
            }
            return KSMHttpDownloadResult{
                path,
                total_bytes
            };
        }
    } catch (...) {
        output.close();
        cleanup();
        throw;
    }
}

bool KSMWindowsHostServices::IsExternalUrlAllowed(
    const std::string& url
) const {
    return KSMUrlPolicy::IsAllowedExternalUrl(
        url,
        allowed_external_origins_
    );
}

bool KSMWindowsHostServices::IsHttpRequestUrlAllowed(
    const std::string& url
) const {
    return KSMUrlPolicy::IsAllowedDownloadUrl(url, allowed_http_origins_);
}

bool KSMWindowsHostServices::OpenExternal(const std::string& url) {
    if (!KSMUrlPolicy::IsAllowedExternalUrl(url, allowed_external_origins_)) {
        throw KSMHostException(
            "PERMISSION_DENIED",
            "The URL origin is not allowlisted."
        );
    }
    const std::wstring wide_url = ToWide(url);
    const HINSTANCE result = ShellExecuteW(
        window_,
        L"open",
        wide_url.c_str(),
        nullptr,
        nullptr,
        SW_SHOWNORMAL
    );
    return reinterpret_cast<INT_PTR>(result) > 32;
}

bool KSMWindowsHostServices::OpenPath(const std::string& path) {
    const std::wstring wide_path = ToWide(path);
    const HINSTANCE result = ShellExecuteW(
        window_,
        L"open",
        wide_path.c_str(),
        nullptr,
        nullptr,
        SW_SHOWNORMAL
    );
    return reinterpret_cast<INT_PTR>(result) > 32;
}

bool KSMWindowsHostServices::ShowInFolder(const std::string& path) {
    const std::wstring wide_path = ToWide(path);
    const HINSTANCE result = ShellExecuteW(
        window_,
        L"open",
        L"explorer.exe",
        (L"/select,\"" + wide_path + L"\"").c_str(),
        nullptr,
        SW_SHOWNORMAL
    );
    return reinterpret_cast<INT_PTR>(result) > 32;
}

bool KSMWindowsHostServices::IsPrimaryInstance() const {
    std::lock_guard lock(capability_mutex_);
    return single_instance_mutex_ == nullptr;
}

bool KSMWindowsHostServices::FocusMainWindow() {
    if (!window_) {
        return false;
    }
    bool focused = false;
    if (!RunOnWindowUiThread([this, &focused] {
            if (IsIconic(window_)) {
                ShowWindow(window_, SW_RESTORE);
            }
            focused = SetForegroundWindow(window_) != FALSE;
        })) {
        return false;
    }
    return focused;
}

bool KSMWindowsHostServices::ConfigureTray(const KSMTrayConfig& config) {
    if (!window_) {
        return false;
    }
    NOTIFYICONDATAW icon{};
    icon.cbSize = sizeof(icon);
    icon.hWnd = window_;
    icon.uID = 1;
    icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    icon.uCallbackMessage = kTrayCallbackMessage;
    icon.hIcon = LoadTrayIcon();
    const std::wstring tooltip = config.tooltip
        ? ToWide(*config.tooltip)
        : L"Kasumi";
    wcsncpy_s(icon.szTip, tooltip.c_str(), _TRUNCATE);
    {
        std::lock_guard lock(capability_mutex_);
        tray_items_ = config.items;
        if (tray_visible_) {
            Shell_NotifyIconW(NIM_DELETE, &icon);
        }
        tray_visible_ = Shell_NotifyIconW(NIM_ADD, &icon) != FALSE;
        if (tray_visible_) {
            return true;
        }
        tray_items_.clear();
        return false;
    }
}

bool KSMWindowsHostServices::TrayShow() {
    if (!window_) {
        return false;
    }
    NOTIFYICONDATAW icon{};
    icon.cbSize = sizeof(icon);
    icon.hWnd = window_;
    icon.uID = 1;
    icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    icon.uCallbackMessage = kTrayCallbackMessage;
    icon.hIcon = LoadTrayIcon();
    wcscpy_s(icon.szTip, L"Kasumi");
    std::lock_guard lock(capability_mutex_);
    if (tray_visible_) {
        return true;
    }
    tray_visible_ = Shell_NotifyIconW(NIM_ADD, &icon) != FALSE;
    return tray_visible_;
}

bool KSMWindowsHostServices::TrayHide() {
    if (!window_) {
        return false;
    }
    NOTIFYICONDATAW icon{};
    icon.cbSize = sizeof(icon);
    icon.hWnd = window_;
    icon.uID = 1;
    std::lock_guard lock(capability_mutex_);
    if (!tray_visible_) {
        return false;
    }
    tray_visible_ = !Shell_NotifyIconW(NIM_DELETE, &icon);
    return !tray_visible_;
}

bool KSMWindowsHostServices::RegisterGlobalShortcut(
    const std::string& shortcut
) {
    const auto parsed = ParseHotkey(shortcut);
    if (!parsed || !window_) {
        return false;
    }
    std::function<bool(std::function<void()>)> runner;
    {
        std::lock_guard lock(capability_mutex_);
        if (hotkeys_.contains(shortcut)) {
            return true;
        }
        runner = ui_thread_runner_;
    }
    if (!runner) {
        return false;
    }
    bool registered = false;
    if (!runner([this, shortcut, parsed, &registered] {
            std::lock_guard lock(capability_mutex_);
            registered = RegisterGlobalShortcutOnUiThread(
                shortcut,
                *parsed
            );
        })) {
        return false;
    }
    return registered;
}

bool KSMWindowsHostServices::RegisterGlobalShortcutOnUiThread(
    const std::string& shortcut,
    const std::pair<UINT, UINT>& parsed
) {
    if (hotkeys_.contains(shortcut)) {
        return true;
    }
    const HWND hotkey_target = ResolveHotkeyTargetWindow(window_);
    if (!hotkey_target) {
        return false;
    }
    static std::atomic<UINT> next_hotkey_id{kFirstHotkeyId};
    const UINT hotkey_id = next_hotkey_id.fetch_add(1);
    if (hotkey_id > kLastHotkeyId) {
        return false;
    }
    if (!RegisterHotKey(
            hotkey_target,
            static_cast<int>(hotkey_id),
            parsed.first | MOD_NOREPEAT,
            parsed.second
        )) {
        return false;
    }
    hotkeys_.insert(shortcut);
    hotkey_ids_[hotkey_id] = shortcut;
    return true;
}

bool KSMWindowsHostServices::UnregisterGlobalShortcut(
    const std::string& shortcut
) {
    std::function<bool(std::function<void()>)> runner;
    {
        std::lock_guard lock(capability_mutex_);
        runner = ui_thread_runner_;
    }
    if (!runner) {
        return false;
    }
    bool unregistered = false;
    if (!runner([this, shortcut, &unregistered] {
            std::lock_guard lock(capability_mutex_);
            unregistered = UnregisterGlobalShortcutOnUiThread(shortcut);
        })) {
        return false;
    }
    return unregistered;
}

bool KSMWindowsHostServices::UnregisterGlobalShortcutOnUiThread(
    const std::string& shortcut
) {
    const auto iterator = std::find_if(
        hotkey_ids_.begin(),
        hotkey_ids_.end(),
        [&shortcut](const auto& entry) {
            return entry.second == shortcut;
        }
    );
    if (iterator == hotkey_ids_.end() ||
        !ResolveHotkeyTargetWindow(window_) ||
        !UnregisterHotKey(
            ResolveHotkeyTargetWindow(window_),
            iterator->first
        )) {
        return false;
    }
    hotkey_ids_.erase(iterator);
    hotkeys_.erase(shortcut);
    return true;
}

void KSMWindowsHostServices::UnregisterAllHotkeysOnUiThread() {
    const HWND hotkey_target = ResolveHotkeyTargetWindow(window_);
    for (const auto& [hotkey_id, shortcut] : hotkey_ids_) {
        (void)shortcut;
        if (hotkey_target) {
            UnregisterHotKey(hotkey_target, hotkey_id);
        }
    }
    hotkey_ids_.clear();
    hotkeys_.clear();
}

bool KSMWindowsHostServices::InstallUpdate(
    const std::string& package_path,
    const std::string& expected_hash,
    const std::string& signature,
    const std::string& request_id
) {
    (void)expected_hash;
    (void)signature;
    (void)request_id;
    const auto resolved = file_system_
        ? file_system_->ResolveReadableFile(package_path)
        : std::nullopt;
    const auto picked = resolved
        ? std::nullopt
        : ResolvePicked(package_path);
    const auto target = resolved ? resolved : picked;
    if (!target || !std::filesystem::is_regular_file(*target)) {
        return false;
    }
    const HINSTANCE result = ShellExecuteW(
        window_,
        L"open",
        target->c_str(),
        nullptr,
        target->parent_path().c_str(),
        SW_SHOWNORMAL
    );
    return reinterpret_cast<std::intptr_t>(result) > 32;
}

std::optional<std::string>
KSMWindowsHostServices::TakePendingDeepLink() {
    std::lock_guard lock(capability_mutex_);
    if (pending_deep_links_.empty()) {
        return std::nullopt;
    }
    const std::string value = pending_deep_links_.front();
    pending_deep_links_.pop_front();
    return value;
}

bool KSMWindowsHostServices::OpenDevtools(bool enabled) {
    if (!window_) {
        return false;
    }
    std::function<bool(bool)> handler;
    {
        std::lock_guard lock(capability_mutex_);
        devtools_open_ = enabled;
        handler = devtools_handler_;
    }
    if (!handler) {
        return false;
    }
    return handler(enabled);
}

void KSMWindowsHostServices::SetDevtoolsHandler(
    std::function<bool(bool)> handler
) {
    std::lock_guard lock(capability_mutex_);
    devtools_handler_ = std::move(handler);
}

bool KSMWindowsHostServices::DispatchSystemMessage(
    unsigned int message,
    std::uintptr_t wparam
) {
    if (message == WM_HOTKEY) {
        std::string shortcut;
        {
            std::lock_guard lock(capability_mutex_);
            const auto iterator = hotkey_ids_.find(static_cast<int>(wparam));
            if (iterator != hotkey_ids_.end()) {
                shortcut = iterator->second;
            }
        }
        if (!shortcut.empty()) {
            DispatchCapabilityEvent(
                "globalShortcut.triggered",
                nlohmann::json{{"shortcut", shortcut}}.dump()
            );
            return true;
        }
    }
    if (message == kTrayCallbackMessage) {
        const UINT event = LOWORD(static_cast<DWORD>(wparam));
        if (event == WM_LBUTTONUP || event == WM_RBUTTONUP) {
            DispatchCapabilityEvent(
                "tray.click",
                nlohmann::json{{"button", event == WM_LBUTTONUP
                    ? "left"
                    : "right"}}.dump()
            );
            return true;
        }
    }
    return false;
}

std::optional<std::vector<KSMAudioDevice>>
KSMWindowsHostServices::AudioDevices() const {
    std::vector<KSMAudioDevice> devices;
    devices.push_back(KSMAudioDevice{"default", "系统默认输出", true});
    const UINT count = waveOutGetNumDevs();
    for (UINT index = 0; index < count; ++index) {
        WAVEOUTCAPSW caps{};
        if (waveOutGetDevCapsW(
                static_cast<UINT_PTR>(index),
                &caps,
                sizeof(caps)
            ) != MMSYSERR_NOERROR) {
            continue;
        }
        std::string name = ToUtf8(std::wstring(caps.szPname));
        if (name.empty()) {
            name = "输出设备 " + std::to_string(index + 1);
        }
        devices.push_back(KSMAudioDevice{
            "waveout-" + std::to_string(index),
            name,
            false
        });
    }
    return devices;
}

bool KSMWindowsHostServices::SetAudioDevice(const std::string& id) {
    if (id.empty()) {
        return false;
    }
    const auto devices = AudioDevices();
    if (!devices) {
        return false;
    }
    const bool known = std::any_of(
        devices->begin(),
        devices->end(),
        [&id](const KSMAudioDevice& device) {
            return device.id == id;
        }
    );
    if (!known) {
        return false;
    }
    // MCI 播放始终跟随系统默认输出，这里只记录偏好供状态查询回显
    std::lock_guard lock(audio_mutex_);
    audio_device_id_ = id;
    return true;
}

bool KSMWindowsHostServices::SetExclusiveAudioOutput(bool exclusive) {
    (void)exclusive;
    return false;
}

bool KSMWindowsHostServices::SetAudioEqualizer(
    const std::vector<double>& gains
) {
    (void)gains;
    return false;
}

bool KSMWindowsHostServices::SetAudioSpeed(double speed) {
    if (!std::isfinite(speed) || speed < 0.25 || speed > 4.0) {
        throw KSMHostException(
            "INVALID_ARGS",
            "speed must be between 0.25 and 4."
        );
    }
    std::lock_guard lock(audio_mutex_);
    audio_speed_ = speed;
    return !audio_loaded_ || MciCommand(
        L"set kasumi_audio speed " +
        std::to_wstring(static_cast<long long>(speed * 1000.0))
    );
}

bool KSMWindowsHostServices::SetAudioVolume(double volume) {
    if (!std::isfinite(volume) || volume < 0.0 || volume > 1.0) {
        throw KSMHostException(
            "INVALID_ARGS",
            "volume must be between 0 and 1."
        );
    }
    std::lock_guard lock(audio_mutex_);
    audio_volume_ = volume;
    return !audio_loaded_ || MciCommand(
        L"setaudio kasumi_audio volume to " +
        std::to_wstring(static_cast<long long>(volume * 1000.0))
    );
}

std::optional<KSMAudioProbe> KSMWindowsHostServices::ProbeAudio(
    const std::string& path
) {
    const auto probe = ProbeMedia(path);
    if (!probe) {
        return std::nullopt;
    }
    KSMAudioProbe result;
    result.duration_ms = probe->duration_ms;
    result.codec = probe->format;
    return result;
}

bool KSMWindowsHostServices::LoadAudio(const std::string& path) {
    const auto resolved = ResolveScopeFile(path);
    if (!resolved || !std::filesystem::is_regular_file(*resolved)) {
        throw KSMHostException(
            "NOT_FOUND",
            "The audio source does not exist."
        );
    }
    const auto wide_path = resolved->wstring();
    if (wide_path.find(L'"') != std::wstring::npos) {
        throw KSMHostException(
            "INVALID_ARGS",
            "The audio source contains an invalid quote."
        );
    }
    std::lock_guard lock(audio_mutex_);
    MciCommand(L"close kasumi_audio");
    if (!MciCommand(
            L"open \"" + wide_path +
            L"\" type mpegvideo alias kasumi_audio"
        )) {
        audio_loaded_ = false;
        audio_source_.clear();
        audio_duration_ms_.reset();
        throw KSMHostException(
            "MEDIA_UNSUPPORTED",
            "The audio source could not be opened."
        );
    }
    audio_source_ = path;
    audio_duration_ms_ = MciStatusMilliseconds(L"length");
    audio_loaded_ = true;
    audio_playing_ = false;
    MciCommand(
        L"setaudio kasumi_audio volume to " +
        std::to_wstring(static_cast<long long>(audio_volume_ * 1000.0))
    );
    MciCommand(
        L"set kasumi_audio speed " +
        std::to_wstring(static_cast<long long>(audio_speed_ * 1000.0))
    );
    return true;
}

bool KSMWindowsHostServices::SetAudioPlayback(bool playing) {
    std::lock_guard lock(audio_mutex_);
    if (!audio_loaded_) {
        return false;
    }
    const bool updated = playing
        ? MciCommand(L"play kasumi_audio")
        : MciCommand(L"pause kasumi_audio");
    if (updated) {
        audio_playing_ = playing;
    }
    return updated;
}

bool KSMWindowsHostServices::SeekAudio(std::int64_t position_ms) {
    if (position_ms < 0) {
        throw KSMHostException(
            "INVALID_ARGS",
            "positionMs must be non-negative."
        );
    }
    std::lock_guard lock(audio_mutex_);
    if (!audio_loaded_) {
        return false;
    }
    const bool updated = MciCommand(
        L"seek kasumi_audio to " + std::to_wstring(position_ms)
    );
    if (updated && audio_playing_) {
        MciCommand(L"play kasumi_audio");
    }
    return updated;
}

std::optional<KSMAudioState> KSMWindowsHostServices::GetAudioState() const {
    std::lock_guard lock(audio_mutex_);
    KSMAudioState state;
    state.playing = audio_playing_;
    state.playback = audio_loaded_
        ? (audio_playing_ ? "playing" : "paused")
        : "idle";
    state.position_ms = audio_loaded_
        ? MciStatusMilliseconds(L"position").value_or(0)
        : 0;
    state.duration_ms = audio_duration_ms_;
    state.volume = audio_volume_;
    state.speed = audio_speed_;
    state.output_mode = "shared";
    state.device_id = audio_device_id_;
    state.source = audio_source_.empty()
        ? std::nullopt
        : std::optional<std::string>(audio_source_);
    return state;
}

bool KSMWindowsHostServices::UpdateMediaSession(
    const KSMMediaSessionMetadata& metadata
) {
    std::lock_guard lock(audio_mutex_);
    if (!audio_loaded_) {
        return false;
    }
    if (metadata.position_ms) {
        const bool updated = MciCommand(
            L"seek kasumi_audio to " +
            std::to_wstring(std::max<std::int64_t>(0, *metadata.position_ms))
        );
        if (!updated) {
            return false;
        }
    }
    if (metadata.state == "playing") {
        if (!MciCommand(L"play kasumi_audio")) {
            return false;
        }
        audio_playing_ = true;
    } else if (metadata.state == "paused") {
        const bool updated = MciCommand(L"pause kasumi_audio");
        audio_playing_ = false;
        if (!updated) {
            return false;
        }
    } else if (metadata.state == "stopped") {
        const bool updated = MciCommand(L"stop kasumi_audio");
        audio_playing_ = false;
        if (!updated) {
            return false;
        }
        if (!MciCommand(L"seek kasumi_audio to 0")) {
            return false;
        }
    }
    return true;
}

bool KSMWindowsHostServices::ClearMediaSession() {
    std::lock_guard lock(audio_mutex_);
    if (!audio_loaded_) {
        return true;
    }
    audio_playing_ = false;
    return MciCommand(L"pause kasumi_audio");
}

std::optional<std::string> KSMWindowsHostServices::CreateWindowInstance(
    const std::string& route,
    const KSMWindowState& state
) {
    if (!window_registry_) {
        return std::nullopt;
    }
    return window_registry_->Create(route, state);
}

bool KSMWindowsHostServices::ShowWindowById(
    const std::string& window_id,
    bool visible
) {
    HWND target = window_;
    if (!window_id.empty()) {
        if (!window_registry_) {
            return false;
        }
        const auto entry = window_registry_->Find(window_id);
        if (!entry || !IsWindow(entry->window)) {
            return false;
        }
        target = entry->window;
    }
    if (!target) {
        return false;
    }
    static constexpr wchar_t kDesiredVisibleProperty[] =
        L"KSM.DesiredVisible";
    SetPropW(
        target,
        kDesiredVisibleProperty,
        reinterpret_cast<HANDLE>(
            static_cast<std::intptr_t>(visible ? 1 : 2)
        )
    );
    return ShowWindow(target, visible ? SW_SHOW : SW_HIDE) != FALSE;
}

bool KSMWindowsHostServices::SetWindowPosition(
    const std::string& window_id,
    int x,
    int y
) {
    HWND target = window_;
    if (!window_id.empty()) {
        if (!window_registry_) {
            return false;
        }
        const auto entry = window_registry_->Find(window_id);
        if (!entry || !IsWindow(entry->window)) {
            return false;
        }
        target = entry->window;
    }
    if (!target) {
        return false;
    }
    return SetWindowPos(
        target,
        nullptr,
        x,
        y,
        0,
        0,
        SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE
    ) != FALSE;
}

bool KSMWindowsHostServices::SetWindowAlwaysOnTop(
    const std::string& window_id,
    bool enabled
) {
    HWND target = window_;
    if (!window_id.empty()) {
        if (!window_registry_) {
            return false;
        }
        const auto entry = window_registry_->Find(window_id);
        if (!entry || !IsWindow(entry->window)) {
            return false;
        }
        target = entry->window;
    }
    if (!target) {
        return false;
    }
    return SetWindowPos(
        target,
        enabled ? HWND_TOPMOST : HWND_NOTOPMOST,
        0,
        0,
        0,
        0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE
    ) != FALSE;
}

bool KSMWindowsHostServices::SetWindowTransparent(
    const std::string& window_id,
    bool enabled
) {
    HWND target = window_;
    if (!window_id.empty()) {
        if (!window_registry_) {
            return false;
        }
        const auto entry = window_registry_->Find(window_id);
        if (!entry || !IsWindow(entry->window)) {
            return false;
        }
        target = entry->window;
    }
    if (!target) {
        return false;
    }
    LONG style = GetWindowLongW(target, GWL_EXSTYLE);
    if (enabled) {
        style |= WS_EX_LAYERED;
        SetWindowLongW(target, GWL_EXSTYLE, style);
        return SetLayeredWindowAttributes(target, 0, 255, LWA_ALPHA)
            != FALSE;
    }
    style &= ~WS_EX_LAYERED;
    SetWindowLongW(target, GWL_EXSTYLE, style);
    return SetWindowPos(
        target,
        nullptr,
        0,
        0,
        0,
        0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
            SWP_NOACTIVATE | SWP_FRAMECHANGED
    ) != FALSE;
}

bool KSMWindowsHostServices::StartWindowDrag(const std::string& window_id) {
    HWND target = window_;
    if (!window_id.empty()) {
        if (!window_registry_) {
            return false;
        }
        const auto entry = window_registry_->Find(window_id);
        if (!entry || !IsWindow(entry->window)) {
            return false;
        }
        target = entry->window;
    }
    if (!target) {
        return false;
    }
    return KSMWindowFrame::StartDrag(target);
}

bool KSMWindowsHostServices::StartWindowResize(
    const std::string& window_id,
    const std::string& direction
) {
    HWND target = window_;
    if (!window_id.empty()) {
        if (!window_registry_) {
            return false;
        }
        const auto entry = window_registry_->Find(window_id);
        if (!entry || !IsWindow(entry->window)) {
            return false;
        }
        target = entry->window;
    }
    if (!target) {
        return false;
    }

    KSMWindowResizeDirection parsed;
    if (direction == "top") {
        parsed = KSMWindowResizeDirection::Top;
    } else if (direction == "bottom") {
        parsed = KSMWindowResizeDirection::Bottom;
    } else if (direction == "left") {
        parsed = KSMWindowResizeDirection::Left;
    } else if (direction == "right") {
        parsed = KSMWindowResizeDirection::Right;
    } else if (direction == "topLeft") {
        parsed = KSMWindowResizeDirection::TopLeft;
    } else if (direction == "topRight") {
        parsed = KSMWindowResizeDirection::TopRight;
    } else if (direction == "bottomLeft") {
        parsed = KSMWindowResizeDirection::BottomLeft;
    } else if (direction == "bottomRight") {
        parsed = KSMWindowResizeDirection::BottomRight;
    } else {
        return false;
    }
    return KSMWindowFrame::StartResize(target, parsed);
}

std::optional<KSMWindowState> KSMWindowsHostServices::GetWindowState(
    const std::string& window_id
) const {
    HWND target = window_;
    if (!window_id.empty()) {
        if (!window_registry_) {
            return std::nullopt;
        }
        const auto entry = window_registry_->Find(window_id);
        if (!entry || !IsWindow(entry->window)) {
            return std::nullopt;
        }
        target = entry->window;
    }
    if (!target) {
        return std::nullopt;
    }
    RECT rect{};
    if (!GetWindowRect(target, &rect)) {
        return std::nullopt;
    }
    const LONG style = GetWindowLongW(target, GWL_EXSTYLE);
    KSMWindowState state;
    state.visible = IsWindowVisible(target) != FALSE;
    state.always_on_top = (style & WS_EX_TOPMOST) != 0;
    state.transparent = (style & WS_EX_LAYERED) != 0;
    state.maximized =
        IsZoomed(target) != FALSE ||
        (GetWindowLongW(target, GWL_STYLE) & WS_MAXIMIZE) != 0;
    state.x = rect.left;
    state.y = rect.top;
    state.width = rect.right - rect.left;
    state.height = rect.bottom - rect.top;
    state.resizable = (GetWindowLongW(target, GWL_STYLE) & WS_THICKFRAME) != 0;
    state.decorations = !KSMWindowFrame::IsFrameless(target);
    state.skip_taskbar = (style & WS_EX_TOOLWINDOW) != 0;
    return state;
}

bool KSMWindowsHostServices::EmitWindowEvent(
    const std::string& window_id,
    const std::string& event,
    const std::string& payload
) {
    if (
        !window_id.empty() &&
        window_registry_ &&
        window_registry_->Emit(window_id, event, payload)
    ) {
        return true;
    }
    DispatchCapabilityEvent(event, payload);
    std::lock_guard lock(capability_mutex_);
    return static_cast<bool>(event_dispatcher_);
}

bool KSMWindowsHostServices::CheckUpdate(
    bool& available,
    std::string& version
) {
    available = false;
    version.clear();
    return true;
}

bool KSMWindowsHostServices::DownloadUpdate(const std::string& version) {
    (void)version;
    return false;
}

bool KSMWindowsHostServices::SetWindowSize(const KSMWindowSize& size) {
    if (!window_) {
        return false;
    }
    if (
        IsIconic(window_) ||
        IsZoomed(window_) ||
        IsFullscreenWindow(window_)
    ) {
        throw KSMHostException(
            "NOT_SUPPORTED",
            "The window cannot be resized in its current state."
        );
    }
    if (
        size.width < kMinWindowWidth ||
        size.height < kMinWindowHeight
    ) {
        throw KSMHostException(
            "INVALID_ARGS",
            "width must be at least 320 and height at least 240."
        );
    }

    UINT dpi = GetDpiForWindow(window_);
    if (dpi == 0) {
        dpi = GetDpiForSystem();
    }
    if (dpi == 0) {
        dpi = 96;
    }
    int width = MulDiv(size.width, static_cast<int>(dpi), 96);
    int height = MulDiv(size.height, static_cast<int>(dpi), 96);

    const HMONITOR monitor = MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) {
        return false;
    }
    const int work_width = info.rcWork.right - info.rcWork.left;
    const int work_height = info.rcWork.bottom - info.rcWork.top;
    if (work_width < kMinWindowWidth || work_height < kMinWindowHeight) {
        return false;
    }
    width = std::clamp(width, kMinWindowWidth, work_width);
    height = std::clamp(height, kMinWindowHeight, work_height);

    RECT current{};
    if (!GetWindowRect(window_, &current)) {
        return false;
    }
    const int x = std::clamp(
        static_cast<int>(current.left),
        static_cast<int>(info.rcWork.left),
        static_cast<int>(info.rcWork.right) - width
    );
    const int y = std::clamp(
        static_cast<int>(current.top),
        static_cast<int>(info.rcWork.top),
        static_cast<int>(info.rcWork.bottom) - height
    );
    return SetWindowPos(
        window_,
        nullptr,
        x,
        y,
        width,
        height,
        SWP_NOZORDER | SWP_NOACTIVATE
    ) != FALSE;
}

std::optional<KSMDeviceInfo> KSMWindowsHostServices::GetDeviceInfo() const {
    return std::nullopt;
}

std::optional<KSMOperatingSystemInfo>
KSMWindowsHostServices::GetOperatingSystemInfo() const {
    RTL_OSVERSIONINFOW version_info{};
    version_info.dwOSVersionInfoSize = sizeof(version_info);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) {
        return std::nullopt;
    }
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    const auto rtl_get_version = reinterpret_cast<RtlGetVersionFn>(
        GetProcAddress(ntdll, "RtlGetVersion")
    );
    if (!rtl_get_version || rtl_get_version(&version_info) != 0) {
        return std::nullopt;
    }

    SYSTEM_INFO system_info{};
    GetNativeSystemInfo(&system_info);
    std::string architecture = "unknown";
    switch (system_info.wProcessorArchitecture) {
    case PROCESSOR_ARCHITECTURE_AMD64:
        architecture = "x86_64";
        break;
    case PROCESSOR_ARCHITECTURE_ARM64:
        architecture = "arm64";
        break;
    case PROCESSOR_ARCHITECTURE_ARM:
        architecture = "arm";
        break;
    case PROCESSOR_ARCHITECTURE_INTEL:
        architecture = "x86";
        break;
    default:
        break;
    }

    wchar_t locale[LOCALE_NAME_MAX_LENGTH]{};
    if (GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH) == 0) {
        return std::nullopt;
    }

    DYNAMIC_TIME_ZONE_INFORMATION timezone{};
    std::string timezone_id;
    if (GetDynamicTimeZoneInformation(&timezone) != TIME_ZONE_ID_INVALID) {
        timezone_id = ToUtf8(timezone.TimeZoneKeyName);
        if (timezone_id.empty()) {
            timezone_id = ToUtf8(timezone.StandardName);
        }
    }
    if (timezone_id.empty()) {
        timezone_id = "UTC";
    }

    return KSMOperatingSystemInfo{
        "windows",
        architecture,
        std::to_string(version_info.dwMajorVersion) + "." +
            std::to_string(version_info.dwMinorVersion) + "." +
            std::to_string(version_info.dwBuildNumber),
        ToUtf8(locale),
        timezone_id,
        false,
        std::nullopt,
        std::nullopt
    };
}

bool KSMWindowsHostServices::WriteLog(
    const std::string& level,
    const std::string& target,
    const std::string& message
) {
    const std::string line =
        "[" + level + "] [" +
        (target.empty() ? std::string("kasumi") : target) +
        "] " + message + "\n";
    OutputDebugStringW(ToWide(line).c_str());
    return true;
}

void KSMWindowsHostServices::CancelRequest(const std::string& request_id) {
    KSMHostServices::CancelRequest(request_id);
    std::shared_ptr<DownloadState> state;
    {
        std::lock_guard lock(download_mutex_);
        const auto iterator = downloads_.find(request_id);
        if (iterator != downloads_.end()) {
            state = iterator->second;
        }
    }
    if (!state) {
        return;
    }
    state->cancelled.store(true);
    CloseDownloadHandles(state);
    std::shared_ptr<TransferState> transfer;
    {
        std::lock_guard lock(capability_mutex_);
        const auto iterator = transfers_.find(request_id);
        if (iterator != transfers_.end()) {
            transfer = iterator->second;
        }
    }
    if (transfer) {
        transfer->cancelled.store(true);
        CloseTransferHandles(transfer);
    }
}

void KSMWindowsHostServices::CancelRequestWithScope(
    const std::string& request_id
) {
    CancelRequest(request_id);
}
