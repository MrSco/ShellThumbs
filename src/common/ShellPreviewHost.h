// SPDX-License-Identifier: MIT
// ShellPreviewHost.h: Double-buffered Win32 preview canvas host with aspect-fit rendering
// and optional file-change watching for Explorer's preview pane (prevhost.exe).
#pragma once
#include <windows.h>
#include <functional>
#include <string>

namespace ShellThumbs {

typedef std::function<HRESULT(UINT width, UINT height, HBITMAP* outBitmap)> PreviewBitmapRenderCallback;

class ShellPreviewHost {
  public:
    ShellPreviewHost();
    ~ShellPreviewHost();

    HRESULT Create(HWND parent, const RECT& rect);
    void Destroy();
    void SetRect(const RECT& rect);
    void Show(int cmdShow);
    HWND GetHwnd() const { return hwnd_; }

    void SetBitmapRenderCallback(PreviewBitmapRenderCallback cb);
    void SetStaticBitmap(HBITMAP hbmp);
    void Refresh();

    void StartWatchingFile(const std::wstring& filePath, std::function<void()> onFileChanged);
    void StopWatchingFile();

  private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void OnPaint(HDC hdc);
    void UpdateBitmap(UINT w, UINT h);
    void RefreshBackgroundBrush();

    HWND hwnd_{nullptr};
    HWND parent_{nullptr};
    HBITMAP cachedBmp_{nullptr};
    UINT bmpW_{0};
    UINT bmpH_{0};
    PreviewBitmapRenderCallback renderCb_{nullptr};
    HBRUSH bgBrush_{nullptr};
    bool isDarkMode_{false};

    std::wstring watchPath_;
    FILETIME lastWriteTime_{0, 0};
    std::function<void()> fileChangedCb_{nullptr};
};

} // namespace ShellThumbs
