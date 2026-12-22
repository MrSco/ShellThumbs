// SPDX-License-Identifier: MIT
// SbsarRender.cpp: Thumbnail and interactive preview renderer for Adobe Substance 3D (.sbsar) 7z archives.
#include "SbsarRender.h"
#include <gdiplus.h>
#include <knownfolders.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <algorithm>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "shlwapi.lib")

namespace {

void EnsureGdiplus() {
    struct GdiplusGuard {
        ULONG_PTR token = 0;
        GdiplusGuard() {
            Gdiplus::GdiplusStartupInput input;
            Gdiplus::GdiplusStartup(&token, &input, nullptr);
        }
        ~GdiplusGuard() {
            if (token) Gdiplus::GdiplusShutdown(token);
        }
    };
    static GdiplusGuard s_guard;
}

bool IsSystemDarkMode() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
                      KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD val = 1;
        DWORD cb = sizeof(val);
        RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr, reinterpret_cast<LPBYTE>(&val), &cb);
        RegCloseKey(hKey);
        return val == 0;
    }
    return true;
}

bool RunTarCapture(const std::wstring& args, std::string& outBytes) {
    outBytes.clear();
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE hRead = nullptr, hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return false;
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    wchar_t sysDir[MAX_PATH]{};
    GetSystemDirectoryW(sysDir, MAX_PATH);
    std::wstring cmd = std::wstring(L"\"") + sysDir + L"\\tar.exe\" " + args;
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;

    PROCESS_INFORMATION pi{};
    BOOL ok =
        CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(hWrite);
    if (!ok) {
        CloseHandle(hRead);
        return false;
    }

    char buf[8192];
    DWORD bytesRead = 0;
    while (ReadFile(hRead, buf, sizeof(buf), &bytesRead, nullptr) && bytesRead > 0) {
        if (outBytes.size() + bytesRead > 16 * 1024 * 1024) break;
        outBytes.append(buf, bytesRead);
    }
    WaitForSingleObject(pi.hProcess, 5000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(hRead);
    return exitCode == 0;
}

struct SbsarOutput {
    std::wstring identifier;
    std::wstring sizeLabel;
};

struct SbsarMetadata {
    std::wstring label;
    std::wstring author;
    std::wstring category;
    std::wstring keywords;
    std::wstring description;
    std::vector<SbsarOutput> outputs;
    std::vector<std::wstring> inputs;
    std::vector<BYTE> embeddedImage;
};

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string DecodeXmlEntities(std::string s) {
    auto repl = [&](const char* from, const char* to) {
        size_t pos = 0;
        size_t fl = strlen(from);
        size_t tl = strlen(to);
        while ((pos = s.find(from, pos)) != std::string::npos) {
            s.replace(pos, fl, to);
            pos += tl;
        }
    };
    repl("&#xa;", "\n");
    repl("&#xA;", "\n");
    repl("&#10;", "\n");
    repl("&amp;", "&");
    repl("&lt;", "<");
    repl("&gt;", ">");
    repl("&quot;", "\"");
    repl("&apos;", "'");
    return s;
}

std::string ExtractXmlAttr(const std::string& tag, const char* attr) {
    std::string key = std::string(attr) + "=\"";
    size_t p = tag.find(key);
    if (p == std::string::npos) return "";
    p += key.size();
    size_t e = tag.find('"', p);
    if (e == std::string::npos) return "";
    return DecodeXmlEntities(tag.substr(p, e - p));
}

bool EndsWithIgnoreCase(const std::string& s, const char* suffix) {
    size_t sl = strlen(suffix);
    if (s.size() < sl) return false;
    return _stricmp(s.c_str() + s.size() - sl, suffix) == 0;
}

void ParseXmlMetadata(const std::string& xml, SbsarMetadata& out) {
    size_t gPos = xml.find("<graph ");
    if (gPos != std::string::npos) {
        size_t gEnd = xml.find('>', gPos);
        if (gEnd != std::string::npos) {
            std::string gTag = xml.substr(gPos, gEnd - gPos + 1);
            out.label = Utf8ToWide(ExtractXmlAttr(gTag, "label"));
            out.author = Utf8ToWide(ExtractXmlAttr(gTag, "author"));
            out.category = Utf8ToWide(ExtractXmlAttr(gTag, "category"));
            out.keywords = Utf8ToWide(ExtractXmlAttr(gTag, "keywords"));
            out.description = Utf8ToWide(ExtractXmlAttr(gTag, "description"));
        }
    }

    size_t pos = 0;
    while ((pos = xml.find("<output ", pos)) != std::string::npos) {
        size_t end = xml.find('>', pos);
        if (end == std::string::npos) break;
        std::string oTag = xml.substr(pos, end - pos + 1);
        std::string id = ExtractXmlAttr(oTag, "identifier");
        std::string w = ExtractXmlAttr(oTag, "width");
        std::string h = ExtractXmlAttr(oTag, "height");
        if (!id.empty()) {
            SbsarOutput o;
            o.identifier = Utf8ToWide(id);
            if (!w.empty() && !h.empty()) o.sizeLabel = Utf8ToWide(w + "x" + h);
            out.outputs.push_back(std::move(o));
        }
        pos = end + 1;
    }

    pos = 0;
    while ((pos = xml.find("<input ", pos)) != std::string::npos) {
        size_t end = xml.find('>', pos);
        if (end == std::string::npos) break;
        std::string iTag = xml.substr(pos, end - pos + 1);
        std::string id = ExtractXmlAttr(iTag, "identifier");
        if (!id.empty() && id[0] != '$') {
            out.inputs.push_back(Utf8ToWide(id));
        }
        pos = end + 1;
    }
}

bool ParseSbsarFile(const wchar_t* filePath, SbsarMetadata& out) {
    if (!filePath || !*filePath) return false;

    // Fast path: scan raw .sbsar bytes for uncompressed (Method=Copy) PNG icon or <sbsdescription> XML
    HANDLE hFile = CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER fsize{};
        if (GetFileSizeEx(hFile, &fsize) && fsize.QuadPart > 0 && fsize.QuadPart <= 64LL * 1024 * 1024) {
            std::string raw(static_cast<size_t>(fsize.QuadPart), '\0');
            DWORD totalRead = 0;
            while (totalRead < raw.size()) {
                DWORD chunk = 0;
                if (!ReadFile(hFile, raw.data() + totalRead, static_cast<DWORD>(raw.size() - totalRead), &chunk,
                              nullptr) ||
                    chunk == 0) {
                    break;
                }
                totalRead += chunk;
            }
            raw.resize(totalRead);

            static const char kPngSig[] = "\x89PNG\r\n\x1a\n";
            static const char kIend[] = "IEND\xae\x42\x60\x82";
            size_t pngPos = raw.find(kPngSig, 0, 8);
            if (pngPos != std::string::npos) {
                size_t iendPos = raw.find(kIend, pngPos + 8, 8);
                if (iendPos != std::string::npos) {
                    size_t pngLen = (iendPos + 8) - pngPos;
                    out.embeddedImage.assign(reinterpret_cast<const BYTE*>(raw.data() + pngPos),
                                             reinterpret_cast<const BYTE*>(raw.data() + pngPos + pngLen));
                }
            }

            size_t xmlStart = raw.find("<sbsdescription");
            if (xmlStart != std::string::npos) {
                size_t xmlEnd = raw.find("</sbsdescription>", xmlStart);
                if (xmlEnd != std::string::npos) {
                    ParseXmlMetadata(raw.substr(xmlStart, (xmlEnd + 17) - xmlStart), out);
                }
            }
        }
        CloseHandle(hFile);
        if (!out.embeddedImage.empty() || !out.outputs.empty()) {
            if (out.label.empty()) out.label = PathFindFileNameW(filePath);
            return true;
        }
    }

    // Fallback: use Windows tar.exe (libarchive) for LZMA-compressed single-block 7z entries
    std::string listOut;
    if (!RunTarCapture(std::wstring(L"-tf \"") + filePath + L"\"", listOut)) return false;

    std::vector<std::string> entries;
    std::istringstream iss(listOut);
    std::string line;
    while (std::getline(iss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' '))
            line.pop_back();
        if (!line.empty()) entries.push_back(line);
    }
    if (entries.empty()) return false;

    std::string bestImg;
    int bestScore = -1;
    for (const auto& e : entries) {
        if (EndsWithIgnoreCase(e, ".png") || EndsWithIgnoreCase(e, ".jpg") || EndsWithIgnoreCase(e, ".jpeg") ||
            EndsWithIgnoreCase(e, ".bmp")) {
            int score = 1;
            if (e.find("thumb") != std::string::npos || e.find("Thumb") != std::string::npos)
                score = 4;
            else if (e.find("preview") != std::string::npos || e.find("Preview") != std::string::npos)
                score = 3;
            else if (e.find("icon") != std::string::npos || e.find("Icon") != std::string::npos)
                score = 2;
            if (score > bestScore) {
                bestScore = score;
                bestImg = e;
            }
        }
    }
    if (!bestImg.empty()) {
        std::string imgBytes;
        if (RunTarCapture(std::wstring(L"-xOf \"") + filePath + L"\" \"" + Utf8ToWide(bestImg) + L"\"", imgBytes) &&
            !imgBytes.empty()) {
            out.embeddedImage.assign(imgBytes.begin(), imgBytes.end());
        }
    }

    std::string xmlEntry;
    for (const auto& e : entries) {
        if (EndsWithIgnoreCase(e, ".xml")) {
            xmlEntry = e;
            break;
        }
    }
    if (!xmlEntry.empty()) {
        std::string xml;
        if (RunTarCapture(std::wstring(L"-xOf \"") + filePath + L"\" \"" + Utf8ToWide(xmlEntry) + L"\"", xml) &&
            !xml.empty()) {
            ParseXmlMetadata(xml, out);
        }
    }

    if (out.label.empty()) {
        out.label = PathFindFileNameW(filePath);
    }
    return !out.embeddedImage.empty() || !out.outputs.empty() || !out.label.empty();
}

Gdiplus::Color ChannelColor(const std::wstring& id) {
    if (_wcsicmp(id.c_str(), L"Diffuse") == 0 || _wcsicmp(id.c_str(), L"BaseColor") == 0 ||
        _wcsicmp(id.c_str(), L"Albedo") == 0) {
        return Gdiplus::Color(255, 227, 82, 5); // Substance Orange
    }
    if (_wcsicmp(id.c_str(), L"Normal") == 0) return Gdiplus::Color(255, 92, 133, 255);
    if (_wcsicmp(id.c_str(), L"Roughness") == 0 || _wcsicmp(id.c_str(), L"Glossiness") == 0)
        return Gdiplus::Color(255, 70, 171, 139);
    if (_wcsicmp(id.c_str(), L"Metallic") == 0 || _wcsicmp(id.c_str(), L"Specular") == 0)
        return Gdiplus::Color(255, 214, 158, 46);
    if (_wcsicmp(id.c_str(), L"Height") == 0 || _wcsicmp(id.c_str(), L"Displacement") == 0 ||
        _wcsicmp(id.c_str(), L"Bump") == 0) {
        return Gdiplus::Color(255, 148, 163, 184);
    }
    return Gdiplus::Color(255, 120, 130, 145);
}

void DrawSbsarCanvas(Gdiplus::Graphics& g, int w, int h, const SbsarMetadata& meta, bool isPreview) {
    g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    if (!meta.embeddedImage.empty()) {
        IStream* imgStream = SHCreateMemStream(meta.embeddedImage.data(), static_cast<UINT>(meta.embeddedImage.size()));
        if (imgStream) {
            Gdiplus::Bitmap srcBmp(imgStream);
            imgStream->Release();
            if (srcBmp.GetLastStatus() == Gdiplus::Ok && srcBmp.GetWidth() > 0 && srcBmp.GetHeight() > 0) {
                g.Clear(Gdiplus::Color(255, 24, 24, 24));
                float scale =
                    (std::min)(static_cast<float>(w) / srcBmp.GetWidth(), static_cast<float>(h) / srcBmp.GetHeight());
                int dw = static_cast<int>(srcBmp.GetWidth() * scale);
                int dh = static_cast<int>(srcBmp.GetHeight() * scale);
                g.DrawImage(&srcBmp, (w - dw) / 2, (h - dh) / 2, dw, dh);
                return;
            }
        }
    }

    if (!isPreview) {
        // Standard fallback badge when no embedded thumbnail is present
        Gdiplus::SolidBrush bgBrush(Gdiplus::Color(255, 248, 249, 250));
        g.FillRectangle(&bgBrush, 0, 0, w, h);

        float docL = w * 0.12f, docT = h * 0.08f, docR = w * 0.88f, docB = h * 0.92f;
        Gdiplus::RectF docRc(docL, docT, docR - docL, docB - docT);
        Gdiplus::SolidBrush pageBrush(Gdiplus::Color(255, 255, 255, 255));
        Gdiplus::Pen pagePen(Gdiplus::Color(255, 218, 224, 233), 1.0f);
        g.FillRectangle(&pageBrush, docRc);
        g.DrawRectangle(&pagePen, docRc);

        Gdiplus::RectF barRc(docRc.X, docRc.Y, docRc.Width, docRc.Height * 0.28f);
        Gdiplus::SolidBrush barBrush(Gdiplus::Color(255, 0x9E, 0x2A, 0x2B));
        g.FillRectangle(&barBrush, barRc);

        Gdiplus::FontFamily ff(L"Segoe UI");
        Gdiplus::Font badgeFont(&ff, (std::max)(12.0f, w * 0.12f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush whiteBrush(Gdiplus::Color(255, 255, 255, 255));
        Gdiplus::StringFormat sfCenter;
        sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        g.DrawString(L"SBSAR", -1, &badgeFont, barRc, &sfCenter, &whiteBrush);

        Gdiplus::Pen linePen(Gdiplus::Color(255, 218, 224, 233), (std::max)(2.0f, h * 0.015f));
        float lineStart = docRc.X + docRc.Width * 0.12f;
        float lineEnd = docRc.GetRight() - docRc.Width * 0.12f;
        float lineY = barRc.GetBottom() + docRc.Height * 0.12f;
        for (int li = 0; li < 4; ++li) {
            float endX = (li == 3) ? (lineStart + (lineEnd - lineStart) * 0.5f) : lineEnd;
            g.DrawLine(&linePen, lineStart, lineY, endX, lineY);
            lineY += docRc.Height * 0.11f;
        }
        return;
    }

    bool dark = IsSystemDarkMode();
    Gdiplus::Color bgCol = dark ? Gdiplus::Color(255, 25, 25, 25) : Gdiplus::Color(255, 248, 249, 250);
    Gdiplus::Color cardCol = dark ? Gdiplus::Color(255, 34, 34, 36) : Gdiplus::Color(255, 255, 255, 255);
    Gdiplus::Color borderCol = dark ? Gdiplus::Color(255, 64, 64, 68) : Gdiplus::Color(255, 210, 214, 220);
    Gdiplus::Color textPrim = dark ? Gdiplus::Color(255, 243, 243, 243) : Gdiplus::Color(255, 26, 26, 26);
    Gdiplus::Color textSec = dark ? Gdiplus::Color(255, 168, 168, 174) : Gdiplus::Color(255, 96, 96, 102);
    Gdiplus::Color accent(255, 227, 82, 5); // Substance 3D Orange

    g.Clear(bgCol);

    float pad = (std::max)(8.0f, w * 0.05f);
    Gdiplus::RectF card(pad, pad, w - pad * 2.0f, h - pad * 2.0f);
    Gdiplus::SolidBrush cardBrush(cardCol);
    Gdiplus::Pen borderPen(borderCol, 1.0f);
    g.FillRectangle(&cardBrush, card);
    g.DrawRectangle(&borderPen, card);

    // Top Substance accent strip
    Gdiplus::SolidBrush accentBrush(accent);
    float barH = (std::max)(4.0f, h * 0.025f);
    g.FillRectangle(&accentBrush, card.X, card.Y, card.Width, barH);

    float innerX = card.X + (std::max)(12.0f, card.Width * 0.06f);
    float innerW = card.Width - (innerX - card.X) * 2.0f;
    float curY = card.Y + barH + (std::max)(10.0f, card.Height * 0.05f);

    Gdiplus::FontFamily ff(L"Segoe UI");
    float badgeFs = isPreview ? 11.0f : (std::max)(8.5f, w * 0.045f);
    Gdiplus::Font badgeFont(&ff, badgeFs, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush whiteBrush(Gdiplus::Color(255, 255, 255, 255));
    Gdiplus::RectF badgeRc(innerX, curY, badgeFs * 5.2f, badgeFs * 1.7f);
    g.FillRectangle(&accentBrush, badgeRc);
    Gdiplus::StringFormat sfCenter;
    sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
    sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    g.DrawString(L"SBSAR", -1, &badgeFont, badgeRc, &sfCenter, &whiteBrush);

    curY += badgeRc.Height + (std::max)(6.0f, card.Height * 0.03f);

    float titleFs = isPreview ? 22.0f : (std::max)(12.0f, w * 0.075f);
    Gdiplus::Font titleFont(&ff, titleFs, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush primBrush(textPrim);
    Gdiplus::RectF titleRc(innerX, curY, innerW, titleFs * 1.4f);
    Gdiplus::StringFormat sfLeft;
    sfLeft.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    g.DrawString(meta.label.c_str(), -1, &titleFont, titleRc, &sfLeft, &primBrush);
    curY += titleFs * 1.45f;

    std::wstring sub = meta.author;
    if (!meta.category.empty()) {
        if (!sub.empty()) sub += L"  \x2022  ";
        sub += meta.category;
    }
    if (!sub.empty()) {
        float subFs = isPreview ? 13.0f : (std::max)(9.0f, w * 0.045f);
        Gdiplus::Font subFont(&ff, subFs, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush secBrush(textSec);
        Gdiplus::RectF subRc(innerX, curY, innerW, subFs * 1.4f);
        g.DrawString(sub.c_str(), -1, &subFont, subRc, &sfLeft, &secBrush);
        curY += subFs * 1.8f;
    }

    // Output channel pills
    float pillFs = isPreview ? 12.0f : (std::max)(8.5f, w * 0.042f);
    Gdiplus::Font pillFont(&ff, pillFs, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    float px = innerX;
    float py = curY;
    float pillH = pillFs * 1.85f;
    for (const auto& out : meta.outputs) {
        std::wstring text = out.identifier;
        if (isPreview && !out.sizeLabel.empty()) text += L" (" + out.sizeLabel + L")";
        Gdiplus::RectF measured;
        g.MeasureString(text.c_str(), -1, &pillFont, Gdiplus::PointF(0, 0), &measured);
        float pw = measured.Width + pillFs * 1.2f;
        if (px + pw > innerX + innerW && px > innerX) {
            px = innerX;
            py += pillH + 6.0f;
        }
        if (py + pillH > card.GetBottom() - 8.0f) break;
        Gdiplus::RectF pr(px, py, (std::min)(pw, innerW), pillH);
        Gdiplus::SolidBrush chBrush(ChannelColor(out.identifier));
        g.FillRectangle(&chBrush, pr);
        g.DrawString(text.c_str(), -1, &pillFont, pr, &sfCenter, &whiteBrush);
        px += pw + 6.0f;
    }

    if (isPreview && !meta.description.empty()) {
        py += pillH + 18.0f;
        if (py + 30.0f < card.GetBottom()) {
            Gdiplus::Font descFont(&ff, 13.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::SolidBrush secBrush(textSec);
            Gdiplus::RectF descRc(innerX, py, innerW, card.GetBottom() - py - 12.0f);
            Gdiplus::StringFormat sfWrap;
            sfWrap.SetTrimming(Gdiplus::StringTrimmingEllipsisWord);
            g.DrawString(meta.description.c_str(), -1, &descFont, descRc, &sfWrap, &secBrush);
        }
    }
}

HRESULT RenderMetadataToBitmap(const SbsarMetadata& meta, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!outBitmap || width == 0 || height == 0) return E_INVALIDARG;
    EnsureGdiplus();
    Gdiplus::Bitmap bmp(width, height, PixelFormat32bppPARGB);
    Gdiplus::Graphics g(&bmp);
    DrawSbsarCanvas(g, static_cast<int>(width), static_cast<int>(height), meta, false);
    return (bmp.GetHBITMAP(Gdiplus::Color(0, 0, 0, 0), outBitmap) == Gdiplus::Ok) ? S_OK : E_FAIL;
}

std::wstring WriteStreamToTempFile(IStream* stream) {
    if (!stream) return L"";
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    wchar_t tmpDir[MAX_PATH]{};
    wchar_t tmpFile[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmpDir);
    if (!GetTempFileNameW(tmpDir, L"sbs", 0, tmpFile)) {
        // The sandboxed preview host can only write in LocalLow.
        PWSTR low = nullptr;
        std::wstring dir;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppDataLow, 0, nullptr, &low))) dir = low;
        CoTaskMemFree(low);
        dir += L"\\Temp";
        CreateDirectoryW(dir.c_str(), nullptr);
        if (!GetTempFileNameW(dir.c_str(), L"sbs", 0, tmpFile)) return L"";
    }
    HANDLE hFile = CreateFileW(tmpFile, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        DeleteFileW(tmpFile);
        return L"";
    }
    BYTE buf[16384];
    ULONG read = 0;
    while (SUCCEEDED(stream->Read(buf, sizeof(buf), &read)) && read > 0) {
        DWORD written = 0;
        WriteFile(hFile, buf, read, &written, nullptr);
    }
    CloseHandle(hFile);
    return tmpFile;
}

} // namespace

HRESULT RenderSbsarToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    SbsarMetadata meta;
    if (!ParseSbsarFile(filePath, meta)) return E_FAIL;
    return RenderMetadataToBitmap(meta, width, height, outBitmap);
}

HRESULT RenderSbsarStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    std::wstring tmp = WriteStreamToTempFile(stream);
    if (tmp.empty()) return E_FAIL;
    HRESULT hr = RenderSbsarToBitmap(tmp.c_str(), width, height, outBitmap);
    DeleteFileW(tmp.c_str());
    return hr;
}

HRESULT RenderSbsarToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;
    SbsarMetadata meta;
    if (!ParseSbsarFile(filePath, meta)) return E_FAIL;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int w = (std::max)(1, static_cast<int>(rc.right - rc.left));
    int h = (std::max)(1, static_cast<int>(rc.bottom - rc.top));
    EnsureGdiplus();
    HDC hdc = GetDC(hwnd);
    HDC memDc = CreateCompatibleDC(hdc);
    HBITMAP hBmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old = SelectObject(memDc, hBmp);
    {
        Gdiplus::Graphics g(memDc);
        DrawSbsarCanvas(g, w, h, meta, true);
    }
    BitBlt(hdc, 0, 0, w, h, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, old);
    DeleteObject(hBmp);
    DeleteDC(memDc);
    ReleaseDC(hwnd, hdc);
    return S_OK;
}

HRESULT RenderSbsarStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;
    std::wstring tmp = WriteStreamToTempFile(stream);
    if (tmp.empty()) return E_FAIL;
    HRESULT hr = RenderSbsarToWindow(tmp.c_str(), hwnd);
    DeleteFileW(tmp.c_str());
    return hr;
}
