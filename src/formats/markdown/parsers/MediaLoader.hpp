// SPDX-License-Identifier: MIT
// MediaLoader.hpp: Image, SVG, and remote asset loading helpers for Markdown media blocks.
#pragma once

#include <windows.h>
#include <winhttp.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <d2d1_1.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include <unordered_set>
#include <mutex>

#pragma comment(lib, "winhttp.lib")

static std::unordered_set<std::wstring> g_downloadingUrls;
static std::unordered_set<std::wstring> g_failedUrls;
static std::mutex g_imageMutex;

static std::wstring GetImageCacheBaseDir() {
    std::wstring base;
    PWSTR lowPath = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppDataLow, 0, nullptr, &lowPath)) && lowPath) {
        base = lowPath;
        CoTaskMemFree(lowPath);
    } else {
        wchar_t tmp[MAX_PATH]{};
        if (GetTempPathW(MAX_PATH, tmp) > 0) base = tmp;
    }
    if (!base.empty() && base.back() != L'\\') base.push_back(L'\\');
    std::wstring stDir = base + L"ShellThumbs";
    std::wstring cacheDir = stDir + L"\\ImageCache\\";
    CreateDirectoryW(stDir.c_str(), nullptr);
    CreateDirectoryW(cacheDir.c_str(), nullptr);
    return cacheDir;
}

static std::wstring GetLocalCachePathForUrl(const std::wstring& url, const wchar_t* defaultExt = L".png") {
    std::wstring cacheDir = GetImageCacheBaseDir();

    size_t h = std::hash<std::wstring>{}(url);
    std::wstring basePath = cacheDir + std::to_wstring(h);
    if (PathFileExistsW((basePath + L".svg").c_str())) return basePath + L".svg";
    if (PathFileExistsW((basePath + L".png").c_str())) return basePath + L".png";
    if (defaultExt && *defaultExt && PathFileExistsW((basePath + defaultExt).c_str())) return basePath + defaultExt;

    std::wstring ext = (defaultExt && *defaultExt) ? defaultExt : L".png";
    if (url.find(L"shields.io") != std::wstring::npos || url.find(L"badge") != std::wstring::npos ||
        url.find(L".svg") != std::wstring::npos) {
        ext = L".svg";
    } else {
        size_t dotPos = url.rfind(L'.');
        if (dotPos != std::wstring::npos && dotPos + 5 >= url.size()) {
            ext = url.substr(dotPos);
            size_t q = ext.find(L'?');
            if (q != std::wstring::npos) ext = ext.substr(0, q);
        }
    }
    return basePath + ext;
}

static bool IsGithubAssetUrl(const std::wstring& url) {
    auto containsNoCase = [](const std::wstring& haystack, const wchar_t* needle) {
        size_t nLen = wcslen(needle);
        if (haystack.size() < nLen) return false;
        for (size_t i = 0; i <= haystack.size() - nLen; ++i) {
            if (_wcsnicmp(haystack.c_str() + i, needle, nLen) == 0) return true;
        }
        return false;
    };
    return containsNoCase(url, L"github.com/") || containsNoCase(url, L"githubusercontent.com/") ||
           containsNoCase(url, L"githubassets.com/");
}

static bool ShouldLoadRemoteAsset(const std::wstring& url) {
    if (IsGithubAssetUrl(url)) {
        HKEY hKey = nullptr;
        DWORD val = 1;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\ShellThumbs\\Settings", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
            DWORD cb = sizeof(val);
            RegQueryValueExW(hKey, L"MarkdownLoadGithubAssets", nullptr, nullptr, (LPBYTE)&val, &cb);
            RegCloseKey(hKey);
        }
        return val != 0;
    }
    return true;
}

static bool IsMarkdownVideoPlayerEnabled() {
    HKEY hKey = nullptr;
    DWORD val = 1;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\ShellThumbs\\Settings", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD cb = sizeof(val);
        RegQueryValueExW(hKey, L"MarkdownVideoPlayer", nullptr, nullptr, (LPBYTE)&val, &cb);
        RegCloseKey(hKey);
    }
    return val != 0;
}

static bool DownloadUrlWithWinHttp(const std::wstring& url, const std::wstring& localPath) {
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{};
    wchar_t path[2048]{};
    uc.lpszHostName = host;
    uc.dwHostNameLength = ARRAYSIZE(host);
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = ARRAYSIZE(path);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return false;

    HINTERNET hSession = WinHttpOpen(L"ShellThumbs/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;

    DWORD timeouts = 8000;
    WinHttpSetTimeouts(hSession, timeouts, timeouts, timeouts, 15000);
    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hSession, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

    bool ok = false;
    HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (hConnect) {
        DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path[0] ? path : L"/", nullptr, WINHTTP_NO_REFERER,
                                                WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (hRequest) {
            if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(hRequest, nullptr)) {
                DWORD statusCode = 0;
                DWORD statusSize = sizeof(statusCode);
                if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                        WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize,
                                        WINHTTP_NO_HEADER_INDEX) &&
                    statusCode >= 200 && statusCode < 300) {
                    std::wstring tmpPath = localPath + L".tmp";
                    HANDLE hFile = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                               FILE_ATTRIBUTE_NORMAL, nullptr);
                    if (hFile != INVALID_HANDLE_VALUE) {
                        std::vector<BYTE> buf(16384);
                        DWORD totalWritten = 0;
                        constexpr DWORD kMaxImageBytes = 25 * 1024 * 1024;
                        bool writeOk = true;
                        for (;;) {
                            DWORD avail = 0;
                            if (!WinHttpQueryDataAvailable(hRequest, &avail)) {
                                writeOk = false;
                                break;
                            }
                            if (avail == 0) break;
                            while (avail > 0) {
                                DWORD toRead = (std::min)(avail, static_cast<DWORD>(buf.size()));
                                DWORD read = 0;
                                if (!WinHttpReadData(hRequest, buf.data(), toRead, &read) || read == 0) {
                                    writeOk = false;
                                    break;
                                }
                                if (totalWritten + read > kMaxImageBytes) {
                                    writeOk = false;
                                    break;
                                }
                                DWORD written = 0;
                                if (!WriteFile(hFile, buf.data(), read, &written, nullptr) || written != read) {
                                    writeOk = false;
                                    break;
                                }
                                totalWritten += written;
                                avail -= read;
                            }
                            if (!writeOk) break;
                        }
                        CloseHandle(hFile);
                        if (writeOk && totalWritten > 0) {
                            ok = MoveFileExW(tmpPath.c_str(), localPath.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
                        }
                        if (!ok) DeleteFileW(tmpPath.c_str());
                    }
                }
            }
            WinHttpCloseHandle(hRequest);
        }
        WinHttpCloseHandle(hConnect);
    }
    WinHttpCloseHandle(hSession);
    return ok;
}

static bool DownloadUrlAsync(const std::wstring& url, HWND notifyHwnd, const wchar_t* defaultExt = L".png") {
    if (!ShouldLoadRemoteAsset(url)) return false;
    {
        std::lock_guard<std::mutex> lock(g_imageMutex);
        if (g_failedUrls.find(url) != g_failedUrls.end()) return false;
        if (g_downloadingUrls.find(url) != g_downloadingUrls.end()) return true;
        g_downloadingUrls.insert(url);
    }

    std::wstring localPath = GetLocalCachePathForUrl(url, defaultExt);

    // Pin module in host process (prevhost.exe) so thread cannot execute unmapped code
    HMODULE hDll = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<LPCWSTR>(DownloadUrlAsync), &hDll);

    std::thread([url, localPath, notifyHwnd]() {
        bool ok = DownloadUrlWithWinHttp(url, localPath);
        {
            std::lock_guard<std::mutex> lk(g_imageMutex);
            g_downloadingUrls.erase(url);
            if (!ok) g_failedUrls.insert(url);
        }
        if (ok && IsWindow(notifyHwnd)) {
            PostMessageW(notifyHwnd, WM_IMAGE_DOWNLOADED, 0, 0);
        }
    }).detach();

    return false;
}

static ComPtr<ID2D1Bitmap> LoadImageToD2D(ID2D1RenderTarget* rt, const std::wstring& filePath, int& outW, int& outH) {
    if (filePath.empty() || !rt) return nullptr;

    IWICImagingFactory* pWicFactory = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pWicFactory));
    if (FAILED(hr) || !pWicFactory) return nullptr;

    IWICBitmapDecoder* pDecoder = nullptr;
    hr = pWicFactory->CreateDecoderFromFilename(filePath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                                &pDecoder);
    if (FAILED(hr) || !pDecoder) {
        pWicFactory->Release();
        return nullptr;
    }

    IWICBitmapFrameDecode* pFrame = nullptr;
    hr = pDecoder->GetFrame(0, &pFrame);
    if (FAILED(hr) || !pFrame) {
        pDecoder->Release();
        pWicFactory->Release();
        return nullptr;
    }

    UINT w = 0, h = 0;
    pFrame->GetSize(&w, &h);
    outW = (int)w;
    outH = (int)h;

    IWICFormatConverter* pConverter = nullptr;
    hr = pWicFactory->CreateFormatConverter(&pConverter);
    ComPtr<ID2D1Bitmap> d2dBmp;
    if (SUCCEEDED(hr) && pConverter) {
        hr = pConverter->Initialize(pFrame, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                    WICBitmapPaletteTypeCustom);
        if (SUCCEEDED(hr)) {
            rt->CreateBitmapFromWicBitmap(pConverter, nullptr, &d2dBmp);
        }
        pConverter->Release();
    }

    pFrame->Release();
    pDecoder->Release();
    pWicFactory->Release();
    return d2dBmp;
}

static ComPtr<ID2D1Bitmap> LoadBrokenImageFallbackBitmap(ID2D1RenderTarget* rt) {
    if (!rt) return nullptr;

    HMODULE hDll = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(LoadBrokenImageFallbackBitmap), &hDll) ||
        !hDll) {
        return nullptr;
    }

    HRSRC hRes = FindResourceW(hDll, MAKEINTRESOURCEW(102), MAKEINTRESOURCEW(10));
    if (!hRes) return nullptr;
    DWORD resSize = SizeofResource(hDll, hRes);
    HGLOBAL hGlob = LoadResource(hDll, hRes);
    if (!hGlob || resSize == 0) return nullptr;
    const void* resBytes = LockResource(hGlob);
    if (!resBytes) return nullptr;

    ComPtr<IStream> memStream;
    memStream.Attach(SHCreateMemStream(static_cast<const BYTE*>(resBytes), resSize));
    if (!memStream) return nullptr;

    ComPtr<ID2D1Bitmap> d2dBmp;
    HBITMAP hBmp = nullptr;
    if (SUCCEEDED(RenderSvgToBitmap(memStream.Get(), 36, 36, &hBmp, true)) && hBmp) {
        ComPtr<IWICImagingFactory> factory;
        if (SUCCEEDED(
                CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) {
            ComPtr<IWICBitmap> wicBmp;
            if (SUCCEEDED(factory->CreateBitmapFromHBITMAP(hBmp, nullptr, WICBitmapUseAlpha, &wicBmp))) {
                ComPtr<IWICFormatConverter> converter;
                if (SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
                    SUCCEEDED(converter->Initialize(wicBmp.Get(), GUID_WICPixelFormat32bppPBGRA,
                                                    WICBitmapDitherTypeNone, nullptr, 0.0,
                                                    WICBitmapPaletteTypeCustom))) {
                    rt->CreateBitmapFromWicBitmap(converter.Get(), nullptr, &d2dBmp);
                }
            }
        }
        DeleteObject(hBmp);
    }
    return d2dBmp;
}

static bool IsSvgFile(const std::wstring& filePath) {
    std::wstring ext = PathFindExtensionW(filePath.c_str());
    if (_wcsicmp(ext.c_str(), L".svg") == 0) return true;

    // Sniff first few bytes of file to catch SVGs saved without .svg extension
    HANDLE hFile = CreateFileW(filePath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        char buf[512] = {};
        DWORD read = 0;
        if (ReadFile(hFile, buf, sizeof(buf) - 1, &read, nullptr) && read > 0) {
            CloseHandle(hFile);
            std::string header(buf, read);
            if (header.find("<svg") != std::string::npos || header.find("<?xml") != std::string::npos) {
                return true;
            }
        } else {
            CloseHandle(hFile);
        }
    }
    return false;
}

static CachedImage LoadSvgFromStream(ID2D1RenderTarget* rt, IStream* svgStream, const std::string& xml, int reqW,
                                     int reqH) {
    CachedImage res;
    int svgW = reqW > 0 ? reqW : 120;
    int svgH = reqH > 0 ? reqH : 20;

    auto findAttr = [&](const char* attr) -> float {
        size_t p = xml.find(attr);
        if (p == std::string::npos) return 0.0f;
        return (float)atof(xml.c_str() + p + strlen(attr));
    };
    float wVal = findAttr("width=\"");
    if (wVal <= 0.0f) wVal = findAttr("width='");
    if (wVal > 0.0f) svgW = (int)ceilf(wVal);

    float hVal = findAttr("height=\"");
    if (hVal <= 0.0f) hVal = findAttr("height='");
    if (hVal > 0.0f) svgH = (int)ceilf(hVal);

    if (svgW == 120 && svgH == 20) {
        size_t vb = xml.find("viewBox=\"");
        if (vb != std::string::npos) {
            float minX = 0, minY = 0, vbW = 0, vbH = 0;
            if (sscanf_s(xml.c_str() + vb + 9, "%f %f %f %f", &minX, &minY, &vbW, &vbH) == 4 ||
                sscanf_s(xml.c_str() + vb + 9, "%f,%f,%f,%f", &minX, &minY, &vbW, &vbH) == 4) {
                if (vbW > 0 && vbH > 0) {
                    svgW = (int)ceilf(vbW);
                    svgH = (int)ceilf(vbH);
                }
            }
        }
    }

    LARGE_INTEGER zero{};
    svgStream->Seek(zero, STREAM_SEEK_SET, nullptr);

    HBITMAP hBmp = nullptr;
    if (SUCCEEDED(RenderSvgToBitmap(svgStream, (UINT)svgW, (UINT)svgH, &hBmp, true)) && hBmp) {
        BITMAP bm{};
        GetObjectW(hBmp, sizeof(bm), &bm);
        res.width = bm.bmWidth;
        res.height = bm.bmHeight;

        IWICImagingFactory* pWicFactory = nullptr;
        if (SUCCEEDED(
                CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pWicFactory))) &&
            pWicFactory) {
            IWICBitmap* wicBmp = nullptr;
            if (SUCCEEDED(pWicFactory->CreateBitmapFromHBITMAP(hBmp, nullptr, WICBitmapUseAlpha, &wicBmp)) && wicBmp) {
                IWICFormatConverter* pConverter = nullptr;
                if (SUCCEEDED(pWicFactory->CreateFormatConverter(&pConverter)) && pConverter) {
                    if (SUCCEEDED(pConverter->Initialize(wicBmp, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                                         nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                        rt->CreateBitmapFromWicBitmap(pConverter, nullptr, &res.d2dBitmap);
                    }
                    pConverter->Release();
                }
                wicBmp->Release();
            }
            pWicFactory->Release();
        }
        DeleteObject(hBmp);
    }
    res.loadFailed = (res.d2dBitmap == nullptr);
    return res;
}

static CachedImage LoadImageOrSvg(ID2D1RenderTarget* rt, const std::wstring& filePath, int reqW, int reqH) {
    CachedImage res;
    if (filePath.empty() || !rt) {
        res.loadFailed = true;
        return res;
    }

    if (_wcsnicmp(filePath.c_str(), L"data:image/svg+xml", 18) == 0) {
        size_t comma = filePath.find(L',');
        if (comma != std::wstring::npos) {
            std::wstring meta = filePath.substr(0, comma);
            std::wstring payload = filePath.substr(comma + 1);
            std::string xmlUtf8;
            if (meta.find(L"base64") != std::wstring::npos) {
                DWORD binLen = 0;
                if (CryptStringToBinaryW(payload.c_str(), (DWORD)payload.size(), CRYPT_STRING_BASE64, nullptr, &binLen,
                                         nullptr, nullptr) &&
                    binLen > 0) {
                    xmlUtf8.resize(binLen);
                    CryptStringToBinaryW(payload.c_str(), (DWORD)payload.size(), CRYPT_STRING_BASE64,
                                         reinterpret_cast<BYTE*>(xmlUtf8.data()), &binLen, nullptr, nullptr);
                }
            } else {
                // URL-decode %XX and convert wide string to UTF-8
                std::wstring decoded;
                decoded.reserve(payload.size());
                for (size_t k = 0; k < payload.size(); ++k) {
                    if (payload[k] == L'%' && k + 2 < payload.size() && iswxdigit(payload[k + 1]) &&
                        iswxdigit(payload[k + 2])) {
                        wchar_t hex[3] = {payload[k + 1], payload[k + 2], 0};
                        decoded.push_back(static_cast<wchar_t>(wcstol(hex, nullptr, 16)));
                        k += 2;
                    } else {
                        decoded.push_back(payload[k]);
                    }
                }
                int u8Len =
                    WideCharToMultiByte(CP_UTF8, 0, decoded.c_str(), (int)decoded.size(), nullptr, 0, nullptr, nullptr);
                if (u8Len > 0) {
                    xmlUtf8.resize(u8Len);
                    WideCharToMultiByte(CP_UTF8, 0, decoded.c_str(), (int)decoded.size(), xmlUtf8.data(), u8Len,
                                        nullptr, nullptr);
                }
            }
            if (!xmlUtf8.empty()) {
                ComPtr<IStream> memStream;
                memStream.Attach(
                    SHCreateMemStream(reinterpret_cast<const BYTE*>(xmlUtf8.data()), (UINT)xmlUtf8.size()));
                if (memStream) {
                    return LoadSvgFromStream(rt, memStream.Get(), xmlUtf8, reqW, reqH);
                }
            }
        }
        res.loadFailed = true;
        return res;
    }

    if (_wcsnicmp(filePath.c_str(), L"data:image/", 11) == 0) {
        size_t b64Pos = filePath.find(L"base64,");
        if (b64Pos != std::wstring::npos) {
            std::wstring b64 = filePath.substr(b64Pos + 7);
            DWORD binLen = 0;
            if (CryptStringToBinaryW(b64.c_str(), (DWORD)b64.size(), CRYPT_STRING_BASE64, nullptr, &binLen, nullptr,
                                     nullptr) &&
                binLen > 0) {
                std::vector<BYTE> raw(binLen);
                if (CryptStringToBinaryW(b64.c_str(), (DWORD)b64.size(), CRYPT_STRING_BASE64, raw.data(), &binLen,
                                         nullptr, nullptr)) {
                    ComPtr<IStream> memStream;
                    memStream.Attach(SHCreateMemStream(raw.data(), binLen));
                    if (memStream) {
                        ComPtr<IWICImagingFactory> wicFactory;
                        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                                       IID_PPV_ARGS(&wicFactory)))) {
                            ComPtr<IWICBitmapDecoder> decoder;
                            if (SUCCEEDED(wicFactory->CreateDecoderFromStream(
                                    memStream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder))) {
                                ComPtr<IWICBitmapFrameDecode> frame;
                                if (SUCCEEDED(decoder->GetFrame(0, &frame))) {
                                    UINT w = 0, h = 0;
                                    frame->GetSize(&w, &h);
                                    ComPtr<IWICFormatConverter> converter;
                                    if (SUCCEEDED(wicFactory->CreateFormatConverter(&converter)) &&
                                        SUCCEEDED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                                                                        WICBitmapDitherTypeNone, nullptr, 0.0,
                                                                        WICBitmapPaletteTypeCustom))) {
                                        ComPtr<ID2D1Bitmap> d2dBmp;
                                        if (SUCCEEDED(
                                                rt->CreateBitmapFromWicBitmap(converter.Get(), nullptr, &d2dBmp))) {
                                            res.d2dBitmap = d2dBmp;
                                            res.width = (int)w;
                                            res.height = (int)h;
                                            return res;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        res.loadFailed = true;
        return res;
    }

    if (IsSvgFile(filePath)) {
        ComPtr<IStream> fileStream;
        if (SUCCEEDED(SHCreateStreamOnFileEx(filePath.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL,
                                             FALSE, nullptr, &fileStream))) {
            std::string xml;
            STATSTG stat{};
            if (SUCCEEDED(fileStream->Stat(&stat, STATFLAG_NONAME)) && stat.cbSize.QuadPart > 0 &&
                stat.cbSize.QuadPart < 5 * 1024 * 1024) {
                xml.resize((size_t)stat.cbSize.QuadPart);
                ULONG read = 0;
                fileStream->Read(&xml[0], (ULONG)xml.size(), &read);
                xml.resize(read);
            }
            return LoadSvgFromStream(rt, fileStream.Get(), xml, reqW, reqH);
        }
    }

    // Raster image via WIC
    int w = 0, h = 0;
    res.d2dBitmap = LoadImageToD2D(rt, filePath, w, h);
    res.width = w;
    res.height = h;
    res.loadFailed = (res.d2dBitmap == nullptr);
    return res;
}

// ─────────────────────────────────────────────────────────────────────────────
// Forward Declarations
// ─────────────────────────────────────────────────────────────────────────────
static std::wstring DecodeUtf8OrAnsi(const uint8_t* data, size_t size);
