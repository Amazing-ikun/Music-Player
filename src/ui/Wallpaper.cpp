// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "Wallpaper.h"
#include "WallpaperCrop.h"
#include "TextFile.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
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

bool FilesEqual(const std::wstring& pathA, const std::wstring& pathB) {
    HANDLE a = CreateFileW(pathA.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (a == INVALID_HANDLE_VALUE) return false;
    HANDLE b = CreateFileW(pathB.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (b == INVALID_HANDLE_VALUE) { CloseHandle(a); return false; }
    LARGE_INTEGER sa{}, sb{};
    bool equal = GetFileSizeEx(a, &sa) && GetFileSizeEx(b, &sb) && sa.QuadPart == sb.QuadPart;
    std::vector<BYTE> ba(64 * 1024), bb(64 * 1024);
    while (equal && sa.QuadPart > 0) {
        DWORD want = (DWORD)std::min<long long>(sa.QuadPart, (long long)ba.size());
        DWORD ra = 0, rb = 0;
        if (!ReadFile(a, ba.data(), want, &ra, nullptr) || !ReadFile(b, bb.data(), want, &rb, nullptr) ||
            ra != want || rb != want || memcmp(ba.data(), bb.data(), want) != 0) {
            equal = false;
            break;
        }
        sa.QuadPart -= want;
    }
    CloseHandle(b);
    CloseHandle(a);
    return equal;
}

bool WriteWholeFile(const std::wstring& path, const std::vector<BYTE>& data) {
    // 先写入独立临时文件, 完整写入后再替换目标, 避免写入失败破坏已有暂存草稿
    wchar_t suffix[64];
    swprintf(suffix, 64, L".tmp%lu%llu", (unsigned long)GetCurrentProcessId(),
             (unsigned long long)GetTickCount64());
    std::wstring tmp = path + suffix;
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr,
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
    if (ok) ok = FlushFileBuffers(h) != FALSE;
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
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

bool IsSwapOrientation(int orientation) { return orientation >= 5 && orientation <= 8; }

// 将纠正方向后的整数源矩形映射回未旋转的原始图片坐标
bool MapOrientedRectToRaw(int orientation, int rawW, int rawH,
                          int ox0, int oy0, int ox1, int oy1, WICRect& raw) {
    int rx0 = 0, ry0 = 0, rx1 = 0, ry1 = 0;
    switch (orientation) {
        case 2: rx0 = rawW - ox1; rx1 = rawW - ox0; ry0 = oy0; ry1 = oy1; break;
        case 3: rx0 = rawW - ox1; rx1 = rawW - ox0; ry0 = rawH - oy1; ry1 = rawH - oy0; break;
        case 4: rx0 = ox0; rx1 = ox1; ry0 = rawH - oy1; ry1 = rawH - oy0; break;
        case 5: rx0 = oy0; rx1 = oy1; ry0 = ox0; ry1 = ox1; break;
        case 6: rx0 = oy0; rx1 = oy1; ry0 = rawH - ox1; ry1 = rawH - ox0; break;
        case 7: rx0 = rawW - oy1; rx1 = rawW - oy0; ry0 = rawH - ox1; ry1 = rawH - ox0; break;
        case 8: rx0 = rawW - oy1; rx1 = rawW - oy0; ry0 = ox0; ry1 = ox1; break;
        default: rx0 = ox0; rx1 = ox1; ry0 = oy0; ry1 = oy1; break;
    }
    rx0 = std::clamp(rx0, 0, rawW - 1);
    ry0 = std::clamp(ry0, 0, rawH - 1);
    rx1 = std::clamp(rx1, rx0 + 1, rawW);
    ry1 = std::clamp(ry1, ry0 + 1, rawH);
    raw.X = rx0;
    raw.Y = ry0;
    raw.Width = rx1 - rx0;
    raw.Height = ry1 - ry0;
    return true;
}

// 对小尺寸已缩放像素应用 EXIF 方向 (5..8 时 rawW/rawH 与输出宽高互换)
void TransformOrientedPixels(const BYTE* src, int rawW, int rawH, int orientation,
                             BYTE* dst, int outW, int outH) {
    for (int y = 0; y < outH; ++y) {
        BYTE* drow = dst + (size_t)y * outW * 4;
        for (int x = 0; x < outW; ++x) {
            int sx = x, sy = y;
            switch (orientation) {
                case 2: sx = rawW - 1 - x; sy = y; break;
                case 3: sx = rawW - 1 - x; sy = rawH - 1 - y; break;
                case 4: sx = x; sy = rawH - 1 - y; break;
                case 5: sx = y; sy = x; break;
                case 6: sx = y; sy = rawH - 1 - x; break;
                case 7: sx = rawW - 1 - y; sy = rawH - 1 - x; break;
                case 8: sx = rawW - 1 - y; sy = x; break;
                default: break;
            }
            const BYTE* sp = src + ((size_t)sy * rawW + sx) * 4;
            BYTE* dp = drow + (size_t)x * 4;
            dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = 255;
        }
    }
}

int ReadImageOrientation(const std::wstring& path, IWICBitmapFrameDecode* frame) {
    int orientation = ReadWicOrientation(frame);
    if (orientation <= 0) {
        GP::Bitmap probe(path.c_str(), FALSE);
        if (probe.GetLastStatus() == GP::Ok) orientation = ReadOrientation(probe);
    }
    if (orientation < 1 || orientation > 8) orientation = 1;
    return orientation;
}

// 使用 WIC 按目标尺寸解码并裁切, 避免为大图常驻/瞬时解码整幅像素
// 注意: 直接对大图使用 FlipRotator+Scaler 链在某些 JPEG 上极慢, 因此先在不旋转的
// 原图上裁切缩放, 再对小尺寸像素应用 EXIF 方向。
bool LoadScaledViaWic(const std::wstring& path, int targetW, int targetH,
                      double logicalW, double logicalH,
                      const WallpaperCrop::State& cropState,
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

    int orientation = ReadImageOrientation(path, frame.get());
    bool swap = IsSwapOrientation(orientation);
    int cw = swap ? (int)sh : (int)sw;
    int ch = swap ? (int)sw : (int)sh;

    // 按持久化的中心/缩放从完整(方向纠正后)原图取景
    WallpaperCrop::Rect area = WallpaperCrop::ComputeCrop(
        logicalW, logicalH, (double)cw, (double)ch, cropState);
    if (!(area.width > 0.0) || !(area.height > 0.0)) return false;
    int ox0 = std::clamp((int)std::floor(area.x), 0, cw - 1);
    int oy0 = std::clamp((int)std::floor(area.y), 0, ch - 1);
    int ox1 = std::clamp((int)std::ceil(area.x + area.width), ox0 + 1, cw);
    int oy1 = std::clamp((int)std::ceil(area.y + area.height), oy0 + 1, ch);
    WICRect raw{};
    MapOrientedRectToRaw(orientation, (int)sw, (int)sh, ox0, oy0, ox1, oy1, raw);

    ComPtr<IWICBitmapClipper> clipper;
    if (FAILED(factory->CreateBitmapClipper(&clipper.p)) || !clipper.ok()) return false;
    if (FAILED(clipper->Initialize(frame.get(), &raw))) return false;

    int tmpW = swap ? targetH : targetW;
    int tmpH = swap ? targetW : targetH;
    ComPtr<IWICBitmapScaler> scaler;
    if (FAILED(factory->CreateBitmapScaler(&scaler.p)) || !scaler.ok()) return false;
    if (FAILED(scaler->Initialize(clipper.get(), (UINT)tmpW, (UINT)tmpH,
                                  WICBitmapInterpolationModeFant)))
        return false;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter.p)) || !converter.ok()) return false;
    if (FAILED(converter->Initialize(scaler.get(), GUID_WICPixelFormat32bppBGR,
                                     WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom)))
        return false;
    std::vector<BYTE> tmp((size_t)tmpW * tmpH * 4, 0);
    if (FAILED(converter->CopyPixels(nullptr, (UINT)tmpW * 4, (UINT)tmp.size(), tmp.data())))
        return false;
    out.assign((size_t)targetW * targetH * 4, 0);
    if (orientation == 1) {
        out.swap(tmp);
        for (size_t i = 3; i < out.size(); i += 4) out[i] = 255;
    } else {
        TransformOrientedPixels(tmp.data(), tmpW, tmpH, orientation,
                                out.data(), targetW, targetH);
    }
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

bool LoadOrientedThumbnailImpl(const std::wstring& path, int maxSide, Thumbnail& out,
                               std::wstring& error) {
    out = Thumbnail{};
    maxSide = std::clamp(maxSide, 64, 4096);
    if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        SetError(error, L"无法读取壁纸，请重新选择图片");
        return false;
    }
    Theme::EnsureGdiplus();

    // 优先 WIC: 不旋转原图直接缩放到缩略图所需原始布局, 再对小图应用 EXIF 方向
    {
        ComPtr<IWICImagingFactory> factory;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&factory.p))) && factory.ok()) {
            ComPtr<IWICBitmapDecoder> decoder;
            if (SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                             WICDecodeMetadataCacheOnDemand, &decoder.p)) &&
                decoder.ok()) {
                ComPtr<IWICBitmapFrameDecode> frame;
                if (SUCCEEDED(decoder->GetFrame(0, &frame.p)) && frame.ok()) {
                    UINT sw = 0, sh = 0;
                    if (SUCCEEDED(frame->GetSize(&sw, &sh)) && sw > 0 && sh > 0) {
                        int orientation = ReadImageOrientation(path, frame.get());
                        bool swap = IsSwapOrientation(orientation);
                        int cw = swap ? (int)sh : (int)sw;
                        int ch = swap ? (int)sw : (int)sh;
                        int tw = cw, th = ch;
                        int mx = std::max(cw, ch);
                        if (mx > maxSide) {
                            double s = (double)maxSide / mx;
                            tw = std::max(1, (int)std::lround(cw * s));
                            th = std::max(1, (int)std::lround(ch * s));
                        }
                        int tmpW = swap ? th : tw;
                        int tmpH = swap ? tw : th;
                        ComPtr<IWICBitmapScaler> scaler;
                        ComPtr<IWICFormatConverter> converter;
                        if (SUCCEEDED(factory->CreateBitmapScaler(&scaler.p)) && scaler.ok() &&
                            SUCCEEDED(scaler->Initialize(frame.get(), (UINT)tmpW, (UINT)tmpH,
                                                         WICBitmapInterpolationModeFant)) &&
                            SUCCEEDED(factory->CreateFormatConverter(&converter.p)) && converter.ok() &&
                            SUCCEEDED(converter->Initialize(scaler.get(), GUID_WICPixelFormat32bppBGR,
                                                            WICBitmapDitherTypeNone, nullptr, 0.0,
                                                            WICBitmapPaletteTypeCustom))) {
                            std::vector<BYTE> tmp((size_t)tmpW * tmpH * 4, 0);
                            if (SUCCEEDED(converter->CopyPixels(nullptr, (UINT)tmpW * 4,
                                                                (UINT)tmp.size(), tmp.data()))) {
                                if (orientation == 1) {
                                    out.bgra.swap(tmp);
                                    for (size_t i = 3; i < out.bgra.size(); i += 4) out.bgra[i] = 255;
                                } else {
                                    out.bgra.assign((size_t)tw * th * 4, 0);
                                    TransformOrientedPixels(tmp.data(), tmpW, tmpH, orientation,
                                                            out.bgra.data(), tw, th);
                                }
                                out.width = tw; out.height = th;
                                out.imageWidth = cw; out.imageHeight = ch;
                                error.clear();
                                return true;
                            }
                        }
                    }
                }
            }
        }
    }

    // GDI+ 后备路径
    {
        GP::Bitmap loaded(path.c_str(), FALSE);
        if (loaded.GetLastStatus() == GP::Ok && loaded.GetWidth() > 0 && loaded.GetHeight() > 0) {
            int orientation = ReadOrientation(loaded);
            std::unique_ptr<GP::Bitmap> oriented = OrientBitmap(loaded, orientation);
            GP::Bitmap* src = oriented ? oriented.get() : &loaded;
            int sw = src->GetWidth(), sh = src->GetHeight();
            if (sw > 0 && sh > 0) {
                int tw = sw, th = sh;
                int mx = std::max(sw, sh);
                if (mx > maxSide) {
                    double s = (double)maxSide / mx;
                    tw = std::max(1, (int)std::lround(sw * s));
                    th = std::max(1, (int)std::lround(sh * s));
                }
                GP::Bitmap dest(tw, th, PixelFormat32bppPARGB);
                if (dest.GetLastStatus() == GP::Ok) {
                    {
                        GP::Graphics g(&dest);
                        g.SetCompositingMode(GP::CompositingModeSourceCopy);
                        g.SetInterpolationMode(GP::InterpolationModeHighQualityBicubic);
                        g.SetPixelOffsetMode(GP::PixelOffsetModeHighQuality);
                        g.DrawImage(src, GP::Rect(0, 0, tw, th), 0, 0, sw, sh, GP::UnitPixel);
                    }
                    GP::Rect dr(0, 0, tw, th);
                    GP::BitmapData bd{};
                    if (dest.LockBits(&dr, GP::ImageLockModeRead, PixelFormat32bppPARGB, &bd) == GP::Ok) {
                        out.bgra.assign((size_t)tw * th * 4, 0);
                        for (int y = 0; y < th; ++y) {
                            const BYTE* row = (const BYTE*)bd.Scan0 + (size_t)y * bd.Stride;
                            memcpy(out.bgra.data() + (size_t)y * tw * 4, row, (size_t)tw * 4);
                        }
                        dest.UnlockBits(&bd);
                        for (size_t i = 3; i < out.bgra.size(); i += 4) out.bgra[i] = 255;
                        out.width = tw; out.height = th;
                        out.imageWidth = sw; out.imageHeight = sh;
                        error.clear();
                        return true;
                    }
                }
            }
        }
    }
    SetError(error, L"无法读取壁纸，请重新选择图片");
    return false;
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

bool LoadOrientedThumbnail(const std::wstring& path, int maxSide, Thumbnail& out,
                           std::wstring& error) {
    return LoadOrientedThumbnailImpl(path, maxSide, out, error);
}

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
                       oldW != m_logicalW || oldH != m_logicalH ||
                       old.zoomPermille != cfg.zoomPermille ||
                       old.centerXPpm != cfg.centerXPpm || old.centerYPpm != cfg.centerYPpm;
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
        WallpaperCrop::State cropState;
        WallpaperCrop::FromConfigInts(m_cfg.zoomPermille, m_cfg.centerXPpm,
                                      m_cfg.centerYPpm, cropState);
        if (!LoadScaledViaWic(m_cfg.sourcePath, m_cacheW, m_cacheH,
                              (double)m_logicalW, (double)m_logicalH, cropState,
                              m_impl->basePixels)) {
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
            // 按中心/缩放从完整原图取景
            WallpaperCrop::Rect area = WallpaperCrop::ComputeCrop(
                (double)m_logicalW, (double)m_logicalH, (double)sw, (double)sh, cropState);
            if (!(area.width > 0.0) || !(area.height > 0.0)) { m_failed = true; return; }
            float maxCropX = (float)std::max(0, sw - 1);
            float maxCropY = (float)std::max(0, sh - 1);
            float cropX = (float)std::clamp(area.x, 0.0, (double)maxCropX);
            float cropY = (float)std::clamp(area.y, 0.0, (double)maxCropY);
            float maxW = std::max(1.0f, (float)sw - cropX);
            float maxH = std::max(1.0f, (float)sh - cropY);
            float cropW = (float)std::clamp(area.width, 1.0, (double)maxW);
            float cropH = (float)std::clamp(area.height, 1.0, (double)maxH);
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
    if (_wcsicmp(stagedPath.c_str(), finalPath.c_str()) == 0) {
        if (GetFileAttributesW(finalPath.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
        SetError(error, L"壁纸暂存文件不存在");
        return false;
    }
    if (GetFileAttributesW(stagedPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (GetFileAttributesW(finalPath.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
        SetError(error, L"壁纸暂存文件不存在");
        return false;
    }
    // 重复选择同一张图片时正式资源已存在且内容一致, 无需覆盖正在使用的文件
    if (GetFileAttributesW(finalPath.c_str()) != INVALID_FILE_ATTRIBUTES &&
        FilesEqual(stagedPath, finalPath)) {
        DeleteFileW(stagedPath.c_str());
        return true;
    }
    if (!MoveFileExW(stagedPath.c_str(), finalPath.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        SetError(error, L"无法提交壁纸文件，请检查数据目录权限");
        return false;
    }
    return true;
}

void RemoveStaged(const std::wstring& stagedPath) {
    if (stagedPath.empty()) return;
    // 只清理暂存文件, 避免误删已提交的正式壁纸资源
    if (stagedPath.size() < 6) return;
    std::wstring tail = stagedPath.substr(stagedPath.size() - 6);
    for (auto& c : tail) c = towlower(c);
    if (tail != L".stage") return;
    DeleteFileW(stagedPath.c_str());
}

namespace {

bool IsManagedWallpaperFile(const std::wstring& name) {
    std::wstring low = name;
    for (auto& c : low) c = towlower(c);
    const wchar_t* prefix = L"wallpaper_";
    const size_t plen = 10;
    if (low.size() <= plen + 12 || low.compare(0, plen, prefix) != 0) return false;
    for (size_t i = plen; i < plen + 12; ++i) {
        wchar_t c = low[i];
        if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'))) return false;
    }
    std::wstring rest = low.substr(plen + 12);
    const wchar_t* exts[] = { L".jpg", L".jpeg", L".png", L".bmp" };
    size_t extLen = 0;
    for (const wchar_t* ext : exts) {
        size_t len = wcslen(ext);
        if (rest.compare(0, len, ext) == 0) { extLen = len; break; }
    }
    if (extLen == 0) return false;
    std::wstring tail = rest.substr(extLen);
    if (tail.empty() || tail == L".stage") return true;
    if (tail.rfind(L".stage.tmp", 0) == 0) {
        std::wstring digits = tail.substr(10);
        if (!digits.empty()) {
            bool allDigits = true;
            for (wchar_t c : digits) if (c < L'0' || c > L'9') { allDigits = false; break; }
            if (allDigits) return true;
        }
    }
    if (tail.rfind(L".tmp", 0) == 0) {
        std::wstring digits = tail.substr(4);
        if (!digits.empty()) {
            bool allDigits = true;
            for (wchar_t c : digits) if (c < L'0' || c > L'9') { allDigits = false; break; }
            if (allDigits) return true;
        }
    }
    return false;
}

}  // namespace

void CleanupUnused(const std::wstring& dataDir, const std::wstring& keepRelName) {
    if (dataDir.empty()) return;
    std::wstring pattern = dataDir + L"\\wallpaper_*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    std::wstring keepLow = keepRelName;
    for (auto& c : keepLow) c = towlower(c);
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring name = fd.cFileName;
        std::wstring low = name;
        for (auto& c : low) c = towlower(c);
        if (!keepLow.empty() && low == keepLow) continue;
        if (IsManagedWallpaperFile(name))
            DeleteFileW((dataDir + L"\\" + name).c_str());
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

}  // namespace Wallpaper
