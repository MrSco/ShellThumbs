// SPDX-License-Identifier: MIT
// Broken and hostile files of every other kind (tests\broken), through the thumbnail and preview handlers of
// release\ShellThumbs.dll the way Explorer calls them. The handlers catch a crash and draw a placeholder, so a crash
// is looked for with a vectored handler: any access violation or stack overflow fails the file, and so does taking
// more than 10 seconds or 2 GB.
//   broken_files              every file, each in its own process
//   broken_files <file>       one file; exit code 0 = passed
#include <windows.h>

#include <objbase.h>
#include <propsys.h>
#include <psapi.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <thumbcache.h>
#include <wrl/client.h>

#include <cstdio>
#include <filesystem>
#include <string>

#include "FormatRegistry.h"

using Microsoft::WRL::ComPtr;

namespace {

constexpr ULONGLONG MAX_MS = 10000;
constexpr SIZE_T MAX_MEMORY = 2ull << 30;

using GetClassObject = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**);
GetClassObject g_getClass;
volatile long g_faults;

LONG CALLBACK CountFaults(EXCEPTION_POINTERS* e) {
    const DWORD c = e->ExceptionRecord->ExceptionCode;
    if (c == EXCEPTION_ACCESS_VIOLATION || c == EXCEPTION_STACK_OVERFLOW || c == EXCEPTION_INT_DIVIDE_BY_ZERO)
        InterlockedIncrement(&g_faults);
    return EXCEPTION_CONTINUE_SEARCH;
}

HRESULT Open(IUnknown* handler, const wchar_t* path) {
    ComPtr<IInitializeWithStream> stream;
    ComPtr<IInitializeWithFile> file;
    if (FAILED(handler->QueryInterface(IID_PPV_ARGS(&stream)))) {
        HRESULT hr = handler->QueryInterface(IID_PPV_ARGS(&file));
        return FAILED(hr) ? hr : file->Initialize(path, STGM_READ);
    }
    ComPtr<IStream> s;
    HRESULT hr = SHCreateStreamOnFileEx(path, STGM_READ | STGM_SHARE_DENY_WRITE, 0, FALSE, nullptr, &s);
    return FAILED(hr) ? hr : stream->Initialize(s.Get(), STGM_READ);
}

void Pump(DWORD ms) {
    const ULONGLONG t0 = GetTickCount64();
    do {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&m);
        Sleep(1);
    } while (GetTickCount64() - t0 < ms);
}

void Thumbnail(REFCLSID id, const wchar_t* path) {
    if (id == CLSID_NULL) return; // Windows draws this kind itself
    ComPtr<IClassFactory> factory;
    ComPtr<IThumbnailProvider> t;
    if (FAILED(g_getClass(id, IID_PPV_ARGS(&factory))) || FAILED(factory->CreateInstance(nullptr, IID_PPV_ARGS(&t)))) {
        InterlockedIncrement(&g_faults);
        return;
    }
    // Windows hands thumbnail code in its isolated host a stream only: without this there would be no thumbnail
    ComPtr<IInitializeWithStream> stream;
    if (FAILED(t.As(&stream))) {
        printf("takes no stream; ");
        InterlockedIncrement(&g_faults);
    }
    HBITMAP b = nullptr;
    WTS_ALPHATYPE alpha;
    if (SUCCEEDED(Open(t.Get(), path))) t->GetThumbnail(256, &b, &alpha);
    if (b) DeleteObject(b);
}

void Preview(REFCLSID id, const wchar_t* path) {
    ComPtr<IClassFactory> factory;
    ComPtr<IPreviewHandler> p;
    if (FAILED(g_getClass(id, IID_PPV_ARGS(&factory))) || FAILED(factory->CreateInstance(nullptr, IID_PPV_ARGS(&p)))) {
        InterlockedIncrement(&g_faults);
        return;
    }
    // On the desktop but off the screen
    HWND parent = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP | WS_VISIBLE, -3000,
                                  -3000, 500, 400, nullptr, nullptr, nullptr, nullptr);
    RECT rc{0, 0, 500, 400};
    if (SUCCEEDED(Open(p.Get(), path)) && SUCCEEDED(p->SetWindow(parent, &rc))) p->DoPreview();
    Pump(20);
    // Big files are read on another thread, which marks its window meanwhile
    auto loading = [&] {
        bool any = false;
        EnumChildWindows(
            parent,
            [](HWND h, LPARAM out) -> BOOL {
                if (GetPropW(h, L"ShellThumbs.Loading")) *reinterpret_cast<bool*>(out) = true;
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&any));
        return any;
    };
    for (const ULONGLONG t0 = GetTickCount64(); loading() && GetTickCount64() - t0 < 3 * MAX_MS;)
        Pump(5);
    if (HWND child = GetWindow(parent, GW_CHILD)) {
        SendMessageW(child, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-120)), 0);
        RedrawWindow(child, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    }
    p->Unload();
    p.Reset();
    DestroyWindow(parent);
}

int RunOne(const wchar_t* path) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    // A file that asks for too much gets a failed allocation, as on a full machine
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    limit.ProcessMemoryLimit = 2 * MAX_MEMORY;
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limit, sizeof(limit));
    AssignProcessToJobObject(job, GetCurrentProcess());

    HMODULE dll = LoadLibraryW(std::filesystem::absolute(L"release\\ShellThumbs.dll").c_str());
    if (dll) g_getClass = reinterpret_cast<GetClassObject>(GetProcAddress(dll, "DllGetClassObject"));
    const auto* format = ShellThumbs::FormatRegistry::FindByExtension(PathFindExtensionW(path));
    if (!g_getClass || !format || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
        printf("no DLL, or not a supported file type\n");
        return 2;
    }
    AddVectoredExceptionHandler(1, CountFaults);
    const std::wstring full = std::filesystem::absolute(path).wstring();
    ULONGLONG t0 = GetTickCount64();
    Thumbnail(format->clsidThumbnail, full.c_str());
    const ULONGLONG thumbMs = GetTickCount64() - t0;
    t0 = GetTickCount64();
    Preview(format->clsidPreview, full.c_str());
    const ULONGLONG previewMs = GetTickCount64() - t0;

    PROCESS_MEMORY_COUNTERS memory{sizeof(memory)};
    GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory));
    printf("thumbnail %llu ms, preview %llu ms, %llu MB, %ld faults\n", thumbMs, previewMs,
           static_cast<unsigned long long>(memory.PeakPagefileUsage) >> 20, g_faults);
    fflush(stdout);
    return g_faults || thumbMs > MAX_MS || previewMs > MAX_MS || memory.PeakPagefileUsage > MAX_MEMORY;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc > 1) TerminateProcess(GetCurrentProcess(), static_cast<UINT>(RunOne(argv[1])));

    wchar_t self[MAX_PATH]{};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    int tried = 0, failed = 0;
    for (const auto& entry : std::filesystem::directory_iterator(L"tests\\broken")) {
        std::wstring cmd = L"\"" + std::wstring(self) + L"\" \"" + entry.path().wstring() + L"\"";
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        printf("  %-18ls ", entry.path().filename().c_str());
        fflush(stdout);
        DWORD code = 1;
        if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
            if (WaitForSingleObject(pi.hProcess, 60000) != WAIT_OBJECT_0) {
                printf("still busy after a minute\n");
                TerminateProcess(pi.hProcess, 1);
                WaitForSingleObject(pi.hProcess, 5000);
            }
            GetExitCodeProcess(pi.hProcess, &code);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        ++tried;
        if (code != 0) {
            ++failed;
            printf("    [FAIL] %ls, exit %lx\n", entry.path().filename().c_str(), code);
        }
    }
    printf("Results: %d broken files tried, %d failed\n", tried, failed);
    return failed || !tried;
}
