// SPDX-License-Identifier: MIT
// Localization.cpp: Embedded JSON locale string table loader and lookup helpers.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "Localization.hpp"
#include "Utf8.hpp"

#include <windows.h>
#include <mutex>
#include <unordered_map>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

namespace ShellThumbs::App {

namespace {

struct StringHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view sv) const noexcept { return std::hash<std::string_view>{}(sv); }
};

std::mutex g_locMutex;
std::unordered_map<std::string, std::string, StringHash, std::equal_to<>> g_strings;
bool g_initialized = false;

bool ParseJsonToMap(std::string_view jsonUtf8,
                    std::unordered_map<std::string, std::string, StringHash, std::equal_to<>>& out) {
    std::wstring wide = WideFromUtf8(jsonUtf8);
    winrt::Windows::Data::Json::JsonObject obj;
    if (!winrt::Windows::Data::Json::JsonObject::TryParse(wide, obj)) return false;

    out.clear();
    for (auto const& kvp : obj) {
        if (kvp.Value().ValueType() == winrt::Windows::Data::Json::JsonValueType::String) {
            out.emplace(Utf8FromWide(kvp.Key().c_str()), Utf8FromWide(kvp.Value().GetString().c_str()));
        }
    }
    return !out.empty();
}

} // namespace

bool Loc::Initialize() {
    std::lock_guard lock(g_locMutex);
    if (g_initialized) return !g_strings.empty();
    g_initialized = true;

    HMODULE hMod = GetModuleHandleW(nullptr);
    HRSRC hRes = FindResourceW(hMod, MAKEINTRESOURCEW(200), MAKEINTRESOURCEW(10));
    if (!hRes) return false;

    DWORD resSize = SizeofResource(hMod, hRes);
    HGLOBAL hData = LoadResource(hMod, hRes);
    if (!hData || resSize == 0) return false;

    const char* ptr = static_cast<const char*>(LockResource(hData));
    if (!ptr) return false;

    return ParseJsonToMap(std::string_view(ptr, resSize), g_strings);
}

bool Loc::LoadFromJson(std::string_view jsonUtf8) {
    std::unordered_map<std::string, std::string, StringHash, std::equal_to<>> parsed;
    if (!ParseJsonToMap(jsonUtf8, parsed)) return false;

    std::lock_guard lock(g_locMutex);
    g_strings = std::move(parsed);
    g_initialized = true;
    return !g_strings.empty();
}

void Loc::Clear() {
    std::lock_guard lock(g_locMutex);
    g_strings.clear();
    g_initialized = false;
}

std::size_t Loc::Count() {
    std::lock_guard lock(g_locMutex);
    return g_strings.size();
}

std::string Loc::Tr(std::string_view key, std::string_view fallback) {
    std::lock_guard lock(g_locMutex);
    if (auto it = g_strings.find(key); it != g_strings.end()) {
        return it->second;
    }
    return std::string(fallback);
}

std::wstring Loc::TrW(std::string_view key, std::wstring_view fallback) {
    std::lock_guard lock(g_locMutex);
    if (auto it = g_strings.find(key); it != g_strings.end()) {
        return WideFromUtf8(it->second);
    }
    return std::wstring(fallback);
}

} // namespace ShellThumbs::App
