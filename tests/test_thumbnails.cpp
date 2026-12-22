#define NOMINMAX
#include <windows.h>
#include <thumbcache.h>
#include <propsys.h>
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
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")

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

enum class ThumbTestResult { Pass, Fail, Skip };

// tests\samples\assembly.step uses one part twice, in inches inside an assembly in millimetres: blue with one orange
// face. The second one stands to the right, on its side, with its orange face turned away.
static bool CheckStepAssembly(const std::wstring& png) {
    Bitmap b(png.c_str());
    const int w = static_cast<int>(b.GetWidth()), h = static_cast<int>(b.GetHeight());
    int blue[2]{}, orange[2]{};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            Color c;
            b.GetPixel(x, y, &c);
            if (c.GetA() < 200) continue;
            if (c.GetB() > c.GetR() + 60) ++blue[x >= w / 2];
            if (c.GetR() > c.GetB() + 100) ++orange[x >= w / 2];
        }
    const bool ok = w > 0 && blue[0] > w * h / 40 && blue[1] > w * h / 40 && orange[0] > w * h / 100 && !orange[1];
    std::wcout << (ok ? L"  [PASS]" : L"  [FAIL]") << L" STEP assembly: blue " << blue[0] << L" + " << blue[1]
               << L", orange " << orange[0] << L" + " << orange[1] << std::endl;
    return ok;
}

static bool IsCiEnvironment() {
    return GetEnvironmentVariableW(L"GITHUB_ACTIONS", nullptr, 0) > 0 || GetEnvironmentVariableW(L"CI", nullptr, 0) > 0;
}

static ThumbTestResult TestThumbnail(REFCLSID clsid, const std::wstring& filePath, const std::wstring& outPng,
                                     bool isRawFormat) {
    IThumbnailProvider* pThumb = nullptr;

    if (g_fnGetClassObject) {
        IClassFactory* pFactory = nullptr;
        if (SUCCEEDED(g_fnGetClassObject(clsid, IID_IClassFactory, (void**)&pFactory))) {
            pFactory->CreateInstance(nullptr, IID_IThumbnailProvider, (void**)&pThumb);
            pFactory->Release();
        }
    }
    if (!pThumb) {
        HRESULT hr = CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, IID_IThumbnailProvider, (void**)&pThumb);
        if (FAILED(hr)) {
            std::wcout << L"  [FAIL] CoCreateInstance failed hr=0x" << std::hex << hr << std::endl;
            return ThumbTestResult::Fail;
        }
    }

    wchar_t fullPath[MAX_PATH];
    GetFullPathNameW(filePath.c_str(), MAX_PATH, fullPath, nullptr);

    IInitializeWithFile* pInitFile = nullptr;
    IInitializeWithStream* pInitStream = nullptr;

    HRESULT hr = pThumb->QueryInterface(IID_IInitializeWithFile, (void**)&pInitFile);
    if (SUCCEEDED(hr)) {
        hr = pInitFile->Initialize(fullPath, STGM_READ);
        pInitFile->Release();
    } else {
        hr = pThumb->QueryInterface(IID_IInitializeWithStream, (void**)&pInitStream);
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
        pThumb->Release();
        std::wcout << L"  [FAIL] Initialize failed hr=0x" << std::hex << hr << std::endl;
        return ThumbTestResult::Fail;
    }

    HBITMAP hbmp = nullptr;
    WTS_ALPHATYPE alpha = WTSAT_UNKNOWN;
    hr = pThumb->GetThumbnail(256, &hbmp, &alpha);
    pThumb->Release();

    if (FAILED(hr) || !hbmp) {
        if (isRawFormat && IsCiEnvironment() &&
            (hr == static_cast<HRESULT>(0x88982f50) || hr == static_cast<HRESULT>(0x88982f8b))) {
            std::wcout << L"  [SKIP] System WIC RAW codec not available on CI (hr=0x" << std::hex << hr << L")"
                       << std::dec << std::endl;
            return ThumbTestResult::Skip;
        }
        std::wcout << L"  [FAIL] GetThumbnail failed hr=0x" << std::hex << hr << std::dec << std::endl;
        return ThumbTestResult::Fail;
    }

    DIBSECTION ds{};
    std::unique_ptr<Bitmap> bmp;
    if (GetObject(hbmp, sizeof(ds), &ds) == sizeof(ds) && ds.dsBm.bmBits && ds.dsBm.bmBitsPixel == 32 &&
        alpha == WTSAT_ARGB) {
        bmp = std::make_unique<Bitmap>(ds.dsBm.bmWidth, std::abs(ds.dsBm.bmHeight), ds.dsBm.bmWidthBytes,
                                       PixelFormat32bppPARGB, (BYTE*)ds.dsBm.bmBits);
    } else {
        bmp = std::make_unique<Bitmap>(hbmp, nullptr);
    }
    CLSID pngClsid;
    if (GetEncoderClsid(L"image/png", &pngClsid) < 0) {
        DeleteObject(hbmp);
        std::wcout << L"  [FAIL] PNG encoder not found" << std::endl;
        return ThumbTestResult::Fail;
    }

    Status s = bmp->Save(outPng.c_str(), &pngClsid, nullptr);
    DeleteObject(hbmp);

    if (s != Ok) {
        std::wcout << L"  [FAIL] Failed to save PNG to " << outPng << std::endl;
        return ThumbTestResult::Fail;
    }

    uintmax_t fileSize = 0;
    try {
        fileSize = fs::file_size(outPng);
    } catch (...) {
    }

    if (fileSize < 50) {
        std::wcout << L"  [FAIL] Output PNG too small (" << fileSize << L" bytes)" << std::endl;
        return ThumbTestResult::Fail;
    }

    std::wcout << L"  [PASS] " << outPng << L" (" << fileSize << L" bytes)" << std::endl;
    return ThumbTestResult::Pass;
}

int main(int argc, char** argv) {
    std::vector<std::wstring> filterExts;
    for (int a = 1; a < argc; ++a) {
        std::string s = argv[a];
        if (s.empty()) continue;
        std::wstring ws(s.begin(), s.end());
        std::transform(ws.begin(), ws.end(), ws.begin(), ::towlower);
        if (ws[0] != L'.') ws = L"." + ws;
        filterExts.push_back(ws);
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    GdiplusStartupInput gdiplusStartupInput;
    ULONG_PTR gdiplusToken;
    GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr);

    fs::create_directories(L"tests/output/thumbnails");

    // Attempt direct DLL load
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
        GdiplusShutdown(gdiplusToken);
        CoUninitialize();
        return 1;
    }

    std::wcout << L"==========================================" << std::endl;
    std::wcout << L"  ShellThumbs Automated Thumbnail Tests   " << std::endl;
    std::wcout << L"==========================================" << std::endl;

    const auto& formats = ShellThumbs::FormatRegistry::GetAllFormats();
    int passed = 0;
    int failed = 0;
    int skipped = 0;

    for (const auto& fmt : formats) {
        // Skip formats that don't have thumbnail provider
        if (fmt.clsidThumbnail == GUID_NULL) continue;

        std::wstring ext = fmt.extension;
        if (!filterExts.empty()) {
            std::wstring lowerExt = ext;
            std::transform(lowerExt.begin(), lowerExt.end(), lowerExt.begin(), ::towlower);
            if (std::find(filterExts.begin(), filterExts.end(), lowerExt) == filterExts.end()) continue;
        }
        std::wstring sample = FindSampleFile(ext);
        if (sample.empty()) {
            std::wcout << L"Testing " << ext << L"... [SKIP] No sample file in tests/samples, Samples/, or Files/"
                       << std::endl;
            skipped++;
            continue;
        }

        std::wcout << L"Testing " << ext << L" (" << sample << L")..." << std::endl;

        std::wstring outPng = L"tests/output/thumbnails/";
        outPng += (ext.c_str() + 1);
        outPng += L"_thumb.png";

        ThumbTestResult res =
            TestThumbnail(fmt.clsidThumbnail, sample, outPng, fmt.category == ShellThumbs::FormatCategory::Raw);
        if (res == ThumbTestResult::Pass) {
            passed++;
        } else if (res == ThumbTestResult::Skip) {
            skipped++;
        } else {
            failed++;
        }
    }

    if (filterExts.empty()) {
        const auto* step = ShellThumbs::FormatRegistry::FindByExtension(L".step");
        const std::wstring png = L"tests/output/thumbnails/step_assembly.png";
        const bool ok = step &&
                        TestThumbnail(step->clsidThumbnail, L"tests\\samples\\assembly.step", png, false) ==
                            ThumbTestResult::Pass &&
                        CheckStepAssembly(png);
        ok ? passed++ : failed++;
    }

    std::wcout << L"------------------------------------------" << std::endl;
    std::wcout << L"Results: " << passed << L" PASSED, " << failed << L" FAILED, " << skipped << L" SKIPPED"
               << std::endl;
    std::wcout << L"Thumbnails rendered to: tests/output/thumbnails/" << std::endl;
    std::wcout << L"==========================================" << std::endl;

    GdiplusShutdown(gdiplusToken);
    if (hDll) FreeLibrary(hDll);
    CoUninitialize();
    return failed == 0 ? 0 : 1;
}
