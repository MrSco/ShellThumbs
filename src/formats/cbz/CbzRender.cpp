// SPDX-License-Identifier: MIT
// CbzRender.cpp: ShellThumbs thumbnail and preview renderer for cbz formats.
#include "CbzRender.h"
#include "../../common/ZipExtractor.h"
#include <algorithm>
#include <vector>
#include <string>

namespace ShellThumbs {

namespace {

bool IsImageEntry(const std::string& name) {
    if (name.empty() || name.back() == '/') return false;
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return (char)::tolower(c); });
    // Ignore OS metadata files like __MACOSX, Thumbs.db
    if (lower.find("__macosx") != std::string::npos) return false;
    if (lower.find("thumbs.db") != std::string::npos) return false;

    return lower.ends_with(".jpg") || lower.ends_with(".jpeg") || lower.ends_with(".png") || lower.ends_with(".webp") ||
           lower.ends_with(".bmp") || lower.ends_with(".gif");
}

bool ExtractCbzCover(const uint8_t* data, size_t size, std::vector<uint8_t>& outImage) {
    std::vector<ZipEntry> entries;
    if (!ReadZipCentralDirectory(data, size, entries)) return false;

    std::vector<const ZipEntry*> imageEntries;
    for (const auto& e : entries) {
        if (IsImageEntry(e.name)) {
            imageEntries.push_back(&e);
        }
    }
    if (imageEntries.empty()) return false;

    // Sort alphabetically so the cover / first page (e.g. 000.jpg, 001.jpg, cover.jpg) comes first
    std::sort(imageEntries.begin(), imageEntries.end(),
              [](const ZipEntry* a, const ZipEntry* b) { return a->name < b->name; });

    return ExtractZipFileData(data, size, *imageEntries[0], outImage);
}

} // namespace

HRESULT RenderCbzStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractCbzCover(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderCbzToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractCbzCover(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderCbzStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractCbzCover(buf.data(), buf.size(), imgBytes)) return E_FAIL;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return S_OK;

    HBITMAP bmp = nullptr;
    HRESULT hr = ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), (UINT)w, (UINT)h, &bmp);
    if (FAILED(hr) || !bmp) return hr;

    hr = ShellThumbs::RenderBitmapToWindow(bmp, hwnd);
    DeleteObject(bmp);
    return hr;
}

HRESULT RenderCbzToWindow(LPCWSTR filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractCbzCover(buf.data(), buf.size(), imgBytes)) return E_FAIL;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return S_OK;

    HBITMAP bmp = nullptr;
    HRESULT hr = ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), (UINT)w, (UINT)h, &bmp);
    if (FAILED(hr) || !bmp) return hr;

    hr = ShellThumbs::RenderBitmapToWindow(bmp, hwnd);
    DeleteObject(bmp);
    return hr;
}

} // namespace ShellThumbs
