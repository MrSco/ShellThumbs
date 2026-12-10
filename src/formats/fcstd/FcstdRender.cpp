// SPDX-License-Identifier: MIT
// FcstdRender.cpp: ShellThumbs thumbnail and preview renderer for fcstd formats.
#include "FcstdRender.h"
#include "../../common/ZipExtractor.h"

namespace {

bool ExtractFcstdImage(const uint8_t* p, size_t size, std::vector<uint8_t>& outImage) {
    std::vector<ShellThumbs::ZipEntry> entries;
    if (!ShellThumbs::ReadZipCentralDirectory(p, size, entries)) return false;

    const ShellThumbs::ZipEntry* targetEntry = nullptr;

    // Search order:
    // 1. "thumbnail.png"
    // 2. Contains "thumbnail" or "preview"
    // 3. Any .png or .jpg
    for (const auto& entry : entries) {
        std::string lower = entry.name;
        for (char& c : lower)
            c = (char)tolower((unsigned char)c);

        if (lower.find("thumbnail.png") != std::string::npos) {
            targetEntry = &entry;
            break;
        }
        if (!targetEntry &&
            (lower.find("thumbnail") != std::string::npos || lower.find("preview") != std::string::npos) &&
            (lower.ends_with(".png") || lower.ends_with(".jpg") || lower.ends_with(".jpeg"))) {
            targetEntry = &entry;
        }
    }

    if (!targetEntry) {
        for (const auto& entry : entries) {
            std::string lower = entry.name;
            for (char& c : lower)
                c = (char)tolower((unsigned char)c);
            if (lower.ends_with(".png") || lower.ends_with(".jpg") || lower.ends_with(".jpeg")) {
                targetEntry = &entry;
                break;
            }
        }
    }

    if (!targetEntry) return false;
    return ShellThumbs::ExtractZipFileData(p, size, *targetEntry, outImage);
}

} // namespace

HRESULT RenderFcstdStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractFcstdImage(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderFcstdToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractFcstdImage(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderFcstdStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return S_OK;

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderFcstdStreamToBitmap(stream, (UINT)width, (UINT)height, &bitmap);
    if (FAILED(hr) || !bitmap) return hr;

    hr = ShellThumbs::RenderBitmapToWindow(bitmap, hwnd);
    DeleteObject(bitmap);
    return hr;
}

HRESULT RenderFcstdToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    Microsoft::WRL::ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderFcstdStreamToWindow(stream.Get(), hwnd);
}
