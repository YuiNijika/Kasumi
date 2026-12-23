#include "ksm_crpc_plugin.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "../platform/ksm_host_services.h"

namespace {

using Json = nlohmann::json;

constexpr char kBase64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr std::size_t kNonceSize = 12;
constexpr std::size_t kTagSize = 16;
constexpr std::size_t kKeySize = 32;
constexpr char kAad[] = "kasumi-crpc-v1";

KSMCRpcOptions g_options;

std::string EncodeBase64(const std::uint8_t* data, std::size_t size) {
    std::string output;
    output.reserve(((size + 2) / 3) * 4);
    for (std::size_t index = 0; index < size; index += 3) {
        const std::uint32_t first = data[index];
        const std::uint32_t second =
            index + 1 < size ? data[index + 1] : 0;
        const std::uint32_t third =
            index + 2 < size ? data[index + 2] : 0;
        const std::uint32_t value =
            (first << 16) | (second << 8) | third;
        output.push_back(kBase64[(value >> 18) & 0x3F]);
        output.push_back(kBase64[(value >> 12) & 0x3F]);
        output.push_back(
            index + 1 < size ? kBase64[(value >> 6) & 0x3F] : '='
        );
        output.push_back(index + 2 < size ? kBase64[value & 0x3F] : '=');
    }
    return output;
}

std::optional<std::vector<std::uint8_t>> DecodeBase64(const std::string& text) {
    if (text.empty() || text.size() % 4 != 0) {
        return std::nullopt;
    }
    std::array<int, 256> table{};
    table.fill(-1);
    for (int index = 0; index < 64; ++index) {
        table[static_cast<unsigned char>(kBase64[index])] = index;
    }
    std::vector<std::uint8_t> output;
    output.reserve(text.size() / 4 * 3);
    for (std::size_t index = 0; index < text.size(); index += 4) {
        const char c0 = text[index];
        const char c1 = text[index + 1];
        const char c2 = text[index + 2];
        const char c3 = text[index + 3];
        if (
            table[static_cast<unsigned char>(c0)] < 0 ||
            table[static_cast<unsigned char>(c1)] < 0
        ) {
            return std::nullopt;
        }
        const bool pad2 = c2 == '=';
        const bool pad3 = c3 == '=';
        if ((pad2 && !pad3) || (!pad2 && table[static_cast<unsigned char>(c2)] < 0)) {
            return std::nullopt;
        }
        if (!pad3 && table[static_cast<unsigned char>(c3)] < 0) {
            return std::nullopt;
        }
        const std::uint32_t v0 = table[static_cast<unsigned char>(c0)];
        const std::uint32_t v1 = table[static_cast<unsigned char>(c1)];
        const std::uint32_t v2 =
            pad2 ? 0 : table[static_cast<unsigned char>(c2)];
        const std::uint32_t v3 =
            pad3 ? 0 : table[static_cast<unsigned char>(c3)];
        const std::uint32_t value = (v0 << 18) | (v1 << 12) | (v2 << 6) | v3;
        output.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFF));
        if (!pad2) {
            output.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
        }
        if (!pad3) {
            output.push_back(static_cast<std::uint8_t>(value & 0xFF));
        }
    }
    return output;
}

void CheckNtStatus(NTSTATUS status, const char* message) {
    if (status < 0) {
        throw KSMHostException("IO_ERROR", message);
    }
}

class AesGcmKey {
public:
    explicit AesGcmKey(const std::string& base64_key) {
        const auto decoded = DecodeBase64(base64_key);
        if (!decoded || decoded->size() != kKeySize) {
            throw KSMHostException(
                "INVALID_ARGS",
                "windows.cRPC.key must be a base64 encoded 32-byte AES-256 key."
            );
        }
        CheckNtStatus(
            BCryptOpenAlgorithmProvider(
                &algorithm_,
                BCRYPT_AES_ALGORITHM,
                nullptr,
                0
            ),
            "The AES provider could not be opened."
        );
        CheckNtStatus(
            BCryptSetProperty(
                algorithm_,
                BCRYPT_CHAINING_MODE,
                reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                sizeof(BCRYPT_CHAIN_MODE_GCM),
                0
            ),
            "AES-GCM mode could not be enabled."
        );
        BCRYPT_KEY_DATA_BLOB_HEADER header{};
        header.dwMagic = BCRYPT_KEY_DATA_BLOB_MAGIC;
        header.dwVersion = BCRYPT_KEY_DATA_BLOB_VERSION1;
        header.cbKeyData = static_cast<ULONG>(kKeySize);
        std::vector<std::uint8_t> blob(sizeof(header) + kKeySize);
        std::memcpy(blob.data(), &header, sizeof(header));
        std::memcpy(blob.data() + sizeof(header), decoded->data(), kKeySize);
        CheckNtStatus(
            BCryptImportKey(
                algorithm_,
                nullptr,
                BCRYPT_KEY_DATA_BLOB,
                &key_,
                nullptr,
                0,
                blob.data(),
                static_cast<ULONG>(blob.size()),
                0
            ),
            "The AES key could not be imported."
        );
    }

    ~AesGcmKey() {
        if (key_ != nullptr) {
            BCryptDestroyKey(key_);
        }
        if (algorithm_ != nullptr) {
            BCryptCloseAlgorithmProvider(algorithm_, 0);
        }
    }

    AesGcmKey(const AesGcmKey&) = delete;
    AesGcmKey& operator=(const AesGcmKey&) = delete;

    Json EncryptEnvelope(const std::string& plaintext) const {
        std::array<std::uint8_t, kNonceSize> nonce{};
        CheckNtStatus(
            BCryptGenRandom(
                nullptr,
                nonce.data(),
                static_cast<ULONG>(nonce.size()),
                BCRYPT_USE_SYSTEM_PREFERRED_RNG
            ),
            "A random nonce could not be generated."
        );
        std::vector<std::uint8_t> ciphertext(plaintext.size());
        std::array<std::uint8_t, kTagSize> tag{};
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = nonce.data();
        info.cbNonce = static_cast<ULONG>(nonce.size());
        info.pbAuthData = reinterpret_cast<PUCHAR>(const_cast<char*>(kAad));
        info.cbAuthData = static_cast<ULONG>(sizeof(kAad) - 1);
        info.pbTag = tag.data();
        info.cbTag = static_cast<ULONG>(tag.size());
        ULONG written = 0;
        CheckNtStatus(
            BCryptEncrypt(
                key_,
                reinterpret_cast<PUCHAR>(const_cast<char*>(plaintext.data())),
                static_cast<ULONG>(plaintext.size()),
                &info,
                nullptr,
                0,
                ciphertext.empty() ? nullptr : ciphertext.data(),
                static_cast<ULONG>(ciphertext.size()),
                &written,
                0
            ),
            "The cRPC request could not be encrypted."
        );
        std::vector<std::uint8_t> combined;
        combined.reserve(written + tag.size());
        combined.insert(
            combined.end(),
            ciphertext.begin(),
            ciphertext.begin() + static_cast<std::ptrdiff_t>(written)
        );
        combined.insert(combined.end(), tag.begin(), tag.end());
        return Json{
            {"v", 1},
            {"iv", EncodeBase64(nonce.data(), nonce.size())},
            {"data", EncodeBase64(combined.data(), combined.size())}
        };
    }

    std::string Decrypt(const std::string& iv_base64, const std::string& data_base64) const {
        const auto nonce = DecodeBase64(iv_base64);
        const auto combined = DecodeBase64(data_base64);
        if (
            !nonce || nonce->size() != kNonceSize ||
            !combined || combined->size() < kTagSize
        ) {
            throw KSMHostException(
                "IO_ERROR",
                "The cRPC response envelope is invalid."
            );
        }
        const std::size_t cipher_size = combined->size() - kTagSize;
        std::vector<std::uint8_t> plaintext(cipher_size);
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = const_cast<PUCHAR>(nonce->data());
        info.cbNonce = static_cast<ULONG>(nonce->size());
        info.pbAuthData = reinterpret_cast<PUCHAR>(const_cast<char*>(kAad));
        info.cbAuthData = static_cast<ULONG>(sizeof(kAad) - 1);
        info.pbTag = const_cast<PUCHAR>(combined->data() + cipher_size);
        info.cbTag = static_cast<ULONG>(kTagSize);
        ULONG written = 0;
        const NTSTATUS status = BCryptDecrypt(
            key_,
            cipher_size == 0 ? nullptr : const_cast<PUCHAR>(combined->data()),
            static_cast<ULONG>(cipher_size),
            &info,
            nullptr,
            0,
            plaintext.empty() ? nullptr : plaintext.data(),
            static_cast<ULONG>(plaintext.size()),
            &written,
            0
        );
        if (status < 0) {
            throw KSMHostException(
                "IO_ERROR",
                "The cRPC response could not be decrypted."
            );
        }
        return std::string(
            reinterpret_cast<const char*>(plaintext.data()),
            written
        );
    }

private:
    BCRYPT_ALG_HANDLE algorithm_ = nullptr;
    BCRYPT_KEY_HANDLE key_ = nullptr;
};

void ValidatePath(const std::string& path) {
    if (
        path.empty() ||
        path.size() > 2048 ||
        path.front() != '/' ||
        path.find("..") != std::string::npos ||
        path.find("://") != std::string::npos
    ) {
        throw KSMHostException(
            "INVALID_ARGS",
            "path must be an absolute cRPC path starting with /."
        );
    }
    for (const unsigned char character : path) {
        if (character <= 0x20 || character == 0x7F) {
            throw KSMHostException(
                "INVALID_ARGS",
                "path contains invalid characters."
            );
        }
    }
}

std::string TrimBaseUrl(std::string base_url) {
    while (!base_url.empty() && base_url.back() == '/') {
        base_url.pop_back();
    }
    if (base_url.rfind("https://", 0) != 0) {
        throw KSMHostException(
            "NOT_SUPPORTED",
            "windows.cRPC.baseUrl must use HTTPS."
        );
    }
    return base_url;
}

} // namespace

void ConfigureKSMCRpc(const KSMCRpcOptions& options) {
    g_options = options;
}

const KSMCRpcOptions& CurrentKSMCRpcOptions() {
    return g_options;
}

const std::string& KSMCRpcPlugin::Id() const {
    static const std::string id = "crpc";
    return id;
}

const std::vector<std::string>& KSMCRpcPlugin::Commands() const {
    static const std::vector<std::string> commands = {"crpc.request"};
    return commands;
}

const std::vector<std::string>& KSMCRpcPlugin::Permissions() const {
    static const std::vector<std::string> permissions = {"crpc.request"};
    return permissions;
}

Json KSMCRpcPlugin::Handle(
    const std::string& command,
    const Json& args,
    const KSMPluginContext& context
) {
    (void)command;
    if (!context.has_permission || !context.has_permission("crpc.request")) {
        throw KSMHostException(
            "PERMISSION_DENIED",
            "The requested permission was denied."
        );
    }
    if (
        !g_options.enabled ||
        g_options.base_url.empty() ||
        g_options.key.empty()
    ) {
        throw KSMHostException(
            "NOT_SUPPORTED",
            "cRPC mode is not enabled. Configure windows.cRPC first."
        );
    }
    if (!context.host_services) {
        throw KSMHostException(
            "NOT_SUPPORTED",
            "The HTTP service is not configured."
        );
    }
    if (
        !args.is_object() ||
        !args.contains("path") ||
        !args.at("path").is_string()
    ) {
        throw KSMHostException("INVALID_ARGS", "path is required.");
    }
    const std::string path = args.at("path").get<std::string>();
    ValidatePath(path);
    std::string method = "POST";
    if (args.contains("method")) {
        if (!args.at("method").is_string()) {
            throw KSMHostException("INVALID_ARGS", "method must be a string.");
        }
        method = args.at("method").get<std::string>();
        if (method != "GET" && method != "POST") {
            throw KSMHostException(
                "INVALID_ARGS",
                "method must be GET or POST."
            );
        }
    }
    Json headers = Json::array();
    if (args.contains("headers")) {
        if (!args.at("headers").is_array() || args.at("headers").size() > 32) {
            throw KSMHostException(
                "INVALID_ARGS",
                "headers must be an array of at most 32 items."
            );
        }
        for (const auto& header : args.at("headers")) {
            if (
                !header.is_object() ||
                !header.contains("name") ||
                !header.at("name").is_string() ||
                !header.contains("value") ||
                !header.at("value").is_string()
            ) {
                throw KSMHostException(
                    "INVALID_ARGS",
                    "Each header needs string name and value."
                );
            }
            const std::string name = header.at("name").get<std::string>();
            if (
                name.empty() ||
                name.size() > 128 ||
                name.find_first_of("\r\n:") != std::string::npos
            ) {
                throw KSMHostException(
                    "INVALID_ARGS",
                    "Header name is invalid."
                );
            }
            if (header.at("value").get<std::string>().size() > 8192) {
                throw KSMHostException(
                    "INVALID_ARGS",
                    "Header value is too long."
                );
            }
            headers.push_back(header);
        }
    }
    if (args.contains("timeoutMs")) {
        if (
            !args.at("timeoutMs").is_number_integer() ||
            args.at("timeoutMs").get<std::int64_t>() < 1 ||
            args.at("timeoutMs").get<std::int64_t>() > 600000
        ) {
            throw KSMHostException(
                "INVALID_ARGS",
                "timeoutMs must be an integer between 1 and 600000."
            );
        }
    }

    const Json plaintext = Json{
        {"v", 1},
        {"method", method},
        {"path", path},
        {"headers", headers},
        {"body", args.contains("body") ? args.at("body") : Json(nullptr)}
    };
    const AesGcmKey key(g_options.key);
    const Json envelope = key.EncryptEnvelope(plaintext.dump());

    KSMHttpRequestSpec spec;
    spec.url = TrimBaseUrl(g_options.base_url) + path;
    spec.method = "POST";
    spec.headers = {
        {"Content-Type", "application/json"},
        {"Accept", "application/json"},
        {"X-Kasumi-CRPC", "1"}
    };
    spec.body = envelope.dump();
    const auto response = context.host_services->HttpRequest(
        spec,
        context.request_id
    );
    if (!response) {
        throw KSMHostException(
            "IO_ERROR",
            "The cRPC request could not be completed."
        );
    }

    Json data = nullptr;
    bool decrypted = false;
    try {
        const Json payload = Json::parse(response->body);
        if (
            payload.is_object() &&
            payload.value("v", 0) == 1 &&
            payload.contains("iv") &&
            payload.at("iv").is_string() &&
            payload.contains("data") &&
            payload.at("data").is_string()
        ) {
            const std::string plaintext_response = key.Decrypt(
                payload.at("iv").get<std::string>(),
                payload.at("data").get<std::string>()
            );
            data = Json::parse(plaintext_response);
            decrypted = true;
        } else {
            data = payload;
            decrypted = true;
        }
    } catch (const KSMHostException&) {
        throw;
    } catch (...) {
        data = response->body;
    }
    if (!decrypted && data.is_null()) {
        data = response->body;
    }

    Json response_headers = Json::array();
    for (const auto& header : response->headers) {
        response_headers.push_back(
            Json{{"name", header.name}, {"value", header.value}}
        );
    }
    return Json{
        {"status", response->status},
        {"headers", response_headers},
        {"data", data}
    };
}
