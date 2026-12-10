// SPDX-License-Identifier: MIT
// ProcreateRender.cpp: ShellThumbs thumbnail and preview renderer for procreate formats.
#include "ProcreateRender.h"
#include "../../common/ZipExtractor.h"
#include <algorithm>
#include <vector>
#include <string>

namespace ShellThumbs {

namespace {

bool ExtractProcreateThumbnail(const uint8_t* data, size_t size, std::vector<uint8_t>& outImage) {
    std::vector<ZipEntry> entries;
    if (!ReadZipCentralDirectory(data, size, entries)) return false;

    // Search for QuickLook/Thumbnail.png or any Thumbnail.png
    for (const auto& e : entries) {
        std::string lower = e.name;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return (char)::tolower(c); });
        if (lower.find("thumbnail.png") != std::string::npos ||
            lower.find("quicklook/thumbnail") != std::string::npos) {
            if (ExtractZipFileData(data, size, e, outImage)) {
                return true;
            }
        }
    }

    // Fallback: search for any PNG in archive
    for (const auto& e : entries) {
        std::string lower = e.name;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return (char)::tolower(c); });
        if (lower.ends_with(".png") && lower.find("__macosx") == std::string::npos) {
            if (ExtractZipFileData(data, size, e, outImage)) {
                return true;
            }
        }
    }

    return false;
}

} // namespace

HRESULT RenderProcreateStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractProcreateThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderProcreateToBitmap(LPCWSTR filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractProcreateThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderProcreateStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractProcreateThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;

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

HRESULT RenderProcreateToWindow(LPCWSTR filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractProcreateThumbnail(buf.data(), buf.size(), imgBytes)) return E_FAIL;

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
