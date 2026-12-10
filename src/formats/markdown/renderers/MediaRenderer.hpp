// SPDX-License-Identifier: MIT
// MediaRenderer.hpp: Direct2D renderer for Markdown video player cards.
#pragma once

#include "../MarkdownLayout.hpp"

/// Renders a `BlockType::Video` interactive video player card and registers its click hit target.
static void RenderVideoBlock(MarkdownPreviewData* data, const BlockNode& block, int drawY, int bPadX, int bMaxW) {
    if (!IsMarkdownVideoPlayerEnabled()) {
        int phW = (std::min)(bMaxW, 420);
        D2D1_ROUNDED_RECT rr{D2D1::RectF((float)bPadX + 0.5f, (float)drawY + 0.5f, (float)(bPadX + phW) - 0.5f,
                                         (float)(drawY + 38) - 0.5f),
                             6.0f, 6.0f};
        ComPtr<ID2D1SolidColorBrush> bBg, bBrd, bTxt;
        data->dcTarget->CreateSolidColorBrush(data->theme.tableHeaderBgD2D, &bBg);
        data->dcTarget->CreateSolidColorBrush(data->theme.borderD2D, &bBrd);
        data->dcTarget->CreateSolidColorBrush(data->theme.textSecondaryD2D, &bTxt);
        data->dcTarget->FillRoundedRectangle(&rr, bBg.Get());
        data->dcTarget->DrawRoundedRectangle(&rr, bBrd.Get(), 1.0f);
        std::wstring label = L"[Video (player disabled): " + block.videoSrc + L"]";
        D2D1_RECT_F txtR =
            D2D1::RectF((float)(bPadX + 12), (float)(drawY + 8), (float)(bPadX + phW - 12), (float)(drawY + 32));
        data->dcTarget->DrawText(label.c_str(), (UINT32)label.size(), data->fmtSmall.Get(), &txtR, bTxt.Get());
        return;
    }
    std::wstring resolved = block.videoSrc;
    bool isWeb = (resolved.compare(0, 7, L"http://") == 0 || resolved.compare(0, 8, L"https://") == 0);
    if (isWeb) {
        if (!ShouldLoadRemoteAsset(resolved)) {
            resolved.clear();
        } else {
            std::wstring localCached = GetLocalCachePathForUrl(resolved, L".mp4");
            resolved = PathFileExistsW(localCached.c_str()) ? localCached : L"";
        }
    } else {
        resolved = ResolveLocalImagePath(data->baseDir, resolved);
    }
    auto it = resolved.empty() ? data->videoCache.end() : data->videoCache.find(resolved);
    auto vp = (it != data->videoCache.end()) ? it->second : nullptr;

    int natW = (vp && vp->dispSrcW > 0) ? vp->dispSrcW : ((vp && vp->videoW > 0) ? vp->videoW : 480);
    int natH = (vp && vp->dispSrcH > 0) ? vp->dispSrcH : ((vp && vp->videoH > 0) ? vp->videoH : 270);
    int dispW = (block.videoReqW > 0) ? block.videoReqW : (std::min)(natW, bMaxW);
    if (dispW > bMaxW) dispW = bMaxW;
    int dispH = (block.videoReqH > 0) ? block.videoReqH : (natW > 0 ? (dispW * natH) / natW : 270);
    if (block.videoReqW > 0 && block.videoReqH > 0 && dispW < block.videoReqW) {
        dispH = (block.videoReqH * dispW) / block.videoReqW;
    }
    if (dispH > 480 && block.videoReqH == 0) {
        dispW = (dispW * 480) / (std::max)(1, dispH);
        dispH = 480;
    }
    dispH = (std::max)(80, dispH);

    D2D1_RECT_F vRect = D2D1::RectF((float)bPadX, (float)drawY, (float)(bPadX + dispW), (float)(drawY + dispH));

    ComPtr<ID2D1SolidColorBrush> bBg, bBorder;
    data->dcTarget->CreateSolidColorBrush(D2D1::ColorF(0.07f, 0.08f, 0.10f), &bBg);
    data->dcTarget->CreateSolidColorBrush(data->theme.borderD2D, &bBorder);
    data->dcTarget->FillRectangle(vRect, bBg.Get());

    if (vp && vp->frameBitmap) {
        D2D1_RECT_F srcRect = D2D1::RectF((float)vp->dispSrcX, (float)vp->dispSrcY,
                                          (float)(vp->dispSrcX + (vp->dispSrcW > 0 ? vp->dispSrcW : vp->videoW)),
                                          (float)(vp->dispSrcY + (vp->dispSrcH > 0 ? vp->dispSrcH : vp->videoH)));
        data->dcTarget->DrawBitmap(vp->frameBitmap.Get(), vRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &srcRect);
    } else {
        ComPtr<ID2D1SolidColorBrush> bMsg;
        data->dcTarget->CreateSolidColorBrush(data->theme.textSecondaryD2D, &bMsg);
        std::wstring msg = L"Video: " + block.videoSrc;
        D2D1_RECT_F msgRect =
            D2D1::RectF(vRect.left + 12.0f, vRect.bottom - 28.0f, vRect.right - 12.0f, vRect.bottom - 6.0f);
        data->dcTarget->DrawText(msg.c_str(), (UINT32)msg.size(), data->fmtSmall.Get(), &msgRect, bMsg.Get());
    }

    // Subtle bottom progress bar
    if (vp && vp->durationHns > 0) {
        float pct = (float)((double)vp->currentPosHns / (double)vp->durationHns);
        pct = (std::max)(0.0f, (std::min)(1.0f, pct));
        ComPtr<ID2D1SolidColorBrush> bTrack, bProg;
        data->dcTarget->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.25f), &bTrack);
        data->dcTarget->CreateSolidColorBrush(data->theme.accentD2D, &bProg);
        D2D1_RECT_F trk = D2D1::RectF(vRect.left, vRect.bottom - 5.0f, vRect.right, vRect.bottom);
        D2D1_RECT_F prg = D2D1::RectF(vRect.left, vRect.bottom - 5.0f, vRect.left + dispW * pct, vRect.bottom);
        data->dcTarget->FillRectangle(trk, bTrack.Get());
        data->dcTarget->FillRectangle(prg, bProg.Get());
    }

    // Centered Play button overlay when paused
    if (!vp || !vp->isPlaying) {
        float cx = (vRect.left + vRect.right) * 0.5f;
        float cy = (vRect.top + vRect.bottom) * 0.5f;
        ComPtr<ID2D1SolidColorBrush> bCircle, bPlay;
        data->dcTarget->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.62f), &bCircle);
        data->dcTarget->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.95f), &bPlay);
        data->dcTarget->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 26.0f, 26.0f), bCircle.Get());
        data->dcTarget->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 26.0f, 26.0f), bBorder.Get(), 1.2f);
        ComPtr<ID2D1Factory> d2dFac;
        data->dcTarget->GetFactory(&d2dFac);
        ComPtr<ID2D1PathGeometry> tri;
        ComPtr<ID2D1GeometrySink> sink;
        if (d2dFac && SUCCEEDED(d2dFac->CreatePathGeometry(&tri)) && SUCCEEDED(tri->Open(&sink))) {
            sink->BeginFigure(D2D1::Point2F(cx - 7.0f, cy - 10.0f), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(cx + 11.0f, cy));
            sink->AddLine(D2D1::Point2F(cx - 7.0f, cy + 10.0f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            data->dcTarget->FillGeometry(tri.Get(), bPlay.Get());
        }
    }

    MarkdownPreviewData::VideoHitTarget vht;
    vht.bounds = {bPadX, drawY, bPadX + dispW, drawY + dispH};
    vht.progressBounds = {bPadX, drawY + dispH - 16, bPadX + dispW, drawY + dispH};
    vht.resolvedPath = resolved;
    data->videoTargets.push_back(std::move(vht));
    return;
}
