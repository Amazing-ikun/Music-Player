// SPDX-License-Identifier: GPL-3.0-only
#define UNICODE
#define _UNICODE
#include "UiDpi.h"
#include "LyricLayout.h"
#include "LyricOffset.h"
#include "Theme.h"
#include <commctrl.h>
#include "NowPlayingView.h"
#include "RecordTiming.h"

#include <windows.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <cstdio>
#include <new>
#include <vector>

namespace {

namespace GP = Gdiplus;
constexpr wchar_t kClassName[] = L"MusicPlayerNowPlaying";
constexpr UINT_PTR kAnimTimer = 1;
constexpr int kFrameMs = 30;
constexpr double kDegPerSec = 18.0;        // 20 秒一圈
constexpr double kNeedleDegPerSec = 420.0;
constexpr unsigned long long kFollowPauseMs = 3000;
constexpr double kNeedleDown = 2.55;       // 落在唱片外圈时唱臂角度 (弧度)
constexpr double kNeedleUp = 0.55;         // 抬起并停在唱片外侧

bool EnsureGdiplus() {
    static ULONG_PTR token = 0;
    static bool tried = false;
    if (!tried) {
        tried = true;
        GP::GdiplusStartupInput input;
        GP::GdiplusStartup(&token, &input, nullptr);
    }
    return token != 0;
}

bool IsHighContrast() {
    HIGHCONTRASTW hc{sizeof(hc)};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) &&
           (hc.dwFlags & HCF_HIGHCONTRASTON);
}

GP::Color ToColor(COLORREF c, BYTE a = 255) {
    return GP::Color(a, GetRValue(c), GetGValue(c), GetBValue(c));
}

void AddRoundRect(GP::GraphicsPath& path, float x, float y, float w, float h, float r) {
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r <= 0) { path.AddRectangle(GP::RectF(x, y, w, h)); return; }
    float d = r * 2;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
}

const wchar_t* UiFontFamily() {
    return L"Microsoft YaHei UI";
}

std::wstring Ellipsize(const std::wstring& s, size_t maxChars) {
    if (s.size() <= maxChars) return s;
    if (maxChars <= 1) return L"…";
    return s.substr(0, maxChars - 1) + L"…";
}

// 对 32bpp BGRA 位图做可分离盒式模糊, 用于底栏毛玻璃背景 (仅换曲/尺寸变化时执行一次)
void BoxBlurArgb256(void* bits, int w, int h, int radius) {
    if (!bits || w <= 0 || h <= 0 || radius <= 0) return;
    std::vector<unsigned char> temp((size_t)w * h * 4);
    unsigned char* src = reinterpret_cast<unsigned char*>(bits);
    int win = radius * 2 + 1;
    // 水平
    for (int y = 0; y < h; ++y) {
        const unsigned char* srow = src + (size_t)y * w * 4;
        unsigned char* drow = temp.data() + (size_t)y * w * 4;
        long sum[3] = {0, 0, 0};
        for (int k = -radius; k <= radius; ++k) {
            int x = std::clamp(k, 0, w - 1);
            sum[0] += srow[x * 4]; sum[1] += srow[x * 4 + 1]; sum[2] += srow[x * 4 + 2];
        }
        for (int x = 0; x < w; ++x) {
            drow[x * 4] = (unsigned char)(sum[0] / win);
            drow[x * 4 + 1] = (unsigned char)(sum[1] / win);
            drow[x * 4 + 2] = (unsigned char)(sum[2] / win);
            drow[x * 4 + 3] = 255;
            int xr = std::clamp(x + radius + 1, 0, w - 1);
            int xl = std::clamp(x - radius, 0, w - 1);
            sum[0] += (long)srow[xr * 4] - srow[xl * 4];
            sum[1] += (long)srow[xr * 4 + 1] - srow[xl * 4 + 1];
            sum[2] += (long)srow[xr * 4 + 2] - srow[xl * 4 + 2];
        }
    }
    // 垂直 (写回 src)
    for (int x = 0; x < w; ++x) {
        long sum[3] = {0, 0, 0};
        for (int k = -radius; k <= radius; ++k) {
            int y = std::clamp(k, 0, h - 1);
            const unsigned char* p = temp.data() + ((size_t)y * w + x) * 4;
            sum[0] += p[0]; sum[1] += p[1]; sum[2] += p[2];
        }
        for (int y = 0; y < h; ++y) {
            unsigned char* d = src + ((size_t)y * w + x) * 4;
            d[0] = (unsigned char)(sum[0] / win);
            d[1] = (unsigned char)(sum[1] / win);
            d[2] = (unsigned char)(sum[2] / win);
            d[3] = 255;
            int yr = std::clamp(y + radius + 1, 0, h - 1);
            int yl = std::clamp(y - radius, 0, h - 1);
            const unsigned char* pr = temp.data() + ((size_t)yr * w + x) * 4;
            const unsigned char* pl = temp.data() + ((size_t)yl * w + x) * 4;
            sum[0] += (long)pr[0] - pl[0];
            sum[1] += (long)pr[1] - pl[1];
            sum[2] += (long)pr[2] - pl[2];
        }
    }
}

}  // namespace

struct NowPlayingView::Impl {
    HWND hwnd = nullptr;
    HWND parent = nullptr;
    HINSTANCE hInst = nullptr;
    NowPlayingViewListener* listener = nullptr;

    int width = 0, height = 0;
    bool fullLayout = false;
    bool viewVisible = false;
    bool hostVisible = true;
    bool destroyed = false;

    // ---- Cover / derived images ----
    std::unique_ptr<GP::Bitmap> origCover;      // 最长边 <= 1024
    std::vector<unsigned char> centerPixels;    // 预合成的中心封面圆片 BGRA(预乘)
    int centerSize = 0;
    std::unique_ptr<GP::Bitmap> backgroundBmp;  // 最长边 <= 1600 的暗化背景
    // Trade the cover background cache for the already scaled
    // backdrop under the lyrics. Only one of the two persists between paints.
    std::unique_ptr<DWORD[]> lyricBackdrop;
    // 底栏背景缓存 (DIB, 供各子控件 BitBlt 快速绘制)
    HBITMAP barBmp = nullptr;
    HDC barDC = nullptr;
    HGDIOBJ barOld = nullptr;
    void* barBits = nullptr;
    int barHeight = 0;
    int barBgW = 0, barBgH = 0;
    bool barBgDirty = true;
    bool recordDirty = true;
    int recordTargetSize = 0;
    bool bgDirty = true;
    int bgW = 0, bgH = 0;
    bool resizeBgPending = false;
    unsigned long long resizeBgDeadline = 0;
    bool hasCover = false;
    COLORREF accentColor = RGB(120, 170, 255);

    // ---- Track / playback ----
    std::wstring trackPath, trackTitle, trackArtist;
    bool hasSong = false;
    bool rotating = false;
    double recordAngle = 0.0;
    double needleAngle = kNeedleUp;
    double needleTarget = kNeedleUp;
    unsigned long long lastTick = 0;
    bool timerOn = false;

    // ---- Lyrics ----
    struct Unit {
        int rawStart = -1;
        int rawEnd = -1;
        double timeMs = -1.0;
        std::wstring text;
        std::wstring translation;
        float top = 0.0f;
        float height = 0.0f;
        float mainH = 0.0f;
        float transH = 0.0f;
    };
    std::vector<LyricLine> rawLines;
    std::vector<Unit> units;
    bool synced = true;
    bool showTranslation = false;
    int currentRawIndex = -1;
    int currentUnit = -1;
    std::wstring emptyText = L"暂无歌词";
    bool lyricsDirty = true;
    bool lyricPaintDirty = false; // Cached geometry is valid; only repaint the viewport.
    bool scrollPending = false;
    float contentHeight = 0.0f;
    float scroll = 0.0f;
    float scrollTarget = 0.0f;
    bool scrollAnimating = false;
    bool followPaused = false;
    unsigned long long followPausedUntil = 0;
    bool draggingLyrics = false;
    bool dragMoved = false;
    POINT dragStart{};
    float dragStartScroll = 0.0f;
    bool jumpToCurrent = true;

    // ---- Interaction ----
    bool backPressed = false;
    bool transPressed = false;
    bool recordPressed = false;
    bool hoverBack = false;
    bool hoverTrans = false;
    bool trackingMouse = false;

    // ---- Geometry ----
    RECT backRect{};
    RECT transRect{};
    RECT offsetRect{}, cells[3]{};
    HWND tips{};
    int offset = 0, hotCell = -1, downCell = -1, hotLine = -1, firstClick = -1;
    unsigned long long lastQuery = 0;
    bool HasClock() const { return synced && !rawLines.empty(); }
    RECT lyricsRect{};
    RECT recordRect{};
    RECT animRect{};
    RECT titleRect{};
    RECT artistRect{};
    float recCx = 0.0f, recCy = 0.0f, recR = 0.0f;

    // ---- Buffers ----
    HDC staticDC = nullptr, frameDC = nullptr;
    HBITMAP staticBmp = nullptr, frameBmp = nullptr;
    HGDIOBJ staticOld = nullptr, frameOld = nullptr;
    void* staticBits = nullptr;
    void* frameBits = nullptr;
    int bufW = 0, bufH = 0, frameW = 0;
    bool staticDirty = true;

    // ========================================================
    // Resource management
    // ========================================================
    void FreeBuffers() {
        lyricBackdrop.reset();
        scrollPending = false;
        if (staticDC) {
            if (staticOld) SelectObject(staticDC, staticOld);
            DeleteDC(staticDC);
            staticDC = nullptr;
            staticOld = nullptr;
        }
        if (frameDC) {
            if (frameOld) SelectObject(frameDC, frameOld);
            DeleteDC(frameDC);
            frameDC = nullptr;
            frameOld = nullptr;
        }
        if (staticBmp) { DeleteObject(staticBmp); staticBmp = nullptr; }
        if (frameBmp) { DeleteObject(frameBmp); frameBmp = nullptr; }
        staticBits = nullptr;
        frameBits = nullptr;
        bufW = bufH = frameW = 0;
        staticDirty = true;
    }

    void FreeBarDib() {
        if (barDC) {
            if (barOld) SelectObject(barDC, barOld);
            DeleteDC(barDC);
            barDC = nullptr;
            barOld = nullptr;
        }
        if (barBmp) { DeleteObject(barBmp); barBmp = nullptr; }
        barBits = nullptr;
        barBgW = barBgH = 0;
        barBgDirty = true;
    }

    void FreeImages() {
        lyricBackdrop.reset();
        origCover.reset();
        centerPixels.clear();
        centerSize = 0;
        backgroundBmp.reset();
        FreeBarDib();
        recordDirty = true;
        bgDirty = true;
        bgW = bgH = 0;
        hasCover = false;
        resizingBgReset();
    }

    void resizingBgReset() {
        resizeBgPending = false;
        resizeBgDeadline = 0;
    }

    void EnsureBuffers() {
        RecordTiming::Scope stageTime(RecordTiming::buffer);
        if (width <= 0 || height <= 0) return;
        // Only the disc and needle need a second surface. Lyrics are static
        // between scroll ticks and can be copied straight to the window.
        const int animatedWidth = fullLayout ? std::clamp((int)animRect.right, 1, width) : 1;
        if (staticDC && frameDC && bufW == width && bufH == height && frameW == animatedWidth) return;
        FreeBuffers();
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = width;
        bmi.bmiHeader.biHeight = -height;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        staticBmp = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &staticBits, nullptr, 0);
        frameW = animatedWidth;
        bmi.bmiHeader.biWidth = frameW;
        frameBmp = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &frameBits, nullptr, 0);
        if (!staticBmp || !frameBmp) { FreeBuffers(); return; }
        staticDC = CreateCompatibleDC(nullptr);
        frameDC = CreateCompatibleDC(nullptr);
        if (!staticDC || !frameDC) { FreeBuffers(); return; }
        staticOld = SelectObject(staticDC, staticBmp);
        frameOld = SelectObject(frameDC, frameBmp);
        bufW = width;
        bufH = height;
        staticDirty = true;
    }

    void DestroyResources() {
        StopTimer();
        FreeBuffers();
        FreeImages();
    }

    // ========================================================
    // Timer
    // ========================================================
    void StopTimer() {
        if (hwnd && timerOn) KillTimer(hwnd, kAnimTimer);
        timerOn = false;
    }

    void EnsureTimer() {
        if (!hwnd || destroyed) return;
        bool needPaint = viewVisible && hostVisible && width > 0 && height > 0;
        bool anim = fullLayout &&
                    (rotating || std::fabs(needleAngle - needleTarget) > 0.05);
        bool need = needPaint && ((rotating && HasClock()) || anim || scrollAnimating || scrollPending || followPaused || resizeBgPending);
        if (need && !timerOn) {
            lastTick = GetTickCount64();
            timerOn = SetTimer(hwnd, kAnimTimer, kFrameMs, nullptr) != 0;
        } else if (!need && timerOn) {
            StopTimer();
        }
    }

    void OnTimerTick() {
        unsigned long long now = GetTickCount64();
        if (listener && rotating && HasClock() && now - lastQuery >= 48) {
            lastQuery = now;
            listener->OnLyricClock();
        }
        double dt = (lastTick == 0) ? 0.0 : (now - lastTick) / 1000.0;
        lastTick = now;
        if (dt < 0.0) dt = 0.0;
        if (dt > 1.0) dt = 1.0;   // 系统短暂卡顿时避免角度猛跳

        bool animChanged = false;
        if (viewVisible && hostVisible && fullLayout) {
            if (rotating) {
                recordAngle = std::fmod(recordAngle + kDegPerSec * dt, 360.0);
                if (recordAngle < 0) recordAngle += 360.0;
                animChanged = true;
            }
            double diff = needleTarget - needleAngle;
            if (std::fabs(diff) > 0.001) {
                double maxStep = kNeedleDegPerSec * dt;
                if (std::fabs(diff) <= maxStep) needleAngle = needleTarget;
                else needleAngle += (diff > 0 ? maxStep : -maxStep);
                animChanged = true;
            }
        }
        if (animChanged) {
            RECT r = animRect;
            InvalidateRect(hwnd, &r, FALSE);
        }

        if (scrollPending) {
            scrollPending = false;
            InvalidateLyrics();
        }
        if (scrollAnimating) {
            hotLine = -1;
            float diff = scrollTarget - scroll;
            if (std::fabs(diff) < 0.4f) {
                scroll = scrollTarget;
                scrollAnimating = false;
            } else {
                float factor = (float)std::min(1.0, dt * 12.0);
                scroll += diff * factor;
            }
            InvalidateLyrics();
        }

        if (followPaused && now >= followPausedUntil) {
            followPaused = false;
            if (synced) {
                scrollTarget = ComputeScrollTarget(currentUnit);
                scrollAnimating = std::fabs(scrollTarget - scroll) > 0.4f;
            }
        }

        if (resizeBgPending && now >= resizeBgDeadline) {
            resizeBgPending = false;
            bgDirty = true;
            if (recordTargetSize > 0 && centerSize != recordTargetSize)
                recordDirty = true;
            staticDirty = true;
            InvalidateRect(hwnd, nullptr, FALSE);
        }

        EnsureTimer();
    }

    // ========================================================
    // Geometry / layout
    // ========================================================
    UiDpi px{96};
    void RecalcLayout() {
        RecordTiming::Scope stageTime(RecordTiming::geometry);
        if (width <= 0 || height <= 0) return;
        bool wasFull = fullLayout;
        // fullLayout 由宿主根据主窗口客户区阈值设置; 此处仅按尺寸计算几何
        px = UiDpi::For(hwnd);
        const int logicalW = px.logical(width), logicalH = px.logical(height);
        backRect = {24, 18, 24 + 92, 18 + 34};
        constexpr int kTransBtnW = 128;
        transRect = {logicalW - 24 - kTransBtnW, 18, logicalW - 24, 18 + 34};
        int x = transRect.left, y = transRect.bottom + 8;
        offsetRect = px.rect({x,y,x+128,y+28});
        cells[0] = px.rect({x,y,x+28,y+28});
        cells[1] = px.rect({x+30,y,x+98,y+28});
        cells[2] = px.rect({x+100,y,x+128,y+28});
        UpdateTips(false);
        if (fullLayout) {
            int leftW = std::max(300, (int)(logicalW * 0.46f));
            if (leftW > logicalW - 300) leftW = std::max(260, logicalW - 300);
            int topMargin = 36, bottomMargin = 24;
            int availH = std::max(120, logicalH - topMargin - bottomMargin);
            int D = std::min(leftW - 100, availH);
            D = std::max(150, D);
            D = std::min(D, 620);
            float R = D / 2.0f;
            recR = R;
            recCx = std::max(leftW / 2.0f, R + 26.0f);
            recCy = topMargin + availH / 2.0f;
            recordRect = {(LONG)(recCx - R), (LONG)(recCy - R),
                          (LONG)(recCx + R), (LONG)(recCy + R)};
            // 唱针摆动范围 (枢轴周围)
            float px = recCx + 0.70f * R, py = recCy - 0.90f * R;
            float arm = 0.60f * R;
            float margin = 26.0f;
            RECT needleRect = {(LONG)(px - arm - margin), (LONG)(py - arm - margin),
                               (LONG)(px + arm + margin), (LONG)(py + arm + margin)};
            UnionRect(&animRect, &recordRect, &needleRect);
            int rightX = leftW + 16;
            int rightW = logicalW - rightX - 32;
            if (rightW < 220) { rightX = leftW + 8; rightW = logicalW - rightX - 16; }
            // 右上角“显示/隐藏歌词译文”按钮与标题同排, 标题/歌手右侧避让按钮
            int rightEdge = rightX + rightW;
            if (transRect.left - 16 < rightEdge) rightEdge = std::max(rightX, (int)transRect.left - 16);
            titleRect = {rightX, 38, rightEdge, 38 + 38};
            artistRect = {rightX, 78, rightEdge, 78 + 26};
            int ly = 118;
            lyricsRect = {rightX, ly, logicalW - 32, logicalH - 24};
            if (lyricsRect.bottom < lyricsRect.top + 40) lyricsRect.bottom = lyricsRect.top + 40;
        } else {
            recordRect = {0, 0, 0, 0};
            animRect = {0, 0, 0, 0};
            recR = 0.0f;
            titleRect = {0, 0, 0, 0};
            artistRect = {0, 0, 0, 0};
            int lx = logicalW < 620 ? 18 : 32;
            int ly = HasClock() ? y + 28 + 16 : backRect.bottom + 16;
            lyricsRect = {lx, ly, logicalW - lx, logicalH - 16};
            if (lyricsRect.bottom < lyricsRect.top + 30) lyricsRect.bottom = lyricsRect.top + 30;
        }
        for (RECT* r : {&backRect, &transRect, &recordRect, &animRect,
                        &titleRect, &artistRect, &lyricsRect}) *r = px.rect(*r);
        recCx *= px.value / 96.f;
        recCy *= px.value / 96.f;
        recR *= px.value / 96.f;
        int wantRecord = fullLayout ? std::clamp((int)std::ceil(recR * 0.76f), 32, 512) : 0;
        if (wantRecord != recordTargetSize) {
            recordTargetSize = wantRecord;
            if (centerSize > 0) {
                resizeBgPending = true;
                resizeBgDeadline = GetTickCount64() + 180;
            } else {
                recordDirty = true;
            }
        }
        lyricsDirty = true;
        staticDirty = true;
        RelayoutLyrics();
        if (wasFull != fullLayout) {
            lastTick = GetTickCount64();
            if (!fullLayout) needleAngle = needleTarget;
        }
    }

    float LyricTextLeft() const {
        return (float)lyricsRect.left + px(fullLayout ? 18 : 14);
    }
    float LyricTextWidth() const {
        float l = LyricTextLeft();
        return std::max(40.0f, (float)lyricsRect.right - px(12) - l);
    }
    float LyricViewportHeight() const {
        return std::max(1.0f, (float)(lyricsRect.bottom - lyricsRect.top));
    }
    float MaxScroll() const {
        return std::max(0.0f, contentHeight - LyricViewportHeight());
    }

    void RelayoutLyrics() {
        lyricsDirty = false;
        if (!synced && units.empty()) { contentHeight = 0.0f; return; }
        if (units.empty()) { contentHeight = 0.0f; return; }
        if (!EnsureGdiplus()) return;
        float width = LyricTextWidth();
        int mainPx = px(fullLayout ? 22 : 20);
        int transPx = px(fullLayout ? 15 : 14);
        GP::Bitmap tmp(8, 8, PixelFormat32bppPARGB);
        GP::Graphics g(&tmp);
        GP::FontFamily family(UiFontFamily());
        GP::Font mainFont(&family, (GP::REAL)mainPx, GP::FontStyleRegular, GP::UnitPixel);
        GP::Font activeFont(&family, (GP::REAL)mainPx, GP::FontStyleBold, GP::UnitPixel);
        GP::Font transFont(&family, (GP::REAL)transPx, GP::FontStyleRegular, GP::UnitPixel);
        GP::StringFormat fmt;
        LyricLayout::Configure(g, fmt);

        for (auto& u : units) {
            std::wstring shown = u.text.empty() ? L"···" : u.text;
            // Reserve both weights so changing the active line cannot shift the list.
            float mh = LyricLayout::MainHeight(g, shown, mainFont, activeFont, width, fmt);
            float th = 0.0f;
            if (showTranslation && !u.translation.empty())
                th = LyricLayout::MeasureTextHeight(g, u.translation, transFont, width, fmt);
            u.mainH = mh;
            u.transH = th;
            u.height = mh + (th > 0.0f ? (px(5) + th) : 0.0f) + px(18);
        }
        contentHeight = LyricLayout::PositionRows(units, LyricViewportHeight(), synced);
        scroll = std::clamp(scroll, 0.0f, MaxScroll());
        scrollTarget = std::clamp(scrollTarget, 0.0f, MaxScroll());
        if (!synced) {
            if (jumpToCurrent) { scroll = 0.0f; scrollTarget = 0.0f; }
            else { scroll = std::clamp(scroll, 0.0f, MaxScroll()); scrollTarget = scroll; }
            jumpToCurrent = false;
            scrollAnimating = false;
        } else if (jumpToCurrent) {
            scrollTarget = ComputeScrollTarget(currentUnit);
            scroll = scrollTarget;
            scrollAnimating = false;
            jumpToCurrent = false;
        } else if (followPaused) {
            // 保持手动滚动位置, 只做范围约束
            scroll = std::clamp(scroll, 0.0f, MaxScroll());
            scrollTarget = scroll;
        } else if (scrollAnimating) {
            scrollTarget = ComputeScrollTarget(currentUnit);
        } else {
            scrollTarget = ComputeScrollTarget(currentUnit);
            scroll = scrollTarget;
        }
    }

    float ComputeScrollTarget(int unitIndex) const {
        if (unitIndex < 0 || unitIndex >= (int)units.size()) return 0.0f;
        float view = LyricViewportHeight();
        if (contentHeight <= view) return 0.0f;
        const auto& u = units[unitIndex];
        float center = u.top + u.height * 0.5f;
        float target = center - view * 0.5f;
        return std::clamp(target, 0.0f, MaxScroll());
    }

    int UnitForRawIndex(int rawIndex) const {
        if (!synced || rawIndex < 0) return -1;
        for (int i = 0; i < (int)units.size(); ++i)
            if (rawIndex >= units[i].rawStart && rawIndex <= units[i].rawEnd) return i;
        return -1;
    }

    void RebuildUnits() {
        units.clear();
        if (synced) {
            for (size_t i = 0; i < rawLines.size();) {
                size_t j = i + 1;
                while (j < rawLines.size() && rawLines[j].timeMs == rawLines[i].timeMs) ++j;
                Unit u;
                u.rawStart = (int)i;
                u.rawEnd = (int)j - 1;
                u.timeMs = rawLines[i].timeMs;
                u.text = rawLines[i].text;
                if (showTranslation && j > i + 1) u.translation = rawLines[i + 1].text;
                units.push_back(std::move(u));
                i = j;
            }
        } else {
            for (size_t i = 0; i < rawLines.size(); ++i) {
                Unit u;
                u.rawStart = u.rawEnd = (int)i;
                u.timeMs = -1.0;
                u.text = rawLines[i].text;
                units.push_back(std::move(u));
            }
        }
        currentUnit = UnitForRawIndex(currentRawIndex);
        lyricsDirty = true;
    }

    void ClampScroll() {
        scroll = std::clamp(scroll, 0.0f, MaxScroll());
        scrollTarget = std::clamp(scrollTarget, 0.0f, MaxScroll());
    }

    // ========================================================
    // Cover / background / record
    // ========================================================
    void BackgroundTargetSize(int& bw, int& bh) const {
        bw = std::max(1, width);
        bh = std::max(1, height);
        int mx = std::max(bw, bh);
        if (mx > 1600) {
            double s = 1600.0 / mx;
            bw = std::max(1, (int)std::lround(bw * s));
            bh = std::max(1, (int)std::lround(bh * s));
        }
    }

    void GenerateBackground() {
        bgDirty = false;
        if (!hasCover || !origCover || width <= 0 || height <= 0 || !EnsureGdiplus()) {
            backgroundBmp.reset();
            bgW = bgH = 0;
            return;
        }
        int bw = 1, bh = 1;
        BackgroundTargetSize(bw, bh);
        auto bmp = std::make_unique<GP::Bitmap>(bw, bh, PixelFormat32bppPARGB);
        if (bmp->GetLastStatus() != GP::Ok) { backgroundBmp.reset(); bgW = bgH = 0; return; }
        GP::Graphics g(bmp.get());
        g.SetInterpolationMode(GP::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(GP::PixelOffsetModeHighQuality);
        g.SetSmoothingMode(GP::SmoothingModeHighQuality);
        int sw = origCover->GetWidth(), sh = origCover->GetHeight();
        float scale = std::max((float)bw / std::max(1, sw), (float)bh / std::max(1, sh));
        float dw = sw * scale, dh = sh * scale;
        float dx = (bw - dw) * 0.5f, dy = (bh - dh) * 0.5f;
        g.DrawImage(origCover.get(), GP::RectF(dx, dy, dw, dh));
        // 暗色遮罩: 保持背景可辨识同时压暗, 保证歌词与按钮对比度
        GP::SolidBrush overlay(GP::Color(158, 8, 10, 16));
        g.FillRectangle(&overlay, 0.0f, 0.0f, (GP::REAL)bw, (GP::REAL)bh);
        // 底部再压暗一点, 便于歌词阅读
        GP::LinearGradientBrush bottom(
            GP::PointF(0, (GP::REAL)bh * 0.55f), GP::PointF(0, (GP::REAL)bh),
            GP::Color(0, 0, 0, 0), GP::Color(80, 0, 0, 0));
        g.FillRectangle(&bottom, 0.0f, (GP::REAL)bh * 0.55f, (GP::REAL)bw, (GP::REAL)bh * 0.45f);
        backgroundBmp = std::move(bmp);
        bgW = bw;
        bgH = bh;
    }

    void GenerateBarBackground() {
        RecordTiming::Scope stageTime(RecordTiming::barBackground);
        barBgDirty = false;
        int bw = std::max(1, width);
        int bh = std::max(1, barHeight);
        if (width <= 0 || barHeight <= 0 || !EnsureGdiplus()) {
            FreeBarDib();
            return;
        }
        if (!(barBmp && barBgW == bw && barBgH == bh)) {
            FreeBarDib();
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = bw;
            bmi.bmiHeader.biHeight = -bh;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            barBmp = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &barBits, nullptr, 0);
            barDC = CreateCompatibleDC(nullptr);
            if (!barBmp || !barDC) { FreeBarDib(); return; }
            barOld = SelectObject(barDC, barBmp);
            barBgW = bw;
            barBgH = bh;
        }
        bool hc = IsHighContrast();
        bool useCover = !hc && hasCover && origCover;
        {
            GP::Bitmap bmp(bw, bh, bw * 4, PixelFormat32bppPARGB,
                           reinterpret_cast<BYTE*>(barBits));
            GP::Graphics g(&bmp);
            if (hc) {
                GP::SolidBrush fill(ToColor(GetSysColor(COLOR_BTNFACE)));
                g.FillRectangle(&fill, 0.0f, 0.0f, (GP::REAL)bw, (GP::REAL)bh);
            } else if (useCover) {
                // 先铺不透明底色, 再画同封面居中等比裁切
                GP::SolidBrush base(GP::Color(255, 14, 16, 22));
                g.FillRectangle(&base, 0.0f, 0.0f, (GP::REAL)bw, (GP::REAL)bh);
                g.SetInterpolationMode(GP::InterpolationModeHighQualityBicubic);
                g.SetPixelOffsetMode(GP::PixelOffsetModeHalf);
                int sw = origCover->GetWidth(), sh = origCover->GetHeight();
                float scale = std::max((float)bw / std::max(1, sw), (float)bh / std::max(1, sh));
                float dw = sw * scale, dh = sh * scale;
                float dx = (bw - dw) * 0.5f, dy = (bh - dh) * 0.5f;
                g.DrawImage(origCover.get(), GP::RectF(dx, dy, dw, dh));
            } else {
                GP::LinearGradientBrush grad(
                    GP::PointF(0, 0), GP::PointF(0, (GP::REAL)bh),
                    GP::Color(255, 54, 60, 78), GP::Color(255, 32, 36, 48));
                g.FillRectangle(&grad, 0.0f, 0.0f, (GP::REAL)bw, (GP::REAL)bh);
            }
        }
        if (useCover) {
            // 毛玻璃: 对封面做两次盒式模糊, 再叠加比主体区域更浅的暗色遮罩与轻微乳白提亮
            int radius = std::clamp(bh / 7, 8, 20);
            BoxBlurArgb256(barBits, bw, bh, radius);
            BoxBlurArgb256(barBits, bw, bh, std::max(6, radius * 2 / 3));
        }
        {
            GP::Bitmap bmp(bw, bh, bw * 4, PixelFormat32bppPARGB,
                           reinterpret_cast<BYTE*>(barBits));
            GP::Graphics g(&bmp);
            if (useCover) {
                GP::SolidBrush overlay(GP::Color(104, 8, 10, 16));
                g.FillRectangle(&overlay, 0.0f, 0.0f, (GP::REAL)bw, (GP::REAL)bh);
                GP::SolidBrush frost(GP::Color(16, 245, 248, 255));
                g.FillRectangle(&frost, 0.0f, 0.0f, (GP::REAL)bw, (GP::REAL)bh);
            }
            if (!hc) {
                GP::Pen divider(GP::Color(42, 255, 255, 255), 1.0f);
                g.DrawLine(&divider, 0.0f, 0.5f, (GP::REAL)bw, 0.5f);
            }
        }
    }

    void DrawCenterCover(GP::Graphics& g, float cx, float cy, float radius) {
        if (!hasCover || !origCover) {
            // 默认唱片中心图案: 蓝色渐变圆 + 音符
            GP::LinearGradientBrush grad(
                GP::PointF(cx - radius, cy - radius), GP::PointF(cx + radius, cy + radius),
                GP::Color(255, 34, 94, 226), GP::Color(255, 12, 48, 140));
            g.FillEllipse(&grad, cx - radius, cy - radius, radius * 2, radius * 2);
            RecordTiming::Scope fontTime(RecordTiming::symbol);
            GP::FontFamily sym(L"Segoe UI Symbol");
            GP::Font font(&sym, radius * 1.05f, GP::FontStyleRegular, GP::UnitPixel);
            GP::StringFormat fmt;
            fmt.SetAlignment(GP::StringAlignmentCenter);
            fmt.SetLineAlignment(GP::StringAlignmentCenter);
            GP::SolidBrush white(GP::Color(235, 255, 255, 255));
            g.DrawString(L"♫", -1, &font, GP::RectF(cx - radius, cy - radius * 1.05f,
                                                   radius * 2, radius * 2),
                         &fmt, &white);
            return;
        }
        int sw = origCover->GetWidth(), sh = origCover->GetHeight();
        int size = std::min(sw, sh);
        int isz = std::max(1, (int)std::ceil(radius * 2.0f));
        GP::Bitmap scaled(isz, isz, PixelFormat32bppPARGB);
        if (scaled.GetLastStatus() != GP::Ok) return;
        {
            GP::Graphics sg(&scaled);
            sg.SetInterpolationMode(GP::InterpolationModeHighQualityBicubic);
            sg.SetPixelOffsetMode(GP::PixelOffsetModeHighQuality);
            sg.DrawImage(origCover.get(), GP::Rect(0, 0, isz, isz),
                         (sw - size) / 2, (sh - size) / 2, size, size, GP::UnitPixel);
        }
        GP::GraphicsState st = g.Save();
        g.TranslateTransform(cx - radius, cy - radius);
        GP::TextureBrush brush(&scaled, GP::WrapModeClamp);
        g.FillEllipse(&brush, 0.0f, 0.0f, radius * 2, radius * 2);
        g.Restore(st);
    }

    void BuildRecord(int targetSize) {
        RecordTiming::Scope stageTime(RecordTiming::record);
        recordDirty = false;
        if (!EnsureGdiplus()) { centerPixels.clear(); centerSize = 0; return; }
        const int S = std::clamp(targetSize, 32, 512);
        centerPixels.assign((size_t)S * S * 4, 0);
        {
            GP::Bitmap bmp(S, S, S * 4, PixelFormat32bppPARGB,
                           reinterpret_cast<BYTE*>(centerPixels.data()));
            GP::Graphics g(&bmp);
            g.Clear(GP::Color(0, 0, 0, 0));
            g.SetSmoothingMode(GP::SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(GP::PixelOffsetModeHighQuality);
            g.SetInterpolationMode(GP::InterpolationModeHighQualityBicubic);
            float cx = S * 0.5f, cy = S * 0.5f;
            float R = std::max(4.0f, S * 0.5f - 1.5f);
            DrawCenterCover(g, cx, cy, R);
            GP::Pen labelRing(GP::Color(210, 205, 212, 224), std::max(1.5f, S * 0.018f));
            g.DrawEllipse(&labelRing, cx - R, cy - R, R * 2, R * 2);
            // 中心轴孔
            float holeR = std::max(3.0f, S * 0.045f);
            GP::SolidBrush hole(GP::Color(255, 8, 10, 14));
            g.FillEllipse(&hole, cx - holeR, cy - holeR, holeR * 2, holeR * 2);
            GP::Pen holeRing(GP::Color(200, 215, 220, 232), std::max(1.0f, S * 0.013f));
            g.DrawEllipse(&holeRing, cx - holeR, cy - holeR, holeR * 2, holeR * 2);
        }
        centerSize = S;
    }

    // 手写双线性旋转并预乘 alpha 混合到 frame DIB: 避免 GDI+ 每帧旋转 DrawImage 的高开销
    void BlitRotatedCenter(BYTE* dstBits, int dstW, int dstH) {
        if (!dstBits || centerSize <= 0 || centerPixels.empty() || recR <= 0.0f) return;
        const int S = centerSize;
        const double rad = recordAngle * 3.14159265358979323846 / 180.0;
        const float cs = (float)std::cos(rad);
        const float sn = (float)std::sin(rad);
        const float half = S * 0.5f;
        const float srcHalf = S * 0.5f - 0.5f;
        int x0 = std::max(0, (int)std::floor(recCx - half - 1));
        int x1 = std::min(dstW - 1, (int)std::ceil(recCx + half + 1));
        int y0 = std::max(0, (int)std::floor(recCy - half - 1));
        int y1 = std::min(dstH - 1, (int)std::ceil(recCy + half + 1));
        const float lim = half - 0.5f;
        const float lim2 = lim * lim;
        const unsigned char* src = centerPixels.data();
        for (int y = y0; y <= y1; ++y) {
            float dy = (y + 0.5f) - recCy;
            BYTE* drow = dstBits + (size_t)y * dstW * 4;
            for (int x = x0; x <= x1; ++x) {
                float dx = (x + 0.5f) - recCx;
                if (dx * dx + dy * dy > lim2) continue;
                float u = dx * cs + dy * sn + srcHalf;
                float v = -dx * sn + dy * cs + srcHalf;
                int iu = (int)std::floor(u), iv = (int)std::floor(v);
                if (iu < 0 || iv < 0 || iu >= S - 1 || iv >= S - 1) continue;
                float fu = u - iu, fv = v - iv;
                const unsigned char* p00 = src + ((size_t)iv * S + iu) * 4;
                const unsigned char* p10 = p00 + 4;
                const unsigned char* p01 = p00 + (size_t)S * 4;
                const unsigned char* p11 = p01 + 4;
                float w00 = (1 - fu) * (1 - fv), w10 = fu * (1 - fv);
                float w01 = (1 - fu) * fv, w11 = fu * fv;
                float b = p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11;
                float g = p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11;
                float r = p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11;
                float a = p00[3] * w00 + p10[3] * w10 + p01[3] * w01 + p11[3] * w11;
                if (a < 0.5f) continue;
                BYTE* d = drow + (size_t)x * 4;
                float inv = (255.0f - a) / 255.0f;
                int ob = (int)(b + d[0] * inv + 0.5f);
                int og = (int)(g + d[1] * inv + 0.5f);
                int orr = (int)(r + d[2] * inv + 0.5f);
                d[0] = (BYTE)std::min(255, ob);
                d[1] = (BYTE)std::min(255, og);
                d[2] = (BYTE)std::min(255, orr);
                d[3] = 255;
            }
        }
    }

    // 固定不动的黑胶盘体 (圆形对称): 阴影、外圈、沟槽、反光与唱针共用静态层缓存
    void DrawVinylDisc(GP::Graphics& g) {
        if (recR <= 0.0f) return;
        float cx = recCx, cy = recCy, R = recR;
        GP::SolidBrush shadow(GP::Color(80, 0, 0, 0));
        g.FillEllipse(&shadow, cx - R - 3, cy - R + 4, (R + 3) * 2, (R + 3) * 2);
        GP::SolidBrush vinyl(GP::Color(255, 17, 19, 25));
        g.FillEllipse(&vinyl, cx - R, cy - R, R * 2, R * 2);
        // 同心纹路 (唱片沟槽)
        for (int i = 0; i < 18; ++i) {
            float rr = R * (0.42f + 0.031f * i);
            if (rr >= R - 2) break;
            BYTE a = (i % 3 == 0) ? 34 : 20;
            GP::Pen pen(GP::Color(a, 255, 255, 255), std::max(1.0f, R * 0.003f));
            g.DrawEllipse(&pen, cx - rr, cy - rr, rr * 2, rr * 2);
        }
        // 固定光源反光
        GP::LinearGradientBrush sheen(
            GP::PointF(cx - R * 0.8f, cy - R * 0.8f), GP::PointF(cx + R * 0.8f, cy + R * 0.8f),
            GP::Color(34, 255, 255, 255), GP::Color(0, 255, 255, 255));
        g.FillEllipse(&sheen, cx - R * 0.96f, cy - R * 0.96f, R * 1.92f, R * 1.92f);
        GP::Pen rim(GP::Color(150, 130, 138, 154), std::max(2.0f, R * 0.015f));
        g.DrawEllipse(&rim, cx - R, cy - R, R * 2, R * 2);
    }

    // ========================================================
    // Static layer drawing
    // ========================================================
    // Borrow the graphics DC only for text. Keep the original GDI+ path on failure.
    bool DrawButtonText(GP::Graphics& g, RECT rect, const wchar_t* label,
                        COLORREF color, RecordTiming::TextTimer& detail) {
        HFONT font = CreateFontW(-px(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 ANTIALIASED_QUALITY, DEFAULT_PITCH, UiFontFamily());
        detail.Finish(RecordTiming::Part::Font);
        if (!font) return false;
        bool drawn = false;
        if (HDC dc = g.GetHDC()) {
            const int saved = SaveDC(dc);
            if (saved) {
                if (SelectObject(dc, font) && SetBkMode(dc, TRANSPARENT) &&
                    SetTextColor(dc, color) != CLR_INVALID) {
                    detail.Finish(RecordTiming::Part::Format);
                    drawn = DrawTextW(dc, label, -1, &rect,
                                      DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX) > 0;
                    detail.Finish(RecordTiming::Part::Draw);
                }
                RestoreDC(dc, saved);
            }
            g.ReleaseHDC(dc);
        }
        DeleteObject(font);
        return drawn;
    }

    void DrawPillButton(GP::Graphics& g, const RECT& rect, const wchar_t* label,
                        RecordTiming::TextTarget button, bool pressed, bool hover, bool hc) {
        float x = (float)rect.left, y = (float)rect.top;
        float w = (float)(rect.right - rect.left);
        float h = (float)(rect.bottom - rect.top);
        GP::GraphicsPath path;
        AddRoundRect(path, x, y, w, h, h * 0.5f);
        GP::Color fill = hc ? ToColor(GetSysColor(pressed ? COLOR_HIGHLIGHT : COLOR_BTNFACE))
                            : (pressed ? GP::Color(205, 52, 62, 82)
                                       : (hover ? GP::Color(185, 38, 45, 60)
                                                : GP::Color(128, 0, 0, 0)));
        GP::Color border = hc ? ToColor(GetSysColor(COLOR_WINDOWTEXT))
                              : (hover ? GP::Color(180, 255, 255, 255)
                                       : GP::Color(80, 255, 255, 255));
        GP::SolidBrush brush(fill);
        g.FillPath(&brush, &path);
        GP::Pen pen(border, 1.0f);
        g.DrawPath(&pen, &path);
        RecordTiming::Scope fontTime(RecordTiming::font);
        RecordTiming::TextTimer detail(button);
        const COLORREF color = hc ? GetSysColor(pressed ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT)
                                  : RGB(245, 248, 255);
        if (RecordTiming::GdiButtons() && DrawButtonText(g, rect, label, color, detail)) {
            detail.MarkGdi();
            return;
        }
        GP::FontFamily family(UiFontFamily());
        detail.Finish(RecordTiming::Part::Family);
        GP::Font font(&family, (float)px(14), GP::FontStyleRegular, GP::UnitPixel);
        detail.Finish(RecordTiming::Part::Font);
        GP::StringFormat fmt;
        fmt.SetAlignment(GP::StringAlignmentCenter);
        fmt.SetLineAlignment(GP::StringAlignmentCenter);
        detail.Finish(RecordTiming::Part::Format);
        GP::SolidBrush text(hc ? ToColor(GetSysColor(pressed ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT))
                               : GP::Color(255, 245, 248, 255));
        detail.Finish(RecordTiming::Part::Brush);
        g.DrawString(label, -1, &font, GP::RectF(x, y, w, h), &fmt, &text);
        detail.Finish(RecordTiming::Part::Draw);
    }

    void DrawBackButton(GP::Graphics& g, bool hc) {
        DrawPillButton(g, backRect, L"← 返回", RecordTiming::TextTarget::Back, backPressed, hoverBack, hc);
    }

    void UpdateTips(bool add) {
        if (!tips) return;
        static const wchar_t* labels[] = {L"歌词延后 0.25 秒", L"重置歌词时间偏移", L"歌词提前 0.25 秒"};
        for (int i = 0; i < 3; ++i) {
            TOOLINFOW tool{sizeof(tool)};
            tool.hwnd = hwnd;
            tool.uFlags = TTF_SUBCLASS;
            tool.uId = 101 + i;
            tool.rect = HasClock() ? cells[i] : RECT{};
            tool.lpszText = const_cast<wchar_t*>(labels[i]);
            SendMessageW(tips, add ? TTM_ADDTOOLW : TTM_NEWTOOLRECTW, 0, (LPARAM)&tool);
        }
    }

    bool Enabled(int i) const {
        return i == 1 || (i == 0 && offset > -LyricOffset::limit) ||
               (i == 2 && offset < LyricOffset::limit);
    }
    int Cell(POINT pt) const {
        if (HasClock())
            for (int i = 0; i < 3; ++i)
                if (Enabled(i) && PtInRect(&cells[i], pt)) return i;
        return -1;
    }

    void DrawOffset(HDC dc, RECT dirty) {
        RECT intersection;
        if (!HasClock() || !IntersectRect(&intersection, &dirty, &offsetRect)) return;
        GP::Graphics g(dc);
        g.SetSmoothingMode(GP::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(GP::TextRenderingHintAntiAliasGridFit);
        bool hc = IsHighContrast();
        for (int i = 0; i < 3; ++i) {
            RECT r = cells[i];
            float w = float(r.right-r.left), h = float(r.bottom-r.top);
            float x = r.left + w/2, y = r.top + h/2;
            if (hotCell == i && Enabled(i)) {
                GP::GraphicsPath shape;
                AddRoundRect(shape, r.left, r.top, w, h, px(5));
                GP::SolidBrush bg(GP::Color(downCell == i ? 46 : 26,255,255,255));
                g.FillPath(&bg, &shape);
            }
            if (i == 1) {
                GP::FontFamily family(UiFontFamily());
                GP::Font font(&family, (float)px(13), GP::FontStyleRegular, GP::UnitPixel);
                GP::StringFormat fmt;
                fmt.SetAlignment(GP::StringAlignmentCenter);
                fmt.SetLineAlignment(GP::StringAlignmentCenter);
                fmt.SetFormatFlags(GP::StringFormatFlagsNoWrap);
                GP::SolidBrush ink(ToColor(hc ? GetSysColor(COLOR_WINDOWTEXT) :
                    offset ? Theme::Current().accent : RGB(180,191,208)));
                auto label = LyricOffset::Label(offset);
                g.DrawString(label.c_str(), -1, &font, GP::RectF(r.left,r.top,w,h), &fmt, &ink);
            } else {
                GP::Pen pen(hc ? ToColor(GetSysColor(Enabled(i) ? COLOR_WINDOWTEXT : COLOR_GRAYTEXT))
                               : GP::Color(Enabled(i) ? 240 : 82,236,242,252), px(16)*0.1f);
                pen.SetStartCap(GP::LineCapRound);
                pen.SetEndCap(GP::LineCapRound);
                float dir = i == 0 ? -1.f : 1.f;
                float tip = x + dir * px(7);
                g.DrawLine(&pen, x-dir*px(7), y, tip, y);
                g.DrawLine(&pen, tip, y, tip-dir*px(5), y-px(5));
                g.DrawLine(&pen, tip, y, tip-dir*px(5), y+px(5));
            }
        }
    }

    int HitLine(POINT pt) {
        if (!HasClock() || lyricsDirty || !staticDC || !PtInRect(&lyricsRect, pt)) return -1;
        float left = LyricTextLeft(), w = LyricTextWidth();
        if (pt.x < left || pt.x >= left + w) return -1;
        for (int i = 0; i < (int)units.size(); ++i) {
            const auto& u = units[i];
            float top = std::round(lyricsRect.top + u.top - scroll);
            if (pt.y < top) break;
            if (pt.y >= top + u.height) continue;
            bool translation = pt.y >= top + u.mainH + px(5);
            if (translation) top += u.mainH + px(5);
            float height = translation ? u.transH : u.mainH;
            auto& text = translation ? u.translation : u.text;
            if (text.empty() || pt.y >= top + height) return -1;
            // Use the same wrapping and weight as DrawLyrics, excluding trailing whitespace.
            GP::Graphics g(staticDC);
            GP::StringFormat fmt;
            LyricLayout::Configure(g, fmt);
            GP::CharacterRange range(0, (INT)text.size());
            fmt.SetMeasurableCharacterRanges(1, &range);
            GP::FontFamily family(UiFontFamily());
            GP::Font font(&family, (float)px(translation ? (fullLayout ? 15 : 14) : (fullLayout ? 22 : 20)),
                !translation && i == currentUnit ? GP::FontStyleBold : GP::FontStyleRegular, GP::UnitPixel);
            GP::Region region;
            if (g.MeasureCharacterRanges(text.c_str(), (INT)text.size(), &font,
                GP::RectF(left, top, w, height), &fmt, 1, &region) != GP::Ok) return -1;
            return region.IsVisible((INT)pt.x, (INT)pt.y, &g) ? i : -1;
        }
        return -1;
    }

    void Hover(int cell, int line) {
        if (hotCell != cell) {
            hotCell = cell;
            InvalidateRect(hwnd, &offsetRect, FALSE);
        }
        if (hotLine != line) {
            hotLine = line;
            InvalidateLyrics();
        }
    }

    void DrawTranslateButton(GP::Graphics& g, bool hc) {
        DrawPillButton(g, transRect,
                       showTranslation ? L"隐藏歌词译文" : L"显示歌词译文",
                       RecordTiming::TextTarget::Translate, transPressed, hoverTrans, hc);
    }

    static bool PaintHeading(GP::Graphics& g, bool hc, UiDpi px, RECT titleRect, RECT artistRect,
                             const std::wstring& trackTitle, const std::wstring& trackArtist, bool hasSong) {
        RecordTiming::Scope stageTime(RecordTiming::title);
        if (titleRect.right <= titleRect.left) return false;
        RecordTiming::TextTimer detail(RecordTiming::TextTarget::Heading);
        GP::FontFamily family(UiFontFamily());
        detail.Finish(RecordTiming::Part::Family);
        GP::Font titleFont(&family, (float)px(28), GP::FontStyleBold, GP::UnitPixel);
        GP::Font artistFont(&family, (float)px(15), GP::FontStyleRegular, GP::UnitPixel);
        detail.Finish(RecordTiming::Part::Font);
        GP::StringFormat fmt;
        fmt.SetAlignment(GP::StringAlignmentNear);
        fmt.SetLineAlignment(GP::StringAlignmentCenter);
        fmt.SetTrimming(GP::StringTrimmingEllipsisCharacter);
        fmt.SetFormatFlags(GP::StringFormatFlagsNoWrap);

        std::wstring title = trackTitle;
        if (title.empty()) title = hasSong ? L"" : L"就绪";
        detail.Finish(RecordTiming::Part::Format);
        std::wstring artist = trackArtist;
        GP::SolidBrush titleBrush(hc ? ToColor(GetSysColor(COLOR_WINDOWTEXT))
                                     : GP::Color(255, 246, 249, 255));
        GP::SolidBrush artistBrush(hc ? ToColor(GetSysColor(COLOR_WINDOWTEXT))
                                     : GP::Color(255, 180, 191, 208));
        detail.Finish(RecordTiming::Part::Brush);
        const auto titleStatus = g.DrawString(title.c_str(), (INT)title.size(), &titleFont,
                     GP::RectF((float)titleRect.left, (float)titleRect.top,
                               (float)(titleRect.right - titleRect.left),
                               (float)(titleRect.bottom - titleRect.top)),
                     &fmt, &titleBrush);
        detail.FinishHeading(false);
        const auto artistStatus = g.DrawString(artist.c_str(), (INT)artist.size(), &artistFont,
                     GP::RectF((float)artistRect.left, (float)artistRect.top,
                               (float)(artistRect.right - artistRect.left),
                               (float)(artistRect.bottom - artistRect.top)),
                     &fmt, &artistBrush);
        detail.FinishHeading(true);
        return (title.empty() || titleStatus == GP::Ok) && (artist.empty() || artistStatus == GP::Ok);
    }

    void DrawTitleAndArtist(GP::Graphics& g, bool hc) {
        PaintHeading(g, hc, px, titleRect, artistRect, trackTitle, trackArtist, hasSong);
    }

    void DrawLyrics(GP::Graphics& g, bool hc) {
        RecordTiming::Scope stageTime(RecordTiming::lyricDraw);
        if (width <= 0 || height <= 0) return;
        if (lyricsDirty) RelayoutLyrics();
        GP::GraphicsState saved = g.Save();
        g.SetClip(GP::RectF((GP::REAL)lyricsRect.left, (GP::REAL)lyricsRect.top,
                            (GP::REAL)(lyricsRect.right - lyricsRect.left),
                            (GP::REAL)(lyricsRect.bottom - lyricsRect.top)));
        GP::FontFamily family(UiFontFamily());
        int mainPx = px(fullLayout ? 22 : 20);
        int transPx = px(fullLayout ? 15 : 14);
        GP::Font mainFont(&family, (GP::REAL)mainPx, GP::FontStyleRegular, GP::UnitPixel);
        GP::Font activeFont(&family, (GP::REAL)mainPx, GP::FontStyleBold, GP::UnitPixel);
        GP::Font transFont(&family, (GP::REAL)transPx, GP::FontStyleRegular, GP::UnitPixel);
        GP::StringFormat fmt;
        LyricLayout::Configure(g, fmt);

        if (units.empty()) {
            GP::Font emptyFont(&family, (float)px(18), GP::FontStyleRegular, GP::UnitPixel);
            GP::StringFormat center;
            center.SetAlignment(GP::StringAlignmentCenter);
            center.SetLineAlignment(GP::StringAlignmentCenter);
            GP::SolidBrush dim(hc ? ToColor(GetSysColor(COLOR_WINDOWTEXT))
                                  : GP::Color(210, 160, 170, 188));
            g.DrawString(emptyText.c_str(), -1, &emptyFont,
                         GP::RectF((float)lyricsRect.left, (float)lyricsRect.top,
                                   (float)(lyricsRect.right - lyricsRect.left),
                                   (float)(lyricsRect.bottom - lyricsRect.top)),
                         &center, &dim);
            g.Restore(saved);
            return;
        }

        float textX = LyricTextLeft();
        float textW = LyricTextWidth();
        float viewTop = (float)lyricsRect.top;
        float viewBottom = (float)lyricsRect.bottom;
        for (int i = 0; i < (int)units.size(); ++i) {
            const Unit& u = units[i];
            float y = std::round(viewTop + u.top - scroll);
            if (y + u.height < viewTop - 8.0f) continue;
            if (y > viewBottom + 8.0f) break;
            bool active = synced && i == currentUnit;
            if (active && !hc) {
                GP::SolidBrush glow(GP::Color(26, 255, 255, 255));
                g.FillRectangle(&glow, (GP::REAL)lyricsRect.left + 2.0f, (GP::REAL)y + px(10) * 0.5f,
                                (GP::REAL)(lyricsRect.right - lyricsRect.left) - 4.0f,
                                u.height - px(10));
                GP::SolidBrush accent(ToColor(accentColor));
                g.FillRectangle(&accent, (GP::REAL)lyricsRect.left + 2.0f, (GP::REAL)y + px(8),
                                3.0f, std::max(8.0f, u.height - px(22)));
            }
            std::wstring shown = u.text.empty() ? L"···" : u.text;
            GP::SolidBrush mainBrush(
                hc ? ToColor(GetSysColor(active ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT))
                   : (active || i == hotLine ? GP::Color(255, 250, 252, 255) : GP::Color(218, 176, 187, 204)));
            g.DrawString(shown.c_str(), (INT)shown.size(), active ? &activeFont : &mainFont,
                         GP::RectF(textX, y, textW, u.mainH), &fmt, &mainBrush);
            if (showTranslation && !u.translation.empty()) {
                float ty = y + u.mainH + px(5);
                GP::SolidBrush transBrush(
                    hc ? ToColor(GetSysColor(COLOR_WINDOWTEXT))
                       : (active || i == hotLine ? GP::Color(255, 214, 224, 240) : GP::Color(180, 138, 150, 168)));
                g.DrawString(u.translation.c_str(), (INT)u.translation.size(), &transFont,
                             GP::RectF(textX, ty, textW, u.transH), &fmt, &transBrush);
            }
        }

        // 细滚动条提示
        float maxScroll = MaxScroll();
        if (maxScroll > 0.5f) {
            float trackX = (float)lyricsRect.right - 5.0f;
            float trackTop = viewTop + 4.0f;
            float trackH = std::max(10.0f, (float)(lyricsRect.bottom - lyricsRect.top) - 8.0f);
            GP::SolidBrush track(GP::Color(60, 255, 255, 255));
            g.FillRectangle(&track, trackX, trackTop, 3.0f, trackH);
            float ratio = LyricViewportHeight() / std::max(1.0f, contentHeight);
            float thumbH = std::max(20.0f, trackH * ratio);
            float maxThumb = std::max(0.0f, trackH - thumbH);
            float thumbY = trackTop + (maxScroll > 0 ? (scroll / maxScroll) * maxThumb : 0.0f);
            GP::SolidBrush thumb(GP::Color(150, 255, 255, 255));
            g.FillRectangle(&thumb, trackX - 1.0f, thumbY, 5.0f, thumbH);
        }
        g.Restore(saved);
    }

    void InvalidateLyrics() {
        lyricPaintDirty = true;
        if (hwnd) InvalidateRect(hwnd, &lyricsRect, FALSE);
    }

    void CopyLyricBackdrop(bool restore) {
        GdiFlush();
        const int stride = lyricsRect.right - lyricsRect.left;
        auto* cached = lyricBackdrop.get();
        for (int y = lyricsRect.top; y < lyricsRect.bottom; ++y) {
            auto* row = static_cast<DWORD*>(staticBits) + size_t(y) * width + lyricsRect.left;
            if (restore) std::copy_n(cached, stride, row);
            else std::copy_n(row, stride, cached);
            cached += stride;
        }
    }

    void BuildStatic() {
        RecordTiming::Scope stageTime(RecordTiming::staticPage);
        bool hc = IsHighContrast();
        if (!EnsureGdiplus()) return;
        const bool lyricsOnly = !staticDirty;
        staticDirty = lyricPaintDirty = false;
        if (!lyricsOnly) lyricBackdrop.reset();
        const bool restore = lyricBackdrop && !hc && hasCover && !bgDirty;
        if (restore) CopyLyricBackdrop(true);
        GP::Graphics g(staticDC);
        // Keep the full background transform so gradients and covers stay aligned.
        if (lyricsOnly) {
            g.SetClip(GP::Rect(lyricsRect.left, lyricsRect.top,
                               lyricsRect.right - lyricsRect.left, lyricsRect.bottom - lyricsRect.top));
        }
        g.SetSmoothingMode(GP::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(GP::PixelOffsetModeHighQuality);
        g.SetInterpolationMode(GP::InterpolationModeHighQualityBicubic);
        g.SetTextRenderingHint(GP::TextRenderingHintAntiAliasGridFit);

        // 背景
        if (restore) {
            DrawLyrics(g, hc);
            return;
        }
        {
            RecordTiming::Scope background(RecordTiming::background);
            if (hc) {
                GP::SolidBrush bg(ToColor(GetSysColor(COLOR_WINDOW)));
                g.FillRectangle(&bg, 0.0f, 0.0f, (GP::REAL)width, (GP::REAL)height);
            } else if (hasCover) {
                // Transparent artwork and filtered bitmap edges must never blend
                // over a previous frame's text or decorations.
                GP::SolidBrush base(GP::Color(255, 18, 20, 27));
                g.FillRectangle(&base, 0, 0, width, height);
                if (bgDirty || !backgroundBmp) GenerateBackground();
                if (backgroundBmp) {
                    if (bgW > 0 && bgH > 0 && (bgW != width || bgH != height))
                        g.DrawImage(backgroundBmp.get(), GP::RectF(0, 0, (GP::REAL)width, (GP::REAL)height));
                    else
                        g.DrawImage(backgroundBmp.get(), 0, 0);
                }
            } else {
                GP::LinearGradientBrush bg(
                    GP::PointF(0, 0), GP::PointF(0, (GP::REAL)height),
                    GP::Color(255, 28, 32, 43), GP::Color(255, 11, 13, 18));
                g.FillRectangle(&bg, 0.0f, 0.0f, (GP::REAL)width, (GP::REAL)height);
            }
        }

        if (!lyricsOnly && !hc && hasCover && backgroundBmp && !resizeBgPending &&
            lyricsRect.right <= width &&
            lyricsRect.bottom <= height && lyricsRect.left >= 0 && lyricsRect.top >= 0 &&
            !IsRectEmpty(&lyricsRect)) {
            size_t pixels = size_t(lyricsRect.right - lyricsRect.left) *
                            (lyricsRect.bottom - lyricsRect.top);
            if (pixels <= 1600u * 1600u) {
                g.Flush(GP::FlushIntentionSync);
                lyricBackdrop.reset(new (std::nothrow) DWORD[pixels]);
                if (lyricBackdrop) {
                    CopyLyricBackdrop(false);
                    backgroundBmp.reset();
                }
            }
        }
        if (!lyricsOnly) {
            if (fullLayout && recR > 0.0f) {
                RecordTiming::Scope disc(RecordTiming::disc);
                DrawVinylDisc(g);
            }
            DrawBackButton(g, hc);
            DrawTranslateButton(g, hc);
            if (fullLayout) DrawTitleAndArtist(g, hc);
        }
        DrawLyrics(g, hc);
    }

    void DrawNeedle(GP::Graphics& g) {
        if (recR <= 0.0f) return;
        float R = recR;
        float cx = recCx, cy = recCy;
        float px = cx + 0.70f * R, py = cy - 0.90f * R;
        float arm = 0.60f * R;
        float ang = (float)needleAngle;
        float tx = px + arm * std::cos(ang);
        float ty = py + arm * std::sin(ang);

        // 唱针落下程度: 1=落在唱片上, 0=抬起停在外侧
        double range = std::fabs(kNeedleDown - kNeedleUp);
        double downFactor = range > 1e-6 ? 1.0 - std::min(1.0, std::fabs(needleAngle - kNeedleDown) / range) : 1.0;

        float width = std::max(3.0f, R * 0.026f);
        // 投影: 落下时更明显
        {
            GP::Pen shadowPen(GP::Color((BYTE)(35 + 55 * downFactor), 0, 0, 0), width + 1.0f);
            shadowPen.SetStartCap(GP::LineCapRound);
            shadowPen.SetEndCap(GP::LineCapRound);
            float ox = 5.0f + 4.0f * (float)downFactor;
            float oy = 6.0f + 6.0f * (float)downFactor;
            g.DrawLine(&shadowPen, px + ox, py + oy, tx + ox, ty + oy);
        }
        // 唱臂
        {
            GP::Pen outline(GP::Color(235, 16, 19, 26), width + 2.0f);
            outline.SetStartCap(GP::LineCapRound);
            outline.SetEndCap(GP::LineCapRound);
            g.DrawLine(&outline, px, py, tx, ty);
            GP::Pen metal(GP::Color(255, 198, 205, 218), width);
            metal.SetStartCap(GP::LineCapRound);
            metal.SetEndCap(GP::LineCapRound);
            g.DrawLine(&metal, px, py, tx, ty);
        }
        // 唱头
        {
            float hx = px + arm * 0.86f * std::cos(ang);
            float hy = py + arm * 0.86f * std::sin(ang);
            GP::Pen head(GP::Color(255, 238, 242, 250), width * 1.9f);
            head.SetStartCap(GP::LineCapRound);
            head.SetEndCap(GP::LineCapRound);
            g.DrawLine(&head, hx, hy, tx, ty);
            GP::SolidBrush tip(GP::Color(255, 240, 243, 250));
            g.FillEllipse(&tip, tx - width * 0.8f, ty - width * 0.8f, width * 1.6f, width * 1.6f);
        }
        // 支点底座
        {
            float br = std::max(10.0f, R * 0.085f);
            GP::SolidBrush base(GP::Color(255, 45, 50, 62));
            g.FillEllipse(&base, px - br, py - br, br * 2, br * 2);
            GP::Pen ring(GP::Color(220, 170, 178, 196), 2.5f);
            g.DrawEllipse(&ring, px - br, py - br, br * 2, br * 2);
            GP::SolidBrush center(GP::Color(255, 150, 158, 176));
            g.FillEllipse(&center, px - br * 0.34f, py - br * 0.34f, br * 0.68f, br * 0.68f);
        }
    }

    void Paint(HDC hdc, const RECT& paintRc) {
        RecordTiming::Scope stageTime(RecordTiming::paint);
        PaintBase(hdc, paintRc);
        DrawOffset(hdc, paintRc);
    }

    void PaintBase(HDC hdc, const RECT& paintRc) {
        if (width <= 0 || height <= 0) return;
        EnsureBuffers();
        if (!staticDC || !frameDC) return;
        if (staticDirty || lyricPaintDirty) BuildStatic();
        RECT dirty = paintRc;
        RECT client{0, 0, width, height};
        IntersectRect(&dirty, &dirty, &client);
        if (IsRectEmpty(&dirty)) return;

        int h = dirty.bottom - dirty.top;
        const int split = fullLayout ? std::max((int)dirty.left, frameW) : (int)dirty.left;
        if (dirty.right > split) {
            BitBlt(hdc, split, dirty.top, dirty.right - split, h, staticDC, split, dirty.top, SRCCOPY);
            dirty.right = split;
        }
        int w = dirty.right - dirty.left;
        if (w <= 0 || h <= 0) return;
        BitBlt(frameDC, dirty.left, dirty.top, w, h, staticDC, dirty.left, dirty.top, SRCCOPY);

        if (fullLayout && recR > 0.0f) {
            int want = recordTargetSize > 0 ? recordTargetSize : 32;
            if (recordDirty || centerSize != want)
                BuildRecord(want);
            BlitRotatedCenter(reinterpret_cast<BYTE*>(frameBits), frameW, height);
            if (EnsureGdiplus()) {
                GP::Bitmap surface(frameW, height, frameW * 4, PixelFormat32bppPARGB,
                                   reinterpret_cast<BYTE*>(frameBits));
                GP::Graphics gf(&surface);
                gf.SetClip(GP::RectF((GP::REAL)dirty.left, (GP::REAL)dirty.top,
                                     (GP::REAL)w, (GP::REAL)h));
                gf.SetPixelOffsetMode(GP::PixelOffsetModeHalf);
                gf.SetCompositingQuality(GP::CompositingQualityHighSpeed);
                gf.SetInterpolationMode(GP::InterpolationModeBilinear);
                gf.SetSmoothingMode(GP::SmoothingModeAntiAlias);
                // 外圈旋转高光弧, 让封面图案对称时也能看出唱片在转
                gf.TranslateTransform(recCx, recCy);
                gf.RotateTransform((GP::REAL)recordAngle);
                float ar = recR * 0.80f;
                GP::Pen arcPen(GP::Color(70, 255, 255, 255), std::max(2.0f, recR * 0.016f));
                arcPen.SetStartCap(GP::LineCapRound);
                arcPen.SetEndCap(GP::LineCapRound);
                gf.DrawArc(&arcPen, -ar, -ar, ar * 2, ar * 2, 0.0f, 16.0f);
                gf.ResetTransform();
                DrawNeedle(gf);
            }
        }
        BitBlt(hdc, dirty.left, dirty.top, w, h, frameDC, dirty.left, dirty.top, SRCCOPY);
    }

    // ========================================================
    // Interaction helpers
    // ========================================================
    bool HitRecord(POINT pt) const {
        if (!fullLayout || recR <= 0.0f) return false;
        float dx = (float)pt.x - recCx;
        float dy = (float)pt.y - recCy;
        return dx * dx + dy * dy <= recR * recR;
    }

    void PauseFollow() {
        if (!synced) return;
        followPaused = true;
        followPausedUntil = GetTickCount64() + kFollowPauseMs;
        EnsureTimer();
    }

    void ManualScrollTo(float position) {
        const float next = std::clamp(position, 0.0f, MaxScroll());
        if (synced) PauseFollow();
        if (next == scroll && !scrollAnimating) return;
        scroll = next;
        scrollTarget = scroll;
        scrollAnimating = false;
        // Apply every input delta, but publish at most once per animation tick.
        scrollPending = true;
        EnsureTimer();
        if (!timerOn) {
            scrollPending = false;
            InvalidateLyrics();
        }
    }

    // ========================================================
    // Public state setters
    // ========================================================
    void UpdateSizeFromWindow() {
        if (!hwnd) return;
        RECT rc{};
        GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        if (w == width && h == height) return;
        width = w;
        height = h;
        barBgDirty = true;
        if (width <= 0 || height <= 0) return;
        RecalcLayout();
        staticDirty = true;
        if (backgroundBmp || lyricBackdrop) {
            int bw = 1, bh = 1;
            BackgroundTargetSize(bw, bh);
            if (bw != bgW || bh != bgH) {
                resizeBgPending = true;
                resizeBgDeadline = GetTickCount64() + 180;
            }
        }
        EnsureTimer();
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_NCDESTROY:
                DestroyResources();
                destroyed = true;
                return DefWindowProcW(hwnd, msg, wp, lp);
            case WM_DESTROY:
                DestroyResources();
                hwnd = nullptr;
                return 0;
            case WM_ERASEBKGND:
                return 1;
            case WM_SIZE:
                UpdateSizeFromWindow();
                return 0;
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC dc = BeginPaint(hwnd, &ps);
                Paint(dc, ps.rcPaint);
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_TIMER:
                if (wp == kAnimTimer) { OnTimerTick(); return 0; }
                break;
            case WM_KEYDOWN:
                if (wp == VK_ESCAPE) {
                    if (listener) listener->OnNowPlayingBack();
                    return 0;
                }
                break;
            case WM_SETCURSOR:
                if (LOWORD(lp) == HTCLIENT) {
                    POINT pt{};
                    GetCursorPos(&pt);
                    ScreenToClient(hwnd, &pt);
                    if (Cell(pt) >= 0 || HitLine(pt) >= 0 || PtInRect(&backRect, pt) || PtInRect(&transRect, pt) || HitRecord(pt)) {
                        SetCursor(LoadCursorW(nullptr, IDC_HAND));
                        return TRUE;
                    }
                    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                    return TRUE;
                }
                break;
            case WM_MOUSEMOVE: {
                POINT pt{(short)LOWORD(lp), (short)HIWORD(lp)};
                if (!trackingMouse) {
                    TRACKMOUSEEVENT tm{sizeof(tm), TME_LEAVE, hwnd, 0};
                    TrackMouseEvent(&tm);
                    trackingMouse = true;
                }
                Hover(Cell(pt), draggingLyrics ? -1 : HitLine(pt));
                bool hb = PtInRect(&backRect, pt) != FALSE;
                if (hb != hoverBack) {
                    hoverBack = hb;
                    staticDirty = true;
                    InvalidateRect(hwnd, &backRect, FALSE);
                }
                bool ht = PtInRect(&transRect, pt) != FALSE;
                if (ht != hoverTrans) {
                    hoverTrans = ht;
                    staticDirty = true;
                    InvalidateRect(hwnd, &transRect, FALSE);
                }
                if (draggingLyrics) {
                    int dy = pt.y - dragStart.y;
                    if (!dragMoved && (std::abs(dy) > px(4) || std::abs(pt.x-dragStart.x) > px(4)))
                        dragMoved = true;
                    if (dragMoved) {
                        ManualScrollTo(dragStartScroll - (float)dy);
                    }
                }
                return 0;
            }
            case WM_MOUSELEAVE:
                Hover(-1, -1);
                trackingMouse = false;
                if (hoverBack) {
                    hoverBack = false;
                    staticDirty = true;
                    InvalidateRect(hwnd, &backRect, FALSE);
                }
                if (hoverTrans) {
                    hoverTrans = false;
                    staticDirty = true;
                    InvalidateRect(hwnd, &transRect, FALSE);
                }
                return 0;
            case WM_LBUTTONDBLCLK:
                // Treat fast arrow clicks as two steps. Other existing buttons
                // keep their single-click behavior.
                if (!PtInRect(&lyricsRect, POINT{(short)LOWORD(lp), (short)HIWORD(lp)}) &&
                    Cell(POINT{(short)LOWORD(lp), (short)HIWORD(lp)}) < 0) return 0;
                [[fallthrough]];
            case WM_LBUTTONDOWN: {
                POINT pt{(short)LOWORD(lp), (short)HIWORD(lp)};
                SetFocus(hwnd);
                int cell = Cell(pt);
                if (cell >= 0) {
                    firstClick = -1;
                    downCell = hotCell = cell;
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, &offsetRect, FALSE);
                    return 0;
                }
                int line = HitLine(pt);
                if (msg == WM_LBUTTONDBLCLK && line >= 0 && firstClick == line && !dragMoved) {
                    firstClick = -1;
                    if (listener) listener->OnLyricSeek(units[line].rawStart);
                    return 0;
                }
                firstClick = line;
                if (PtInRect(&backRect, pt)) {
                    backPressed = true;
                    SetCapture(hwnd);
                    staticDirty = true;
                    InvalidateRect(hwnd, &backRect, FALSE);
                    return 0;
                }
                if (PtInRect(&transRect, pt)) {
                    transPressed = true;
                    SetCapture(hwnd);
                    staticDirty = true;
                    InvalidateRect(hwnd, &transRect, FALSE);
                    return 0;
                }
                if (HitRecord(pt)) {
                    recordPressed = true;
                    SetCapture(hwnd);
                    return 0;
                }
                if (PtInRect(&lyricsRect, pt)) {
                    draggingLyrics = true;
                    dragMoved = false;
                    dragStart = pt;
                    dragStartScroll = scroll;
                    SetCapture(hwnd);
                    return 0;
                }
                return 0;
            }
            case WM_LBUTTONUP: {
                POINT pt{(short)LOWORD(lp), (short)HIWORD(lp)};
                if (downCell >= 0) {
                    int cell = downCell;
                    downCell = -1;
                    ReleaseCapture();
                    InvalidateRect(hwnd, &offsetRect, FALSE);
                    if (cell == Cell(pt) && listener) listener->OnLyricOffset(cell - 1);
                    return 0;
                }
                bool wasBack = backPressed;
                bool wasTrans = transPressed;
                bool wasRecord = recordPressed;
                bool wasDrag = draggingLyrics;
                backPressed = false;
                transPressed = false;
                recordPressed = false;
                draggingLyrics = false;
                // ReleaseCapture 会同步触发 WM_CAPTURECHANGED, 先保存按下状态
                if (GetCapture() == hwnd) ReleaseCapture();
                if (wasBack) {
                    staticDirty = true;
                    InvalidateRect(hwnd, &backRect, FALSE);
                    bool inside = PtInRect(&backRect, pt) != FALSE;
                    if (inside && listener) listener->OnNowPlayingBack();
                    return 0;
                }
                if (wasTrans) {
                    staticDirty = true;
                    InvalidateRect(hwnd, &transRect, FALSE);
                    bool inside = PtInRect(&transRect, pt) != FALSE;
                    if (inside && listener) listener->OnNowPlayingToggleTranslation();
                    return 0;
                }
                if (wasRecord) {
                    bool inside = HitRecord(pt);
                    if (inside && listener) listener->OnNowPlayingTogglePlayback();
                    return 0;
                }
                if (wasDrag) {
                    return 0;
                }
                return 0;
            }
            case WM_CAPTURECHANGED:
                if (downCell >= 0) {
                    downCell = -1;
                    InvalidateRect(hwnd, &offsetRect, FALSE);
                }
                backPressed = false;
                transPressed = false;
                recordPressed = false;
                draggingLyrics = false;
                return 0;
            case WM_MOUSEWHEEL: {
                POINT pt{(short)LOWORD(lp), (short)HIWORD(lp)};
                ScreenToClient(hwnd, &pt);
                if (PtInRect(&lyricsRect, pt)) {
                    int delta = GET_WHEEL_DELTA_WPARAM(wp);
                    Hover(-1, -1);
                    firstClick = -1;
                    ManualScrollTo(scroll - (delta / (float)WHEEL_DELTA) * 54.0f);
                    return 0;
                }
                if (parent) return SendMessageW(parent, WM_MOUSEWHEEL, wp, lp);
                return 0;
            }
            default:
                break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
};

// ========================================================
// NowPlayingView implementation
// ========================================================
NowPlayingView::WarmRequest NowPlayingView::SnapshotHeading(int dpi, int width) const {
    if (!m_impl || !m_impl->hasSong) return {};
    UiDpi scale(dpi);
    const int logical = scale.logical(width);
    // Same horizontal bounds as the full page: disc, gap, heading, translation button.
    const int left = std::max(300, int(logical * 0.46f)) + 16;
    const int right = logical - 24 - 128 - 16;
    return {m_impl->trackTitle, m_impl->trackArtist, dpi, scale(right) - scale(left)};
}

// Only immutable copies cross threads. Never share a Graphics or Font with the UI.
bool NowPlayingView::WarmText(const WarmRequest& request) {
    if (!EnsureGdiplus()) return false;
    UiDpi scale(request.dpi);
    const int width = std::clamp(request.width, scale(128), 2048);
    GP::Bitmap bitmap(width, scale(108), PixelFormat32bppPARGB);
    if (bitmap.GetLastStatus() != GP::Ok) return false;
    GP::Graphics graphics(&bitmap);
    graphics.SetTextRenderingHint(GP::TextRenderingHintAntiAliasGridFit);
    GP::FontFamily family(UiFontFamily());
    GP::Font font(&family, float(scale(14)), GP::FontStyleRegular, GP::UnitPixel);
    GP::SolidBrush ink(GP::Color(255, 245, 248, 255));
    GP::StringFormat fmt;
    fmt.SetAlignment(GP::StringAlignmentCenter);
    fmt.SetLineAlignment(GP::StringAlignmentCenter);
    if (graphics.DrawString(L"← 返回", -1, &font,
            GP::RectF(0, 0, float(scale(92)), float(scale(34))), &fmt, &ink) != GP::Ok)
        return false;
    const RECT title{0, scale(38), width, scale(76)};
    const RECT artist{0, scale(78), width, scale(104)};
    return Impl::PaintHeading(graphics, false, scale, title, artist, request.title, request.artist, true);
}

NowPlayingView::NowPlayingView() : m_impl(std::make_unique<Impl>()) {}
NowPlayingView::~NowPlayingView() { Destroy(); }

bool NowPlayingView::Create(HWND parent, HINSTANCE hInst) {
    if (m_hwnd) return true;
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
            Impl* impl = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (msg == WM_NCCREATE) {
                auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
                impl = reinterpret_cast<Impl*>(cs->lpCreateParams);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(impl));
                if (impl) impl->hwnd = hwnd;
            }
            if (impl) return impl->HandleMessage(msg, wp, lp);
            return DefWindowProcW(hwnd, msg, wp, lp);
        };
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kClassName;
        if (!RegisterClassExW(&wc)) return false;
        registered = true;
    }
    m_impl->parent = parent;
    m_impl->hInst = hInst;
    m_impl->hostVisible = parent ? (IsWindowVisible(parent) && !IsIconic(parent)) : true;
    m_hwnd = CreateWindowExW(0, kClassName, L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | WS_TABSTOP,
                             0, 0, 0, 0, parent, nullptr, hInst, m_impl.get());
    if (!m_hwnd) return false;
    m_impl->hwnd = m_hwnd;
    EnsureGdiplus();
    return true;
}

void NowPlayingView::Destroy() {
    if (m_hwnd) {
        HWND h = m_hwnd;
        m_hwnd = nullptr;
        if (IsWindow(h)) DestroyWindow(h);
    }
    if (m_impl) m_impl->hwnd = nullptr;
}

void NowPlayingView::SetListener(NowPlayingViewListener* listener) {
    if (m_impl) m_impl->listener = listener;
}

void NowPlayingView::Layout(int x, int y, int w, int h, bool fullLayout, int barHeight) {
    if (!m_hwnd) return;
    if (barHeight != m_impl->barHeight) {
        m_impl->barHeight = barHeight;
        m_impl->barBgDirty = true;
    }
    bool fullChanged = m_impl->fullLayout != fullLayout ||
                       m_impl->px.value != UiDpi::For(m_hwnd).value;
    m_impl->fullLayout = fullLayout;
    SetWindowPos(m_hwnd, nullptr, x, y, std::max(0, w), std::max(0, h),
                 SWP_NOZORDER | SWP_NOACTIVATE);
    m_impl->UpdateSizeFromWindow();
    if (fullChanged) {
        if (!fullLayout || !m_impl->viewVisible || !m_impl->hostVisible)
            m_impl->needleAngle = m_impl->needleTarget;
        m_impl->lastTick = GetTickCount64();
        m_impl->RecalcLayout();
        m_impl->staticDirty = true;
        m_impl->EnsureTimer();
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void NowPlayingView::SetPageActive(bool visible) {
    if (!m_hwnd) return;
    if (m_impl->viewVisible == visible) return;
    m_impl->viewVisible = visible;
    if (visible) {
        m_impl->UpdateSizeFromWindow();
        m_impl->RecalcLayout();
        m_impl->lastTick = GetTickCount64();
        m_impl->needleAngle = m_impl->needleTarget;
        if (m_impl->synced && m_impl->currentUnit >= 0) {
            m_impl->scrollTarget = m_impl->ComputeScrollTarget(m_impl->currentUnit);
            m_impl->scroll = m_impl->scrollTarget;
            m_impl->scrollAnimating = false;
        }
        m_impl->lyricsDirty = true;
        m_impl->staticDirty = true;
        // Warm the normal buffers while the library still covers the client.
        m_impl->EnsureBuffers();
        if (m_impl->staticDC && m_impl->frameDC) {
            m_impl->BuildStatic();
            if (m_impl->barBgDirty || !m_impl->barDC) m_impl->GenerateBarBackground();
            if (m_impl->fullLayout && m_impl->recordTargetSize > 0 && m_impl->recordDirty)
                m_impl->BuildRecord(m_impl->recordTargetSize);
        }
        InvalidateRect(m_hwnd, nullptr, FALSE);
        m_impl->EnsureTimer();
    } else {
        m_impl->hotLine = m_impl->firstClick = m_impl->hotCell = m_impl->downCell = -1;
        m_impl->StopTimer();
        m_impl->FreeBuffers();
        m_impl->FreeBarDib();
    }
}

bool NowPlayingView::Visible() const { return m_hwnd && m_impl && m_impl->viewVisible; }

void NowPlayingView::SetTrack(const std::wstring& path, const std::wstring& title,
                              const std::wstring& artist, bool hasSong) {
    if (!m_impl) return;
    bool pathChanged = path != m_impl->trackPath;
    bool changed = pathChanged || title != m_impl->trackTitle || artist != m_impl->trackArtist ||
                   hasSong != m_impl->hasSong;
    if (!changed) return;
    if (pathChanged) {
        m_impl->firstClick = m_impl->hotLine = m_impl->downCell = -1;
        m_impl->recordAngle = 0.0;
        m_impl->jumpToCurrent = true;
        m_impl->followPaused = false;
        m_impl->scrollAnimating = false;
        m_impl->scroll = 0.0f;
        m_impl->scrollTarget = 0.0f;
    }
    m_impl->trackPath = path;
    m_impl->trackTitle = title;
    m_impl->trackArtist = artist;
    m_impl->hasSong = hasSong;
    m_impl->staticDirty = true;
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

void NowPlayingView::SetCoverArt(HBITMAP art) {
    if (!m_impl) return;
    m_impl->FreeImages();
    if (art && EnsureGdiplus()) {
        GP::Bitmap src(art, nullptr);
        if (src.GetLastStatus() == GP::Ok && src.GetWidth() > 0 && src.GetHeight() > 0) {
            int sw = src.GetWidth(), sh = src.GetHeight();
            int mx = std::max(sw, sh);
            if (mx > 1024) {
                double s = 1024.0 / mx;
                int nw = std::max(1, (int)std::lround(sw * s));
                int nh = std::max(1, (int)std::lround(sh * s));
                auto scaled = std::make_unique<GP::Bitmap>(nw, nh, PixelFormat32bppPARGB);
                if (scaled->GetLastStatus() == GP::Ok) {
                    GP::Graphics g(scaled.get());
                    g.SetInterpolationMode(GP::InterpolationModeHighQualityBicubic);
                    g.SetPixelOffsetMode(GP::PixelOffsetModeHighQuality);
                    g.DrawImage(&src, 0, 0, nw, nh);
                    m_impl->origCover = std::move(scaled);
                }
            } else {
                auto copy = std::make_unique<GP::Bitmap>(sw, sh, PixelFormat32bppPARGB);
                if (copy->GetLastStatus() == GP::Ok) {
                    GP::Graphics g(copy.get());
                    g.SetInterpolationMode(GP::InterpolationModeHighQualityBicubic);
                    g.DrawImage(&src, 0, 0, sw, sh);
                    m_impl->origCover = std::move(copy);
                }
            }
            m_impl->hasCover = m_impl->origCover != nullptr;
        }
    }
    m_impl->recordDirty = true;
    m_impl->bgDirty = true;
    m_impl->barBgDirty = true;
    m_impl->resizingBgReset();
    m_impl->staticDirty = true;
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

void NowPlayingView::SetAccent(COLORREF accent) {
    if (!m_impl || m_impl->accentColor == accent) return;
    m_impl->accentColor = accent;
    m_impl->staticDirty = true;
    if (m_impl->hwnd) InvalidateRect(m_impl->hwnd, nullptr, FALSE);
}

void NowPlayingView::SetPlaybackState(bool rotating) {
    if (!m_impl) return;
    if (m_impl->rotating == rotating) return;
    m_impl->rotating = rotating;
    m_impl->EnsureTimer();
    double target = rotating ? kNeedleDown : kNeedleUp;
    if (m_impl->needleTarget != target) {
        m_impl->needleTarget = target;
        if (!m_impl->viewVisible || !m_impl->hostVisible || !m_impl->fullLayout) {
            m_impl->needleAngle = target;
        } else {
            m_impl->lastTick = GetTickCount64();
            m_impl->EnsureTimer();
            if (m_impl->hwnd) InvalidateRect(m_impl->hwnd, &m_impl->animRect, FALSE);
        }
    }
    if (m_impl->hwnd) InvalidateRect(m_impl->hwnd, &m_impl->animRect, FALSE);
}

void NowPlayingView::SetLyrics(const std::vector<LyricLine>& lines, bool synced,
                               int currentIndex, const std::wstring& emptyText,
                               bool showTranslation) {
    if (!m_impl) return;
    bool contentChanged = synced != m_impl->synced ||
                          showTranslation != m_impl->showTranslation ||
                          emptyText != m_impl->emptyText ||
                          lines.size() != m_impl->rawLines.size();
    if (!contentChanged) {
        for (size_t i = 0; i < lines.size(); ++i) {
            if (lines[i].timeMs != m_impl->rawLines[i].timeMs ||
                lines[i].text != m_impl->rawLines[i].text) {
                contentChanged = true;
                break;
            }
        }
    }
    bool showChanged = showTranslation != m_impl->showTranslation;
    m_impl->rawLines = lines;
    m_impl->synced = synced;
    m_impl->showTranslation = showTranslation;
    m_impl->emptyText = emptyText;
    if (contentChanged || showChanged) {
        m_impl->hotLine = m_impl->firstClick = m_impl->hotCell = m_impl->downCell = -1;
        m_impl->RebuildUnits();
        m_impl->currentRawIndex = synced ? currentIndex : -1;
        m_impl->currentUnit = m_impl->UnitForRawIndex(m_impl->currentRawIndex);
        m_impl->jumpToCurrent = true;
        m_impl->followPaused = false;
        m_impl->scrollAnimating = false;
        m_impl->lyricsDirty = true;
        m_impl->RecalcLayout();
        m_impl->staticDirty = true;
        m_impl->EnsureTimer();
        if (m_impl->hwnd) {
            InvalidateRect(m_hwnd, &m_impl->offsetRect, FALSE);
            if (m_impl->fullLayout) {
                RECT r = m_impl->lyricsRect;
                InvalidateRect(m_impl->hwnd, &r, FALSE);
                if (showChanged) InvalidateRect(m_impl->hwnd, &m_impl->transRect, FALSE);
            } else {
                InvalidateRect(m_impl->hwnd, nullptr, FALSE);
            }
        }
    } else {
        SetCurrentLyric(synced ? currentIndex : -1);
    }
}

void NowPlayingView::SetTips(HWND tips) {
    m_impl->tips = tips;
    m_impl->UpdateTips(true);
}
void NowPlayingView::SetOffset(int ms) {
    if (ms == m_impl->offset) return;
    m_impl->offset = ms;
    if (m_hwnd) InvalidateRect(m_hwnd, &m_impl->offsetRect, FALSE);
}
void NowPlayingView::ResumeFollow() {
    m_impl->followPaused = m_impl->scrollPending = m_impl->scrollAnimating = false;
    m_impl->scroll = m_impl->scrollTarget = m_impl->ComputeScrollTarget(m_impl->currentUnit);
    m_impl->InvalidateLyrics();
}
void NowPlayingView::SetCurrentLyric(int currentIndex) {
    if (!m_impl) return;
    if (!m_impl->synced) currentIndex = -1;
    if (m_impl->currentRawIndex == currentIndex) return;
    m_impl->currentRawIndex = currentIndex;
    int unit = m_impl->UnitForRawIndex(currentIndex);
    bool unitChanged = unit != m_impl->currentUnit;
    m_impl->currentUnit = unit;
    // Both weights are already measured. Scrolling only invalidates painting.
    if (m_impl->synced && !m_impl->followPaused) {
        float target = m_impl->ComputeScrollTarget(unit);
        if (unitChanged) {
            if (m_impl->jumpToCurrent) {
                m_impl->scrollTarget = target;
                m_impl->scroll = target;
                m_impl->scrollAnimating = false;
                m_impl->jumpToCurrent = false;
            } else {
                m_impl->scrollTarget = target;
                m_impl->scrollAnimating = std::fabs(target - m_impl->scroll) > 0.4f;
                m_impl->EnsureTimer();
            }
        }
    }
    if (unitChanged) m_impl->InvalidateLyrics();
}

void NowPlayingView::OnHostVisibilityChanged(bool visible) {
    if (!m_impl) return;
    if (m_impl->hostVisible == visible) return;
    m_impl->hostVisible = visible;
    if (visible) {
        m_impl->lastTick = GetTickCount64();
        if (m_impl->fullLayout) m_impl->needleAngle = m_impl->needleTarget;
        if (m_impl->viewVisible && m_impl->hwnd) InvalidateRect(m_impl->hwnd, nullptr, FALSE);
        m_impl->EnsureTimer();
    } else {
        m_impl->StopTimer();
    }
}

bool NowPlayingView::FillBarBackground(HDC dc, int dstX, int dstY, int srcX, int srcY, int w, int h) {
    if (!m_impl || !dc || w <= 0 || h <= 0) return false;
    if (!EnsureGdiplus()) return false;
    if (!m_impl->barDC || m_impl->barBgW != m_impl->width || m_impl->barBgH != m_impl->barHeight ||
        m_impl->barBgDirty) {
        m_impl->GenerateBarBackground();
    }
    if (!m_impl->barDC) return false;
    int sx = srcX, sy = srcY, dx = dstX, dy = dstY, ww = w, hh = h;
    if (sx < 0) { dx -= sx; ww += sx; sx = 0; }
    if (sy < 0) { dy -= sy; hh += sy; sy = 0; }
    if (sx + ww > m_impl->barBgW) ww = m_impl->barBgW - sx;
    if (sy + hh > m_impl->barBgH) hh = m_impl->barBgH - sy;
    if (ww <= 0 || hh <= 0) return false;
    return BitBlt(dc, dx, dy, ww, hh, m_impl->barDC, sx, sy, SRCCOPY) != FALSE;
}
