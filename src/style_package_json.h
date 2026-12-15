#pragma once

#include <string>

bool EncodeStylePackageJson(const std::wstring& style, const std::wstring* effects, std::wstring& json);
bool DecodeStylePackageJson(const std::wstring& json, std::wstring& style, std::wstring* effects);
