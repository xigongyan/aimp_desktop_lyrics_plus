#pragma once

#include <cstddef>
#include <string>
#include <map>
#include <vector>

namespace bundle_online {

struct MirrorProfile {
    std::wstring name;
    bool webdav = false;
};

using MirrorProfiles = std::map<std::wstring, MirrorProfile>;
MirrorProfiles DecodeMirrorProfiles(const std::wstring& encoded);
std::wstring EncodeMirrorProfiles(const MirrorProfiles& profiles);

struct Credentials {
    std::wstring username;
    std::wstring password;
};

enum class ConnectionStatus { Ready, InvalidAddress, Network, Authentication, InvalidCatalog };
struct ConnectionTest {
    ConnectionStatus status;
    std::wstring url;
};

Credentials ReadCredentials(const std::wstring& url);
bool SaveCredentials(const std::wstring& url, const Credentials& credentials);
bool RemoveCredentials(const std::wstring& url);
ConnectionTest TestConnection(const std::wstring& address, const Credentials& credentials);

struct Entry {
    std::wstring id;
    std::wstring name;
    std::wstring filename;
    std::wstring url;
    std::string hash;
    size_t size = 0;
};

const wchar_t* DefaultCatalogUrl();
bool IsCatalogUrl(const std::wstring& url);
bool IsHttpsCatalogUrl(const std::wstring& url);
const std::vector<Entry>& EmbeddedCatalog();
std::vector<Entry> LoadCatalog(const std::wstring& mirror);
std::wstring DecodeBundleText(const std::string& bytes);
std::string DownloadBundle(const Entry& entry, const std::wstring& catalog = {});

} // namespace bundle_online
