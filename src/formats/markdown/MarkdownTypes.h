// SPDX-License-Identifier: MIT
// MarkdownTypes.h: AST nodes, theme palette, syntax-highlighting tokens, and preview state for MarkdownRender.
#pragma once

#include "MarkdownRender.h"
#include "EmojiTable.h"
#include <vector>
#include <string>
#include <string_view>
#include <algorithm>
#include <sstream>
#include <memory>
#include <cmath>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <shlwapi.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <windowsx.h>
#include <wincodec.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <d2d1_3.h>
#include <dwrite.h>
#include <urlmon.h>
#include <wincrypt.h>
#include <shobjidl.h>
#include <shlguid.h>
#include <exdisp.h>
#include <shldisp.h>
#include <wrl/client.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include "../svg/SvgRender.h"

#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")

#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "urlmon.lib")

using Microsoft::WRL::ComPtr;

namespace ShellThumbs {

namespace {

using namespace Gdiplus;

#define WM_IMAGE_DOWNLOADED (WM_USER + 101)

static void EnsureGdiplus() {
    static ULONG_PTR s_token = 0;
    static std::once_flag s_once;
    std::call_once(s_once, []() {
        Gdiplus::GdiplusStartupInput si;
        Gdiplus::GdiplusStartup(&s_token, &si, nullptr);
    });
}

static void Trace(const char* /*msg*/) {}

static std::wstring UnescapeHtmlEntities(const std::wstring& str) {
    std::wstring res;
    res.reserve(str.size());
    for (size_t i = 0; i < str.size();) {
        if (str[i] == L'&') {
            if (str.compare(i, 5, L"&amp;") == 0) {
                res += L'&';
                i += 5;
                continue;
            }
            if (str.compare(i, 6, L"&quot;") == 0) {
                res += L'\"';
                i += 6;
                continue;
            }
            if (str.compare(i, 4, L"&lt;") == 0) {
                res += L'<';
                i += 4;
                continue;
            }
            if (str.compare(i, 4, L"&gt;") == 0) {
                res += L'>';
                i += 4;
                continue;
            }
            if (str.compare(i, 6, L"&nbsp;") == 0) {
                res += L' ';
                i += 6;
                continue;
            }
            if (str.compare(i, 6, L"&copy;") == 0) {
                res += L'\u00A9';
                i += 6;
                continue;
            }
            if (str.compare(i, 5, L"&reg;") == 0) {
                res += L'\u00AE';
                i += 5;
                continue;
            }
            if (str.compare(i, 7, L"&trade;") == 0) {
                res += L'\u2122';
                i += 7;
                continue;
            }
            if (str.compare(i, 8, L"&hearts;") == 0) {
                res += L'\u2665';
                i += 8;
                continue;
            }
            if (str.compare(i, 7, L"&mdash;") == 0) {
                res += L'\u2014';
                i += 7;
                continue;
            }
            if (str.compare(i, 7, L"&ndash;") == 0) {
                res += L'\u2013';
                i += 7;
                continue;
            }
            if (i + 3 < str.size() && str[i + 1] == L'#') {
                size_t semi = str.find(L';', i + 2);
                if (semi != std::wstring::npos && semi - i <= 10) {
                    uint32_t cp = 0;
                    bool ok = false;
                    if (str[i + 2] == L'x' || str[i + 2] == L'X') {
                        for (size_t k = i + 3; k < semi; ++k) {
                            wchar_t c = str[k];
                            if (c >= L'0' && c <= L'9') {
                                cp = (cp << 4) | (c - L'0');
                                ok = true;
                            } else if (c >= L'a' && c <= L'f') {
                                cp = (cp << 4) | (10 + c - L'a');
                                ok = true;
                            } else if (c >= L'A' && c <= L'F') {
                                cp = (cp << 4) | (10 + c - L'A');
                                ok = true;
                            } else {
                                ok = false;
                                break;
                            }
                        }
                    } else {
                        for (size_t k = i + 2; k < semi; ++k) {
                            wchar_t c = str[k];
                            if (c >= L'0' && c <= L'9') {
                                cp = cp * 10 + (c - L'0');
                                ok = true;
                            } else {
                                ok = false;
                                break;
                            }
                        }
                    }
                    if (ok && cp > 0 && cp <= 0xFFFF) {
                        res += static_cast<wchar_t>(cp);
                        i = semi + 1;
                        continue;
                    }
                }
            }
            if (str.compare(i, 5, L"&#39;") == 0) {
                res += L'\'';
                i += 5;
                continue;
            }
            if (str.compare(i, 6, L"&rarr;") == 0) {
                res += L'\u2192';
                i += 6;
                continue;
            }
            if (str.compare(i, 6, L"&larr;") == 0) {
                res += L'\u2190';
                i += 6;
                continue;
            }
            if (str.compare(i, 8, L"&middot;") == 0) {
                res += L'\u00B7';
                i += 8;
                continue;
            }
            if (str.compare(i, 7, L"&mdash;") == 0) {
                res += L'\u2014';
                i += 7;
                continue;
            }
            if (str.compare(i, 7, L"&ndash;") == 0) {
                res += L'\u2013';
                i += 7;
                continue;
            }
        }
        res += str[i++];
    }
    return res;
}

static const wchar_t* MARKDOWN_PREVIEW_WINDOW_CLASS = L"ShellThumbs_MarkdownPreview_Class";

// ─────────────────────────────────────────────────────────────────────────────
// Fluent Theming & Colors
// ─────────────────────────────────────────────────────────────────────────────

#include "MarkdownTheme.h"

#include "parsers/SyntaxHighlighter.hpp"

enum class Align { Left, Center, Right };

struct InlineSpan {
    std::wstring text;
    bool bold{false};
    bool italic{false};
    bool strikethrough{false};
    bool underline{false};
    bool isCode{false};
    bool isKbd{false};
    bool isSuperscript{false};
    bool isSubscript{false};
    bool isMark{false};
    bool isAbbr{false};
    bool isMath{false};
    bool isLink{false};
    bool isImage{false};
    std::wstring linkUrl;
    std::wstring abbrTitle;
    std::wstring imageUrl;
    std::wstring imageUrlDark;
    int linkId{0};
    int customW{0};
    int customH{0};
    bool isInlineImage{false};
    COLORREF customColor{0};
    bool hasCustomColor{false};

    const std::wstring& EffectiveImageUrl(bool isDark) const {
        return (isDark && !imageUrlDark.empty()) ? imageUrlDark : imageUrl;
    }
};

struct TableCell {
    std::vector<InlineSpan> inlines;
    Align align{Align::Left};
};

struct TableData {
    std::vector<TableCell> headerRow;
    std::vector<std::vector<TableCell>> rows;
    std::vector<Align> colAlignments;
    std::vector<int> colWidths;
    std::vector<int> rowHeights;
    int headerHeight{38};
    int totalTableH{0};
    int totalTableW{0};
    int scrollX{0};
};

struct TableScrollTarget {
    TableData* table{nullptr};
    RECT trackBounds{};
    RECT thumbBounds{};
    RECT tableBounds{};
    int maxScrollX{0};
};

struct BlockNode;

struct ListItemData {
    int indentLevel{0};
    int number{0};
    bool isTask{false};
    bool isChecked{false};
    std::vector<InlineSpan> inlines;
    std::vector<BlockNode> childBlocks;
};

enum class BlockType {
    Paragraph,
    Heading,
    CodeBlock,
    ThematicBreak,
    Table,
    Blockquote,
    List,
    Details,
    Video,
    MathBlock
};

struct CodeVisualRun {
    int visualLine{0};
    int x{0};
    int width{0};
    COLORREF color{0};
    std::wstring text;
};

enum class AlertType { None, Note, Tip, Important, Warning, Caution };

struct BlockNode {
    BlockType type{BlockType::Paragraph};
    int headingLevel{1};
    AlertType alertType{AlertType::None};
    std::wstring videoSrc;
    int videoReqW{0};
    int videoReqH{0};
    Align alignment{Align::Left};
    std::wstring codeLang;
    std::vector<std::wstring> codeLines;
    std::wstring mathSource;
    TableData table;
    std::vector<ListItemData> listItems;
    std::vector<InlineSpan> inlines;

    // Code Block Details
    int codeBlockId{0};
    std::vector<CodeVisualRun> codeVisualRuns;
    int codeVisualLines{0};

    // Collapsible Details / Summary
    int detailsId{0};
    bool isOpen{true};
    int indentLevel{0};
    std::vector<InlineSpan> summaryInlines;
    std::vector<BlockNode> childBlocks;
    RECT toggleHitRect{};

    // Precomputed layout positioning
    int y{0};
    int height{0};
};

struct LinkHitTarget {
    RECT bounds{};
    std::wstring url;
    int linkId{0};
};

struct ToggleHitTarget {
    RECT bounds{};
    int detailsId{0};
};

struct CopyHitTarget {
    RECT bounds{};
    int codeBlockId{0};
    std::wstring codeText;
};

struct HeadingTarget {
    std::wstring slug;
    std::wstring plainText;
    int y{0};
};

// ─────────────────────────────────────────────────────────────────────────────
// Image Management & Caching
// ─────────────────────────────────────────────────────────────────────────────

struct CachedImage {
    ComPtr<ID2D1Bitmap> d2dBitmap;
    ComPtr<ID2D1SvgDocument> svgDoc;
    int width{0};
    int height{0};
    bool loadFailed{false};
};

#include "parsers/MediaLoader.hpp"

// ─────────────────────────────────────────────────────────────────────────────
// Markdown Preview State
// ─────────────────────────────────────────────────────────────────────────────

struct MarkdownPreviewData {
    HWND hwnd{nullptr};
    std::wstring filePath;
    std::wstring baseDir;
    std::wstring fullContent;
    std::vector<BlockNode> blocks;
    std::vector<HeadingTarget> headingTargets;
    std::vector<LinkHitTarget> linkTargets;
    std::vector<LinkHitTarget> abbrTargets;
    std::wstring hoveredAbbr;
    HWND tooltipHwnd{nullptr};
    std::vector<ToggleHitTarget> toggleTargets;
    std::vector<CopyHitTarget> copyTargets;
    std::vector<TableScrollTarget> tableScrollTargets;
    TableData* draggingTable{nullptr};
    int dragStartX{0};
    int dragStartScrollX{0};
    RECT dragTrackBounds{};
    int dragMaxScrollX{0};
    int hoveredCopyBlockId{0};
    int copiedCopyBlockId{0};
    int hoveredLinkId{0};
    std::wstring hoveredUrl;
    int scrollPos{0};
    int maxScroll{0};
    int totalDocHeight{0};
    int clientWidth{0};
    int clientHeight{0};
    int wheelRemainder{0};
    int lastLayoutWidth{0};
    bool layoutDirty{true};
    int nextDetailsId{1};
    DWORD activeFontSizeOpt{1};

    MarkdownTheme theme;
    std::unordered_map<std::wstring, CachedImage> imageCache;
    ComPtr<ID2D1Bitmap> brokenImageBitmap;

    struct VideoHitTarget {
        RECT bounds{};
        RECT progressBounds{};
        std::wstring resolvedPath;
    };

    struct VideoPlayerState {
        ComPtr<IMFSourceReader> reader;
        ComPtr<ID2D1Bitmap> frameBitmap;
        std::vector<BYTE> bgraBuf;
        int videoW{0};
        int videoH{0};
        int dispSrcX{0};
        int dispSrcY{0};
        int dispSrcW{0};
        int dispSrcH{0};
        LONG videoStride{0};
        LONGLONG durationHns{0};
        LONGLONG currentPosHns{0};
        DWORD frameIntervalMs{33};
        DWORD lastTick{0};
        bool isPlaying{false};
        bool hasError{false};
        bool initialized{false};
        std::wstring filePath;

        bool Init(MarkdownPreviewData* owner, const std::wstring& path) {
            if (initialized) return !hasError;
            initialized = true;
            filePath = path;
            if (!owner || path.empty()) {
                hasError = true;
                return false;
            }

            if (!owner->mfStarted) {
                if (SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET))) {
                    owner->mfStarted = true;
                } else {
                    hasError = true;
                    return false;
                }
            }

            ComPtr<IMFAttributes> attrs;
            MFCreateAttributes(&attrs, 1);
            if (attrs) {
                attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
            }

            if (FAILED(MFCreateSourceReaderFromURL(path.c_str(), attrs.Get(), &reader)) || !reader) {
                hasError = true;
                return false;
            }

            reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
            if (FAILED(reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), TRUE))) {
                reader.Reset();
                hasError = true;
                return false;
            }

            ComPtr<IMFMediaType> outType;
            MFCreateMediaType(&outType);
            if (outType) {
                outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
                outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
                if (FAILED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr,
                                                       outType.Get()))) {
                    reader.Reset();
                    hasError = true;
                    return false;
                }
            }

            auto updateMediaTypeInfo = [&](IMFMediaType* mt) {
                if (!mt) return;
                UINT32 w = 0, h = 0;
                if (SUCCEEDED(MFGetAttributeSize(mt, MF_MT_FRAME_SIZE, &w, &h)) && w > 0 && h > 0) {
                    if ((int)w != videoW || (int)h != videoH) {
                        videoW = (int)w;
                        videoH = (int)h;
                        frameBitmap.Reset();
                    }
                    videoStride = (LONG)(videoW * 4);
                    UINT32 rawStride = 0;
                    if (SUCCEEDED(mt->GetUINT32(MF_MT_DEFAULT_STRIDE, &rawStride)) && rawStride != 0) {
                        videoStride = (LONG)(INT32)rawStride;
                    }
                    dispSrcX = 0;
                    dispSrcY = 0;
                    dispSrcW = videoW;
                    dispSrcH = videoH;
                    MFVideoArea area{};
                    UINT32 cb = 0;
                    if (SUCCEEDED(mt->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, (UINT8*)&area, sizeof(area), &cb)) &&
                        cb == sizeof(MFVideoArea) && area.Area.cx > 0 && area.Area.cy > 0) {
                        dispSrcX = (int)area.OffsetX.value;
                        dispSrcY = (int)area.OffsetY.value;
                        dispSrcW = (int)area.Area.cx;
                        dispSrcH = (int)area.Area.cy;
                    }
                }
            };

            ComPtr<IMFMediaType> curType;
            if (SUCCEEDED(
                    reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &curType)) &&
                curType) {
                updateMediaTypeInfo(curType.Get());
                UINT32 fpsNum = 0, fpsDen = 0;
                if (SUCCEEDED(MFGetAttributeRatio(curType.Get(), MF_MT_FRAME_RATE, &fpsNum, &fpsDen)) && fpsNum > 0 &&
                    fpsDen > 0) {
                    DWORD ms = (DWORD)((1000ULL * fpsDen) / fpsNum);
                    frameIntervalMs = (std::max)(16UL, (std::min)(100UL, ms));
                }
            }

            PROPVARIANT varDur{};
            PropVariantInit(&varDur);
            if (SUCCEEDED(reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE),
                                                           MF_PD_DURATION, &varDur))) {
                if (varDur.vt == VT_UI8)
                    durationHns = (LONGLONG)varDur.uhVal.QuadPart;
                else if (varDur.vt == VT_I8)
                    durationHns = varDur.hVal.QuadPart;
                PropVariantClear(&varDur);
            }

            if (videoW <= 0 || videoH <= 0) {
                reader.Reset();
                hasError = true;
                return false;
            }

            ReadNextFrame(owner);
            return true;
        }

        bool ReadNextFrame(MarkdownPreviewData* owner) {
            if (!reader || !owner || !owner->dcTarget || videoW <= 0 || videoH <= 0) return false;

            for (int tries = 0; tries < 4; ++tries) {
                DWORD streamIdx = 0, flags = 0;
                LONGLONG ts = 0;
                ComPtr<IMFSample> sample;
                HRESULT hr = reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, &streamIdx,
                                                &flags, &ts, &sample);
                if (FAILED(hr)) {
                    isPlaying = false;
                    return false;
                }
                if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
                    PROPVARIANT varPos{};
                    PropVariantInit(&varPos);
                    varPos.vt = VT_I8;
                    varPos.hVal.QuadPart = 0;
                    reader->SetCurrentPosition(GUID_NULL, varPos);
                    PropVariantClear(&varPos);
                    currentPosHns = 0;
                    isPlaying = false;
                    continue;
                }
                if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
                    ComPtr<IMFMediaType> newType;
                    if (SUCCEEDED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM),
                                                              &newType)) &&
                        newType) {
                        UINT32 nw = 0, nh = 0;
                        if (SUCCEEDED(MFGetAttributeSize(newType.Get(), MF_MT_FRAME_SIZE, &nw, &nh)) && nw > 0 &&
                            nh > 0) {
                            if ((int)nw != videoW || (int)nh != videoH) {
                                videoW = (int)nw;
                                videoH = (int)nh;
                                frameBitmap.Reset();
                            }
                            videoStride = (LONG)(videoW * 4);
                            UINT32 rawStride = 0;
                            if (SUCCEEDED(newType->GetUINT32(MF_MT_DEFAULT_STRIDE, &rawStride)) && rawStride != 0) {
                                videoStride = (LONG)(INT32)rawStride;
                            }
                            dispSrcX = 0;
                            dispSrcY = 0;
                            dispSrcW = videoW;
                            dispSrcH = videoH;
                            MFVideoArea area{};
                            UINT32 cb = 0;
                            if (SUCCEEDED(newType->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, (UINT8*)&area, sizeof(area),
                                                           &cb)) &&
                                cb == sizeof(MFVideoArea) && area.Area.cx > 0 && area.Area.cy > 0) {
                                dispSrcX = (int)area.OffsetX.value;
                                dispSrcY = (int)area.OffsetY.value;
                                dispSrcW = (int)area.Area.cx;
                                dispSrcH = (int)area.Area.cy;
                            }
                        }
                    }
                }
                if (!sample) continue;

                ComPtr<IMFMediaBuffer> buf;
                if (FAILED(sample->GetBufferByIndex(0, &buf)) || !buf) {
                    if (FAILED(sample->ConvertToContiguousBuffer(&buf)) || !buf) continue;
                }

                BYTE* srcPtr = nullptr;
                LONG pitch = videoStride ? videoStride : (LONG)(videoW * 4);
                DWORD curLen = 0;
                bool locked2d = false;

                ComPtr<IMF2DBuffer> buf2d;
                if (SUCCEEDED(buf.As(&buf2d)) && buf2d && SUCCEEDED(buf2d->Lock2D(&srcPtr, &pitch)) && srcPtr) {
                    locked2d = true;
                } else {
                    if (FAILED(buf->Lock(&srcPtr, nullptr, &curLen)) || !srcPtr) continue;
                    if (videoH > 0 && curLen >= (DWORD)(videoW * videoH * 4)) {
                        LONG inferredStride = (LONG)(curLen / (DWORD)videoH);
                        if (inferredStride >= (LONG)(videoW * 4)) {
                            pitch = (pitch < 0) ? -inferredStride : inferredStride;
                        }
                    }
                }

                const size_t rowBytes = (size_t)videoW * 4;
                const size_t needed = rowBytes * (size_t)videoH;
                if (locked2d || curLen >= (DWORD)((size_t)(pitch < 0 ? -pitch : pitch) * (size_t)videoH)) {
                    bgraBuf.resize(needed);
                    for (int y = 0; y < videoH; ++y) {
                        const BYTE* rowSrc = (pitch >= 0) ? (srcPtr + (size_t)y * (size_t)pitch)
                                                          : (srcPtr + (size_t)(videoH - 1 - y) * (size_t)(-pitch));
                        BYTE* rowDst = bgraBuf.data() + (size_t)y * rowBytes;
                        memcpy(rowDst, rowSrc, rowBytes);
                        for (size_t x = 3; x < rowBytes; x += 4) {
                            rowDst[x] = 255;
                        }
                    }
                    if (!frameBitmap) {
                        D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
                            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
                        owner->dcTarget->CreateBitmap(D2D1::SizeU((UINT32)videoW, (UINT32)videoH), bgraBuf.data(),
                                                      (UINT32)rowBytes, &props, &frameBitmap);
                    } else {
                        frameBitmap->CopyFromMemory(nullptr, bgraBuf.data(), (UINT32)rowBytes);
                    }
                    currentPosHns = ts;
                }
                if (locked2d)
                    buf2d->Unlock2D();
                else
                    buf->Unlock();
                return true;
            }
            return false;
        }

        bool SeekToFraction(MarkdownPreviewData* owner, float frac) {
            if (!reader || durationHns <= 0) return false;
            frac = (std::max)(0.0f, (std::min)(1.0f, frac));
            LONGLONG targetHns = static_cast<LONGLONG>(frac * static_cast<double>(durationHns));
            PROPVARIANT varPos{};
            PropVariantInit(&varPos);
            varPos.vt = VT_I8;
            varPos.hVal.QuadPart = targetHns;
            HRESULT hr = reader->SetCurrentPosition(GUID_NULL, varPos);
            PropVariantClear(&varPos);
            if (FAILED(hr)) return false;
            currentPosHns = targetHns;
            return ReadNextFrame(owner);
        }
    };

    bool mfStarted{false};
    std::unordered_map<std::wstring, std::shared_ptr<VideoPlayerState>> videoCache;
    std::vector<VideoHitTarget> videoTargets;
    std::shared_ptr<VideoPlayerState> scrubbingVideo;
    RECT scrubBounds{};
    struct ActiveTableScrollBar {
        TableData* table{nullptr};
        RECT rect{};
        int maxScroll{0};
        int page{0};
        int pos{0};
    };
    std::unordered_map<const TableData*, HWND> tableScrollBars;
    std::vector<ActiveTableScrollBar> frameTableScrollBars;

    ~MarkdownPreviewData() {
        ReleaseBackBuffer();
        for (auto& kv : tableScrollBars) {
            if (kv.second && IsWindow(kv.second)) DestroyWindow(kv.second);
        }
        tableScrollBars.clear();
        videoCache.clear();
        if (mfStarted) {
            MFShutdown();
            mfStarted = false;
        }
    }

    void ReleaseBackBuffer() {
        if (backBufDc) {
            if (backBufOldBmp) {
                SelectObject(backBufDc, backBufOldBmp);
                backBufOldBmp = nullptr;
            }
            if (backBufBmp) {
                DeleteObject(backBufBmp);
                backBufBmp = nullptr;
            }
            DeleteDC(backBufDc);
            backBufDc = nullptr;
        } else if (backBufBmp) {
            DeleteObject(backBufBmp);
            backBufBmp = nullptr;
        }
        backBufW = 0;
        backBufH = 0;
        backBufBound = false;
    }

    // Cached GDI backbuffer for WM_PAINT (avoids per-frame CreateCompatibleBitmap + BindDC)
    HDC backBufDc{nullptr};
    HBITMAP backBufBmp{nullptr};
    HGDIOBJ backBufOldBmp{nullptr};
    int backBufW{0};
    int backBufH{0};
    bool backBufBound{false};

    // Direct2D & DirectWrite Factories and Render Targets
    ComPtr<ID2D1Factory> d2dFactory;
    ComPtr<IDWriteFactory> dwriteFactory;
    ComPtr<ID2D1DCRenderTarget> dcTarget;

    // DirectWrite Text Formats
    ComPtr<IDWriteTextFormat> fmtH1;
    ComPtr<IDWriteTextFormat> fmtH2;
    ComPtr<IDWriteTextFormat> fmtH3;
    ComPtr<IDWriteTextFormat> fmtH4;
    ComPtr<IDWriteTextFormat> fmtH5;
    ComPtr<IDWriteTextFormat> fmtH6;
    ComPtr<IDWriteTextFormat> fmtBody;
    ComPtr<IDWriteTextFormat> fmtBodyBold;
    ComPtr<IDWriteTextFormat> fmtBodyItalic;
    ComPtr<IDWriteTextFormat> fmtBodyBoldItalic;
    ComPtr<IDWriteTextFormat> fmtCode;
    ComPtr<IDWriteTextFormat> fmtSmall;
    ComPtr<IDWriteTextFormat> fmtIcon;
};
