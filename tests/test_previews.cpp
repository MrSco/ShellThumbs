#define NOMINMAX
#include <windows.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <gdiplus.h>
#include <iostream>
#include <vector>
#include <string>
#include <filesystem>
#include <algorithm>

#define SHELLTHUMBS_APP
#include "../src/common/Guids.h"
#include "../src/common/FormatRegistry.h"
#include "../src/common/FormatRegistry.cpp"

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdiplus.lib")

using namespace Gdiplus;
namespace fs = std::filesystem;

typedef HRESULT(__stdcall* pfnDllGetClassObject)(REFCLSID, REFIID, void**);
static pfnDllGetClassObject g_fnGetClassObject = nullptr;

static int GetEncoderClsid(const WCHAR* format, CLSID* pClsid) {
    UINT num = 0, size = 0;
    GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;
    ImageCodecInfo* pImageCodecInfo = (ImageCodecInfo*)(malloc(size));
    if (!pImageCodecInfo) return -1;
    GetImageEncoders(num, size, pImageCodecInfo);
    for (UINT j = 0; j < num; ++j) {
        if (wcscmp(pImageCodecInfo[j].MimeType, format) == 0) {
            *pClsid = pImageCodecInfo[j].Clsid;
            free(pImageCodecInfo);
            return (int)j;
        }
    }
    free(pImageCodecInfo);
    return -1;
}

static std::wstring FindSampleFile(const std::wstring& ext) {
    std::wstring targetExt = ext;
    std::transform(targetExt.begin(), targetExt.end(), targetExt.begin(), ::towlower);

    for (const wchar_t* dir : {L"tests\\samples", L"Samples", L"Files"}) {
        std::error_code ec;
        if (!fs::exists(dir, ec)) continue;

        std::wstring direct = std::wstring(dir) + L"\\model" + ext;
        if (fs::exists(direct, ec)) return direct;
        std::wstring direct1 = std::wstring(dir) + L"\\model_1" + ext;
        if (fs::exists(direct1, ec)) return direct1;

        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            std::wstring e = entry.path().extension().wstring();
            std::transform(e.begin(), e.end(), e.begin(), ::towlower);
            if (e == targetExt) return entry.path().wstring();
        }
    }
    return L"";
}

static bool CaptureHwndToPng(HWND hwnd, int width, int height, const std::wstring& outPng) {
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    UpdateWindow(hwnd);

    HDC hdcWin = GetDC(hwnd);
    HDC hdcMem = CreateCompatibleDC(hdcWin);
    HBITMAP hbm = CreateCompatibleBitmap(hdcWin, width, height);
    HGDIOBJ oldBmp = SelectObject(hdcMem, hbm);

    HWND hChild = GetWindow(hwnd, GW_CHILD);
    HWND grandChild = hChild ? GetWindow(hChild, GW_CHILD) : nullptr;

    if (grandChild) {
        // Child window based previews (Markdown, PDF, GIF, Code)
        PrintWindow(grandChild, hdcMem, PW_CLIENTONLY);
        PrintWindow(hwnd, hdcMem, PW_CLIENTONLY);
    } else if (hChild) {
        // ShellPreviewHost cached bitmap formats
        SendMessageW(hChild, WM_PRINT, (WPARAM)hdcMem, PRF_CLIENT | PRF_CHILDREN | PRF_NONCLIENT | PRF_ERASEBKGND);
    } else {
        PrintWindow(hwnd, hdcMem, PW_CLIENTONLY);
    }

    SelectObject(hdcMem, oldBmp);
    DeleteDC(hdcMem);
    ReleaseDC(hwnd, hdcWin);

    Bitmap bmp(hbm, nullptr);
    CLSID pngClsid;
    if (GetEncoderClsid(L"image/png", &pngClsid) < 0) {
        DeleteObject(hbm);
        return false;
    }

    Status s = bmp.Save(outPng.c_str(), &pngClsid, nullptr);
    DeleteObject(hbm);

    if (s != Ok) return false;

    uintmax_t sz = 0;
    try {
        sz = fs::file_size(outPng);
    } catch (...) {
    }
    return sz > 50;
}

int main(int argc, char** argv) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    GdiplusStartupInput gdiplusStartupInput;
    ULONG_PTR gdiplusToken;
    GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr);

    fs::create_directories(L"tests/output/previews");

    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ShellThumbsPreviewTestHost";
    RegisterClassW(&wc);

    HWND parent = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"PreviewHost", WS_POPUP | WS_VISIBLE, 100, 100, 600,
                                  600, nullptr, nullptr, wc.hInstance, nullptr);
    if (!parent) {
        std::wcout << L"Failed to create test host window" << std::endl;
        return 1;
    }

    HMODULE hDll = LoadLibraryW(L"release\\ShellThumbs.dll");
    if (!hDll) hDll = LoadLibraryW(L"ShellThumbs.dll");
    if (!hDll) hDll = LoadLibraryW(L"x64\\Release\\ShellThumbs.dll");

    if (hDll) {
        g_fnGetClassObject = (pfnDllGetClassObject)GetProcAddress(hDll, "DllGetClassObject");
        std::wcout << L"Loaded Shell Extension DLL directly: " << (g_fnGetClassObject ? L"OK" : L"No DllGetClassObject")
                   << std::endl;
    }
    if (!g_fnGetClassObject) {
        std::wcerr << L"[ERROR] Failed to load ShellThumbs.dll (release\\, .\\, or x64\\Release\\)." << std::endl;
        DestroyWindow(parent);
        GdiplusShutdown(gdiplusToken);
        CoUninitialize();
        return 1;
    }

    std::wcout << L"==========================================" << std::endl;
    std::wcout << L"    ShellThumbs Automated Preview Tests   " << std::endl;
    std::wcout << L"==========================================" << std::endl;

    std::vector<std::wstring> filterExts;
    for (int a = 1; a < argc; ++a) {
        std::string s = argv[a];
        if (s.empty()) continue;
        std::wstring ws(s.begin(), s.end());
        std::transform(ws.begin(), ws.end(), ws.begin(), ::towlower);
        if (ws[0] != L'.') ws = L"." + ws;
        filterExts.push_back(ws);
    }

    const auto& formats = ShellThumbs::FormatRegistry::GetAllFormats();
    int passed = 0;
    int failed = 0;
    int skipped = 0;

    for (const auto& fmt : formats) {
        if (fmt.clsidPreview == GUID_NULL) continue;

        std::wstring ext = fmt.extension;
        if (!filterExts.empty()) {
            std::wstring lowerExt = ext;
            std::transform(lowerExt.begin(), lowerExt.end(), lowerExt.begin(), ::towlower);
            if (std::find(filterExts.begin(), filterExts.end(), lowerExt) == filterExts.end()) continue;
        }
        std::wstring sample = FindSampleFile(ext);
        if (sample.empty()) {
            std::wcout << L"Testing preview for " << ext
                       << L"... [SKIP] No sample file in tests/samples, Samples/, or Files/" << std::endl;
            skipped++;
            continue;
        }
        bool isCiEnv = GetEnvironmentVariableW(L"GITHUB_ACTIONS", nullptr, 0) > 0 ||
                       GetEnvironmentVariableW(L"CI", nullptr, 0) > 0;
        if (isCiEnv && fmt.category == ShellThumbs::FormatCategory::Raw &&
            (_wcsicmp(ext.c_str(), L".crw") == 0 || _wcsicmp(ext.c_str(), L".mrw") == 0 ||
             _wcsicmp(ext.c_str(), L".dcr") == 0)) {
            std::wcout << L"Testing preview for " << ext << L"... [SKIP] System WIC RAW codec not available on CI"
                       << std::endl;
            skipped++;
            continue;
        }

        std::wcout << L"Testing preview for " << ext << L" (" << sample << L")..." << std::endl;

        IPreviewHandler* pPrev = nullptr;
        if (g_fnGetClassObject) {
            IClassFactory* pFactory = nullptr;
            if (SUCCEEDED(g_fnGetClassObject(fmt.clsidPreview, IID_IClassFactory, (void**)&pFactory))) {
                pFactory->CreateInstance(nullptr, IID_IPreviewHandler, (void**)&pPrev);
                pFactory->Release();
            }
        }
        if (!pPrev) {
            HRESULT hr =
                CoCreateInstance(fmt.clsidPreview, nullptr, CLSCTX_INPROC_SERVER, IID_IPreviewHandler, (void**)&pPrev);
            if (FAILED(hr)) {
                std::wcout << L"  [FAIL] CoCreateInstance failed hr=0x" << std::hex << hr << std::endl;
                failed++;
                continue;
            }
        }

        wchar_t fullPath[MAX_PATH];
        GetFullPathNameW(sample.c_str(), MAX_PATH, fullPath, nullptr);

        HRESULT hr = E_FAIL;
        if (fmt.preferFilePath) {
            IInitializeWithFile* pInitFile = nullptr;
            hr = pPrev->QueryInterface(IID_IInitializeWithFile, (void**)&pInitFile);
            if (SUCCEEDED(hr)) {
                hr = pInitFile->Initialize(fullPath, STGM_READ);
                pInitFile->Release();
            }
        } else {
            IInitializeWithStream* pInitStream = nullptr;
            hr = pPrev->QueryInterface(IID_IInitializeWithStream, (void**)&pInitStream);
            if (SUCCEEDED(hr)) {
                IStream* stream = nullptr;
                SHCreateStreamOnFileEx(fullPath, STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &stream);
                if (stream) {
                    hr = pInitStream->Initialize(stream, STGM_READ);
                    stream->Release();
                } else {
                    hr = E_FAIL;
                }
                pInitStream->Release();
            }
        }

        if (FAILED(hr)) {
            pPrev->Release();
            std::wcout << L"  [FAIL] Initialize failed hr=0x" << std::hex << hr << std::endl;
            failed++;
            continue;
        }

        RECT rc{0, 0, 600, 600};
        hr = pPrev->SetWindow(parent, &rc);
        if (FAILED(hr)) {
            pPrev->Release();
            std::wcout << L"  [FAIL] SetWindow failed hr=0x" << std::hex << hr << std::endl;
            failed++;
            continue;
        }

        hr = pPrev->DoPreview();
        if (FAILED(hr)) {
            pPrev->Release();
            std::wcout << L"  [FAIL] DoPreview failed hr=0x" << std::hex << hr << std::endl;
            failed++;
            continue;
        }

        // Pump window messages for 120ms to allow DirectX/GDI rendering
        DWORD t0 = GetTickCount();
        MSG msg;
        while (GetTickCount() - t0 < 120) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Sleep(5);
        }

        // 3D panes read the model in the background and say so with a window property.
        auto loading = [&] {
            bool busy = false;
            EnumChildWindows(
                parent,
                [](HWND h, LPARAM p) -> BOOL {
                    if (GetPropW(h, L"ShellThumbs.Loading")) *reinterpret_cast<bool*>(p) = true;
                    return TRUE;
                },
                reinterpret_cast<LPARAM>(&busy));
            return busy;
        };
        while (loading() && GetTickCount() - t0 < 30000) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
                DispatchMessageW(&msg);
            Sleep(5);
        }

        std::wstring outPng = L"tests/output/previews/";
        outPng += (ext.c_str() + 1);
        outPng += L"_preview.png";

        bool ok = CaptureHwndToPng(parent, 600, 600, outPng);

        pPrev->Unload();
        pPrev->Release();

        if (ok) {
            uintmax_t sz = 0;
            try {
                sz = fs::file_size(outPng);
            } catch (...) {
            }
            std::wcout << L"  [PASS] " << outPng << L" (" << sz << L" bytes)" << std::endl;
            passed++;
        } else {
            std::wcout << L"  [FAIL] Capture preview failed" << std::endl;
            failed++;
        }
    }

    std::wcout << L"------------------------------------------" << std::endl;
    std::wcout << L"Results: " << passed << L" PASSED, " << failed << L" FAILED, " << skipped << L" SKIPPED"
               << std::endl;
    std::wcout << L"Previews rendered to: tests/output/previews/" << std::endl;
    std::wcout << L"==========================================" << std::endl;

    DestroyWindow(parent);
    GdiplusShutdown(gdiplusToken);
    if (hDll) FreeLibrary(hDll);
    CoUninitialize();
    return failed == 0 ? 0 : 1;
}
