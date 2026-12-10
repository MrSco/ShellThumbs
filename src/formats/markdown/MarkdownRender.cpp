// SPDX-License-Identifier: MIT
// MarkdownRender.cpp: Direct2D viewport renderer, Win32 preview window, and COM entry points for Markdown.
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.System.h>
#pragma comment(lib, "windowsapp.lib")
#include "MarkdownLayout.hpp"
#include <commctrl.h>
#pragma comment(lib, "comctl32.lib")
#include "renderers/HeadingRenderer.hpp"
#include "renderers/BlockquoteRenderer.hpp"
#include "renderers/CodeBlockRenderer.hpp"
#include "renderers/TableRenderer.hpp"
#include "renderers/ListRenderer.hpp"
#include "renderers/MediaRenderer.hpp"
#include "renderers/HtmlBlockRenderer.hpp"
#include "renderers/MathRenderer.hpp"

static void RenderDocumentViewport(MarkdownPreviewData* data, int viewTop, int viewBottom, int contentWidth,
                                   int /*contentHeight*/) {
    if (!data || !data->dcTarget) return;

    int maxW = 880;
    int padX = 36;
    if (contentWidth > 880 + 72) {
        padX = (contentWidth - 880) / 2;
        maxW = 880;
    } else {
        padX = (contentWidth < 360) ? (std::max)(12, contentWidth / 20) : 36;
        maxW = (std::max)(120, contentWidth - padX * 2);
    }

    data->linkTargets.clear();
    data->abbrTargets.clear();
    data->toggleTargets.clear();
    data->copyTargets.clear();
    data->tableScrollTargets.clear();
    data->frameTableScrollBars.clear();
    data->videoTargets.clear();

    auto renderBlocks = [&](auto& self, const std::vector<BlockNode>& blocks, int indentLevel) -> void {
        for (const auto& block : blocks) {
            // Viewport Culling
            if (block.y + block.height < viewTop) continue;
            if (block.y > viewBottom) break;

            int drawY = block.y - viewTop;
            int bPadX = padX + indentLevel * 24;
            int bMaxW = maxW - indentLevel * 24;

            switch (block.type) {
            case BlockType::Heading:
                RenderHeadingBlock(data, block, drawY, bPadX, bMaxW);
                break;
            case BlockType::Paragraph:
                RenderParagraphBlock(data, block, drawY, bPadX, bMaxW);
                break;
            case BlockType::Blockquote:
                RenderBlockquoteBlock(data, block, drawY, bPadX, bMaxW, indentLevel, self);
                break;
            case BlockType::CodeBlock:
                RenderCodeBlock(data, block, drawY, bPadX, bMaxW);
                break;
            case BlockType::MathBlock:
                RenderMathBlock(data, block, drawY, bPadX, bMaxW);
                break;
            case BlockType::Table:
                RenderTableBlock(data, block, drawY, bPadX, bMaxW);
                break;
            case BlockType::List:
                RenderListBlock(data, block, drawY, bPadX, bMaxW, indentLevel, maxW, padX, self);
                break;
            case BlockType::ThematicBreak:
                RenderThematicBreakBlock(data, block, drawY, bPadX, bMaxW);
                break;
            case BlockType::Details:
                RenderDetailsBlock(data, block, drawY, bPadX, bMaxW, indentLevel, self);
                break;
            case BlockType::Video:
                RenderVideoBlock(data, block, drawY, bPadX, bMaxW);
                break;
            }
        }
    };
    renderBlocks(renderBlocks, data->blocks, 0);
}

// ─────────────────────────────────────────────────────────────────────────────
// Window Procedure & Interaction Handling
// ─────────────────────────────────────────────────────────────────────────────

static void OpenUrlExternal(HWND hwnd, const std::wstring& url) {
    if (url.empty()) return;

    auto* data = reinterpret_cast<MarkdownPreviewData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    std::wstring target = url;
    bool isWeb = (_wcsnicmp(target.c_str(), L"http://", 7) == 0 || _wcsnicmp(target.c_str(), L"https://", 8) == 0 ||
                  _wcsnicmp(target.c_str(), L"mailto:", 7) == 0);
    if (!isWeb && data && !data->baseDir.empty()) {
        target = ResolveLocalImagePath(data->baseDir, target);
    }

    // Inside prevhost.exe (Low-IL surrogate), ShellExecuteExW / CreateProcessW runs restricted.
    // For web/mailto URIs, use WinRT Launcher::LaunchUriAsync which routes through the Windows
    // Shell broker (RuntimeBroker) and works reliably from Low-IL prevhost.exe.
    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool launched = false;
    if (isWeb) {
        try {
            winrt::Windows::Foundation::Uri uri(target);
            auto op = winrt::Windows::System::Launcher::LaunchUriAsync(uri);
            op.Completed([](auto const&, winrt::Windows::Foundation::AsyncStatus) {});
            launched = true;
        } catch (...) {
            launched = false;
        }
    }

    // Fallback for local files or if WinRT Launcher fails: delegate to the running desktop
    // Explorer shell via IShellWindows -> IShellDispatch2::ShellExecute.
    ComPtr<IShellWindows> shellWindows;
    if (!launched &&
        SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&shellWindows))) &&
        shellWindows) {
        VARIANT vtLoc{};
        vtLoc.vt = VT_I4;
        vtLoc.lVal = 0;
        VARIANT vtEmpty{};
        vtEmpty.vt = VT_EMPTY;
        long lhwnd = 0;
        ComPtr<IDispatch> disp;
        if (SUCCEEDED(shellWindows->FindWindowSW(&vtLoc, &vtEmpty, SWC_DESKTOP, &lhwnd, SWFO_NEEDDISPATCH, &disp)) &&
            disp) {
            ComPtr<IShellBrowser> sb;
            if (SUCCEEDED(IUnknown_QueryService(disp.Get(), SID_STopLevelBrowser, IID_PPV_ARGS(&sb))) && sb) {
                ComPtr<IShellView> sv;
                if (SUCCEEDED(sb->QueryActiveShellView(&sv)) && sv) {
                    ComPtr<IDispatch> bgDisp;
                    if (SUCCEEDED(sv->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&bgDisp))) && bgDisp) {
                        ComPtr<IShellFolderViewDual> sfv;
                        if (SUCCEEDED(bgDisp.As(&sfv)) && sfv) {
                            ComPtr<IDispatch> appDisp;
                            if (SUCCEEDED(sfv->get_Application(&appDisp)) && appDisp) {
                                ComPtr<IShellDispatch2> sd;
                                if (SUCCEEDED(appDisp.As(&sd)) && sd) {
                                    BSTR bFile = SysAllocString(target.c_str());
                                    VARIANT vArgs{};
                                    vArgs.vt = VT_EMPTY;
                                    VARIANT vDir{};
                                    vDir.vt = VT_EMPTY;
                                    VARIANT vOp{};
                                    vOp.vt = VT_BSTR;
                                    vOp.bstrVal = SysAllocString(L"open");
                                    VARIANT vShow{};
                                    vShow.vt = VT_I4;
                                    vShow.lVal = SW_SHOWNORMAL;
                                    if (SUCCEEDED(sd->ShellExecute(bFile, vArgs, vDir, vOp, vShow))) {
                                        launched = true;
                                    }
                                    SysFreeString(bFile);
                                    SysFreeString(vOp.bstrVal);
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    if (SUCCEEDED(hrCo)) CoUninitialize();

    if (!launched) {
        if (reinterpret_cast<INT_PTR>(
                ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32) {
            SHELLEXECUTEINFOW sei{sizeof(sei)};
            sei.fMask = SEE_MASK_NOZONECHECKS | SEE_MASK_NOASYNC;
            sei.hwnd = hwnd;
            sei.lpVerb = L"open";
            sei.lpFile = target.c_str();
            sei.nShow = SW_SHOWNORMAL;
            if (!ShellExecuteExW(&sei)) {
                // Low-IL prevhost.exe fallback: launch via explorer.exe which delegates to the default browser.
                std::wstring cmd = L"explorer.exe \"" + target + L"\"";
                STARTUPINFOW si{sizeof(si)};
                PROCESS_INFORMATION pi{};
                if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
                    CloseHandle(pi.hThread);
                    CloseHandle(pi.hProcess);
                }
            }
        }
    }
}

static LRESULT CALLBACK MarkdownPreviewWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    char buf[64];
    sprintf_s(buf, "WndProc msg=0x%X", msg);
    Trace(buf);

    auto* data = reinterpret_cast<MarkdownPreviewData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_NCCREATE: {
        Trace("WndProc: WM_NCCREATE");
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        data = reinterpret_cast<MarkdownPreviewData*>(cs->lpCreateParams);
        data->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(data));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    case WM_CREATE: {
        Trace("WndProc: WM_CREATE");
        EnsureGdiplus();
        ApplyThemeToWindow(hwnd);
        return 0;
    }

    case WM_MOUSEACTIVATE:
        return MA_ACTIVATE;

    case WM_APP + 501: {
        // File modified notification from preview host: live reload document
        if (data && !data->filePath.empty()) {
            HANDLE hF = CreateFileW(data->filePath.c_str(), GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hF != INVALID_HANDLE_VALUE) {
                DWORD sz = GetFileSize(hF, nullptr);
                if (sz > 0 && sz != INVALID_FILE_SIZE) {
                    std::vector<uint8_t> fileBuf(sz);
                    DWORD rd = 0;
                    ReadFile(hF, fileBuf.data(), sz, &rd, nullptr);
                    CloseHandle(hF);
                    if (rd > 0) {
                        std::wstring newContent = DecodeUtf8OrAnsi(fileBuf.data(), rd);
                        if (!newContent.empty()) {
                            data->fullContent = newContent;
                            data->blocks = ParseMarkdownDocument(newContent);
                            data->layoutDirty = true;
                            data->lastLayoutWidth = 0;
                            RECT rcCl{};
                            GetClientRect(hwnd, &rcCl);
                            int clW = rcCl.right - rcCl.left;
                            int clH = rcCl.bottom - rcCl.top;
                            if (clW > 0) {
                                ComputeDocumentLayout(data, clW);
                                data->lastLayoutWidth = clW;
                                data->layoutDirty = false;
                                data->maxScroll = (std::max)(0, data->totalDocHeight - clH);
                                data->scrollPos = (std::min)(data->scrollPos, data->maxScroll);
                                SCROLLINFO si{sizeof(si)};
                                si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
                                si.nMin = 0;
                                si.nMax = data->totalDocHeight;
                                si.nPage = clH;
                                si.nPos = data->scrollPos;
                                SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
                            }
                            InvalidateRect(hwnd, nullptr, FALSE);
                        }
                    }
                } else {
                    CloseHandle(hF);
                }
            }
        }
        return 0;
    }

    case WM_IMAGE_DOWNLOADED: {
        if (data) {
            data->layoutDirty = true;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED: {
        if (data) {
            data->theme = GetMarkdownTheme(IsSystemDarkMode());
            EnsureD2D(data);
            data->layoutDirty = true;
            if (data->layoutDirty && data->clientWidth > 0) {
                ComputeDocumentLayout(data, data->clientWidth);
                data->layoutDirty = false;
                data->maxScroll = (std::max)(0, data->totalDocHeight - data->clientHeight);
                data->scrollPos = (std::min)(data->scrollPos, data->maxScroll);
                SCROLLINFO si{};
                si.cbSize = sizeof(si);
                si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
                si.nMin = 0;
                si.nMax = (std::max)(0, data->totalDocHeight - 1);
                si.nPage = (UINT)(std::max)(1, data->clientHeight);
                si.nPos = data->scrollPos;
                SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
            }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_SIZE: {
        Trace("WndProc: WM_SIZE");
        if (!data) return 0;
        int clientW = LOWORD(lp);
        int clientH = HIWORD(lp);
        data->clientWidth = clientW;
        data->clientHeight = clientH;

        if (data->layoutDirty || data->lastLayoutWidth != clientW) {
            Trace("WndProc: WM_SIZE before ComputeDocumentLayout");
            ComputeDocumentLayout(data, clientW);
            Trace("WndProc: WM_SIZE after ComputeDocumentLayout");
            data->lastLayoutWidth = clientW;
            data->layoutDirty = false;
        }

        data->maxScroll = (std::max)(0, data->totalDocHeight - clientH);
        data->scrollPos = (std::min)(data->scrollPos, data->maxScroll);

        SCROLLINFO si{sizeof(si)};
        si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        si.nMin = 0;
        si.nMax = data->totalDocHeight;
        si.nPage = (UINT)clientH;
        si.nPos = data->scrollPos;
        SetScrollInfo(hwnd, SB_VERT, &si, TRUE);

        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_HSCROLL: {
        if (!data || !lp) return 0;
        HWND sbHwnd = reinterpret_cast<HWND>(lp);
        TableData* targetTable = nullptr;
        for (const auto& kv : data->tableScrollBars) {
            if (kv.second == sbHwnd) {
                targetTable = const_cast<TableData*>(kv.first);
                break;
            }
        }
        if (!targetTable) return 0;

        SCROLLINFO si{sizeof(si), SIF_ALL};
        GetScrollInfo(sbHwnd, SB_CTL, &si);
        int maxPos = (std::max)(0, si.nMax - static_cast<int>(si.nPage));
        int newPos = targetTable->scrollX;
        switch (LOWORD(wp)) {
        case SB_LINELEFT:
            newPos -= 32;
            break;
        case SB_LINERIGHT:
            newPos += 32;
            break;
        case SB_PAGELEFT:
            newPos -= (std::max)(32, static_cast<int>(si.nPage) - 32);
            break;
        case SB_PAGERIGHT:
            newPos += (std::max)(32, static_cast<int>(si.nPage) - 32);
            break;
        case SB_THUMBTRACK:
            newPos = si.nTrackPos;
            break;
        case SB_THUMBPOSITION:
            newPos = static_cast<int>(static_cast<short>(HIWORD(wp)));
            break;
        case SB_LEFT:
            newPos = 0;
            break;
        case SB_RIGHT:
            newPos = maxPos;
            break;
        }
        newPos = (std::clamp)(newPos, 0, maxPos);
        if (newPos != targetTable->scrollX) {
            targetTable->scrollX = newPos;
            si.fMask = SIF_POS;
            si.nPos = newPos;
            SetScrollInfo(sbHwnd, SB_CTL, &si, TRUE);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_VSCROLL: {
        if (!data) return 0;
        int oldPos = data->scrollPos;
        int lineDelta = 28;
        int pageDelta = (std::max)(28, data->clientHeight - 40);

        switch (LOWORD(wp)) {
        case SB_LINEUP:
            data->scrollPos -= lineDelta;
            break;
        case SB_LINEDOWN:
            data->scrollPos += lineDelta;
            break;
        case SB_PAGEUP:
            data->scrollPos -= pageDelta;
            break;
        case SB_PAGEDOWN:
            data->scrollPos += pageDelta;
            break;
        case SB_THUMBTRACK: {
            SCROLLINFO si{sizeof(si), SIF_TRACKPOS};
            GetScrollInfo(hwnd, SB_VERT, &si);
            data->scrollPos = si.nTrackPos;
            break;
        }
        case SB_THUMBPOSITION: {
            data->scrollPos = (int)(short)HIWORD(wp);
            break;
        }
        case SB_TOP:
            data->scrollPos = 0;
            break;
        case SB_BOTTOM:
            data->scrollPos = data->maxScroll;
            break;
        }

        data->scrollPos = (std::max)(0, (std::min)(data->scrollPos, data->maxScroll));
        if (data->scrollPos != oldPos) {
            SCROLLINFO si{sizeof(si), SIF_POS};
            si.nPos = data->scrollPos;
            SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_MOUSEWHEEL: {
        if (!data) return 0;
        int totalDelta = data->wheelRemainder + GET_WHEEL_DELTA_WPARAM(wp);
        int oldPos = data->scrollPos;
        int scrollAmt = -(totalDelta * 56) / WHEEL_DELTA;
        data->wheelRemainder = (scrollAmt == 0) ? totalDelta : 0;
        if (scrollAmt == 0) return 0;
        data->scrollPos = (std::max)(0, (std::min)(data->scrollPos + scrollAmt, data->maxScroll));

        if (data->scrollPos != oldPos) {
            SCROLLINFO si{sizeof(si), SIF_POS};
            si.nPos = data->scrollPos;
            SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_LBUTTONDOWN: {
        SetFocus(hwnd);
        if (!data) return 0;
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        for (const auto& ts : data->tableScrollTargets) {
            if (PtInRect(&ts.trackBounds, pt) && ts.table && ts.maxScrollX > 0) {
                int trackW = ts.trackBounds.right - ts.trackBounds.left;
                int thumbW = ts.thumbBounds.right - ts.thumbBounds.left;
                if (!PtInRect(&ts.thumbBounds, pt)) {
                    int clickOffset = pt.x - ts.trackBounds.left - thumbW / 2;
                    int usable = (std::max)(1, trackW - thumbW);
                    ts.table->scrollX =
                        (std::clamp)((int)((float)clickOffset / (float)usable * ts.maxScrollX), 0, ts.maxScrollX);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                data->draggingTable = ts.table;
                data->dragStartX = pt.x;
                data->dragStartScrollX = ts.table->scrollX;
                data->dragTrackBounds = ts.trackBounds;
                data->dragMaxScrollX = ts.maxScrollX;
                SetCapture(hwnd);
                return 0;
            }
        }
        for (const auto& vt : data->videoTargets) {
            if (PtInRect(&vt.progressBounds, pt)) {
                auto it = data->videoCache.find(vt.resolvedPath);
                if (it != data->videoCache.end() && it->second && !it->second->hasError &&
                    it->second->durationHns > 0) {
                    data->scrubbingVideo = it->second;
                    data->scrubBounds = vt.progressBounds;
                    int w = (std::max)(1L, vt.progressBounds.right - vt.progressBounds.left);
                    float frac = static_cast<float>(pt.x - vt.progressBounds.left) / static_cast<float>(w);
                    data->scrubbingVideo->SeekToFraction(data, frac);
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }
        }
        return 0;
    }

    case WM_MOUSEMOVE: {
        if (!data) return 0;
        if (data->scrubbingVideo) {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            int w = (std::max)(1L, data->scrubBounds.right - data->scrubBounds.left);
            float frac = static_cast<float>(pt.x - data->scrubBounds.left) / static_cast<float>(w);
            data->scrubbingVideo->SeekToFraction(data, frac);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (data->draggingTable) {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            int trackW = data->dragTrackBounds.right - data->dragTrackBounds.left;
            int thumbW = (std::max)(32, (int)(trackW * 0.4f));
            int usable = (std::max)(1, trackW - thumbW);
            int deltaX = pt.x - data->dragStartX;
            int newX = data->dragStartScrollX + (int)((float)deltaX / (float)usable * data->dragMaxScrollX);
            newX = (std::clamp)(newX, 0, data->dragMaxScrollX);
            if (newX != data->draggingTable->scrollX) {
                data->draggingTable->scrollX = newX;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);

        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        std::wstring foundUrl;
        int foundLinkId = 0;
        for (const auto& target : data->linkTargets) {
            if (PtInRect(&target.bounds, pt)) {
                foundUrl = target.url;
                foundLinkId = target.linkId;
                break;
            }
        }
        int foundCopyId = 0;
        for (const auto& target : data->copyTargets) {
            if (PtInRect(&target.bounds, pt)) {
                foundCopyId = target.codeBlockId;
                break;
            }
        }
        bool needRepaint = false;
        if (foundUrl != data->hoveredUrl) {
            data->hoveredUrl = foundUrl;
            needRepaint = true;
        }
        if (foundLinkId != data->hoveredLinkId) {
            data->hoveredLinkId = foundLinkId;
            needRepaint = true;
        }
        if (foundCopyId != data->hoveredCopyBlockId) {
            data->hoveredCopyBlockId = foundCopyId;
            needRepaint = true;
        }
        std::wstring foundAbbr;
        for (const auto& target : data->abbrTargets) {
            if (PtInRect(&target.bounds, pt)) {
                foundAbbr = target.url;
                break;
            }
        }
        if (foundAbbr != data->hoveredAbbr) {
            data->hoveredAbbr = foundAbbr;
            if (!data->tooltipHwnd && !foundAbbr.empty()) {
                data->tooltipHwnd = CreateWindowExW(
                    WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT,
                    CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
                if (data->tooltipHwnd) {
                    TOOLINFOW ti{sizeof(ti)};
                    ti.uFlags = TTF_IDISHWND | TTF_TRACK | TTF_ABSOLUTE;
                    ti.hwnd = hwnd;
                    ti.uId = reinterpret_cast<UINT_PTR>(hwnd);
                    ti.lpszText = const_cast<LPWSTR>(foundAbbr.c_str());
                    SendMessageW(data->tooltipHwnd, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
                    SendMessageW(data->tooltipHwnd, TTM_SETMAXTIPWIDTH, 0, 400);
                }
            }
            if (data->tooltipHwnd) {
                TOOLINFOW ti{sizeof(ti)};
                ti.uFlags = TTF_IDISHWND | TTF_TRACK | TTF_ABSOLUTE;
                ti.hwnd = hwnd;
                ti.uId = reinterpret_cast<UINT_PTR>(hwnd);
                ti.lpszText = const_cast<LPWSTR>(foundAbbr.c_str());
                if (!foundAbbr.empty()) {
                    SendMessageW(data->tooltipHwnd, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&ti));
                    POINT scrPt = pt;
                    ClientToScreen(hwnd, &scrPt);
                    SendMessageW(data->tooltipHwnd, TTM_TRACKPOSITION, 0, MAKELPARAM(scrPt.x + 12, scrPt.y + 18));
                    SendMessageW(data->tooltipHwnd, TTM_TRACKACTIVATE, TRUE, reinterpret_cast<LPARAM>(&ti));
                } else {
                    SendMessageW(data->tooltipHwnd, TTM_TRACKACTIVATE, FALSE, reinterpret_cast<LPARAM>(&ti));
                }
            }
        }
        if (needRepaint) {
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_MOUSELEAVE: {
        bool needRepaint = false;
        if (data && (!data->hoveredUrl.empty() || data->hoveredLinkId != 0)) {
            data->hoveredUrl.clear();
            data->hoveredLinkId = 0;
            needRepaint = true;
        }
        if (data && !data->hoveredAbbr.empty()) {
            data->hoveredAbbr.clear();
            if (data->tooltipHwnd) {
                TOOLINFOW ti{sizeof(ti)};
                ti.uFlags = TTF_IDISHWND | TTF_TRACK | TTF_ABSOLUTE;
                ti.hwnd = hwnd;
                ti.uId = reinterpret_cast<UINT_PTR>(hwnd);
                SendMessageW(data->tooltipHwnd, TTM_TRACKACTIVATE, FALSE, reinterpret_cast<LPARAM>(&ti));
            }
        }
        if (data && data->hoveredCopyBlockId != 0) {
            data->hoveredCopyBlockId = 0;
            needRepaint = true;
        }
        if (needRepaint) {
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_SETCURSOR: {
        if (data && LOWORD(lp) == HTCLIENT) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);

            for (const auto& target : data->copyTargets) {
                if (PtInRect(&target.bounds, pt)) {
                    SetCursor(LoadCursor(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            for (const auto& target : data->linkTargets) {
                if (PtInRect(&target.bounds, pt)) {
                    SetCursor(LoadCursor(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            for (const auto& target : data->toggleTargets) {
                if (PtInRect(&target.bounds, pt)) {
                    SetCursor(LoadCursor(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            for (const auto& target : data->videoTargets) {
                if (PtInRect(&target.bounds, pt)) {
                    SetCursor(LoadCursor(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            SetCursor(LoadCursor(nullptr, IDC_ARROW));
            return TRUE;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    case WM_TIMER: {
        if (wp == 9999) {
            KillTimer(hwnd, 9999);
            if (data) {
                data->copiedCopyBlockId = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        if (wp == 9998 && data) {
            DWORD now = GetTickCount();
            bool anyPlaying = false;
            bool anyUpdated = false;
            for (auto& kv : data->videoCache) {
                auto& vp = kv.second;
                if (vp && vp->isPlaying) {
                    if (now - vp->lastTick >= vp->frameIntervalMs) {
                        vp->lastTick = now;
                        if (vp->ReadNextFrame(data)) {
                            anyUpdated = true;
                        }
                    }
                    if (vp->isPlaying) anyPlaying = true;
                }
            }
            if (!anyPlaying) {
                KillTimer(hwnd, 9998);
            }
            if (anyUpdated || !anyPlaying) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        break;
    }

    case WM_LBUTTONUP: {
        if (!data) return 0;
        if (data->scrubbingVideo) {
            ReleaseCapture();
            data->scrubbingVideo.reset();
            return 0;
        }
        if (data->draggingTable) {
            ReleaseCapture();
            data->draggingTable = nullptr;
            return 0;
        }
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};

        // 0. Check Copy Targets (Copy Code Block to Clipboard)
        for (const auto& ct : data->copyTargets) {
            if (PtInRect(&ct.bounds, pt)) {
                CopyTextToClipboard(hwnd, ct.codeText);
                data->copiedCopyBlockId = ct.codeBlockId;
                SetTimer(hwnd, 9999, 1500, nullptr);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }

        // 1. Check Toggle Targets (Expand / Collapse)
        for (const auto& tt : data->toggleTargets) {
            if (PtInRect(&tt.bounds, pt)) {
                auto toggleBlock = [&](auto& self, std::vector<BlockNode>& blocks) -> bool {
                    for (auto& b : blocks) {
                        if (b.type == BlockType::Details && b.detailsId == tt.detailsId) {
                            b.isOpen = !b.isOpen;
                            return true;
                        }
                        if (self(self, b.childBlocks)) return true;
                    }
                    return false;
                };
                toggleBlock(toggleBlock, data->blocks);

                ComputeDocumentLayout(data, data->clientWidth);
                data->maxScroll = (std::max)(0, data->totalDocHeight - data->clientHeight);
                data->scrollPos = (std::min)(data->scrollPos, data->maxScroll);
                SetScrollPos(hwnd, SB_VERT, data->scrollPos, TRUE);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }

        // 1.5 Check Video Targets (Play / Pause MP4)
        for (const auto& vt : data->videoTargets) {
            if (PtInRect(&vt.bounds, pt)) {
                auto it = data->videoCache.find(vt.resolvedPath);
                if (it != data->videoCache.end() && it->second && !it->second->hasError) {
                    auto& vp = it->second;
                    vp->isPlaying = !vp->isPlaying;
                    if (vp->isPlaying) {
                        vp->lastTick = GetTickCount();
                        SetTimer(hwnd, 9998, 33, nullptr);
                    } else {
                        bool anyPlaying = false;
                        for (const auto& kv : data->videoCache) {
                            if (kv.second && kv.second->isPlaying) {
                                anyPlaying = true;
                                break;
                            }
                        }
                        if (!anyPlaying) KillTimer(hwnd, 9998);
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
        }

        // 2. Check Link Targets (External URLs & Relative Scroll-To-View)
        for (const auto& target : data->linkTargets) {
            if (PtInRect(&target.bounds, pt)) {
                if (!target.url.empty() && target.url[0] == L'#') {
                    // Relative Anchor Link (Scroll to Heading)
                    std::wstring anchor = target.url.substr(1);

                    // URL decode %xx
                    std::string u8;
                    for (size_t a = 0; a < anchor.size();) {
                        if (anchor[a] == L'%' && a + 2 < anchor.size()) {
                            wchar_t hex[3] = {anchor[a + 1], anchor[a + 2], 0};
                            u8 += (char)wcstol(hex, nullptr, 16);
                            a += 3;
                        } else {
                            u8 += (char)anchor[a++];
                        }
                    }
                    wchar_t decoded[512]{};
                    MultiByteToWideChar(CP_UTF8, 0, u8.c_str(), -1, decoded, 512);
                    std::wstring searchSlug = MakeHeadingSlug(decoded);

                    for (const auto& ht : data->headingTargets) {
                        if (ht.slug.find(searchSlug) != std::wstring::npos ||
                            searchSlug.find(ht.slug) != std::wstring::npos) {
                            data->scrollPos = (std::max)(0, (std::min)(ht.y - 16, data->maxScroll));
                            SetScrollPos(hwnd, SB_VERT, data->scrollPos, TRUE);
                            InvalidateRect(hwnd, nullptr, FALSE);
                            return 0;
                        }
                    }
                } else {
                    OpenUrlExternal(hwnd, target.url);
                }
                return 0;
            }
        }
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        Trace("WndProc: WM_PAINT start");
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (!data) {
            EndPaint(hwnd, &ps);
            return 0;
        }

        RECT rcClient;
        GetClientRect(hwnd, &rcClient);
        int w = rcClient.right - rcClient.left;
        int h = rcClient.bottom - rcClient.top;

        if (w > 0 && h > 0) {
            Trace("WndProc: WM_PAINT EnsureD2D");
            EnsureD2D(data);

            if (data->layoutDirty || data->lastLayoutWidth != w) {
                Trace("WndProc: WM_PAINT before ComputeDocumentLayout");
                ComputeDocumentLayout(data, w);
                Trace("WndProc: WM_PAINT after ComputeDocumentLayout");
                data->lastLayoutWidth = w;
                data->layoutDirty = false;
                data->maxScroll = (std::max)(0, data->totalDocHeight - h);
                data->scrollPos = (std::min)(data->scrollPos, data->maxScroll);
            }

            if (data->dcTarget) {
                if (!data->backBufDc || data->backBufW != w || data->backBufH != h) {
                    data->ReleaseBackBuffer();
                    data->backBufDc = CreateCompatibleDC(hdc);
                    if (data->backBufDc) {
                        data->backBufBmp = CreateCompatibleBitmap(hdc, w, h);
                        if (data->backBufBmp) {
                            data->backBufOldBmp = SelectObject(data->backBufDc, data->backBufBmp);
                            data->backBufW = w;
                            data->backBufH = h;
                        } else {
                            data->ReleaseBackBuffer();
                        }
                    }
                }

                if (data->backBufDc) {
                    HRESULT hrBind = S_OK;
                    if (!data->backBufBound) {
                        Trace("WndProc: WM_PAINT before BindDC");
                        hrBind = data->dcTarget->BindDC(data->backBufDc, &rcClient);
                        data->backBufBound = SUCCEEDED(hrBind);
                    }
                    if (SUCCEEDED(hrBind)) {
                        Trace("WndProc: WM_PAINT before BeginDraw");
                        data->dcTarget->BeginDraw();
                        data->dcTarget->Clear(data->theme.bgD2D);

                        int viewTop = data->scrollPos;
                        int viewBottom = data->scrollPos + h;
                        Trace("WndProc: WM_PAINT before RenderDocumentViewport");
                        RenderDocumentViewport(data, viewTop, viewBottom, w, h);
                        Trace("WndProc: WM_PAINT after RenderDocumentViewport");

                        HRESULT hrEnd = data->dcTarget->EndDraw();
                        if (SUCCEEDED(hrEnd)) {
                            BitBlt(hdc, 0, 0, w, h, data->backBufDc, 0, 0, SRCCOPY);
                        } else if (hrEnd == D2DERR_RECREATE_TARGET) {
                            data->dcTarget.Reset();
                            data->ReleaseBackBuffer();
                            data->imageCache.clear();
                            data->brokenImageBitmap.Reset();
                            InvalidateRect(hwnd, nullptr, FALSE);
                        }
                    }
                }

                // Sync native Windows horizontal scrollbar controls for visible wide tables
                for (auto& kv : data->tableScrollBars) {
                    bool stillActive = false;
                    for (const auto& act : data->frameTableScrollBars) {
                        if (act.table == kv.first) {
                            stillActive = true;
                            break;
                        }
                    }
                    if (!stillActive && kv.second && IsWindowVisible(kv.second)) {
                        ShowWindow(kv.second, SW_HIDE);
                    }
                }
                for (const auto& act : data->frameTableScrollBars) {
                    HWND& sb = data->tableScrollBars[act.table];
                    if (!sb) {
                        sb = CreateWindowExW(0, L"SCROLLBAR", L"", WS_CHILD | WS_VISIBLE | SBS_HORZ, act.rect.left,
                                             act.rect.top, act.rect.right - act.rect.left,
                                             act.rect.bottom - act.rect.top, hwnd, nullptr, GetModuleHandleW(nullptr),
                                             nullptr);
                        if (sb) {
                            SetWindowTheme(sb, data->theme.isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
                        }
                    }
                    if (sb) {
                        RECT curRc{};
                        GetWindowRect(sb, &curRc);
                        MapWindowPoints(HWND_DESKTOP, hwnd, reinterpret_cast<LPPOINT>(&curRc), 2);
                        if (curRc.left != act.rect.left || curRc.top != act.rect.top || curRc.right != act.rect.right ||
                            curRc.bottom != act.rect.bottom) {
                            SetWindowPos(sb, nullptr, act.rect.left, act.rect.top, act.rect.right - act.rect.left,
                                         act.rect.bottom - act.rect.top,
                                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                        } else if (!IsWindowVisible(sb)) {
                            ShowWindow(sb, SW_SHOWNA);
                        }
                        SCROLLINFO si{sizeof(si)};
                        si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
                        si.nMin = 0;
                        si.nMax = act.maxScroll;
                        si.nPage = static_cast<UINT>(act.page);
                        si.nPos = act.pos;
                        SetScrollInfo(sb, SB_CTL, &si, TRUE);
                    }
                }
            }
        }
        Trace("WndProc: WM_PAINT end");
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_PRINTCLIENT: {
        HDC hdc = (HDC)wp;
        if (!data || !hdc) return 0;

        RECT rcClient;
        GetClientRect(hwnd, &rcClient);
        int w = rcClient.right - rcClient.left;
        int h = rcClient.bottom - rcClient.top;

        if (w > 0 && h > 0) {
            EnsureD2D(data);
            if (data->layoutDirty || data->lastLayoutWidth != w) {
                ComputeDocumentLayout(data, w);
                data->lastLayoutWidth = w;
                data->layoutDirty = false;
                data->maxScroll = (std::max)(0, data->totalDocHeight - h);
                data->scrollPos = (std::min)(data->scrollPos, data->maxScroll);
            }
            if (data->dcTarget) {
                HDC memDc = CreateCompatibleDC(hdc);
                HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
                HGDIOBJ oldBmp = SelectObject(memDc, memBmp);

                data->backBufBound = false;
                if (SUCCEEDED(data->dcTarget->BindDC(memDc, &rcClient))) {
                    data->dcTarget->BeginDraw();
                    data->dcTarget->Clear(data->theme.bgD2D);
                    RenderDocumentViewport(data, data->scrollPos, data->scrollPos + h, w, h);
                    HRESULT hrEnd = data->dcTarget->EndDraw();
                    if (SUCCEEDED(hrEnd)) {
                        BitBlt(hdc, 0, 0, w, h, memDc, 0, 0, SRCCOPY);
                    } else if (hrEnd == D2DERR_RECREATE_TARGET) {
                        data->dcTarget.Reset();
                        data->imageCache.clear();
                        data->brokenImageBitmap.Reset();
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }

                SelectObject(memDc, oldBmp);
                DeleteObject(memBmp);
                DeleteDC(memDc);

                // Sync native Windows horizontal scrollbar controls for visible wide tables
                for (auto& kv : data->tableScrollBars) {
                    bool stillActive = false;
                    for (const auto& act : data->frameTableScrollBars) {
                        if (act.table == kv.first) {
                            stillActive = true;
                            break;
                        }
                    }
                    if (!stillActive && kv.second && IsWindowVisible(kv.second)) {
                        ShowWindow(kv.second, SW_HIDE);
                    }
                }
                for (const auto& act : data->frameTableScrollBars) {
                    HWND& sb = data->tableScrollBars[act.table];
                    if (!sb) {
                        sb = CreateWindowExW(0, L"SCROLLBAR", L"", WS_CHILD | WS_VISIBLE | SBS_HORZ, act.rect.left,
                                             act.rect.top, act.rect.right - act.rect.left,
                                             act.rect.bottom - act.rect.top, hwnd, nullptr, GetModuleHandleW(nullptr),
                                             nullptr);
                        if (sb) {
                            SetWindowTheme(sb, data->theme.isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
                        }
                    }
                    if (sb) {
                        RECT curRc{};
                        GetWindowRect(sb, &curRc);
                        MapWindowPoints(HWND_DESKTOP, hwnd, reinterpret_cast<LPPOINT>(&curRc), 2);
                        if (curRc.left != act.rect.left || curRc.top != act.rect.top || curRc.right != act.rect.right ||
                            curRc.bottom != act.rect.bottom) {
                            SetWindowPos(sb, nullptr, act.rect.left, act.rect.top, act.rect.right - act.rect.left,
                                         act.rect.bottom - act.rect.top,
                                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                        } else if (!IsWindowVisible(sb)) {
                            ShowWindow(sb, SW_SHOWNA);
                        }
                        SCROLLINFO si{sizeof(si)};
                        si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
                        si.nMin = 0;
                        si.nMax = act.maxScroll;
                        si.nPage = static_cast<UINT>(act.page);
                        si.nPos = act.pos;
                        SetScrollInfo(sb, SB_CTL, &si, TRUE);
                    }
                }
            }
        }
        return 0;
    }

    case WM_NCDESTROY: {
        delete data;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    }

    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void RegisterMarkdownWindowClass() {
    static bool s_registered = false;
    if (s_registered) return;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = MarkdownPreviewWndProc;
    wc.cbWndExtra = sizeof(void*);
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = MARKDOWN_PREVIEW_WINDOW_CLASS;

    RegisterClassExW(&wc);
    s_registered = true;
}

static bool ReadStreamBytes(IStream* stream, std::vector<uint8_t>& out) {
    if (!stream) return false;
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;

    ULONG size = (ULONG)stat.cbSize.QuadPart;
    if (size == 0) return false;

    out.resize(size);
    LARGE_INTEGER li{};
    stream->Seek(li, STREAM_SEEK_SET, nullptr);

    ULONG read = 0;
    HRESULT hr = stream->Read(out.data(), size, &read);
    return SUCCEEDED(hr) && read > 0;
}

static std::wstring DecodeUtf8OrAnsi(const uint8_t* data, size_t size) {
    if (!data || size == 0) return L"";

    if (size >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
        data += 3;
        size -= 3;
    }

    int wideLen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (LPCCH)data, (int)size, nullptr, 0);
    if (wideLen > 0) {
        std::wstring res(wideLen, 0);
        MultiByteToWideChar(CP_UTF8, 0, (LPCCH)data, (int)size, res.data(), wideLen);
        return res;
    }

    wideLen = MultiByteToWideChar(CP_ACP, 0, (LPCCH)data, (int)size, nullptr, 0);
    if (wideLen > 0) {
        std::wstring res(wideLen, 0);
        MultiByteToWideChar(CP_ACP, 0, (LPCCH)data, (int)size, res.data(), wideLen);
        return res;
    }

    return L"";
}

static HRESULT RenderMarkdownCommon(const std::wstring& mdContent, LPCWSTR filePath, HWND parentHwnd) {
    Trace("RenderMarkdownCommon 1");
    if (!parentHwnd || !IsWindow(parentHwnd)) return E_INVALIDARG;

    RegisterMarkdownWindowClass();
    Trace("RenderMarkdownCommon 2: Class registered");

    RECT rcParent;
    GetClientRect(parentHwnd, &rcParent);
    int w = rcParent.right - rcParent.left;
    int h = rcParent.bottom - rcParent.top;

    auto* data = new MarkdownPreviewData();
    data->fullContent = mdContent;
    if (filePath) {
        data->filePath = filePath;
        wchar_t dir[MAX_PATH];
        wcscpy_s(dir, filePath);
        PathRemoveFileSpecW(dir);
        data->baseDir = dir;
    }
    data->theme = GetMarkdownTheme(IsSystemDarkMode());
    Trace("RenderMarkdownCommon 3: Parse start");
    data->blocks = ParseMarkdownDocument(mdContent);
    Trace("RenderMarkdownCommon 4: Parse done");

    HWND hwnd = CreateWindowExW(0, MARKDOWN_PREVIEW_WINDOW_CLASS, L"",
                                WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, w, h,
                                parentHwnd, nullptr, GetModuleHandleW(nullptr), data);

    Trace("RenderMarkdownCommon 5: CreateWindowExW done");

    if (!hwnd) {
        delete data;
        return E_FAIL;
    }

    return S_OK;
}

} // anonymous namespace

HRESULT RenderMarkdownStreamToWindow(IStream* stream, HWND parentHwnd) {
    if (!stream || !parentHwnd) return E_INVALIDARG;
    std::vector<uint8_t> bytes;
    if (!ReadStreamBytes(stream, bytes)) return E_FAIL;

    std::wstring content = DecodeUtf8OrAnsi(bytes.data(), bytes.size());
    if (content.empty()) return E_FAIL;

    std::wstring filePath;
    STATSTG stat{};
    if (SUCCEEDED(stream->Stat(&stat, STATFLAG_DEFAULT)) && stat.pwcsName) {
        filePath = stat.pwcsName;
        CoTaskMemFree(stat.pwcsName);
    }

    return RenderMarkdownCommon(content, filePath.empty() ? nullptr : filePath.c_str(), parentHwnd);
}

HRESULT RenderMarkdownToWindow(LPCWSTR filePath, HWND parentHwnd) {
    if (!filePath || !parentHwnd) return E_INVALIDARG;

    HANDLE hFile = CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());

    DWORD size = GetFileSize(hFile, nullptr);
    if (size == 0 || size == INVALID_FILE_SIZE) {
        CloseHandle(hFile);
        return E_FAIL;
    }

    std::vector<uint8_t> buffer(size);
    DWORD read = 0;
    ReadFile(hFile, buffer.data(), size, &read, nullptr);
    CloseHandle(hFile);

    if (read == 0) return E_FAIL;

    std::wstring content = DecodeUtf8OrAnsi(buffer.data(), read);
    if (content.empty()) return E_FAIL;

    return RenderMarkdownCommon(content, filePath, parentHwnd);
}

} // namespace ShellThumbs
