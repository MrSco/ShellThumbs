// SPDX-License-Identifier: MIT
// UniversalHandlers.h: COM thumbnail provider (IThumbnailProvider / IExtractImage) and
// preview handler (IPreviewHandler) classes shared across all registered formats.
#pragma once
#include <windows.h>
#include <thumbcache.h>
#include <propsys.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <string>
#include "../common/FormatRegistry.h"
#include "../common/ShellPreviewHost.h"

namespace ShellThumbs {

class UniversalThumbnailProvider final : public IThumbnailProvider,
                                         public IExtractImage,
                                         public IPersistFile,
                                         public IInitializeWithStream,
                                         public IInitializeWithFile,
                                         public IInitializeWithItem {
  public:
    explicit UniversalThumbnailProvider(const FormatDescriptor* desc);

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    // IThumbnailProvider
    HRESULT STDMETHODCALLTYPE GetThumbnail(UINT edge, HBITMAP* bitmap, WTS_ALPHATYPE* alpha) override;

    // IExtractImage
    HRESULT STDMETHODCALLTYPE GetLocation(LPWSTR pszPathBuffer, DWORD cch, DWORD* pdwPriority, const SIZE* prgSize,
                                          DWORD dwRecClrDepth, DWORD* pdwFlags) override;
    HRESULT STDMETHODCALLTYPE Extract(HBITMAP* phBmpThumbnail) override;

    // IPersistFile
    HRESULT STDMETHODCALLTYPE GetClassID(CLSID* pClassID) override;
    HRESULT STDMETHODCALLTYPE IsDirty() override;
    HRESULT STDMETHODCALLTYPE Load(LPCOLESTR pszFileName, DWORD dwMode) override;
    HRESULT STDMETHODCALLTYPE Save(LPCOLESTR pszFileName, BOOL fRemember) override;
    HRESULT STDMETHODCALLTYPE SaveCompleted(LPCOLESTR pszFileName) override;
    HRESULT STDMETHODCALLTYPE GetCurFile(LPOLESTR* ppszFileName) override;

    // Initializers
    HRESULT STDMETHODCALLTYPE Initialize(IStream* stream, DWORD mode) override;
    HRESULT STDMETHODCALLTYPE Initialize(LPCWSTR pszFilePath, DWORD grfMode) override;
    HRESULT STDMETHODCALLTYPE Initialize(IShellItem* psi, DWORD grfMode) override;

  private:
    ~UniversalThumbnailProvider();
    LONG refs_{1};
    const FormatDescriptor* desc_;
    Microsoft::WRL::ComPtr<IStream> stream_;
    std::wstring filePath_;
    UINT reqEdge_{256};
};

class UniversalPreviewHandler final : public IPreviewHandler,
                                      public IInitializeWithStream,
                                      public IInitializeWithFile,
                                      public IInitializeWithItem,
                                      public IOleWindow,
                                      public IObjectWithSite {
  public:
    explicit UniversalPreviewHandler(const FormatDescriptor* desc);

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    HRESULT STDMETHODCALLTYPE Initialize(IStream* stream, DWORD mode) override;
    HRESULT STDMETHODCALLTYPE Initialize(LPCWSTR pszFilePath, DWORD grfMode) override;
    HRESULT STDMETHODCALLTYPE Initialize(IShellItem* psi, DWORD grfMode) override;

    HRESULT STDMETHODCALLTYPE SetWindow(HWND hwnd, const RECT* rect) override;
    HRESULT STDMETHODCALLTYPE SetRect(const RECT* rect) override;
    HRESULT STDMETHODCALLTYPE DoPreview() override;
    HRESULT STDMETHODCALLTYPE Unload() override;
    HRESULT STDMETHODCALLTYPE SetFocus() override;
    HRESULT STDMETHODCALLTYPE QueryFocus(HWND* hwnd) override;
    HRESULT STDMETHODCALLTYPE TranslateAccelerator(MSG* msg) override;
    HRESULT STDMETHODCALLTYPE GetWindow(HWND* hwnd) override;
    HRESULT STDMETHODCALLTYPE ContextSensitiveHelp(BOOL enterMode) override;

    // IObjectWithSite
    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* pUnkSite) override;
    HRESULT STDMETHODCALLTYPE GetSite(REFIID riid, void** ppvSite) override;

  private:
    ~UniversalPreviewHandler();
    LONG refs_{1};
    const FormatDescriptor* desc_;
    HWND parent_{nullptr};
    RECT rect_{0, 0, 0, 0};
    Microsoft::WRL::ComPtr<IStream> stream_;
    std::wstring filePath_;
    ShellPreviewHost host_;
    Microsoft::WRL::ComPtr<IUnknown> site_;
    Microsoft::WRL::ComPtr<IPreviewHandlerFrame> frame_;
};

} // namespace ShellThumbs
