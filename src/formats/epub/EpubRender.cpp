// SPDX-License-Identifier: MIT
// EpubRender.cpp: ShellThumbs thumbnail and preview renderer for epub formats.
#include "EpubRender.h"
#include "../../common/ZipExtractor.h"

namespace {

bool ExtractEpubCoverImage(const uint8_t* p, size_t size, std::vector<uint8_t>& outImage) {
    std::vector<ShellThumbs::ZipEntry> entries;
    if (!ShellThumbs::ReadZipCentralDirectory(p, size, entries)) return false;

    struct Candidate {
        const ShellThumbs::ZipEntry* entry;
        int score;
    };
    std::vector<Candidate> candidates;

    for (const auto& entry : entries) {
        std::string lower = entry.name;
        for (char& c : lower)
            c = (char)tolower((unsigned char)c);

        bool isImage = lower.ends_with(".jpg") || lower.ends_with(".jpeg") || lower.ends_with(".png") ||
                       lower.ends_with(".webp") || lower.ends_with(".bmp");
        if (!isImage) continue;

        int score = 0;
        if (lower.find("cover") != std::string::npos) {
            score = 100;
        } else if (lower.find("front") != std::string::npos || lower.find("title") != std::string::npos) {
            score = 60;
        } else if (lower.find("thumb") != std::string::npos || lower.find("preview") != std::string::npos) {
            score = 40;
        } else {
            score = 10;
        }

        candidates.push_back({&entry, score});
    }

    if (candidates.empty()) return false;

    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.entry->uncompSize > b.entry->uncompSize;
    });

    return ShellThumbs::ExtractZipFileData(p, size, *candidates[0].entry, outImage);
}

} // namespace

HRESULT RenderEpubStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(nullptr, stream, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractEpubCoverImage(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderEpubToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<uint8_t> buf;
    if (!ShellThumbs::ReadSourceBytes(filePath, nullptr, buf)) return E_FAIL;
    std::vector<uint8_t> imgBytes;
    if (!ExtractEpubCoverImage(buf.data(), buf.size(), imgBytes)) return E_FAIL;
    return ShellThumbs::DecodeWicImage(imgBytes.data(), imgBytes.size(), width, height, outBitmap);
}

HRESULT RenderEpubStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) return S_OK;

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderEpubStreamToBitmap(stream, (UINT)width, (UINT)height, &bitmap);
    if (FAILED(hr) || !bitmap) return hr;

    hr = ShellThumbs::RenderBitmapToWindow(bitmap, hwnd);
    DeleteObject(bitmap);
    return hr;
}

HRESULT RenderEpubToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    Microsoft::WRL::ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderEpubStreamToWindow(stream.Get(), hwnd);
}
