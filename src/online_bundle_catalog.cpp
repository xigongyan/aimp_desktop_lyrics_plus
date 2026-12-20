#define NOMINMAX
#include <windows.h>

#include "online_bundle_catalog.h"
#include "online_catalog_snapshot.h"

#include <bcrypt.h>
#include <winhttp.h>
#include <wincred.h>
#include <nlohmann/json.hpp>

#include <array>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <memory>
#include <new>
#include <set>
#include <string_view>

namespace bundle_online {
namespace {

constexpr size_t kBundleLimit = 256 * 1024;
constexpr size_t kCatalogLimit = 512 * 1024;
constexpr wchar_t kPagesCatalog[] =
    L"https://xigongyan.github.io/aimp_desktop_lyrics_plus/manifest.json";
constexpr wchar_t kRepositoryCatalog[] =
    L"https://raw.githubusercontent.com/xigongyan/aimp_desktop_lyrics_plus/gh-pages/manifest.json";

struct CloseInternetHandle {
    void operator()(void* handle) const { WinHttpCloseHandle(handle); }
};
using InternetHandle = std::unique_ptr<void, CloseInternetHandle>;

bool CrackHttpUrl(const std::wstring& url, URL_COMPONENTS& parts) {
    if (url.size() > 2048 || url.find_first_of(L"\\\r\n\t #") != std::wstring::npos ||
        url.find(L'\0') != std::wstring::npos)
        return false;
    parts = {};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = DWORD(-1);
    parts.dwUserNameLength = parts.dwPasswordLength = DWORD(-1);
    return WinHttpCrackUrl(url.c_str(), 0, 0, &parts) &&
           (parts.nScheme == INTERNET_SCHEME_HTTP || parts.nScheme == INTERNET_SCHEME_HTTPS) &&
           parts.dwHostNameLength && parts.dwUrlPathLength && !parts.dwUserNameLength && !parts.dwPasswordLength;
}

bool SameOrigin(const std::wstring& first, const std::wstring& second) {
    URL_COMPONENTS a{}, b{};
    if (!CrackHttpUrl(first, a) || !CrackHttpUrl(second, b) ||
        a.nScheme != b.nScheme || a.nPort != b.nPort || a.dwHostNameLength != b.dwHostNameLength)
        return false;
    return CompareStringOrdinal(a.lpszHostName, static_cast<int>(a.dwHostNameLength),
                                b.lpszHostName, static_cast<int>(b.dwHostNameLength), TRUE) == CSTR_EQUAL;
}

std::wstring ResolveDownloadUrl(const std::wstring& url, const std::wstring& catalog) {
    if (url.empty() || url.compare(0, 2, L"//") == 0) return {};
    if (url.find(L":") != std::wstring::npos || catalog.empty()) return url;
    const auto scheme = catalog.find(L"://");
    if (scheme == std::wstring::npos) return {};
    const auto path = catalog.find(L'/', scheme + 3);
    if (path == std::wstring::npos) return {};
    if (url.front() == L'/') return catalog.substr(0, path) + url;
    const auto query = catalog.find(L'?');
    const auto slash = catalog.rfind(L'/', query);
    return catalog.substr(0, slash + 1) + url;
}

std::string Download(const std::wstring& url, size_t limit, const Credentials& credentials = {},
                     DWORD* response_code = nullptr) {
    URL_COMPONENTS parts{};
    if (!CrackHttpUrl(url, parts)) return {};
    const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
    if (parts.dwExtraInfoLength) path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);

    InternetHandle session(WinHttpOpen(L"AIMP Desktop Lyrics Plus", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                       WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session || !WinHttpSetTimeouts(session.get(), 2500, 2500, 2500, 2500)) return {};
    InternetHandle connection(WinHttpConnect(session.get(), host.c_str(), parts.nPort, 0));
    if (!connection) return {};
    InternetHandle request(WinHttpOpenRequest(connection.get(), L"GET", path.c_str(), nullptr,
                                               WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                               secure ? WINHTTP_FLAG_SECURE : 0));
    if (!request) return {};
    DWORD disabled = WINHTTP_DISABLE_REDIRECTS;
    DWORD auto_logon = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
    if (!WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)) ||
        !WinHttpSetOption(request.get(), WINHTTP_OPTION_AUTOLOGON_POLICY, &auto_logon, sizeof(auto_logon)))
        return {};

    const auto send = [&]() -> DWORD {
        DWORD status = 0, size = sizeof(status);
        if (!WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) ||
            !WinHttpReceiveResponse(request.get(), nullptr) ||
            !WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) return 0;
        return status;
    };
    DWORD status = send();
    if (status == HTTP_STATUS_DENIED && secure && !credentials.username.empty()) {
        DWORD supported = 0, first = 0, target = 0;
        if (WinHttpQueryAuthSchemes(request.get(), &supported, &first, &target) &&
            target == WINHTTP_AUTH_TARGET_SERVER) {
            const DWORD scheme = supported & WINHTTP_AUTH_SCHEME_DIGEST ? WINHTTP_AUTH_SCHEME_DIGEST :
                supported & WINHTTP_AUTH_SCHEME_BASIC ? WINHTTP_AUTH_SCHEME_BASIC : 0;
            if (scheme && WinHttpSetCredentials(request.get(), target, scheme,
                    credentials.username.c_str(), credentials.password.c_str(), nullptr))
                status = send();
        }
    }
    if (response_code) *response_code = status;
    if (status != HTTP_STATUS_OK) return {};

    const auto deadline = GetTickCount64() + 10000;
    std::array<char, 8192> buffer;
    std::string result;
    for (;;) {
        DWORD read = 0;
        if (!WinHttpReadData(request.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &read) ||
            read > limit - result.size() || GetTickCount64() > deadline) return {};
        if (!read) return result;
        result.append(buffer.data(), read);
    }
}

std::wstring Wide(const std::string& input) {
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(),
                                          static_cast<int>(input.size()), nullptr, 0);
    if (length <= 0) return {};
    std::wstring result(length, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(),
                             static_cast<int>(input.size()), result.data(), length)) return {};
    return result;
}

bool Hex(std::string_view text, size_t length) {
    return text.size() == length && text.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

bool SupportedVersion(const std::string& minimum) {
    std::array<unsigned, 3> parts{};
    size_t start = 0;
    for (size_t i = 0; i < parts.size(); ++i) {
        const auto end = minimum.find('.', start);
        const auto part = std::string_view(minimum).substr(start, end == std::string::npos ? end : end - start);
        if (part.empty() || part.size() > 5 || part.find_first_not_of("0123456789") != std::string_view::npos ||
            (i == parts.size() - 1) != (end == std::string::npos)) return false;
        for (char ch : part) parts[i] = parts[i] * 10 + (ch - '0');
        start = end + 1;
    }
    constexpr std::array<unsigned, 3> current{
        AIMP_LYRICS_VERSION_MAJOR, AIMP_LYRICS_VERSION_MINOR, AIMP_LYRICS_VERSION_PATCH
    };
    return parts <= current;
}

std::vector<Entry> ParseCatalog(const std::string& bytes, const std::wstring& catalog_url) {
    if (bytes.empty()) return {};
    try {
        const auto document = nlohmann::json::parse(bytes);
        if (document.at("schemaVersion") != 1) return {};
        const auto& styles = document.at("styles");
        if (!styles.is_array() || styles.size() > 512) return {};
        std::vector<Entry> entries;
        std::set<std::string> ids;
        for (const auto& style : styles) {
            const auto id = style.at("id").get<std::string>();
            if (id.empty() || !ids.insert(id).second) return {};
            const auto& download = style.at("download");
            Entry entry;
            if (id.size() > 120 || id.find_first_not_of(
                    "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ._-") != std::string::npos)
                return {};
            entry.id = Wide(id);
            entry.name = Wide(style.at("name").get<std::string>());
            entry.filename = Wide(download.at("file").get<std::string>());
            entry.url = ResolveDownloadUrl(Wide(download.at("url").get<std::string>()), catalog_url);
            entry.hash = download.at("sha256").get<std::string>();
            entry.size = download.at("sizeBytes").get<size_t>();
            constexpr std::wstring_view root =
                L"https://raw.githubusercontent.com/xigongyan/aimp_desktop_lyrics_plus/";
            const std::wstring_view url = entry.url;
            const auto revision = url.size() > root.size() ? url.substr(root.size(), 40) : std::wstring_view{};
            const bool official_asset = url.substr(0, root.size()) == root && revision.size() == 40 &&
                revision.find_first_not_of(L"0123456789abcdef") == std::wstring_view::npos &&
                url.substr(root.size() + 40, 8) == L"/Styles/";
            if (entry.name.empty() || entry.name.size() > 120 || entry.filename.empty() ||
                entry.filename.size() > 120 || entry.filename.find(L'\0') != std::wstring::npos ||
                entry.filename.find_first_of(L"\\/:*?\"<>|\r\n") != std::wstring::npos ||
                std::filesystem::path(entry.filename).extension() != L".aimplbundle" ||
                (!official_asset && !SameOrigin(entry.url, catalog_url)) || !Hex(entry.hash, 64) ||
                !entry.size || entry.size > kBundleLimit)
                return {};
            if (SupportedVersion(style.at("minimumPluginVersion").get<std::string>()))
                entries.push_back(std::move(entry));
        }
        return entries;
    } catch (const nlohmann::json::exception&) {
        return {};
    }
}

std::string Digest(const std::string& bytes) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::array<UCHAR, 32> result{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return {};
    const bool ok = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0 &&
                    BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
                                   static_cast<ULONG>(bytes.size()), 0) >= 0 &&
                    BCryptFinishHash(hash, result.data(), static_cast<ULONG>(result.size()), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!ok) return {};
    constexpr char digits[] = "0123456789abcdef";
    std::string hex;
    for (const auto byte : result) {
        hex.push_back(digits[byte >> 4]);
        hex.push_back(digits[byte & 15]);
    }
    return hex;
}

} // namespace

const wchar_t* DefaultCatalogUrl() { return kPagesCatalog; }

MirrorProfiles DecodeMirrorProfiles(const std::wstring& encoded) {
    MirrorProfiles profiles;
    std::wistringstream in(encoded);
    std::wstring url, name;
    bool webdav;
    while (in >> std::quoted(url) >> std::quoted(name) >> webdav) {
        if (IsCatalogUrl(url)) profiles.insert_or_assign(url, MirrorProfile{name, webdav});
    }
    return profiles;
}

std::wstring EncodeMirrorProfiles(const MirrorProfiles& profiles) {
    std::wostringstream out;
    for (const auto& [url, profile] : profiles)
        out << std::quoted(url) << L' ' << std::quoted(profile.name) << L' ' << profile.webdav << L' ';
    return out.str();
}

static std::wstring CredentialTarget(const std::wstring& url) {
    return L"AIMP Desktop Lyrics Plus/Mirror/" + url;
}

Credentials ReadCredentials(const std::wstring& url) {
    PCREDENTIALW value = nullptr;
    if (url.empty() || !CredReadW(CredentialTarget(url).c_str(), CRED_TYPE_GENERIC, 0, &value))
        return {};
    Credentials result;
    if (value->UserName) result.username = value->UserName;
    if (value->CredentialBlobSize && value->CredentialBlobSize % sizeof(wchar_t) == 0)
        result.password.assign(reinterpret_cast<const wchar_t*>(value->CredentialBlob),
                               value->CredentialBlobSize / sizeof(wchar_t));
    CredFree(value);
    return result;
}

bool RemoveCredentials(const std::wstring& url) {
    return CredDeleteW(CredentialTarget(url).c_str(), CRED_TYPE_GENERIC, 0) ||
        GetLastError() == ERROR_NOT_FOUND;
}

bool SaveCredentials(const std::wstring& url, const Credentials& credentials) {
    if (credentials.username.empty()) return RemoveCredentials(url);
    if (!IsHttpsCatalogUrl(url)) return false;
    const auto target = CredentialTarget(url);
    const auto size = credentials.password.size() * sizeof(wchar_t);
    if (size > CRED_MAX_CREDENTIAL_BLOB_SIZE) return false;
    CREDENTIALW record{};
    record.Type = CRED_TYPE_GENERIC;
    record.TargetName = const_cast<wchar_t*>(target.c_str());
    record.UserName = const_cast<wchar_t*>(credentials.username.c_str());
    record.CredentialBlobSize = static_cast<DWORD>(size);
    record.CredentialBlob = reinterpret_cast<BYTE*>(const_cast<wchar_t*>(credentials.password.data()));
    record.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&record, 0) != FALSE;
}

ConnectionTest TestConnection(const std::wstring& address, const Credentials& credentials) {
    using Status = ConnectionStatus;
    const auto test = [&](const std::wstring& url) -> ConnectionTest {
        if (!IsCatalogUrl(url)) return {Status::InvalidAddress, url};
        DWORD code = 0;
        const auto bytes = Download(url, kCatalogLimit, credentials, &code);
        if (!ParseCatalog(bytes, url).empty()) return {Status::Ready, url};
        if (code == HTTP_STATUS_DENIED || code == HTTP_STATUS_FORBIDDEN)
            return {Status::Authentication, url};
        return {code == HTTP_STATUS_OK ? Status::InvalidCatalog : Status::Network, url};
    };

    const auto starts_with = [&](const wchar_t* prefix, int length) {
        return address.size() >= static_cast<size_t>(length) &&
            CompareStringOrdinal(address.data(), length, prefix, length, TRUE) == CSTR_EQUAL;
    };
    const size_t authority = starts_with(L"https://", 8) ? 8 : starts_with(L"http://", 7) ? 7 : 0;
    if (!authority || (authority == 7 && !credentials.username.empty()))
        return {Status::InvalidAddress, address};
    auto direct = address;
    if (address.find(L'/', authority) == std::wstring::npos && address.find(L'?') == std::wstring::npos)
        direct += L'/';
    const auto separator = direct.find(L'?');
    const auto path = direct.substr(0, separator);
    const auto last = path.rfind(L'/');
    if (last == std::wstring::npos || last < authority) return {Status::InvalidAddress, direct};
    if (path.back() == L'/' && separator == std::wstring::npos) return test(path + L"manifest.json");
    const auto result = test(direct);
    if (result.status == Status::Ready || result.status == Status::Authentication ||
        result.status == Status::InvalidAddress || separator != std::wstring::npos ||
        path.find(L'.', last) != std::wstring::npos) return result;
    const auto directory = test(path + L"/manifest.json");
    return directory.status == Status::Network ? result : directory;
}

bool IsCatalogUrl(const std::wstring& url) {
    URL_COMPONENTS parts{};
    return CrackHttpUrl(url, parts);
}

bool IsHttpsCatalogUrl(const std::wstring& url) {
    URL_COMPONENTS parts{};
    return CrackHttpUrl(url, parts) && parts.nScheme == INTERNET_SCHEME_HTTPS;
}

const std::vector<Entry>& EmbeddedCatalog() {
    static const auto entries = ParseCatalog(kOnlineCatalogSnapshot, kPagesCatalog);
    return entries;
}

std::vector<Entry> LoadCatalog(const std::wstring& mirror) {
    if (!mirror.empty()) return ParseCatalog(Download(mirror, kCatalogLimit, ReadCredentials(mirror)), mirror);
    for (const auto* url : {kPagesCatalog, kRepositoryCatalog}) {
        auto entries = ParseCatalog(Download(url, kCatalogLimit), url);
        if (!entries.empty()) return entries;
    }
    return EmbeddedCatalog();
}

std::wstring DecodeBundleText(const std::string& bytes) {
    constexpr std::string_view bom("\xEF\xBB\xBF");
    return Wide(bytes.compare(0, bom.size(), bom) == 0 ? bytes.substr(bom.size()) : bytes);
}

std::string DownloadBundle(const Entry& entry, const std::wstring& catalog) {
    const auto credentials = !catalog.empty() && SameOrigin(entry.url, catalog)
        ? ReadCredentials(catalog) : Credentials{};
    auto bytes = Download(entry.url, entry.size, credentials);
    if (bytes.size() != entry.size || Digest(bytes) != entry.hash) return {};
    return bytes;
}

} // namespace bundle_online
