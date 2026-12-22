// SPDX-License-Identifier: MIT
// ModelRender.cpp: Thumbnails and the interactive pane for STL, 3MF, GLB, glTF, FBX, OBJ, PLY and STEP.
// The readers beside this file treat every model as hostile: see SECURITY.md.
#include "ModelRender.h"

#include <shlwapi.h>
#include <wincodec.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "../step/StepRender.h"
#include "gpu.h"
#include "mesh.h"
#include "render.h"
#include "textures.h"

using Microsoft::WRL::ComPtr;

namespace mp {
namespace {

constexpr UINT WM_APP_LOADED = WM_APP + 1;
constexpr UINT WM_APP_GPU = WM_APP + 2;
constexpr UINT WM_APP_CHANGED = WM_APP + 501;  // sent by UniversalPreviewHandler when the file is saved again
// Starts with "ShellThumbs" so that settings changes reach it (NotifySettingsChanged).
const wchar_t kWndClass[] = L"ShellThumbsModelPane";
const wchar_t kBusyProp[] = L"ShellThumbs.Loading";  // set on the pane until the model is read; the tests wait for it
constexpr uint64_t kMaxFile = 1ull << 30;

HINSTANCE Module() {
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&Module), &m);
    return m;
}

bool AppsUseDarkTheme() {
    DWORD v = 1, size = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &size);
    return v == 0;
}

// Explorer hands preview handlers light colours even in dark mode; follow the app theme instead.
void ThemeColors(COLORREF& bg, COLORREF& fg) {
    if (!AppsUseDarkTheme()) return;
    if (GetRValue(bg) + GetGValue(bg) + GetBValue(bg) > 3 * 128) {
        bg = RGB(25, 25, 25);
        fg = RGB(225, 225, 225);
    }
}

uint32_t ToRgb(COLORREF c) { return (uint32_t(GetRValue(c)) << 16) | (uint32_t(GetGValue(c)) << 8) | GetBValue(c); }

std::wstring Widen(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::wstring Thousands(size_t n) {
    std::wstring s = std::to_wstring(n);
    for (int i = int(s.size()) - 3; i > 0; i -= 3) s.insert(size_t(i), 1, L',');
    return s;
}

HRESULT ReadAll(IStream* s, std::vector<uint8_t>& out, uint64_t maxBytes) {
    if (!s) return E_INVALIDARG;
    STATSTG st{};
    LARGE_INTEGER zero{};
    s->Seek(zero, STREAM_SEEK_SET, nullptr);
    out.clear();
    if (SUCCEEDED(s->Stat(&st, STATFLAG_NONAME)) && st.cbSize.QuadPart > 0) {
        if (uint64_t(st.cbSize.QuadPart) > maxBytes) return E_OUTOFMEMORY;
        try {
            out.resize(size_t(st.cbSize.QuadPart));
        } catch (...) {
            return E_OUTOFMEMORY;
        }
        size_t got = 0;
        while (got < out.size()) {
            ULONG chunk = ULONG(std::min<size_t>(out.size() - got, 64u << 20)), read = 0;
            HRESULT hr = s->Read(out.data() + got, chunk, &read);
            if (FAILED(hr)) return hr;
            if (read == 0) break;
            got += read;
        }
        out.resize(got);
        return S_OK;
    }
    // Unknown length: read until end.
    uint8_t buf[1 << 16];
    for (;;) {
        ULONG read = 0;
        HRESULT hr = s->Read(buf, sizeof(buf), &read);
        if (FAILED(hr)) return hr;
        if (read == 0) break;
        if (out.size() + read > maxBytes) return E_OUTOFMEMORY;
        out.insert(out.end(), buf, buf + read);
        if (hr == S_FALSE) break;
    }
    return S_OK;
}

HRESULT ReadModel(LPCWSTR path, IStream* stream, std::vector<uint8_t>& bytes) {
    if (stream) return ReadAll(stream, bytes, kMaxFile);
    ComPtr<IStream> file;
    HRESULT hr = SHCreateStreamOnFileEx(path, STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &file);
    return FAILED(hr) ? hr : ReadAll(file.Get(), bytes, kMaxFile);
}

// Reads a .gltf's data from its own folder. The name has already been through PlainName.
SiblingReader BesideFile(LPCWSTR path) {
    const wchar_t* ext = path ? PathFindExtensionW(path) : L"";
    if (_wcsicmp(ext, L".gltf") != 0) return {};
    const std::wstring dir(path, size_t(PathFindFileNameW(path) - path));
    if (dir.empty()) return {};
    return [dir](const std::string& name, std::vector<uint8_t>& out) {
        const std::wstring full = dir + Widen(name);
        HANDLE h = CreateFileW(full.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        BY_HANDLE_FILE_INFORMATION fi{};
        LARGE_INTEGER size{};
        // A link could lead anywhere, so only a real file will do. Cloud files not on this PC stay there.
        bool ok = GetFileType(h) == FILE_TYPE_DISK && GetFileInformationByHandle(h, &fi) &&
                  !(fi.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE)) &&
                  GetFileSizeEx(h, &size) && size.QuadPart > 0 && uint64_t(size.QuadPart) <= kMaxFile;
        try {
            if (ok) out.resize(size_t(size.QuadPart));
        } catch (...) {
            ok = false;
        }
        for (size_t got = 0; ok && got < out.size();) {
            DWORD n = 0;
            ok = ReadFile(h, out.data() + got, DWORD(std::min<size_t>(out.size() - got, 64u << 20)), &n, nullptr) && n;
            got += n;
        }
        CloseHandle(h);
        return ok;
    };
}

LoadedModel Load(const std::vector<uint8_t>& bytes, const SiblingReader& sibling) {
    LoadedModel r = LoadModel(bytes.data(), bytes.size(), sibling);
    if (r.format == "STEP" && r.mesh.empty()) {
        if (ReadStepModel(reinterpret_cast<const char*>(bytes.data()), bytes.size(), r))
            DropBadTriangles(r.mesh);
        else
            r.error = "No solid shapes found in this STEP file.";
    }
    DecodeTextures(r.mesh);
    return r;
}

// A STEP file with edges only, which formats/step draws as lines. Null for everything else.
ComPtr<IStream> StepWires(const std::vector<uint8_t>& bytes) {
    ComPtr<IStream> s;
    if (SniffKind(bytes.data(), bytes.size()) == FileKind::Step &&
        !StepHasFaces(reinterpret_cast<const char*>(bytes.data()), bytes.size()))
        s.Attach(SHCreateMemStream(bytes.data(), UINT(bytes.size())));
    return s;
}

bool DecodePngFit(const std::vector<uint8_t>& png, int maxW, int maxH, int& w, int& h, std::vector<uint32_t>& px) {
    ComPtr<IWICImagingFactory> f;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return false;
    ComPtr<IStream> mem;
    mem.Attach(SHCreateMemStream(png.data(), UINT(png.size())));
    if (!mem) return false;
    ComPtr<IWICBitmapDecoder> dec;
    ComPtr<IWICBitmapFrameDecode> frame;
    // PNG only: letting WIC guess would hand the bytes to any codec installed on this PC.
    if (FAILED(f->CreateDecoder(GUID_ContainerFormatPng, nullptr, &dec)) ||
        FAILED(dec->Initialize(mem.Get(), WICDecodeMetadataCacheOnDemand)) ||
        FAILED(dec->GetFrame(0, &frame)))
        return false;
    UINT sw = 0, sh = 0;
    frame->GetSize(&sw, &sh);
    if (!sw || !sh) return false;
    double k = std::min(double(maxW) / sw, double(maxH) / sh);
    w = std::max(1, int(sw * k + 0.5));
    h = std::max(1, int(sh * k + 0.5));
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(f->CreateBitmapScaler(&scaler)) ||
        FAILED(scaler->Initialize(frame.Get(), UINT(w), UINT(h), WICBitmapInterpolationModeHighQualityCubic)) ||
        FAILED(f->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                WICBitmapPaletteTypeCustom)))
        return false;
    px.resize(size_t(w) * h);
    return SUCCEEDED(conv->CopyPixels(nullptr, UINT(w * 4), UINT(px.size() * 4), reinterpret_cast<BYTE*>(px.data())));
}

// Shared between the pane and its loader thread, so either can go away first.
struct LoadJob {
    std::vector<uint8_t> bytes;
    SiblingReader sibling;
    std::shared_ptr<LoadedModel> result = std::make_shared<LoadedModel>();  // read-only once done
    std::atomic<bool> done{false};
    std::unique_ptr<GpuRenderer> gpu;  // null: keep drawing with the CPU
    std::atomic<bool> gpuDone{false};
};

struct LoaderArg {
    std::shared_ptr<LoadJob> job;
    HWND hwnd;
    HMODULE pin;  // keeps this DLL loaded until the thread is done
};

// This thread has no caller to catch a fault for it.
void RunGuarded(void (*fn)(LoadJob&), LoadJob& job) {
    __try {
        fn(job);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

DWORD WINAPI LoaderThread(void* arg) {
    HMODULE pin;
    {
        std::unique_ptr<LoaderArg> a(static_cast<LoaderArg*>(arg));
        pin = a->pin;
        LoadJob& job = *a->job;
        job.result->error = "This file could not be read.";
        RunGuarded([](LoadJob& j) {
            try {
                *j.result = Load(j.bytes, j.sibling);
                j.bytes = {};
            } catch (...) {
            }
        }, job);
        job.done = true;
        PostMessageW(a->hwnd, WM_APP_LOADED, 0, 0);
        // Starting Direct3D takes longer than reading a small model, so the pane draws with the CPU
        // until this is ready.
        RunGuarded([](LoadJob& j) {
            try {
                const Mesh& mesh = j.result->mesh;
                if (!mesh.empty()) j.gpu = GpuRenderer::Create(mesh, ComputeBounds(mesh));
            } catch (...) {  // out of memory: the CPU renderer needs less
            }
        }, job);
        job.gpuDone = true;
        PostMessageW(a->hwnd, WM_APP_GPU, 0, 0);
    }
    FreeLibraryAndExitThread(pin, 0);
}

// Explorer is per-monitor DPI aware, but the preview host process (prevhost.exe) that loads
// us may not be. With two screens at different scaling, a rect handed over from Explorer is in
// Explorer's pixels while our window would be placed in the host's scaled pixels, so the view
// lands shifted and the wrong size. Create and move our window as per-monitor aware, and size
// it from the parent's client area measured in that same mode.
struct PerMonitorDpiScope {
    DPI_AWARENESS_CONTEXT old = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    ~PerMonitorDpiScope() {
        if (old) SetThreadDpiAwarenessContext(old);
    }
};

class PreviewPane {
public:
    // Owned by its window from here on: WM_NCDESTROY deletes it.
    static HRESULT Create(HWND parent, LPCWSTR path, std::vector<uint8_t>&& bytes) {
        auto self = std::unique_ptr<PreviewPane>(new PreviewPane);
        PreviewPane* pane = self.get();
        RECT r{};
        PerMonitorDpiScope dpi;
        GetClientRect(parent, &r);
        HWND h = CreateWindowExW(0, kWndClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0,
                                 std::max(1L, r.right), std::max(1L, r.bottom), parent, nullptr, Module(), pane);
        if (!h) return E_FAIL;
        self.release();
        if (path) pane->path_ = path;
        pane->load(std::move(bytes));
        return S_OK;
    }

    void load(std::vector<uint8_t>&& bytes) {
        loading_ = true;
        job_ = std::make_shared<LoadJob>();
        job_->bytes = std::move(bytes);
        job_->sibling = BesideFile(path_.c_str());
        SetPropW(hwnd_, kBusyProp, reinterpret_cast<HANDLE>(1));
        HMODULE pin = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&LoaderThread), &pin);
        auto* arg = new LoaderArg{job_, hwnd_, pin};
        if (HANDLE th = CreateThread(nullptr, 0, LoaderThread, arg, 0, nullptr)) {
            CloseHandle(th);
        } else {
            delete arg;
            if (pin) FreeLibrary(pin);
            error_ = L"Could not start loading.";
            loading_ = false;
            RemovePropW(hwnd_, kBusyProp);
        }
    }

    PreviewPane() {
        ThemeColors(bg_, fg_);
        NONCLIENTMETRICSW ncm{sizeof(ncm)};
        SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
        font_ = CreateFontIndirectW(&ncm.lfMessageFont);
    }

    ~PreviewPane() {
        if (font_) DeleteObject(font_);
    }

    static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        }
        auto self = reinterpret_cast<PreviewPane*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (self) {
            self->hwnd_ = h;
            if (msg == WM_NCDESTROY) {
                RemovePropW(h, kBusyProp);
                SetWindowLongPtrW(h, GWLP_USERDATA, 0);
                delete self;
                return DefWindowProcW(h, msg, wp, lp);
            }
            LRESULT r;
            if (self->handle(msg, wp, lp, r)) return r;
        }
        return DefWindowProcW(h, msg, wp, lp);
    }

private:
    enum class Drag { None, Rotate, Pan };

    bool handle(UINT msg, WPARAM wp, LPARAM lp, LRESULT& r) {
        r = 0;
        switch (msg) {
            case WM_ERASEBKGND:
                r = 1;
                return true;
            case WM_PAINT: {
                PAINTSTRUCT ps;
                HDC dc = BeginPaint(hwnd_, &ps);
                paint(dc);
                EndPaint(hwnd_, &ps);
                return true;
            }
            case WM_PRINT:
            case WM_PRINTCLIENT:
                paint(reinterpret_cast<HDC>(wp));
                return true;
            case WM_SETTINGCHANGE:
            case WM_THEMECHANGED:
                bg_ = GetSysColor(COLOR_WINDOW);
                fg_ = GetSysColor(COLOR_WINDOWTEXT);
                ThemeColors(bg_, fg_);
                pngPx_.clear();
                InvalidateRect(hwnd_, nullptr, FALSE);
                return true;
            case WM_MOUSEACTIVATE:
                r = MA_ACTIVATE;
                return true;
            case WM_KEYDOWN:
                if (wp != 'R' && wp != VK_HOME) return false;
                resetView();
                InvalidateRect(hwnd_, nullptr, FALSE);
                return true;
            case WM_SIZE:
                if (!moved_) fitted_ = false;  // refit to the new size until the person moves the view
                InvalidateRect(hwnd_, nullptr, FALSE);
                return true;
            case WM_APP_GPU:
                if (job_ && job_->gpuDone && !loading_) {
                    gpu_ = std::move(job_->gpu);
                    job_.reset();
                    lastFastMs_ = 0;
                    if (changed_) reload();
                    if (gpu_) InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return true;
            case WM_APP_CHANGED:
                if (job_) {
                    changed_ = true;
                } else {
                    reload();
                }
                return true;
            case WM_APP_LOADED:
                if (job_ && job_->done && loading_) {
                    model_ = job_->result;
                    loading_ = false;
                    RemovePropW(hwnd_, kBusyProp);
                    bounds_ = ComputeBounds(model_->mesh);
                    if (model_->mesh.empty() && model_->embeddedPng.empty()) error_ = Widen(model_->error);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return true;
            case WM_LBUTTONDOWN:
            case WM_RBUTTONDOWN:
            case WM_MBUTTONDOWN:
                SetFocus(hwnd_);
                if (model_->mesh.empty()) return false;
                drag_ = (msg == WM_LBUTTONDOWN && !(wp & MK_SHIFT)) ? Drag::Rotate : Drag::Pan;
                moved_ = true;
                last_ = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                SetCapture(hwnd_);
                return true;
            case WM_MOUSEMOVE:
                if (drag_ != Drag::None) {
                    POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                    float dx = float(p.x - last_.x), dy = float(p.y - last_.y);
                    last_ = p;
                    if (drag_ == Drag::Rotate) {
                        view_.yaw -= dx * 0.01f;
                        view_.pitch = std::fmax(-1.55f, std::fmin(1.55f, view_.pitch + dy * 0.01f));
                    } else {
                        RECT rc;
                        GetClientRect(hwnd_, &rc);
                        float m = float(std::max<LONG>(1, std::min(rc.right, rc.bottom)));
                        view_.panX += dx / m;
                        view_.panY += dy / m;
                    }
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return true;
            case WM_LBUTTONUP:
            case WM_RBUTTONUP:
            case WM_MBUTTONUP:
                if (drag_ != Drag::None) {
                    drag_ = Drag::None;
                    ReleaseCapture();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    return true;
                }
                return msg == WM_RBUTTONUP;  // no context menu over the model
            case WM_CAPTURECHANGED:
                if (drag_ != Drag::None) {
                    drag_ = Drag::None;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return true;
            case WM_MOUSEWHEEL: {
                float steps = float(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA;
                moved_ = true;
                view_.zoom = std::fmax(0.05f, std::fmin(50.f, view_.zoom * std::pow(1.15f, steps)));
                InvalidateRect(hwnd_, nullptr, FALSE);
                return true;
            }
            case WM_LBUTTONDBLCLK:
                resetView();
                InvalidateRect(hwnd_, nullptr, FALSE);
                return true;
        }
        return false;
    }

    void reload() {
        changed_ = false;
        std::vector<uint8_t> bytes;
        if (path_.empty() || FAILED(ReadModel(path_.c_str(), nullptr, bytes))) return;  // keep showing the old one
        gpu_.reset();
        error_.clear();
        pngPx_.clear();
        if (!moved_) fitted_ = false;
        load(std::move(bytes));
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void resetView() {
        view_ = ViewParams{};
        view_.tightFit = false;
        fitted_ = false;
        moved_ = false;
    }

    void paint(HDC dc) {
        RECT rc;
        GetClientRect(hwnd_, &rc);
        const int w = rc.right, h = rc.bottom;
        if (w > 0 && h > 0) {
            BITMAPINFO bi{};
            bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
            void* bits = nullptr;
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP dib = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (mem && dib && bits) {
                HGDIOBJ oldBmp = SelectObject(mem, dib);
                draw(mem, static_cast<uint32_t*>(bits), w, h);
                BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
                SelectObject(mem, oldBmp);
            }
            if (dib) DeleteObject(dib);
            if (mem) DeleteDC(mem);
        }
    }

    void draw(HDC mem, uint32_t* bits, int w, int h) {
        const uint32_t bg = ToRgb(bg_);
        std::fill(bits, bits + size_t(w) * h, 0xFF000000u | bg);
        HGDIOBJ oldFont = SelectObject(mem, font_);
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, fg_);

        if (loading_) {
            RECT r{0, 0, w, h};
            DrawTextW(mem, L"Loading model\u2026", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (!model_->mesh.empty()) {
            if (!fitted_) {
                view_.tightFit = false;
                view_.zoom = FitZoom(model_->mesh, bounds_, view_, w, h - 2 * lineHeight(mem));
                fitted_ = true;
            }
            const bool fast = drag_ != Drag::None;
            const int div = (fast && !gpu_ && lastFastMs_ > 45) ? 2 : 1;
            RenderOptions opt;
            opt.width = w / div;
            opt.height = h / div;
            opt.supersample = gpu_ ? (fast && lastFastMs_ > 45 ? 1 : 2) : fast ? 1 : (model_->mesh.triCount() > 4'000'000 ? 1 : 2);
            auto t0 = std::chrono::steady_clock::now();
            if (gpu_ && !gpu_->Render(model_->mesh, view_, opt, frame_)) {
                gpu_.reset();
            }
            if (!gpu_) RenderMesh(model_->mesh, bounds_, view_, opt, frame_);
            CompositeOver(frame_, bg);
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (fast && div == 1) lastFastMs_ = ms;
            if (div == 1) {
                std::copy(frame_.begin(), frame_.end(), bits);
            } else {
                BITMAPINFO bi{};
                bi.bmiHeader = {sizeof(BITMAPINFOHEADER), opt.width, -opt.height, 1, 32, BI_RGB};
                SetStretchBltMode(mem, HALFTONE);
                StretchDIBits(mem, 0, 0, w, h, 0, 0, opt.width, opt.height, frame_.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
            }
            drawInfo(mem, w, h);
        } else if (!model_->embeddedPng.empty()) {
            if (pngPx_.empty() || pngFor_.cx != w || pngFor_.cy != h) {
                pngFor_ = {w, h};
                if (!DecodePngFit(model_->embeddedPng, w, h - 2 * lineHeight(mem), pngW_, pngH_, pngPx_)) pngPx_.clear();
                CompositeOver(pngPx_, bg);
            }
            if (!pngPx_.empty()) {
                int ox = (w - pngW_) / 2, oy = (h - pngH_) / 2;
                for (int y = 0; y < pngH_; y++)
                    if (oy + y >= 0 && oy + y < h)
                        std::copy(&pngPx_[size_t(y) * pngW_], &pngPx_[size_t(y) * pngW_] + pngW_,
                                  bits + size_t(oy + y) * w + std::max(0, ox));
            }
            RECT r{8, h - lineHeight(mem) - 6, w - 8, h - 4};
            DrawTextW(mem, L"Slicer preview image (no model geometry in this file)", -1, &r,
                      DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        } else {
            RECT r{16, 0, w - 16, h};
            std::wstring msg = error_.empty() ? L"Nothing to show." : error_;
            RECT calc = r;
            DrawTextW(mem, msg.c_str(), -1, &calc, DT_CENTER | DT_WORDBREAK | DT_CALCRECT);
            r.top = (h - (calc.bottom - calc.top)) / 2;
            DrawTextW(mem, msg.c_str(), -1, &r, DT_CENTER | DT_WORDBREAK);
        }
        SelectObject(mem, oldFont);
    }

    int lineHeight(HDC dc) {
        TEXTMETRICW tm{};
        GetTextMetricsW(dc, &tm);
        return tm.tmHeight;
    }

    void drawInfo(HDC mem, int w, int h) {
        V3 s{bounds_.max.x - bounds_.min.x, bounds_.max.y - bounds_.min.y, bounds_.max.z - bounds_.min.z};
        wchar_t dims[256];
        _snwprintf_s(dims, _TRUNCATE, L"%.1f \u00D7 %.1f \u00D7 %.1f mm   \u00B7   %s triangles   \u00B7   %hs", s.x, s.y, s.z,
                   Thousands(model_->mesh.triCount()).c_str(),
                   (model_->format + (model_->note.empty() ? "" : ", " + model_->note)).c_str());
        int lh = lineHeight(mem);
        RECT r{8, h - lh - 6, w - 8, h - 4};
        DrawTextW(mem, dims, -1, &r, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (w > 360) {
            // Hint in a colour halfway between text and background.
            COLORREF mid = RGB((GetRValue(fg_) + GetRValue(bg_)) / 2, (GetGValue(fg_) + GetGValue(bg_)) / 2,
                               (GetBValue(fg_) + GetBValue(bg_)) / 2);
            SetTextColor(mem, mid);
            RECT t{8, 6, w - 8, 6 + lh};
            DrawTextW(mem, L"Drag to rotate \u00B7 right-drag to pan \u00B7 scroll to zoom \u00B7 double-click to reset", -1,
                      &t, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            SetTextColor(mem, fg_);
        }
    }

    HWND hwnd_ = nullptr;
    std::wstring path_;      // may be empty
    bool changed_ = false;  // saved again while it was still being read
    COLORREF bg_ = GetSysColor(COLOR_WINDOW), fg_ = GetSysColor(COLOR_WINDOWTEXT);
    HFONT font_ = nullptr;
    std::shared_ptr<LoadJob> job_;
    bool loading_ = true;
    std::shared_ptr<const LoadedModel> model_ = std::make_shared<LoadedModel>();
    std::unique_ptr<GpuRenderer> gpu_;
    Bounds bounds_;
    std::wstring error_;
    ViewParams view_{-0.9f, 0.52f, 1.f, 0.f, 0.f, false};
    bool fitted_ = false;
    bool moved_ = false;  // the person has rotated, panned or zoomed
    Drag drag_ = Drag::None;
    POINT last_{};
    double lastFastMs_ = 0;
    std::vector<uint32_t> frame_;
    std::vector<uint32_t> pngPx_;
    int pngW_ = 0, pngH_ = 0;
    SIZE pngFor_{};
};

void RegisterPaneClass() {
    static std::once_flag once;
    std::call_once(once, [] {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = PreviewPane::WndProc;
        wc.hInstance = Module();
        wc.hCursor = LoadCursorW(nullptr, IDC_SIZEALL);
        wc.lpszClassName = kWndClass;
        RegisterClassExW(&wc);
    });
}

HBITMAP MakeBitmap(int w, int h, const uint32_t* px) {
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp && bits) memcpy(bits, px, size_t(w) * h * 4);
    return bmp;
}

}  // namespace
}  // namespace mp

HRESULT RenderModelThumbnail(LPCWSTR path, IStream* stream, UINT width, UINT height, HBITMAP* out) {
    using namespace mp;
    if (!out || !width || !height || width > 4096 || height > 4096) return E_INVALIDARG;
    *out = nullptr;
    std::vector<uint8_t> bytes;
    HRESULT hr = ReadModel(path, stream, bytes);
    if (FAILED(hr)) return hr;
    if (auto wires = StepWires(bytes)) return RenderStepStreamToBitmap(wires.Get(), width, height, out);
    LoadedModel model = Load(bytes, BesideFile(path));
    bytes = {};
    int w = int(width), h = int(height);
    std::vector<uint32_t> px;
    if (!model.mesh.empty()) {
        RenderOptions opt;
        opt.width = w;
        opt.height = h;
        opt.supersample = std::max(w, h) <= 256 ? 3 : 2;
        RenderMesh(model.mesh, ComputeBounds(model.mesh), ViewParams{}, opt, px);
    } else if (model.embeddedPng.empty() || !DecodePngFit(model.embeddedPng, w, h, w, h, px)) {
        return E_FAIL;  // the file type's icon is shown instead
    }
    *out = MakeBitmap(w, h, px.data());
    return *out ? S_OK : E_OUTOFMEMORY;
}

HRESULT RenderModelPreview(LPCWSTR path, IStream* stream, HWND hwnd) {
    using namespace mp;
    if (!IsWindow(hwnd)) return E_INVALIDARG;
    std::vector<uint8_t> bytes;
    HRESULT hr = ReadModel(path, stream, bytes);
    if (FAILED(hr)) return hr;
    if (HWND old = GetWindow(hwnd, GW_CHILD)) DestroyWindow(old);
    if (auto wires = StepWires(bytes)) return RenderStepStreamToWindow(wires.Get(), hwnd);
    RegisterPaneClass();
    return PreviewPane::Create(hwnd, path, std::move(bytes));
}
