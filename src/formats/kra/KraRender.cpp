// SPDX-License-Identifier: MIT
// KraRender.cpp: ShellThumbs thumbnail and preview renderer for kra formats.
#include "KraRender.h"
#include "../../common/ZipExtractor.h"

namespace {

bool ExtractKraImage(const uint8_t* p, size_t size, bool preferPreview, std::vector<uint8_t>& outImage) {
    std::vector<ShellThumbs::ZipEntry> entries;
    if (!ShellThumbs::ReadZipCentralDirectory(p, size, entries)) return false;

    const ShellThumbs::ZipEntry* targetEntry = nullptr;
    const ShellThumbs::ZipEntry* fallbackEntry = nullptr;

    const char* targetName = preferPreview ? "mergedimage.png" : "preview.png";
    const char* fallbackName = preferPreview ? "preview.png" : "mergedimage.png";

    for (const auto& entry : entries) {
        std::string lower = entry.name;
        for (char& c : lower)
            c = (char)tolower((unsigned char)c);

        if (lower == targetName ||
            (lower.size() >= strlen(targetName) &&
             lower.compare(lower.size() - strlen(targetName), strlen(targetName), targetName) == 0)) {
            targetEntry = &entry;
            break;
        }
        if (lower == fallbackName ||
            (lower.size() >= strlen(fallbackName) &&
             lower.compare(lower.size() - strlen(fallbackName), strlen(fallbackName), fallbackName) == 0)) {
            fallbackEntry = &entry;
        }
    }

    const ShellThumbs::ZipEntry* chosen = targetEntry ? targetEntry : fallbackEntry;
    if (!chosen) {
        // Fallback to any PNG in archive
        for (const auto& entry : entries) {
            std::string lower = entry.name;
            for (char& c : lower)
                c = (char)tolower((unsigned char)c);
            if (lower.size() >= 4 && lower.substr(lower.size() - 4) == ".png") {
                chosen = &entry;
                break;
            }
        }
    }

    if (!chosen) return false;
    return ShellThumbs::ExtractZipFileData(p, size, *chosen, outImage);
}

} // namespace

HRESULT RenderKraStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractKraImage(buf.data(), buf.size(), false, imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderKraToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractKraImage(buf.data(), buf.size(), false, imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderKraStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return S_OK;

    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractKraImage(buf.data(), buf.size(), true, imgBytes)) return E_FAIL;

    HBITMAP bitmap = nullptr;
    HRESULT hr = ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), (UINT)width, (UINT)height, &bitmap);
    if (FAILED(hr) || !bitmap) return hr;

    hr = ShellThumbs::RenderBitmapToWindow(bitmap, hwnd);
    DeleteObject(bitmap);
    return hr;
}

HRESULT RenderKraToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    Microsoft::WRL::ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderKraStreamToWindow(stream.Get(), hwnd);
}
