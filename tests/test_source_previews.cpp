#define NOMINMAX
#include <windows.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <gdiplus.h>
#include <iostream>
#include <vector>
#include <string>
#include <filesystem>
#include <fstream>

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

static bool CaptureHwndToPng(HWND hwnd, int width, int height, const std::wstring& outPng) {
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    UpdateWindow(hwnd);
    Sleep(50); // Give DirectWrite/GDI paint cycle time to settle

    HDC hdcWin = GetDC(hwnd);
    HDC hdcMem = CreateCompatibleDC(hdcWin);
    HBITMAP hbm = CreateCompatibleBitmap(hdcWin, width, height);
    HGDIOBJ oldBmp = SelectObject(hdcMem, hbm);

    HWND hChild = GetWindow(hwnd, GW_CHILD);
    HWND grandChild = hChild ? GetWindow(hChild, GW_CHILD) : nullptr;

    if (grandChild) {
        PrintWindow(grandChild, hdcMem, PW_CLIENTONLY);
        PrintWindow(hChild, hdcMem, PW_CLIENTONLY);
    } else if (hChild) {
        PrintWindow(hChild, hdcMem, PW_CLIENTONLY);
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
    return sz > 100;
}

struct SourceTestItem {
    std::wstring ext;
    std::wstring desc;
    std::wstring sampleFile;
    std::string fallbackContent;
};

int main() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    GdiplusStartupInput gdiplusStartupInput;
    ULONG_PTR gdiplusToken;
    GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr);

    fs::create_directories(L"tests/output/previews");
    fs::create_directories(L"scratch/test_source_files");

    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ShellThumbsSourcePreviewTestHost";
    RegisterClassW(&wc);

    HWND parent = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"SourcePreviewHost", WS_POPUP | WS_VISIBLE, 100,
                                  100, 700, 600, nullptr, nullptr, wc.hInstance, nullptr);
    if (!parent) {
        std::wcout << L"Failed to create test host window" << std::endl;
        return 1;
    }

    HMODULE hDll = LoadLibraryW(L"release\\ShellThumbs.dll");
    if (!hDll) hDll = LoadLibraryW(L"ShellThumbs.dll");
    if (!hDll) hDll = LoadLibraryW(L"x64\\Release\\ShellThumbs.dll");

    if (hDll) {
        g_fnGetClassObject = (pfnDllGetClassObject)GetProcAddress(hDll, "DllGetClassObject");
        std::wcout << L"Loaded ShellThumbs.dll directly: " << (g_fnGetClassObject ? L"OK" : L"No DllGetClassObject")
                   << std::endl;
    } else {
        std::wcout << L"Failed to load ShellThumbs.dll from release\\ or x64\\Release" << std::endl;
        return 1;
    }

    std::wcout << L"============================================================" << std::endl;
    std::wcout << L"   ShellThumbs Project Source File Preview Automated Tests  " << std::endl;
    std::wcout << L"============================================================" << std::endl;

    std::vector<SourceTestItem> testFiles = {
        {L".cpp", L"C++ Source", L"src/formats/code/CodeRender.cpp", "#include <iostream>\nint main() { return 0; }\n"},
        {L".h", L"C/C++ Header", L"src/formats/code/CodeRender.h", "#pragma once\nvoid Test();\n"},
        {L".cs", L"C# Source File", L"scratch/test_source_files/sample.cs",
         "using System;\nnamespace Test { class Program {} }\n"},
        {L".xaml", L"XAML UI Definition", L"scratch/test_source_files/sample.xaml",
         "<Application xmlns=\"http://schemas.microsoft.com/winfx/2006/xaml/presentation\"></Application>\n"},
        {L".csproj", L"C# Project File", L"scratch/test_source_files/sample.csproj",
         "<Project "
         "Sdk=\"Microsoft.NET.Sdk\"><PropertyGroup><TargetFramework>net10.0</TargetFramework></PropertyGroup></"
         "Project>\n"},
        {L".props", L"MSBuild Directory Props", L"scratch/test_source_files/sample.props",
         "<Project><PropertyGroup><LangVersion>latest</LangVersion></PropertyGroup></Project>\n"},
        {L".manifest", L"Application Manifest", L"src/app/resources/app.manifest",
         "<?xml version=\"1.0\" encoding=\"utf-8\"?><assembly manifestVersion=\"1.0\" "
         "xmlns=\"urn:schemas-microsoft-com:asm.v1\"></assembly>\n"},
        {L".rc", L"Win32 Resource Script", L"src/app/resources/app.rc", "#include <windows.h>\n1 ICON \"logo.ico\"\n"},
        {L".bat", L"Windows Batch Script", L"tests/run_tests.bat", "@echo off\necho Building ShellThumbs...\n"},
        {L".ps1", L"PowerShell Script", L"build.ps1", "param([string]$Target)\nWrite-Host 'Building ShellThumbs...'\n"},
        {L".py", L"Python Script", L"scripts/check_repo_hygiene.py", "import os\nprint('ShellThumbs Python Script')\n"},
        {L".json", L"JSON Configuration", L"src/app/resources/locales/en-us.json", "{\n  \"common.ok\": \"OK\"\n}\n"},
        {L".md", L"Markdown Document", L"README.md",
         "# ShellThumbs\nHigh performance shell thumbnail and preview handlers.\n"},
        {L".sln", L"Visual Studio Solution", L"ShellThumbs.sln",
         "Microsoft Visual Studio Solution File, Format Version 12.00\n# Visual Studio Version 18\n"},
        {L".vcxproj", L"Visual C++ Project", L"ShellThumbs.vcxproj",
         "<Project DefaultTargets=\"Build\" "
         "xmlns=\"http://schemas.microsoft.com/developer/msbuild/2003\"></Project>\n"},
        {L".cmake", L"CMake Configuration", L"scratch/test_source_files/CMakeLists.txt",
         "cmake_minimum_required(VERSION 3.20)\nproject(ShellThumbs)\n"},
        {L".gitignore", L"Git Ignore List", L".gitignore", "*.obj\n*.pdb\n*.ilk\nx64/\n"},
        {L".env", L"Environment Variables", L"scratch/test_source_files/.env",
         "DEBUG=true\nPORT=8080\nAPI_KEY=test_secret_12345\n"},
        {L".toml", L"TOML Configuration", L"scratch/test_source_files/config.toml",
         "[server]\nhost = \"127.0.0.1\"\nport = 8080\n"}};

    int passed = 0;
    int failed = 0;

    for (const auto& item : testFiles) {
        std::wstring targetPath = item.sampleFile;
        if (!fs::exists(targetPath)) {
            // Write fallback content to scratch directory
            std::wstring fallback = L"scratch/test_source_files/sample" + item.ext;
            std::ofstream out(fallback, std::ios::binary);
            out.write(item.fallbackContent.data(), item.fallbackContent.size());
            out.close();
            targetPath = fallback;
        }

        std::wcout << L"Testing source preview for " << item.ext << L" (" << item.desc << L") -> " << targetPath
                   << L" ... ";

        GUID targetClsid = CLSID_CodePreviewHandler;
        if (item.ext == L".md") {
            targetClsid = CLSID_MarkdownPreviewHandler;
        }

        IPreviewHandler* pPrev = nullptr;
        if (g_fnGetClassObject) {
            IClassFactory* pFactory = nullptr;
            if (SUCCEEDED(g_fnGetClassObject(targetClsid, IID_IClassFactory, (void**)&pFactory))) {
                pFactory->CreateInstance(nullptr, IID_IPreviewHandler, (void**)&pPrev);
                pFactory->Release();
            }
        }
        if (!pPrev) {
            HRESULT hr =
                CoCreateInstance(targetClsid, nullptr, CLSCTX_INPROC_SERVER, IID_IPreviewHandler, (void**)&pPrev);
            if (FAILED(hr)) {
                std::wcout << L"[FAIL] Could not instantiate preview handler (hr=0x" << std::hex << hr << L")"
                           << std::endl;
                failed++;
                continue;
            }
        }

        RECT rc{0, 0, 700, 600};
        HRESULT hrWin = pPrev->SetWindow(parent, &rc);
        if (FAILED(hrWin)) {
            std::wcout << L"[FAIL] SetWindow returned hr=0x" << std::hex << hrWin << std::endl;
            pPrev->Release();
            failed++;
            continue;
        }
        pPrev->SetRect(&rc);

        wchar_t fullPath[MAX_PATH];
        GetFullPathNameW(targetPath.c_str(), MAX_PATH, fullPath, nullptr);

        // Test stream initialization
        HRESULT hrInit = E_FAIL;
        IInitializeWithStream* pInitStream = nullptr;
        if (SUCCEEDED(pPrev->QueryInterface(IID_IInitializeWithStream, (void**)&pInitStream))) {
            IStream* stream = nullptr;
            hrInit = SHCreateStreamOnFileEx(fullPath, STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &stream);
            if (SUCCEEDED(hrInit) && stream) {
                hrInit = pInitStream->Initialize(stream, STGM_READ);
                stream->Release();
            }
            pInitStream->Release();
        } else {
            IInitializeWithFile* pInitFile = nullptr;
            if (SUCCEEDED(pPrev->QueryInterface(IID_IInitializeWithFile, (void**)&pInitFile))) {
                hrInit = pInitFile->Initialize(fullPath, STGM_READ);
                pInitFile->Release();
            }
        }
        if (FAILED(hrInit)) {
            std::wcout << L"[FAIL] Initialize returned hr=0x" << std::hex << hrInit << std::endl;
            pPrev->Release();
            failed++;
            continue;
        }

        HRESULT hr = pPrev->DoPreview();
        if (FAILED(hr)) {
            std::wcout << L"[FAIL] DoPreview returned hr=0x" << std::hex << hr << std::endl;
            pPrev->Unload();
            pPrev->Release();
            failed++;
            continue;
        }

        std::wstring cleanExt = item.ext;
        if (!cleanExt.empty() && cleanExt[0] == L'.') cleanExt = cleanExt.substr(1);
        std::wstring outPng = L"tests/output/previews/source_" + cleanExt + L"_preview.png";

        bool ok = CaptureHwndToPng(parent, 700, 600, outPng);
        pPrev->Unload();
        pPrev->Release();

        if (ok) {
            uintmax_t bytes = 0;
            try {
                bytes = fs::file_size(outPng);
            } catch (...) {
            }
            std::wcout << L"[PASS] (" << bytes << L" bytes -> " << outPng << L")" << std::endl;
            passed++;
        } else {
            std::wcout << L"[FAIL] Could not capture preview PNG" << std::endl;
            failed++;
        }
    }

    DestroyWindow(parent);
    GdiplusShutdown(gdiplusToken);
    if (hDll) FreeLibrary(hDll);
    CoUninitialize();

    std::wcout << L"============================================================" << std::endl;
    std::wcout << L"Tests Complete: " << passed << L" Passed, " << failed << L" Failed" << std::endl;
    std::wcout << L"============================================================" << std::endl;

    return failed == 0 ? 0 : 1;
}
