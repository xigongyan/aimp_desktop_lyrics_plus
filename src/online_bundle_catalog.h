#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace bundle_online {

struct Entry {
    std::wstring name;
    std::wstring filename;
    std::wstring url;
    std::string hash;
    size_t size = 0;
};

const wchar_t* DefaultCatalogUrl();
bool IsCatalogUrl(const std::wstring& url);
std::vector<Entry> LoadCatalog(const std::wstring& mirror);
std::string DownloadBundle(const Entry& entry);

} // namespace bundle_online
