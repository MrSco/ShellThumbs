// SPDX-License-Identifier: MIT
// dllmain.cpp: DLL entry point for ShellThumbs.dll; pins the module in memory to prevent
// CoFreeUnusedLibraries from unmapping active COM/DirectX resources.
#include <windows.h>
#include <objbase.h>

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);

        // Pin module in memory for the lifetime of any hosting process (explorer.exe, Photoshop, prevhost, etc.)
        // to prevent CoFreeUnusedLibraries from unmapping the DLL and causing fatal access violations
        // or message-pump crashes on registered window classes, COM factories, and DirectX devices.
        HMODULE hPinned = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCWSTR)instance,
                           &hPinned);
    }
    return TRUE;
}
