// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "Wallpaper.h"
#include "TextFile.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include <gdiplus.h>
#include <wincodec.h>

namespace Wallpaper {

namespace {
namespace GP = Gdiplus;

std::wstring LowerExt(const std::wstring& path) {
    size_t dot = path.rfind(L'.');
    if (dot == std::wstring::npos) return L"";
    std::wstring ext = path.substr(dot);
    for (auto& c : ext) c = towlower(c);
    return ext;
}

void SetError(std::wstring& error, const wchar_t* msg) { error = msg ? msg : L""; }

bool ReadWholeFile(const std::wstring& path, std::vector<BYTE>& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 512LL * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }
    data.resize((size_t)sz.QuadPart);
    DWORD total = 0;
    bool ok = true;
    while (total < data.size()) {
        DWORD got = 0;
        if (!ReadFile(h, data.data() + total, (DWORD)std::min<size_t>(data.size() - total, 1u << 20),
                      &got, nullptr) || got == 0) {
            ok = false;
            break;
        }
        total += got;
    }
    CloseHandle(h);
    return ok && total == data.size();
}

bool WriteWholeFile(const std::wstring& path, const std::vector<BYTE>& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD total = 0;
    bool ok = true;
    while (total < data.size()) {
        DWORD wrote = 0;
        if (!WriteFile(h, data.data() + total, (DWORD)std::min<size_t>(data.size() - total, 1u << 20),
                       &wrote, nullptr) || wrote == 0) {
            ok = false;
            break;
        }
        total += wrote;
    }
    FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) DeleteFileW(path.c_str());
    return ok;
}

unsigned long long Fnv1a64(const std::vector<BYTE>& data) {
    unsigned long long h = 1469598103934665603ULL;
    for (BYTE b : data) {
        h ^= b;
        h *= 1099511628211ULL;
    }
    return h;
}

// 读取 EXIF 方向 (1..8), 失败返回 1
int ReadOrientation(GP::Bitmap& bmp) {
    static const PROPID kOrientation = 0x0112;
    UINT sz = bmp.GetPropertyItemSize(kOrientation);
    if (sz == 0) return 1;
    std::vector<BYTE> buf(sz);
    if (bmp.GetPropertyItem(kOrientation, sz, reinterpret_cast<GP::PropertyItem*>(buf.data())) != GP::Ok)
        return 1;
    auto* item = reinterpret_cast<GP::PropertyItem*>(buf.data());
    if (!item->value || item->length < 2) return 1;
    USHORT v = 0;
    memcpy(&v, item->value, 2);
    return (v >= 1 && v <= 8) ? (int)v : 1;
}

template <class T>
struct ComPtr {
    T* p = nullptr;
    ~ComPtr() { reset(); }
    T** operator&() { return &p; }
    T* operator->() { return p; }
    T* get() const { return p; }
    bool ok() const { return p != nullptr; }
    void reset() { if (p) { p->Release(); p = nullptr; } }
};

int ReadWicOrientation(IWICBitmapFrameDecode* frame) {
    if (!frame) return 0;
    ComPtr<IWICMetadataQueryReader> reader;
    if (FAILED(frame->GetMetadataQueryReader(&reader.p)) || !reader.ok()) return 0;
    const wchar_t* names[] = {
        L"/app1/ifd/{ushort=274}",
        L"/ifd/{ushort=274}",
        L"System.Photo.Orientation",
    };
    for (const wchar_t* name : names) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(reader->GetMetadataByName(name, &v))) {
            int ori = 0;
            if (v.vt == VT_UI2) ori = v.uiVal;
            else if (v.vt == VT_I2) ori = v.iVal;
            else if (v.vt == VT_UI4) ori = (int)v.ulVal;
            else if (v.vt == VT_I4) ori = v.lVal;
            PropVariantClear(&v);
            if (ori >= 1 && ori <= 8) return ori;
        } else {
            PropVariantClear(&v);
        }
    }
    return 0;
}

// 使用 WIC 按目标尺寸解码并居中裁切, 避免为大图常驻/瞬时解码整幅像素
bool LoadScaledViaWic(const std::wstring& path, int targetW, int targetH,
                      std::vector<BYTE>& out) {
    if (targetW <= 0 || targetH <= 0) return false;
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory.p))) || !factory.ok())
        return false;
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnDemand, &decoder.p)) ||
        !decoder.ok())
        return false;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame.p)) || !frame.ok()) return false;
    UINT sw = 0, sh = 0;
    if (FAILED(frame->GetSize(&sw, &sh)) || sw == 0 || sh == 0) return false;

    int orientation = ReadWicOrientation(frame.get());
    if (orientation <= 0) {
        GP::Bitmap probe(path.c_str(), FALSE);
        if (probe.GetLastStatus() == GP::Ok) orientation = ReadOrientation(probe);
    }
    if (orientation < 1 || orientation > 8) orientation = 1;

    WICBitmapTransformOptions opts = WICBitmapTransformRotate0;
    switch (orientation) {
        case 2: opts = WICBitmapTransformFlipHorizontal; break;
        case 3: opts = WICBitmapTransformRotate180; break;
        case 4: opts = WICBitmapTransformFlipVertical; break;
        case 5: opts = (WICBitmapTransformOptions)(WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal); break;
        case 6: opts = WICBitmapTransformRotate90; break;
        case 7: opts = (WICBitmapTransformOptions)(WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal); break;
        case 8: opts = WICBitmapTransformRotate270; break;
        default: opts = WICBitmapTransformRotate0; break;
    }
    IWICBitmapSource* source = frame.get();
    ComPtr<IWICBitmapFlipRotator> rotator;
    if (opts != WICBitmapTransformRotate0) {
        if (FAILED(factory->CreateBitmapFlipRotator(&rotator.p)) || !rotator.ok()) return false;
        if (FAILED(rotator->Initialize(frame.get(), opts))) return false;
        source = rotator.get();
    }
    UINT cw = 0, ch = 0;
    if (FAILED(source->GetSize(&cw, &ch)) || cw == 0 || ch == 0) return false;
    bool swap = orientation >= 5 && orientation <= 8;
    if (!swap) { cw = sw; ch = sh; }

    // 居中裁切到目标宽高比
    double dstAspect = (double)targetW / targetH;
    double srcAspect = (double)cw / ch;
    WICRect crop{};
    crop.X = 0; crop.Y = 0; crop.Width = (INT)cw; crop.Height = (INT)ch;
    if (srcAspect > dstAspect) {
        int nw = std::max(1, (int)std::lround(ch * dstAspect));
        crop.Width = std::min((INT)cw, nw);
        crop.X = ((INT)cw - crop.Width) / 2;
    } else if (srcAspect < dstAspect) {
        int nh = std::max(1, (int)std::lround(cw / dstAspect));
        crop.Height = std::min((INT)ch, nh);
        crop.Y = ((INT)ch - crop.Height) / 2;
    }
    ComPtr<IWICBitmapClipper> clipper;
    if (FAILED(factory->CreateBitmapClipper(&clipper.p)) || !clipper.ok()) return false;
    if (FAILED(clipper->Initialize(source, &crop))) return false;

    ComPtr<IWICBitmapScaler> scaler;
    if (FAILED(factory->CreateBitmapScaler(&scaler.p)) || !scaler.ok()) return false;
    if (FAILED(scaler->Initialize(clipper.get(), (UINT)targetW, (UINT)targetH,
                                  WICBitmapInterpolationModeFant)))
        return false;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter.p)) || !converter.ok()) return false;
    if (FAILED(converter->Initialize(scaler.get(), GUID_WICPixelFormat32bppBGR,
                                     WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom)))
        return false;
    out.assign((size_t)targetW * targetH * 4, 0);
    if (FAILED(converter->CopyPixels(nullptr, (UINT)targetW * 4,
                                     (UINT)out.size(), out.data())))
        return false;
    for (size_t i = 3; i < out.size(); i += 4) out[i] = 255;
    return true;
}

// 按 EXIF 方向生成旋转/翻转后的位图; 失败回退原图
std::unique_ptr<GP::Bitmap> OrientBitmap(GP::Bitmap& src, int orientation) {
    if (orientation <= 1) return nullptr;
    int sw = src.GetWidth(), sh = src.GetHeight();
    if (sw <= 0 || sh <= 0) return nullptr;
    bool swap = orientation >= 5 && orientation <= 8;
    int dw = swap ? sh : sw, dh = swap ? sw : sh;
    auto out = std::make_unique<GP::Bitmap>(dw, dh, PixelFormat32bppPARGB);
    if (out->GetLastStatus() != GP::Ok) return nullptr;

    GP::Rect sr(0, 0, sw, sh);
    GP::BitmapData sd{}, dd{};
    if (src.LockBits(&sr, GP::ImageLockModeRead, PixelFormat32bppPARGB, &sd) != GP::Ok)
        return nullptr;
    GP::Rect dr(0, 0, dw, dh);
    if (out->LockBits(&dr, GP::ImageLockModeWrite, PixelFormat32bppPARGB, &dd) != GP::Ok) {
        src.UnlockBits(&sd);
        return nullptr;
    }
    for (int y = 0; y < dh; ++y) {
        BYTE* drow = (BYTE*)dd.Scan0 + (size_t)y * dd.Stride;
        BYTE* srowBase = (BYTE*)sd.Scan0;
        for (int x = 0; x < dw; ++x) {
            int sx = x, sy = y;
            switch (orientation) {
                case 2: sx = sw - 1 - x; sy = y; break;
                case 3: sx = sw - 1 - x; sy = sh - 1 - y; break;
                case 4: sx = x; sy = sh - 1 - y; break;
                case 5: sx = y; sy = x; break;
                case 6: sx = y; sy = sh - 1 - x; break;
                case 7: sx = sw - 1 - y; sy = sh - 1 - x; break;
                case 8: sx = sw - 1 - y; sy = x; break;
                default: break;
            }
            const BYTE* sp = srowBase + (size_t)sy * sd.Stride + (size_t)sx * 4;
            BYTE* dp = drow + (size_t)x * 4;
            dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = sp[3];
        }
    }
    out->UnlockBits(&dd);
    src.UnlockBits(&sd);
    return out;
}

void BoxBlurLine(const BYTE* src, BYTE* dst, int count, int stride, int radius) {
    if (radius <= 0) {
        for (int i = 0; i < count; ++i)
            memcpy(dst + (size_t)i * stride, src + (size_t)i * stride, 3);
        return;
    }
    const int window = radius * 2 + 1;
    long long sum[3] = {0, 0, 0};
    auto add = [&](int idx, int sign) {
        idx = std::clamp(idx, 0, count - 1);
        const BYTE* p = src + (size_t)idx * stride;
        sum[0] += sign * p[0]; sum[1] += sign * p[1]; sum[2] += sign * p[2];
    };
    for (int k = -radius; k <= radius; ++k) add(k, 1);
    for (int i = 0; i < count; ++i) {
        BYTE* d = dst + (size_t)i * stride;
        d[0] = (BYTE)((sum[0] + window / 2) / window);
        d[1] = (BYTE)((sum[1] + window / 2) / window);
        d[2] = (BYTE)((sum[2] + window / 2) / window);
        add(i + radius + 1, 1);
        add(i - radius, -1);
    }
}

void BoxBlurBgr(std::vector<BYTE>& px, int w, int h, int radius, int passes) {
    if (radius <= 0 || w <= 0 || h <= 0) return;
    // 就地模糊, 仅使用单行/单列临时缓冲, 避免占用整幅图像的额外副本
    const int lineMax = std::max(w, h);
    std::vector<BYTE> lineIn((size_t)lineMax * 4), lineOut((size_t)lineMax * 4);
    for (int pass = 0; pass < passes; ++pass) {
        // 横向
        for (int y = 0; y < h; ++y) {
            BYTE* row = px.data() + (size_t)y * w * 4;
            memcpy(lineIn.data(), row, (size_t)w * 4);
            BoxBlurLine(lineIn.data(), lineOut.data(), w, 4, radius);
            memcpy(row, lineOut.data(), (size_t)w * 4);
        }
        // 纵向
        for (int x = 0; x < w; ++x) {
            for (int y = 0; y < h; ++y)
                memcpy(lineIn.data() + (size_t)y * 4, px.data() + ((size_t)y * w + x) * 4, 4);
            BoxBlurLine(lineIn.data(), lineOut.data(), h, 4, radius);
            for (int y = 0; y < h; ++y)
                memcpy(px.data() + ((size_t)y * w + x) * 4, lineOut.data() + (size_t)y * 4, 4);
        }
    }
}

}  // namespace

struct Renderer::Impl {
    std::vector<BYTE> basePixels;     // 缩放后的原图 (BGRX)
    std::vector<BYTE> effectPixels;   // 模糊后的版本 (仅 blur > 0 时使用)
    HBITMAP dib = nullptr;
    HDC dibDC = nullptr;
    HGDIOBJ dibOld = nullptr;
    void* dibBits = nullptr;
    int dibW = 0, dibH = 0;

    void FreeDib() {
        if (dibDC) {
            if (dibOld) SelectObject(dibDC, dibOld);
            DeleteDC(dibDC);
            dibDC = nullptr;
            dibOld = nullptr;
        }
        if (dib) { DeleteObject(dib); dib = nullptr; }
        dibBits = nullptr;
        dibW = dibH = 0;
    }
};

Renderer::Renderer() : m_impl(std::make_unique<Impl>()) {}
Renderer::~Renderer() { ReleaseCaches(); }

void Renderer::UpdateDerived() {
    const Config& c = m_cfg;
    bool cover = c.coverBar;
    m_logicalW = std::max(0, c.clientW);
    int contentH = std::max(0, c.clientH - (cover ? 0 : c.barHeight));
    m_logicalH = cover ? std::max(0, c.clientH) : contentH;
    if (m_logicalW > 0 && m_logicalH > 0) {
        int mx = std::max(m_logicalW, m_logicalH);
        if (mx > 1600) {
            double s = 1600.0 / mx;
            m_cacheW = std::max(1, (int)std::lround(m_logicalW * s));
            m_cacheH = std::max(1, (int)std::lround(m_logicalH * s));
        } else {
            m_cacheW = m_logicalW;
            m_cacheH = m_logicalH;
        }
    } else {
        m_cacheW = m_cacheH = 0;
    }
}

bool Renderer::Active() const {
    return !m_failed && !m_cfg.highContrast && !m_cfg.sourcePath.empty() &&
           m_logicalW > 0 && m_logicalH > 0;
}

void Renderer::Configure(const Config& cfg) {
    Config old = m_cfg;
    m_cfg = cfg;
    int oldW = m_logicalW, oldH = m_logicalH;
    int oldCW = m_cacheW, oldCH = m_cacheH;
    UpdateDerived();
    m_failed = false;
    if (cfg.highContrast || cfg.sourcePath.empty() || m_logicalW <= 0 || m_logicalH <= 0) {
        ReleaseCaches();
        return;
    }
    bool baseChanged = old.sourcePath != cfg.sourcePath || oldCW != m_cacheW || oldCH != m_cacheH ||
                       oldW != m_logicalW || oldH != m_logicalH;
    if (baseChanged) {
        m_baseDirty = m_blurDirty = m_finalDirty = true;
        m_built = false;
    } else if (old.blur != cfg.blur) {
        if (m_impl->basePixels.empty()) m_baseDirty = true;
        m_blurDirty = m_finalDirty = true;
        m_built = false;
    } else if (old.visible != cfg.visible || old.coverBar != cfg.coverBar ||
               old.dark != cfg.dark || old.baseBg != cfg.baseBg || old.barBg != cfg.barBg ||
               old.barHeight != cfg.barHeight) {
        m_finalDirty = true;
        m_built = false;
    }
}

void Renderer::ReleaseCaches() {
    m_impl->FreeDib();
    m_impl->basePixels.clear();
    std::vector<BYTE>().swap(m_impl->basePixels);
    m_impl->effectPixels.clear();
    std::vector<BYTE>().swap(m_impl->effectPixels);
    m_baseDirty = m_blurDirty = m_finalDirty = true;
    m_built = false;
}

void Renderer::Reset() {
    ReleaseCaches();
    m_cfg = Config{};
    m_logicalW = m_logicalH = m_cacheW = m_cacheH = 0;
    m_failed = false;
}

void Renderer::Rebuild() {
    if (!Active()) return;
    if (!m_baseDirty && !m_blurDirty && !m_finalDirty && m_built) return;
    if (!Theme::EnsureGdiplus()) { m_failed = true; return; }

    if (m_baseDirty) {
        m_baseDirty = false;
        m_blurDirty = true;
        m_finalDirty = true;
        m_built = false;
        m_impl->basePixels.clear();
        m_impl->effectPixels.clear();
        if (!LoadScaledViaWic(m_cfg.sourcePath, m_cacheW, m_cacheH, m_impl->basePixels)) {
        GP::Bitmap loaded(m_cfg.sourcePath.c_str(), FALSE);
        if (loaded.GetLastStatus() != GP::Ok || loaded.GetWidth() <= 0 || loaded.GetHeight() <= 0) {
            m_failed = true;
            return;
        }
        int orientation = ReadOrientation(loaded);
        std::unique_ptr<GP::Bitmap> oriented = OrientBitmap(loaded, orientation);
        GP::Bitmap* srcBmp = oriented ? oriented.get() : &loaded;
        int sw = srcBmp->GetWidth(), sh = srcBmp->GetHeight();
        if (sw <= 0 || sh <= 0 || m_cacheW <= 0 || m_cacheH <= 0) { m_failed = true; return; }

        m_impl->basePixels.assign((size_t)m_cacheW * m_cacheH * 4, 0);
        GP::Bitmap dest(m_cacheW, m_cacheH, m_cacheW * 4, PixelFormat32bppPARGB,
                        m_impl->basePixels.data());
        if (dest.GetLastStatus() != GP::Ok) { m_failed = true; return; }
        {
            GP::Graphics g(&dest);
            g.SetCompositingMode(GP::CompositingModeSourceCopy);
            g.SetInterpolationMode(GP::InterpolationModeHighQualityBicubic);
            g.SetPixelOffsetMode(GP::PixelOffsetModeHighQuality);
            GP::SolidBrush clear(GP::Color(255, 0, 0, 0));
            g.FillRectangle(&clear, 0, 0, m_cacheW, m_cacheH);
            // 等比居中裁切填满目标区域
            double dstAspect = (double)m_cacheW / m_cacheH;
            double srcAspect = (double)sw / sh;
            float cropX = 0, cropY = 0, cropW = (float)sw, cropH = (float)sh;
            if (srcAspect > dstAspect) {
                cropW = (float)(sh * dstAspect);
                cropX = (float)((sw - cropW) * 0.5);
            } else if (srcAspect < dstAspect) {
                cropH = (float)(sw / dstAspect);
                cropY = (float)((sh - cropH) * 0.5);
            }
            g.DrawImage(srcBmp, GP::Rect(0, 0, m_cacheW, m_cacheH),
                        cropX, cropY, cropW, cropH, GP::UnitPixel);
        }
        for (size_t i = 3; i < m_impl->basePixels.size(); i += 4)
            m_impl->basePixels[i] = 255;
        }
    }

    if (m_blurDirty) {
        m_blurDirty = false;
        m_finalDirty = true;
        m_impl->effectPixels.clear();
        if (m_cfg.blur > 0) {
            m_impl->effectPixels = m_impl->basePixels;
            int minSide = std::min(m_cacheW, m_cacheH);
            int radius = (int)std::lround(minSide * (m_cfg.blur / 100.0) * 0.06);
            radius = std::clamp(radius, 1, 80);
            BoxBlurBgr(m_impl->effectPixels, m_cacheW, m_cacheH, radius, 3);
            for (size_t i = 3; i < m_impl->effectPixels.size(); i += 4)
                m_impl->effectPixels[i] = 255;
            // 已有模糊结果后不再同时保留未模糊的原图副本, 控制常驻内存
            std::vector<BYTE>().swap(m_impl->basePixels);
        }
    }

    if (m_finalDirty) {
        m_finalDirty = false;
        const std::vector<BYTE>& img = m_cfg.blur > 0 ? m_impl->effectPixels : m_impl->basePixels;
        if (img.empty()) { m_failed = true; return; }
        if (!m_impl->dib || m_impl->dibW != m_cacheW || m_impl->dibH != m_cacheH) {
            m_impl->FreeDib();
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = m_cacheW;
            bmi.bmiHeader.biHeight = -m_cacheH;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            m_impl->dib = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &m_impl->dibBits, nullptr, 0);
            m_impl->dibDC = CreateCompatibleDC(nullptr);
            if (!m_impl->dib || !m_impl->dibDC) {
                m_impl->FreeDib();
                m_failed = true;
                return;
            }
            m_impl->dibOld = SelectObject(m_impl->dibDC, m_impl->dib);
            m_impl->dibW = m_cacheW;
            m_impl->dibH = m_cacheH;
        }
        BYTE* out = (BYTE*)m_impl->dibBits;
        if (!out) { m_failed = true; return; }
        const double vis = std::clamp(m_cfg.visible / 100.0, 0.0, 1.0);
        const double eff = vis * 0.94;
        const COLORREF base = m_cfg.baseBg;
        const COLORREF bar = m_cfg.barBg;
        const double br = GetRValue(base), bg = GetGValue(base), bb = GetBValue(base);
        const double barR = GetRValue(bar), barG = GetGValue(bar), barB = GetBValue(bar);
        const bool dark = m_cfg.dark;
        const double scaleY = (double)m_cacheH / std::max(1, m_logicalH);
        const int barTopCache = m_cfg.coverBar
            ? std::max(0, (int)std::floor((m_logicalH - m_cfg.barHeight) * scaleY))
            : m_cacheH;
        const double barScrim = dark ? 0.68 : 0.56;

        for (int y = 0; y < m_cacheH; ++y) {
            const BYTE* irow = img.data() + (size_t)y * m_cacheW * 4;
            BYTE* orow = out + (size_t)y * m_cacheW * 4;
            bool inBar = m_cfg.coverBar && y >= barTopCache;
            for (int x = 0; x < m_cacheW; ++x) {
                double b = bb + (irow[x * 4 + 0] - bb) * eff;
                double g = bg + (irow[x * 4 + 1] - bg) * eff;
                double r = br + (irow[x * 4 + 2] - br) * eff;
                // 可读性保护: 浅色主题保持足够亮度, 深色主题压低亮度
                double luma = (0.299 * r + 0.587 * g + 0.114 * b) / 255.0;
                if (dark) {
                    constexpr double kMaxLuma = 0.30;
                    if (luma > kMaxLuma) {
                        double k = kMaxLuma / std::max(luma, 1e-6);
                        r *= k; g *= k; b *= k;
                    }
                } else {
                    constexpr double kMinLuma = 0.62;
                    if (luma < kMinLuma) {
                        double t = (kMinLuma - luma) / std::max(1.0 - luma, 1e-6);
                        r += (255.0 - r) * t;
                        g += (255.0 - g) * t;
                        b += (255.0 - b) * t;
                    }
                }
                if (inBar) {
                    r = r * (1.0 - barScrim) + barR * barScrim;
                    g = g * (1.0 - barScrim) + barG * barScrim;
                    b = b * (1.0 - barScrim) + barB * barScrim;
                }
                orow[x * 4 + 0] = (BYTE)std::clamp((int)std::lround(b), 0, 255);
                orow[x * 4 + 1] = (BYTE)std::clamp((int)std::lround(g), 0, 255);
                orow[x * 4 + 2] = (BYTE)std::clamp((int)std::lround(r), 0, 255);
                orow[x * 4 + 3] = 255;
            }
        }
    }
    m_built = true;
}

bool Renderer::PaintRegion(HDC dc, int dstX, int dstY, int w, int h, int clientX, int clientY) {
    if (!Active() || !m_built || !m_impl->dibDC || w <= 0 || h <= 0) return false;
    double sx = (double)m_cacheW / std::max(1, m_logicalW);
    double sy = (double)m_cacheH / std::max(1, m_logicalH);
    int cx0 = (int)std::floor(clientX * sx);
    int cy0 = (int)std::floor(clientY * sy);
    int cx1 = (int)std::ceil((clientX + w) * sx);
    int cy1 = (int)std::ceil((clientY + h) * sy);
    cx1 = std::min(cx1, m_cacheW);
    cy1 = std::min(cy1, m_cacheH);
    int cw = cx1 - cx0, ch = cy1 - cy0;
    if (cx0 < 0) { dstX += (int)std::lround(cx0 / sx); cw += cx0; cx0 = 0; }
    if (cy0 < 0) { dstY += (int)std::lround(cy0 / sy); ch += cy0; cy0 = 0; }
    if (cw <= 0 || ch <= 0) return false;
    int dw = std::max(1, (int)std::lround(cw / sx));
    int dh = std::max(1, (int)std::lround(ch / sy));
    SetStretchBltMode(dc, COLORONCOLOR);
    return StretchBlt(dc, dstX, dstY, dw, dh, m_impl->dibDC, cx0, cy0, cw, ch, SRCCOPY) != FALSE;
}

bool ValidateImage(const std::wstring& path, std::wstring& error) {
    if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        SetError(error, L"无法找到所选图片文件");
        return false;
    }
    std::wstring ext = LowerExt(path);
    if (ext != L".jpg" && ext != L".jpeg" && ext != L".png" && ext != L".bmp") {
        SetError(error, L"仅支持 JPEG、PNG、BMP 图片");
        return false;
    }
    if (!Theme::EnsureGdiplus()) { SetError(error, L"图像组件初始化失败"); return false; }
    GP::Bitmap bmp(path.c_str(), FALSE);
    if (bmp.GetLastStatus() != GP::Ok || bmp.GetWidth() <= 0 || bmp.GetHeight() <= 0) {
        SetError(error, L"无法解码图片，文件可能已损坏或格式不受支持");
        return false;
    }
    return true;
}

bool IsValidResourceName(const std::wstring& name) {
    if (name.empty() || name.size() > 200) return false;
    if (name.rfind(L"wallpaper_", 0) != 0) return false;
    if (name.find(L"..") != std::wstring::npos) return false;
    for (wchar_t c : name) {
        bool ok = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
                  (c >= L'0' && c <= L'9') || c == L'_' || c == L'.' || c == L'-';
        if (!ok) return false;
    }
    return true;
}

std::wstring ResourcePath(const std::wstring& relName) {
    if (!IsValidResourceName(relName)) return L"";
    return GetDataDirectory() + L"\\" + relName;
}

bool StageImport(const std::wstring& sourcePath, const std::wstring& dataDir,
                 std::wstring& stagedPath, std::wstring& relName, std::wstring& error) {
    stagedPath.clear();
    relName.clear();
    if (!ValidateImage(sourcePath, error)) return false;
    std::wstring ext = LowerExt(sourcePath);
    if (ext == L".jpeg") ext = L".jpg";
    std::vector<BYTE> data;
    if (!ReadWholeFile(sourcePath, data)) {
        SetError(error, L"读取图片文件失败");
        return false;
    }
    if (!CreateDirectoryW(dataDir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        SetError(error, L"无法写入数据目录，请检查目录权限");
        return false;
    }
    wchar_t nameBuf[96];
    swprintf(nameBuf, 96, L"wallpaper_%012llx%ls",
             (unsigned long long)(Fnv1a64(data) & 0xFFFFFFFFFFFFULL), ext.c_str());
    relName = nameBuf;
    stagedPath = dataDir + L"\\" + relName + L".stage";
    if (!WriteWholeFile(stagedPath, data)) {
        stagedPath.clear();
        relName.clear();
        SetError(error, L"无法保存壁纸到数据目录，请检查磁盘空间与目录权限");
        return false;
    }
    return true;
}

bool CommitImport(const std::wstring& stagedPath, const std::wstring& dataDir,
                  const std::wstring& relName, std::wstring& error) {
    if (!IsValidResourceName(relName)) {
        SetError(error, L"壁纸资源名无效");
        return false;
    }
    std::wstring finalPath = dataDir + L"\\" + relName;
    if (stagedPath.empty()) {
        if (GetFileAttributesW(finalPath.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
        SetError(error, L"壁纸暂存文件不存在");
        return false;
    }
    if (!MoveFileExW(stagedPath.c_str(), finalPath.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        SetError(error, L"无法提交壁纸文件，请检查数据目录权限");
        return false;
    }
    return true;
}

void RemoveStaged(const std::wstring& stagedPath) {
    if (!stagedPath.empty()) DeleteFileW(stagedPath.c_str());
}

void CleanupUnused(const std::wstring& dataDir, const std::wstring& keepRelName) {
    std::wstring pattern = dataDir + L"\\wallpaper_*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring name = fd.cFileName;
        if (!keepRelName.empty() && name == keepRelName) continue;
        std::wstring low = name;
        for (auto& c : low) c = towlower(c);
        bool isStage = low.size() > 6 && low.compare(low.size() - 6, 6, L".stage") == 0;
        bool isImg = low.rfind(L".jpg") != std::wstring::npos ||
                     low.rfind(L".jpeg") != std::wstring::npos ||
                     low.rfind(L".png") != std::wstring::npos ||
                     low.rfind(L".bmp") != std::wstring::npos;
        if (isStage || isImg)
            DeleteFileW((dataDir + L"\\" + name).c_str());
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

}  // namespace Wallpaper
