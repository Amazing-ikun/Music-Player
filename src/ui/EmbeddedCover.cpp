// SPDX-License-Identifier: GPL-3.0-only
#include "EmbeddedCover.h"
#include "AudioFormats.h"
#include "MetadataParser.h"
#include "PathUtil.h"
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>

HBITMAP LoadEmbeddedCover(const std::wstring& path, UINT maxSide) {
    using Microsoft::WRL::ComPtr;
    if (!maxSide || maxSide > 1024 || !PathUtil::HasExtension(path, AudioFormats::M4A.data()))
        return nullptr;
    auto bytes = MetadataParser::ReadMp4Cover(path);
    if (bytes.empty()) return nullptr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    UINT w = 0, h = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(bytes.data(), DWORD(bytes.size()))) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&w, &h)) ||
        !w || !h || w > 8192 || h > 8192 || uint64_t(w) * h > 16000000) return nullptr;

    ComPtr<IWICBitmapSource> source = frame;
    const UINT side = (std::max)(w, h);
    if (side > maxSide) {
        w = (std::max)(1u, w * maxSide / side);
        h = (std::max)(1u, h * maxSide / side);
        ComPtr<IWICBitmapScaler> scaler;
        if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
            FAILED(scaler->Initialize(frame.Get(), w, h, WICBitmapInterpolationModeFant))) return nullptr;
        source = scaler;
    }
    ComPtr<IWICFormatConverter> pixels;
    if (FAILED(factory->CreateFormatConverter(&pixels)) ||
        FAILED(pixels->Initialize(source.Get(), GUID_WICPixelFormat32bppBGR,
                                  WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
        return nullptr;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = LONG(w);
    info.bmiHeader.biHeight = -LONG(h);
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* dst = nullptr;
    HBITMAP bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &dst, nullptr, 0);
    if (!bitmap) return nullptr;
    if (FAILED(pixels->CopyPixels(nullptr, 4 * w, 4 * w * h, static_cast<BYTE*>(dst)))) {
        DeleteObject(bitmap);
        return nullptr;
    }
    return bitmap;
}
