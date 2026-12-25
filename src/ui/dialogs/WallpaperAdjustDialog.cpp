// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "UiDpi.h"
#include "WallpaperAdjustDialog.h"
#include "DialogHost.h"
#include "DialogUi.h"
#include "Wallpaper.h"

#include <commctrl.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>
#include <gdiplus.h>

namespace {

namespace GP = Gdiplus;

constexpr int IDC_ADJ_CANVAS    = 760;
constexpr int IDC_ADJ_PREVIEW   = 761;
constexpr int IDC_ADJ_MINUS     = 762;
constexpr int IDC_ADJ_SLIDER    = 763;
constexpr int IDC_ADJ_PLUS      = 764;
constexpr int IDC_ADJ_RESET     = 765;

const wchar_t CANVAS_CLASS[] = L"WallpaperAdjustCanvas";

struct AdjustCtx {
    HINSTANCE hInst = nullptr;
    HWND hDlg = nullptr;
    HWND hCanvas = nullptr;
    HWND hChkPreview = nullptr;
    HWND hLblHint = nullptr;
    HWND hLblZoomTitle = nullptr;
    HWND hLblZoom = nullptr;
    HWND hMinus = nullptr;
    HWND hSlider = nullptr;
    HWND hPlus = nullptr;
    HWND hReset = nullptr;
    HWND hOk = nullptr;
    HWND hCancel = nullptr;
    HFONT font = nullptr;
    HFONT smallFont = nullptr;

    Wallpaper::Thumbnail thumb;
    std::unique_ptr<GP::Bitmap> thumbBmp;
    WallpaperCrop::State state;
    WallpaperCrop::State result;
    Theme::Prefs draft;
    int clientW = 0, clientH = 0, barHeight = 0;
    double imageW = 0.0, imageH = 0.0;

    bool previewEffects = false;
    bool dragging = false;
    POINT lastPt{};
    bool updatingSlider = false;
    bool accepted = false;

    HDC memDC = nullptr;
    HBITMAP dib = nullptr;
    HGDIOBJ oldBmp = nullptr;
    void* dibBits = nullptr;
    int bufW = 0, bufH = 0;
};

void ReleaseBackBuffer(AdjustCtx* c) {
    if (!c) return;
    if (c->memDC) {
        if (c->oldBmp) SelectObject(c->memDC, c->oldBmp);
        DeleteDC(c->memDC);
        c->memDC = nullptr;
        c->oldBmp = nullptr;
    }
    if (c->dib) {
        DeleteObject(c->dib);
        c->dib = nullptr;
    }
    c->dibBits = nullptr;
    c->bufW = c->bufH = 0;
}

bool EnsureBackBuffer(AdjustCtx* c, HDC winDc, int w, int h) {
    if (!c || w <= 0 || h <= 0) return false;
    if (c->memDC && c->bufW == w && c->bufH == h && c->dib && c->dibBits) return true;
    ReleaseBackBuffer(c);
    c->memDC = CreateCompatibleDC(winDc);
    if (!c->memDC) return false;
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    c->dib = CreateDIBSection(c->memDC, &bmi, DIB_RGB_COLORS, &c->dibBits, nullptr, 0);
    if (!c->dib) {
        ReleaseBackBuffer(c);
        return false;
    }
    c->oldBmp = SelectObject(c->memDC, c->dib);
    c->bufW = w;
    c->bufH = h;
    return true;
}

void BlurLine(const BYTE* src, BYTE* dst, int count, int stride, int radius) {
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

void BlurBgra(BYTE* bits, int w, int h, int radius, int passes) {
    if (!bits || radius <= 0 || w <= 0 || h <= 0) return;
    const int lineMax = std::max(w, h);
    std::vector<BYTE> lineIn((size_t)lineMax * 4), lineOut((size_t)lineMax * 4);
    for (int pass = 0; pass < passes; ++pass) {
        for (int y = 0; y < h; ++y) {
            BYTE* row = bits + (size_t)y * w * 4;
            memcpy(lineIn.data(), row, (size_t)w * 4);
            BlurLine(lineIn.data(), lineOut.data(), w, 4, radius);
            memcpy(row, lineOut.data(), (size_t)w * 4);
        }
        for (int x = 0; x < w; ++x) {
            for (int y = 0; y < h; ++y)
                memcpy(lineIn.data() + (size_t)y * 4, bits + ((size_t)y * w + x) * 4, 4);
            BlurLine(lineIn.data(), lineOut.data(), h, 4, radius);
            for (int y = 0; y < h; ++y)
                memcpy(bits + ((size_t)y * w + x) * 4, lineOut.data() + (size_t)y * 4, 4);
        }
    }
}

void ApplyPreviewEffects(AdjustCtx* c, int w, int h) {
    if (!c || !c->previewEffects || !c->dibBits) return;
    BYTE* bits = (BYTE*)c->dibBits;
    if (c->draft.wallpaperBlur > 0) {
        int minSide = std::min(w, h);
        int radius = (int)std::lround(minSide * (c->draft.wallpaperBlur / 100.0) * 0.06);
        radius = std::clamp(radius, 1, 80);
        BlurBgra(bits, w, h, radius, 3);
    }
    Theme::Palette pal = Theme::Build(c->draft, Theme::SystemDarkMode() != 0,
                                      Theme::HighContrastActive());
    const double vis = std::clamp(c->draft.wallpaperVisible / 100.0, 0.0, 1.0);
    const double eff = vis * 0.94;
    const COLORREF base = pal.windowBg;
    const COLORREF bar = pal.barBg;
    const double br = GetRValue(base), bg = GetGValue(base), bb = GetBValue(base);
    const double barR = GetRValue(bar), barG = GetGValue(bar), barB = GetBValue(bar);
    const bool dark = pal.dark;
    const int barTop = (c->draft.wallpaperBar && c->clientH > 0 && c->barHeight > 0)
        ? std::max(0, (int)std::floor((double)(c->clientH - c->barHeight) * h / c->clientH))
        : h;
    const double barScrim = dark ? 0.68 : 0.56;
    for (int y = 0; y < h; ++y) {
        BYTE* row = bits + (size_t)y * w * 4;
        bool inBar = c->draft.wallpaperBar && y >= barTop;
        for (int x = 0; x < w; ++x) {
            BYTE* p = row + (size_t)x * 4;
            double b = bb + (p[0] - bb) * eff;
            double g = bg + (p[1] - bg) * eff;
            double r = br + (p[2] - br) * eff;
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
            p[0] = (BYTE)std::clamp((int)std::lround(b), 0, 255);
            p[1] = (BYTE)std::clamp((int)std::lround(g), 0, 255);
            p[2] = (BYTE)std::clamp((int)std::lround(r), 0, 255);
        }
    }
}

void DrawPreviewMarkers(AdjustCtx* c, int w, int h) {
    if (!c || !c->previewEffects || !c->memDC) return;
    Theme::Palette pal = Theme::Build(c->draft, Theme::SystemDarkMode() != 0,
                                      Theme::HighContrastActive());
    int yBar = -1;
    if (c->draft.wallpaperBar && c->clientH > 0 && c->barHeight > 0) {
        yBar = (int)std::floor((double)(c->clientH - c->barHeight) * h / c->clientH);
    }
    if (yBar > 0 && yBar < h) {
        HBRUSH lineBr = CreateSolidBrush(pal.accent);
        int dash = std::max(4, std::min(10, w / 80));
        for (int x = 0; x < w; x += dash * 2) {
            RECT r{x, yBar, std::min(w, x + dash), std::min(h, yBar + 2)};
            FillRect(c->memDC, &r, lineBr);
        }
        DeleteObject(lineBr);
        if (yBar + 24 <= h) {
            RECT tag{8, yBar + 4, 66, yBar + 22};
            HBRUSH bgBr = CreateSolidBrush(pal.barBg);
            FillRect(c->memDC, &tag, bgBr);
            DeleteObject(bgBr);
            HBRUSH borderBr = CreateSolidBrush(pal.accent);
            FrameRect(c->memDC, &tag, borderBr);
            DeleteObject(borderBr);
            int saved = SaveDC(c->memDC);
            SetBkMode(c->memDC, TRANSPARENT);
            SetTextColor(c->memDC, pal.barText);
            HFONT old = c->smallFont ? (HFONT)SelectObject(c->memDC, c->smallFont) : nullptr;
            RECT tr = tag;
            DrawTextW(c->memDC, L"播放栏", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (old) SelectObject(c->memDC, old);
            RestoreDC(c->memDC, saved);
        }
    }
}

void PaintCanvas(AdjustCtx* c, HDC winDc, int w, int h) {
    if (!c || w <= 0 || h <= 0) return;
    if (!EnsureBackBuffer(c, winDc, w, h) || !c->thumbBmp) return;
    const Theme::Palette pal = Theme::Build(c->draft, Theme::SystemDarkMode() != 0,
                                            Theme::HighContrastActive());
    const bool coverBar = c->draft.wallpaperBar;
    const double targetA = (double)c->clientW;
    const double targetB = coverBar ? (double)c->clientH
                                    : (double)std::max(1, c->clientH - c->barHeight);
    WallpaperCrop::Rect area = WallpaperCrop::ComputeCrop(
        targetA, targetB, c->imageW, c->imageH, c->state);
    if (!(area.width > 0.0) || !(area.height > 0.0)) {
        RECT rc{0, 0, w, h};
        DialogUi::FillBackground(c->memDC, rc, pal.surfaceAlt);
    } else {
        double sx = area.x * c->thumb.width / std::max(1.0, c->imageW);
        double sy = area.y * c->thumb.height / std::max(1.0, c->imageH);
        double sw = area.width * c->thumb.width / std::max(1.0, c->imageW);
        double sh = area.height * c->thumb.height / std::max(1.0, c->imageH);
        double maxSx = std::max(0.0, (double)c->thumb.width - 1.0);
        double maxSy = std::max(0.0, (double)c->thumb.height - 1.0);
        sx = std::clamp(sx, 0.0, maxSx);
        sy = std::clamp(sy, 0.0, maxSy);
        sw = std::clamp(sw, 1.0, (double)c->thumb.width - sx);
        sh = std::clamp(sh, 1.0, (double)c->thumb.height - sy);
        {
            GP::Graphics g(c->memDC);
            g.SetCompositingMode(GP::CompositingModeSourceCopy);
            g.SetInterpolationMode(GP::InterpolationModeHighQualityBicubic);
            g.SetPixelOffsetMode(GP::PixelOffsetModeHighQuality);
            GP::SolidBrush clear(GP::Color(255, 0, 0, 0));
            g.FillRectangle(&clear, 0, 0, w, h);
            g.DrawImage(c->thumbBmp.get(), GP::Rect(0, 0, w, h),
                        (GP::REAL)sx, (GP::REAL)sy, (GP::REAL)sw, (GP::REAL)sh,
                        GP::UnitPixel);
        }
        ApplyPreviewEffects(c, w, h);
    }
    DrawPreviewMarkers(c, w, h);
    // 边框: 聚焦时使用强调色
    bool focused = GetFocus() == c->hCanvas;
    HBRUSH br = CreateSolidBrush(focused ? pal.accent : pal.border);
    RECT border{0, 0, w, h};
    FrameRect(c->memDC, &border, br);
    DeleteObject(br);
    BitBlt(winDc, 0, 0, w, h, c->memDC, 0, 0, SRCCOPY);
}

void SyncZoomUI(AdjustCtx* c) {
    if (!c) return;
    int permille = 0, cx = 0, cy = 0;
    WallpaperCrop::ToConfigInts(c->state, permille, cx, cy);
    if (c->hSlider) {
        c->updatingSlider = true;
        SendMessageW(c->hSlider, TBM_SETPOS, TRUE, permille);
        c->updatingSlider = false;
    }
    if (c->hLblZoom) {
        wchar_t buf[32];
        swprintf(buf, 32, L"%d%%", (permille + 5) / 10);
        SetWindowTextW(c->hLblZoom, buf);
    }
}

void InvalidateCanvas(AdjustCtx* c) {
    if (c && c->hCanvas) InvalidateRect(c->hCanvas, nullptr, FALSE);
}

void ZoomTo(AdjustCtx* c, double newZoom, double u, double v) {
    if (!c) return;
    const bool coverBar = c->draft.wallpaperBar;
    const double A = (double)c->clientW;
    const double B = coverBar ? (double)c->clientH
                              : (double)std::max(1, c->clientH - c->barHeight);
    WallpaperCrop::ZoomPreview(c->state, A, B, c->imageW, c->imageH, newZoom, u, v);
    SyncZoomUI(c);
    InvalidateCanvas(c);
}

void AdjustZoomStep(AdjustCtx* c, int deltaPermille) {
    if (!c) return;
    int permille = 0, cx = 0, cy = 0;
    WallpaperCrop::ToConfigInts(c->state, permille, cx, cy);
    int next = std::clamp(permille + deltaPermille,
                          WallpaperCrop::kZoomMinPermille, WallpaperCrop::kZoomMaxPermille);
    ZoomTo(c, next / 1000.0, 0.5, 0.5);
}

void HandleWheel(AdjustCtx* c, int x, int y, int delta) {
    if (!c || !c->hCanvas) return;
    RECT rc{};
    GetClientRect(c->hCanvas, &rc);
    int pw = std::max(1, (int)(rc.right - rc.left));
    int ph = std::max(1, (int)(rc.bottom - rc.top));
    double u = std::clamp((double)x / pw, 0.0, 1.0);
    double v = std::clamp((double)y / ph, 0.0, 1.0);
    double factor = std::pow(1.1, (double)delta / WHEEL_DELTA);
    double newZoom = WallpaperCrop::ClampZoom(WallpaperCrop::NormalizeState(c->state).zoom * factor);
    ZoomTo(c, newZoom, u, v);
}

void LayoutControls(AdjustCtx* c) {
    if (!c || !c->hDlg || !c->hCanvas || !c->hSlider) return;
    RECT rc{};
    GetClientRect(c->hDlg, &rc);
    auto scale = UiDpi::For(c->hDlg);
    int cw = scale.logical(rc.right), ch = scale.logical(rc.bottom);
    if (cw < 320 || ch < 300) return;
    const int margin = 24;
    int yButtons = ch - 24 - 34;
    int yZoom = yButtons - 12 - 30;
    int yHint = yZoom - 10 - 28;
    int chkW = 176;
    int chkX = cw - margin - chkW;
    MoveDialogControl(c->hLblHint, margin, yHint + 2, std::max(80, chkX - 12 - margin), 24, TRUE);
    MoveDialogControl(c->hChkPreview, chkX, yHint, chkW, 28, TRUE);
    MoveDialogControl(c->hLblZoomTitle, margin, yZoom + 4, 42, 22, TRUE);
    int minusX = margin + 44;
    MoveDialogControl(c->hMinus, minusX, yZoom, 34, 30, TRUE);
    int pctX = cw - margin - 56;
    int plusX = pctX - 10 - 34;
    int sliderX = minusX + 34 + 10;
    int sliderW = std::max(60, plusX - 10 - sliderX);
    MoveDialogControl(c->hSlider, sliderX, yZoom, sliderW, 30, TRUE);
    MoveDialogControl(c->hPlus, plusX, yZoom, 34, 30, TRUE);
    MoveDialogControl(c->hLblZoom, pctX, yZoom + 4, 56, 22, TRUE);
    int okX = cw - margin - 96;
    int cancelX = okX - 12 - 96;
    MoveDialogControl(c->hCancel, cancelX, yButtons, 96, 34, TRUE);
    MoveDialogControl(c->hOk, okX, yButtons, 96, 34, TRUE);
    MoveDialogControl(c->hReset, margin, yButtons, 132, 34, TRUE);

    // 取景框按实际壁纸区域比例在可用区内等比放大
    double A = (double)std::max(1, c->clientW);
    double B = c->draft.wallpaperBar ? (double)std::max(1, c->clientH)
                                     : (double)std::max(1, c->clientH - c->barHeight);
    double aspect = A / B;
    int availX = margin, availY = 18;
    int availW = std::max(40, cw - margin * 2);
    int availH = std::max(40, yHint - 12 - availY);
    int pw = availW, ph = availH;
    if ((double)availW / availH > aspect) {
        ph = availH;
        pw = std::max(16, (int)std::lround(ph * aspect));
    } else {
        pw = availW;
        ph = std::max(16, (int)std::lround(pw / aspect));
    }
    pw = std::min(pw, availW);
    ph = std::min(ph, availH);
    int px = availX + (availW - pw) / 2;
    int py = availY + (availH - ph) / 2;
    MoveDialogControl(c->hCanvas, px, py, pw, ph, TRUE);
}

void HandlePan(AdjustCtx* c, int dx, int dy) {
    if (!c || !c->hCanvas) return;
    RECT rc{};
    GetClientRect(c->hCanvas, &rc);
    int pw = std::max(1, (int)(rc.right - rc.left));
    int ph = std::max(1, (int)(rc.bottom - rc.top));
    const bool coverBar = c->draft.wallpaperBar;
    const double A = (double)c->clientW;
    const double B = coverBar ? (double)c->clientH
                              : (double)std::max(1, c->clientH - c->barHeight);
    WallpaperCrop::PanPreview(c->state, A, B, c->imageW, c->imageH,
                              (double)dx, (double)dy, (double)pw, (double)ph);
    InvalidateCanvas(c);
}

LRESULT CALLBACK CanvasProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    AdjustCtx* c = (AdjustCtx*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            if (c) PaintCanvas(c, dc, rc.right, rc.bottom);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_GETDLGCODE:
            return DLGC_WANTARROWS | DLGC_WANTCHARS;
        case WM_SETFOCUS:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_KILLFOCUS:
            if (c && c->dragging) {
                c->dragging = false;
                if (GetCapture() == hwnd) ReleaseCapture();
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_LBUTTONDOWN: {
            if (!c) return 0;
            SetFocus(hwnd);
            c->dragging = true;
            c->lastPt.x = GET_X_LPARAM(lp);
            c->lastPt.y = GET_Y_LPARAM(lp);
            SetCapture(hwnd);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!c || !c->dragging) return 0;
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            int dx = pt.x - c->lastPt.x;
            int dy = pt.y - c->lastPt.y;
            c->lastPt = pt;
            if (dx != 0 || dy != 0) HandlePan(c, dx, dy);
            return 0;
        }
        case WM_LBUTTONUP: {
            if (c && c->dragging) {
                c->dragging = false;
                if (GetCapture() == hwnd) ReleaseCapture();
            }
            return 0;
        }
        case WM_CAPTURECHANGED: {
            if (c) c->dragging = false;
            return 0;
        }
        case WM_KEYDOWN: {
            if (!c) return 0;
            int step = (GetKeyState(VK_SHIFT) & 0x8000) ? 10 : 1;
            switch (wp) {
                case VK_LEFT:  HandlePan(c, -step, 0); return 0;
                case VK_RIGHT: HandlePan(c, step, 0); return 0;
                case VK_UP:    HandlePan(c, 0, -step); return 0;
                case VK_DOWN:  HandlePan(c, 0, step); return 0;
            }
            break;
        }
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32646)));
                return TRUE;
            }
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

bool AdjustModalFilter(HWND hDlg, const MSG& msg) {
    if (msg.message != WM_MOUSEWHEEL) return false;
    AdjustCtx* c = (AdjustCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    if (!c || !c->hCanvas) return false;
    POINT pt{GET_X_LPARAM(msg.lParam), GET_Y_LPARAM(msg.lParam)};
    RECT wr{};
    GetWindowRect(c->hCanvas, &wr);
    if (PtInRect(&wr, pt)) {
        POINT cp = pt;
        ScreenToClient(c->hCanvas, &cp);
        HandleWheel(c, cp.x, cp.y, GET_WHEEL_DELTA_WPARAM(msg.wParam));
    }
    return true;   // 滚轮仅在取景框内响应, 不交给其它控件改变缩放
}

void FinishAccept(AdjustCtx* c) {
    if (!c) return;
    int permille = 0, cx = 0, cy = 0;
    WallpaperCrop::ToConfigInts(c->state, permille, cx, cy);
    WallpaperCrop::FromConfigInts(permille, cx, cy, c->result);
    c->accepted = true;
    DestroyWindow(c->hDlg);
}

LRESULT CALLBACK AdjustDlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    AdjustCtx* c = (AdjustCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hDlg, &ps);
        DialogUi::PaintDialogBackground(hDlg, dc);
        EndPaint(hDlg, &ps);
        return 0;
    }
    if (msg == Theme::kMsgThemeChanged) {
        RedrawWindow(hDlg, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
        return 0;
    }
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORBTN) {
        if (HBRUSH br = DialogUi::HandleCtlColor(msg, wp, lp)) return (LRESULT)br;
    }
    if (msg == WM_DRAWITEM) {
        auto* d = (DRAWITEMSTRUCT*)lp;
        if (d && d->CtlType == ODT_BUTTON) {
            DialogUi::DrawButton(*d);
            return TRUE;
        }
    }
    if (!c) return DefWindowProcW(hDlg, msg, wp, lp);
    if (msg == WM_SIZE) {
        if (c->hCanvas && c->hSlider) LayoutControls(c);
        return 0;
    }
    if (msg == WM_GETMINMAXINFO) {
        auto* mmi = (MINMAXINFO*)lp;
        if (mmi) {
            RECT work{};
            if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
                work = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
            }
            int availW = std::max(360, (int)(work.right - work.left) - 16);
            int availH = std::max(300, (int)(work.bottom - work.top) - 16);
            mmi->ptMinTrackSize.x = std::min(UiDpi::For(hDlg)(560), availW);
            mmi->ptMinTrackSize.y = std::min(UiDpi::For(hDlg)(430), availH);
        }
        return 0;
    }
    if (msg == WM_ACTIVATE) {
        if (LOWORD(wp) != WA_INACTIVE && c->hCanvas) {
            HWND f = GetFocus();
            if (!f || GetAncestor(f, GA_ROOT) != hDlg) SetFocus(c->hCanvas);
        }
        return 0;
    }
    if (msg == WM_HSCROLL) {
        if ((HWND)lp == c->hSlider && !c->updatingSlider) {
            int pos = (int)SendMessageW(c->hSlider, TBM_GETPOS, 0, 0);
            double newZoom = std::clamp(pos / 1000.0, 1.0, 5.0);
            ZoomTo(c, newZoom, 0.5, 0.5);
        }
        return 0;
    }
    if (msg == WM_CLOSE) {
        DestroyWindow(hDlg);
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        ReleaseBackBuffer(c);
        c->thumbBmp.reset();
        DialogUi::DestroyFont(c->font);
        DialogUi::DestroyFont(c->smallFont);
        return DefWindowProcW(hDlg, msg, wp, lp);
    }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wp);
        if (id == IDOK) { FinishAccept(c); return 0; }
        if (id == IDCANCEL) { DestroyWindow(hDlg); return 0; }
        if (id == IDC_ADJ_PREVIEW) {
            c->previewEffects = !c->previewEffects;
            if (c->hChkPreview) {
                DialogUi::SetChecked(c->hChkPreview, c->previewEffects);
                InvalidateRect(c->hChkPreview, nullptr, FALSE);
            }
            InvalidateCanvas(c);
            return 0;
        }
        if (id == IDC_ADJ_MINUS) { AdjustZoomStep(c, -100); return 0; }
        if (id == IDC_ADJ_PLUS) { AdjustZoomStep(c, 100); return 0; }
        if (id == IDC_ADJ_RESET) {
            c->state = WallpaperCrop::State{};
            SyncZoomUI(c);
            InvalidateCanvas(c);
            return 0;
        }
    }
    return DefWindowProcW(hDlg, msg, wp, lp);
}

}  // namespace

bool ShowWallpaperAdjustDialog(HINSTANCE hInst, HWND owner,
                               const std::wstring& sourcePath,
                               const Theme::Prefs& draft,
                               const std::function<bool(int&, int&, int&)>& getTarget,
                               WallpaperCrop::State& state) {
    std::wstring error;
    Wallpaper::Thumbnail thumb;
    if (!Wallpaper::LoadOrientedThumbnail(sourcePath, 1400, thumb, error)) {
        MessageBoxW(owner, error.empty() ? L"无法读取壁纸，请重新选择图片" : error.c_str(),
                    L"调整壁纸", MB_OK | MB_ICONWARNING);
        return false;
    }
    int clientW = 1200, clientH = 760, barHeight = 84;
    if (getTarget) {
        int w = 0, h = 0, b = 0;
        if (getTarget(w, h, b) && w > 0 && h > 0) {
            clientW = w; clientH = h; barHeight = std::max(0, b);
        }
    }
    if (barHeight <= 0) barHeight = clientW <= 900 ? 72 : 84;
    barHeight = std::min(barHeight, std::max(0, clientH - 1));

    AdjustCtx c;
    c.hInst = hInst;
    c.state = WallpaperCrop::NormalizeState(state);
    c.draft = draft;
    c.thumb = std::move(thumb);
    c.clientW = clientW;
    c.clientH = clientH;
    c.barHeight = barHeight;
    c.imageW = (double)std::max(1, c.thumb.imageWidth);
    c.imageH = (double)std::max(1, c.thumb.imageHeight);
    if (!Theme::EnsureGdiplus()) {
        MessageBoxW(owner, L"图像组件初始化失败", L"调整壁纸", MB_OK | MB_ICONWARNING);
        return false;
    }
    if (c.thumb.width <= 0 || c.thumb.height <= 0 || c.thumb.bgra.empty()) {
        MessageBoxW(owner, L"无法读取壁纸，请重新选择图片", L"调整壁纸", MB_OK | MB_ICONWARNING);
        return false;
    }
    c.thumbBmp = std::make_unique<GP::Bitmap>(
        c.thumb.width, c.thumb.height, c.thumb.width * 4,
        PixelFormat32bppRGB, c.thumb.bgra.data());
    if (!c.thumbBmp || c.thumbBmp->GetLastStatus() != GP::Ok) {
        MessageBoxW(owner, L"无法读取壁纸，请重新选择图片", L"调整壁纸", MB_OK | MB_ICONWARNING);
        return false;
    }
    c.font = DialogUi::CreateFontPx(14);
    c.smallFont = DialogUi::CreateFontPx(12);

    WNDCLASSEXW cwc{};
    cwc.cbSize = sizeof(cwc);
    cwc.style = CS_HREDRAW | CS_VREDRAW;
    cwc.lpfnWndProc = CanvasProc;
    cwc.hInstance = hInst;
    cwc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    cwc.hbrBackground = nullptr;
    cwc.lpszClassName = CANVAS_CLASS;
    if (!RegisterClassExW(&cwc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        c.thumbBmp.reset();
        DialogUi::DestroyFont(c.font);
        DialogUi::DestroyFont(c.smallFont);
        return false;
    }

    constexpr int clientWInit = 920, clientHInit = 680;
    DialogWindowSpec spec;
    spec.hInst = hInst;
    spec.owner = owner;
    spec.className = L"WallpaperAdjustDlg";
    spec.title = L"调整壁纸";
    spec.proc = AdjustDlgProc;
    DWORD styleFlags = WS_CAPTION | WS_SYSMENU | WS_THICKFRAME;
    RECT wr{0, 0, clientWInit, clientHInit};
    AdjustWindowRectEx(&wr, styleFlags, FALSE, 0);
    spec.width = wr.right - wr.left;
    spec.height = wr.bottom - wr.top;
    spec.style = styleFlags | WS_VISIBLE;
    spec.context = &c;
    HWND hDlg = CreateDialogWindow(spec);
    if (!hDlg) {
        UnregisterClassW(CANVAS_CLASS, hInst);
        c.thumbBmp.reset();
        DialogUi::DestroyFont(c.font);
        DialogUi::DestroyFont(c.smallFont);
        return false;
    }
    c.hDlg = hDlg;

    c.hCanvas = CreateWindowExW(0, CANVAS_CLASS, nullptr,
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS,
                                24, 18, 400, 225, hDlg,
                                (HMENU)(INT_PTR)IDC_ADJ_CANVAS, hInst, nullptr);
    SetWindowLongPtrW(c.hCanvas, GWLP_USERDATA, (LONG_PTR)&c);

    auto label = [&](const wchar_t* text, HFONT f, HWND parent, int id, int role) {
        HWND s = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                 0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, hInst, nullptr);
        if (f) SendMessageW(s, WM_SETFONT, (WPARAM)f, TRUE);
        DialogUi::SetTextRole(s, role);
        return s;
    };
    bool hc = Theme::HighContrastActive();
    c.hLblHint = label(hc ? L"高对比度模式下主界面不显示壁纸；拖动调整位置，滚轮缩放。"
                          : L"拖动调整位置，滚轮缩放。",
                       c.smallFont, hDlg, 0, DialogUi::RoleSecondary);
    c.hChkPreview = DialogUi::CreateButton(hDlg, hInst, L"预览壁纸效果", IDC_ADJ_PREVIEW,
                                           0, 0, 176, 28, DialogUi::KindCheck, c.font);
    c.hLblZoomTitle = label(L"缩放", c.font, hDlg, 0, DialogUi::RoleSecondary);
    c.hMinus = DialogUi::CreateButton(hDlg, hInst, L"−", IDC_ADJ_MINUS, 0, 0, 34, 30,
                                      DialogUi::KindPush, c.font);
    c.hSlider = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_FIXEDLENGTH | TBS_NOTICKS,
                                0, 0, 200, 30, hDlg, (HMENU)(INT_PTR)IDC_ADJ_SLIDER, hInst, nullptr);
    SendMessageW(c.hSlider, TBM_SETRANGE, TRUE,
                 MAKELPARAM(WallpaperCrop::kZoomMinPermille, WallpaperCrop::kZoomMaxPermille));
    SendMessageW(c.hSlider, TBM_SETPAGESIZE, 0, 100);
    DialogUi::AttachTrackbar(c.hSlider);
    c.hPlus = DialogUi::CreateButton(hDlg, hInst, L"+", IDC_ADJ_PLUS, 0, 0, 34, 30,
                                     DialogUi::KindPush, c.font);
    c.hLblZoom = label(L"100%", c.font, hDlg, 0, DialogUi::RolePrimary);
    c.hReset = DialogUi::CreateButton(hDlg, hInst, L"恢复居中铺满", IDC_ADJ_RESET, 0, 0, 132, 34,
                                      DialogUi::KindPush, c.font);
    c.hOk = DialogUi::CreateButton(hDlg, hInst, L"确定", IDOK, 0, 0, 96, 34,
                                   DialogUi::KindPush, c.font, DialogUi::kFlagPrimary);
    c.hCancel = DialogUi::CreateButton(hDlg, hInst, L"取消", IDCANCEL, 0, 0, 96, 34,
                                       DialogUi::KindPush, c.font);
    DialogUi::SetChecked(c.hChkPreview, c.previewEffects);
    SyncZoomUI(&c);
    LayoutControls(&c);
    SetForegroundWindow(hDlg);
    SetFocus(c.hCanvas);

    InitDialogDpi(hDlg, true);
    RunModalDialog(hDlg, owner, nullptr, AdjustModalFilter);
    UnregisterClassW(CANVAS_CLASS, hInst);
    if (c.accepted) state = c.result;
    return c.accepted;
}
