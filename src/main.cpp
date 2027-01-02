// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include "UiDpi.h"
#include <windows.h>
#include <commctrl.h>
#include <windowsx.h>   // GET_X_LPARAM / GET_Y_LPARAM
#include "AppInfo.h"
#include "Version.h"
#include "audio/OtherAudio.h"


#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <cmath>
#include <ctime>
#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include <array>
#include <utility>

#include "Resource.h"
#include "AudioEngine.h"
#include "MetadataParser.h"
#include "ArtworkLoader.h"
#include "PlaylistManager.h"
#include "SongImport.h"
#include "ListeningHistory.h"
#include "AnnualReport.h"
#include "LyricsController.h"
#include "DurationCache.h"
#include "Settings.h"
#include "TrayIcon.h"
#include "Dialogs.h"
#include "Hotkey.h"
#include "TextFile.h"
#include "Logger.h"
#include "ResourceMonitor.h"
#include "RecordTiming.h"
#include <thread>
#include <atomic>
#include "PathUtil.h"
#include "StateStore.h"
#include "PlaybackController.h"
#include "SleepTimer.h"
#include "SleepMenu.h"
#include "TrayController.h"
#include "DurationScanService.h"
#include "PlaylistView.h"
#include "NowPlayingView.h"
#include "PlaylistSidebar.h"
#include "Theme.h"
#include "Wallpaper.h"
#include "WallpaperEffects.h"
#include "WallpaperCrop.h"
#include "DialogUi.h"
#include "DialogHost.h"
#include "SettingsWindow.h"
#include "PlaylistActions.h"
#include "TimeFormat.h"
#include "Marquee.h"
#include <chrono>
#include <set>
#include <gdiplus.h>

namespace {
    const wchar_t CLASS_NAME[]  = L"MusicPlayerClass";
    const wchar_t WINDOW_TITLE[] = L"MusicPlayer  ·  v" APP_VERSION_STRING_W;
    constexpr int MIN_W = 680;
    constexpr int MIN_H = 400;
    constexpr int SEEK_RES = 10000;

    bool IsHighContrastActive() {
        HIGHCONTRASTW hc{sizeof(hc)};
        return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) &&
               (hc.dwFlags & HCF_HIGHCONTRASTON);
    }

    HICON LoadScaledAppIcon(HINSTANCE hInst, int logicalPx) {
        int px = UiDpi::For()(logicalPx);
        if (px < 1) px = 1;
        return (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
                                 px, px, LR_DEFAULTCOLOR);
    }

    bool EnsureMainGdiplus() {
        static ULONG_PTR token = 0;
        static bool tried = false;
        if (!tried) {
            tried = true;
            Gdiplus::GdiplusStartupInput input;
            Gdiplus::GdiplusStartup(&token, &input, nullptr);
        }
        return token != 0;
    }

    void FillCircleAntiAliased(HDC dc, const RECT& rc, COLORREF color) {
        if (!EnsureMainGdiplus()) {
            int saved = SaveDC(dc);
            SelectObject(dc, GetStockObject(NULL_PEN));
            SelectObject(dc, GetStockObject(DC_BRUSH));
            SetDCBrushColor(dc, color);
            Ellipse(dc, rc.left, rc.top, rc.right, rc.bottom);
            RestoreDC(dc, saved);
            return;
        }
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        Gdiplus::SolidBrush brush(Gdiplus::Color(255, GetRValue(color), GetGValue(color), GetBValue(color)));
        const Gdiplus::REAL w = (Gdiplus::REAL)(rc.right - rc.left);
        const Gdiplus::REAL h = (Gdiplus::REAL)(rc.bottom - rc.top);
        g.FillEllipse(&brush, (Gdiplus::REAL)rc.left, (Gdiplus::REAL)rc.top, w, h);
    }

    // 抗锯齿圆角矩形 (底栏进度条/音量条轨道)
    void FillRoundRectAA(HDC dc, float x, float y, float w, float h, COLORREF color) {
        if (w <= 0.0f || h <= 0.0f) return;
        const float r = std::min(w, h) * 0.5f;
        if (!EnsureMainGdiplus()) {
            int saved = SaveDC(dc);
            SelectObject(dc, GetStockObject(NULL_PEN));
            SelectObject(dc, GetStockObject(DC_BRUSH));
            SetDCBrushColor(dc, color);
            RoundRect(dc, (int)std::lround(x), (int)std::lround(y),
                      (int)std::lround(x + w), (int)std::lround(y + h),
                      (int)std::lround(r * 2), (int)std::lround(r * 2));
            RestoreDC(dc, saved);
            return;
        }
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        Gdiplus::GraphicsPath path;
        path.AddArc(x, y, r * 2, r * 2, 180, 90);
        path.AddArc(x + w - r * 2, y, r * 2, r * 2, 270, 90);
        path.AddArc(x + w - r * 2, y + h - r * 2, r * 2, r * 2, 0, 90);
        path.AddArc(x, y + h - r * 2, r * 2, r * 2, 90, 90);
        path.CloseFigure();
        Gdiplus::SolidBrush brush(Gdiplus::Color(255, GetRValue(color), GetGValue(color), GetBValue(color)));
        g.FillPath(&brush, &path);
    }

    // 抗锯齿圆形 (底栏滑块端点)
    void FillCircleAA(HDC dc, float cx, float cy, float radius, COLORREF color) {
        if (radius <= 0.0f) return;
        if (!EnsureMainGdiplus()) {
            int saved = SaveDC(dc);
            SelectObject(dc, GetStockObject(NULL_PEN));
            SelectObject(dc, GetStockObject(DC_BRUSH));
            SetDCBrushColor(dc, color);
            Ellipse(dc, (int)std::lround(cx - radius), (int)std::lround(cy - radius),
                    (int)std::lround(cx + radius), (int)std::lround(cy + radius));
            RestoreDC(dc, saved);
            return;
        }
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        Gdiplus::SolidBrush brush(Gdiplus::Color(255, GetRValue(color), GetGValue(color), GetBValue(color)));
        g.FillEllipse(&brush, cx - radius, cy - radius, radius * 2, radius * 2);
    }

    // 将专辑封面缩放为正方形并抗锯齿裁剪为圆形, 失败时回退到纯色圆底
    bool FillCoverArtAntiAliased(HDC dc, const RECT& rc, HBITMAP art) {
        if (!art || !EnsureMainGdiplus()) return false;
        Gdiplus::Bitmap src(art, nullptr);
        if (src.GetLastStatus() != Gdiplus::Ok) return false;
        const int sw = src.GetWidth(), sh = src.GetHeight();
        const int w = rc.right - rc.left, h = rc.bottom - rc.top;
        if (sw <= 0 || sh <= 0 || w <= 0 || h <= 0) return false;
        const int size = std::min(sw, sh);
        Gdiplus::Bitmap scaled(w, h, PixelFormat32bppPARGB);
        if (scaled.GetLastStatus() != Gdiplus::Ok) return false;
        Gdiplus::Graphics sg(&scaled);
        sg.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        sg.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        sg.DrawImage(&src, Gdiplus::Rect(0, 0, w, h),
                     (sw - size) / 2, (sh - size) / 2, size, size, Gdiplus::UnitPixel);
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.TranslateTransform((Gdiplus::REAL)rc.left, (Gdiplus::REAL)rc.top);
        Gdiplus::TextureBrush brush(&scaled, Gdiplus::WrapModeClamp);
        g.FillEllipse(&brush, 0.0f, 0.0f, (Gdiplus::REAL)w, (Gdiplus::REAL)h);
        return true;
    }

    // 明确的双竖线暂停图标 (与底栏播放按钮共用), 不依赖容易与罗马数字混淆的字符
    void DrawPauseBars(HDC dc, const RECT& rc, COLORREF color, int barW, int barH, int gap) {
        const int total = barW * 2 + gap;
        const int x = rc.left + ((rc.right - rc.left) - total) / 2;
        const int y = rc.top + ((rc.bottom - rc.top) - barH) / 2;
        HBRUSH brush = CreateSolidBrush(color);
        RECT left{x, y, x + barW, y + barH};
        RECT right{x + barW + gap, y, x + total, y + barH};
        FillRect(dc, &left, brush);
        FillRect(dc, &right, brush);
        DeleteObject(brush);
    }
}

// MainWindow
class MainWindow : public PlaybackListener,
                   public PlaylistViewListener,
                   public DurationScanListener,
                   public NowPlayingViewListener {
public:
    MainWindow()
        : m_hwnd(NULL), m_hInst(NULL)
        , m_searchEdit(NULL)
        , m_btnPrev(NULL), m_btnPlay(NULL), m_btnNext(NULL), m_btnMode(NULL), m_btnLocate(NULL)
        , m_btnRestart(NULL)
        , m_btnMute(NULL)
        , m_btnLyrics(NULL)
        , m_trackSeek(NULL), m_sliderVol(NULL), m_staticVolPct(NULL)
        , m_staticTime(NULL), m_staticSong(NULL), m_staticArtist(NULL)
        , m_playback(m_audio)
        , m_playlistView(m_playlist)
        , m_lastVol(80)
        , m_userDraggingSeek(false)

        , m_listening(false), m_listenStartWall(0), m_saveTick(0)
        , m_durationScan(m_playlist, m_durationCache, &AudioEngine::ProbeDuration)

    {
        InitDefaultHotkeys();
    }

    bool Create(HINSTANCE hInst, int nCmdShow, ResourceMonitor::Clock::time_point launch) {
        m_launch = launch;
        m_hInst = hInst;

        WNDCLASSEXW wc = {};
        wc.cbSize        = sizeof(wc);
        wc.style         = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc   = StaticWndProc;
        wc.hInstance     = hInst;
        wc.hIcon         = LoadScaledAppIcon(hInst, 32);
        wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszClassName = CLASS_NAME;
        wc.hIconSm       = LoadScaledAppIcon(hInst, 16);

        if (!RegisterClassExW(&wc)) return false;

        RECT rc = m_px.rect({0, 0, 1100, 684});
        AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);

        m_hwnd = CreateWindowExW(0, CLASS_NAME, WINDOW_TITLE,
            WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
            CW_USEDEFAULT, CW_USEDEFAULT,
            rc.right - rc.left, rc.bottom - rc.top,
            NULL, NULL, hInst, this);

        if (!m_hwnd) return false;

        CenterWindow();
        ShowWindow(m_hwnd, nCmdShow);
        UpdateWindow(m_hwnd);
        RecordTiming::Lifecycle(L"window_ready", LaunchMs());
        if (m_firstPaintMs >= 0) RecordTiming::Lifecycle(L"first_paint", m_firstPaintMs);
        m_windowReady = true;
        if (RecordTiming::WarmEnabled() && m_nowPlaying.Hwnd() &&
            !SetTimer(m_hwnd, TIMER_ID_FONT_WARMUP, 15000, nullptr))
            RecordTiming::Lifecycle(L"warm_timer_failed", LaunchMs());
        return true;
    }

private:
    // ---- Controls ----
    HWND m_hwnd;
    HINSTANCE m_hInst;
    HWND m_searchEdit;
    HWND m_btnPrev, m_btnPlay, m_btnNext, m_btnMode, m_btnLocate, m_btnRestart;
    HWND m_btnMute;
    HWND m_btnLyrics;
    HWND m_trackSeek, m_sliderVol, m_staticVolPct;
    HWND m_staticTime, m_staticSong, m_staticArtist;


    // ---- State ----
    AudioEngine      m_audio;
    PlaylistManager m_playlist, m_library;
    UserPlaylistStore m_store{DataFile(L"user_playlists")};
    PlaylistId m_source = LibraryId;
    std::map<PlaylistId, std::pair<int,bool>> m_sortBySource;
    PlaybackController m_playback;
    PlaylistView       m_playlistView;
    int              m_lastVol;   // volume restored on unmute
    bool             m_userDraggingSeek;
    bool m_cancelSeek=false;

    // ---- Settings / Tray ----
    Settings m_settings;
    StateStore m_stateStore;
    TrayController m_tray;

    // ---- Theme / wallpaper ----
    Theme::Prefs m_appliedPrefs;
    Theme::Prefs m_runtimePrefs;
    Theme::Palette m_palette;
    bool m_themeReady = false;
    int m_listLeft = 0, m_listTop = 0, m_sidebarWidth = 0;
    bool m_systemDark = false;
    bool m_hc = false;
    std::wstring m_previewSourceAbs;
    Wallpaper::Renderer m_wallpaper;

    // ---- Desktop lyrics ----
    LyricsController m_lyricsCtl;

    // ---- Hotkeys ----
    HotkeyBinding m_hotkeys[7];
    int m_hotkeyCount;

    // ---- Menu handles (for nested submenus) ----
    SettingsWindow m_preferences;
    ULONGLONG m_muteUntil = 0;
    HMENU m_playSubMenu;
    SleepTimer m_sleep;
    HMENU m_speedSubMenu;

    // ---- Listening history ----
    ListeningHistory m_history;
    ReportCoverage m_reportCoverage;
    bool m_listening;
    std::chrono::steady_clock::time_point m_listenStart;
    time_t m_listenStartWall;
    int m_saveTick;

    // ---- Play count tracking ----
    PlayHistory m_plays;

    // ---- Duration cache & progressive scan ----
    DurationCache m_durationCache;
    DurationScanService m_durationScan;

    // ---- Undo remove ----
    PlaylistActions m_actions;

    UiDpi m_px = UiDpi::For();
    HFONT m_hFont{}, m_titleFont{}, m_iconFont{};
    HWND m_heading{}, m_count{}, m_find{}, m_nav{}, m_gear{}, m_more{}, m_cover{}, m_endTime{}, m_empty{};
    HWND m_tips{};
    std::wstring m_staticTimeText = L"00:00";
    std::wstring m_endTimeText;
    std::wstring m_headingText;
    std::wstring m_countText;
    std::wstring m_modeTipText;
    struct MarqueeLine {
        HWND hwnd{};
        MainWindow* owner{};
        std::wstring text;
        COLORREF color{RGB(20,23,28)};
        int textWidth{};
        int viewWidth{};
        int x{};
        unsigned long long phaseMs{};
        bool overflow{};
        bool hovered{};
    };
    MarqueeLine m_marqueeTitle, m_marqueeArtist;
    bool m_marqueeTimerOn{};
    unsigned long long m_marqueeLastTick{};
    PlaylistSidebar m_sidebar;
    NowPlayingView m_nowPlaying;
    bool m_nowPlayingActive = false;
    bool m_desktopClock = false;
    HWND m_returnFocus = nullptr;
    ArtworkLoader m_artwork;
    HBITMAP m_art{};
    ResourceMonitor m_monitor;
    ResourceMonitor::Clock::time_point m_launch{};
    double m_firstPaintMs = -1;
    bool m_windowReady = false, m_warmClosed = false;
    ULONGLONG m_lastPlayerInput = 0;
    unsigned m_warmCount = 0;
    std::wstring m_warmTitle, m_warmArtist;
    std::atomic<bool> m_warmBusy{false};
    std::jthread m_fontWorker;

    double LaunchMs() const {
        return std::chrono::duration<double, std::milli>(ResourceMonitor::Clock::now() - m_launch).count();
    }
    void TryWarmText() {
        if (m_warmClosed || !RecordTiming::WarmEnabled()) return;
        if (GetTickCount64() - m_lastPlayerInput < 2000) return;
        if (m_warmBusy.load()) return;
        RECT client{};
        if (!GetClientRect(m_hwnd, &client) || client.right <= 0) return;
        auto request = m_nowPlaying.SnapshotHeading(m_px.value, client.right);
        if (request.title.empty() && request.artist.empty()) return;
        if (request.title == m_warmTitle && request.artist == m_warmArtist) return;
        const bool second = m_warmCount != 0;
        m_warmTitle = request.title;
        m_warmArtist = request.artist;
        if (++m_warmCount >= 2) {
            KillTimer(m_hwnd, TIMER_ID_FONT_WARMUP);
            m_warmClosed = true;
            m_warmTitle.clear();
            m_warmArtist.clear();
        }
        RecordTiming::Lifecycle(second ? L"track_warm_start" : L"warm_start", LaunchMs());
        m_warmBusy.store(true);
        try {
            m_fontWorker = std::jthread([busy = &m_warmBusy, request = std::move(request), second](std::stop_token stop) {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                const auto started = ResourceMonitor::Clock::now();
                bool ok = false;
                try {
                    if (!stop.stop_requested()) ok = NowPlayingView::WarmText(request);
                } catch (...) { /* optional warmup must not interrupt playback */ }
                const double ms = std::chrono::duration<double, std::milli>(
                    ResourceMonitor::Clock::now() - started).count();
                RecordTiming::Lifecycle(second ? (ok ? L"track_warm_done" : L"track_warm_failed")
                                               : (ok ? L"warm_done" : L"warm_failed"), ms);
                busy->store(false);
            });
        } catch (...) {
            m_warmBusy.store(false);
            RecordTiming::Lifecycle(L"warm_thread_failed", LaunchMs());
        }
    }

    void SampleResources(const wchar_t* event) {
        if (!m_monitor.Enabled()) return;
        m_monitor.Sample(event, Library().GetCount(),
                         PathUtil::HasExtension(m_playback.CurrentPath(), AudioFormats::M4A.data()),
                         m_nowPlayingActive, m_art);
    }
    HMENU m_mainMenu{};
    bool m_headingPending=false, m_searchOpen=false, m_openSide=false;
    int m_barTop = 0, m_barHeight = 0;
    bool m_lastPageActive = false;

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        MainWindow* win = (MainWindow*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
        if (msg == WM_NCCREATE) {
            CREATESTRUCT* cs = (CREATESTRUCT*)lp;
            win = (MainWindow*)cs->lpCreateParams;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)win);
        }
        if (win) {
            if (!win->m_hwnd) win->m_hwnd = hwnd;
            return win->HandleMessage(msg, wp, lp);
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    // 进度条/音量条共用子类过程: 点击轨道(非滑块)时立即跳到点击处, 而非默认的翻页行为;
    // 点在滑块上则交回默认处理, 保证拖拽功能不变。跳转后统一复用 OnHScroll,
    // 由它按控件分派到 seek / volume 各自的处理逻辑。
    static LRESULT CALLBACK TrackbarClickProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                          UINT_PTR id, DWORD_PTR refData) {
        auto host = reinterpret_cast<MainWindow*>(refData);
        if (msg==WM_NCDESTROY) {
            RemoveWindowSubclass(hwnd, &MainWindow::TrackbarClickProc, id);
            return DefSubclassProc(hwnd, msg, wp, lp);
        }
        if (msg==WM_ERASEBKGND) return 1;
        if (msg==WM_PAINT || msg==WM_PRINTCLIENT) {
            PAINTSTRUCT ps{};
            HDC winDc=msg==WM_PAINT ? BeginPaint(hwnd,&ps) : (HDC)wp;
            RECT rc{}, thumb{};
            GetClientRect(hwnd,&rc);
            // WM_PAINT 走内存双缓冲, 避免底栏背景与滑块分步绘制时闪屏
            HDC dc = winDc;
            HDC memDc = nullptr;
            HBITMAP memBmp = nullptr;
            HGDIOBJ oldBmp = nullptr;
            if (msg==WM_PAINT && rc.right>0 && rc.bottom>0) {
                memDc = CreateCompatibleDC(winDc);
                if (memDc) {
                    memBmp = CreateCompatibleBitmap(winDc, rc.right, rc.bottom);
                    if (memBmp) oldBmp = SelectObject(memDc, memBmp);
                    else { DeleteDC(memDc); memDc = nullptr; }
                }
                if (memDc) dc = memDc;
            }
            int old=SaveDC(dc);
            // BeginPaint 会把绘制限制在局部更新区域内, 取消裁剪后整条重绘,
            // 避免原生 TrackBar 拖动时局部失效留下的旧滑块或粗细参差的轨道。
            SelectClipRgn(dc,NULL);
            SendMessageW(hwnd,TBM_GETTHUMBRECT,0,(LPARAM)&thumb);
            int x=(thumb.left+thumb.right)/2, y=rc.bottom/2;
            if (rc.right>16) x=std::clamp(x,8,(int)rc.right-8);
            SelectObject(dc,GetStockObject(NULL_PEN));
            SelectObject(dc,GetStockObject(DC_BRUSH));
            const Theme::Palette& pal = host ? host->m_palette : Theme::Current();
            bool bgPainted = host && host->DrawBarBackground(dc,hwnd,rc.right,rc.bottom);
            if (!bgPainted) {
                SetDCBrushColor(dc,pal.barBg);
                FillRect(dc,&rc,(HBRUSH)GetStockObject(DC_BRUSH));
            }
            bool coverBar = host && host->m_nowPlayingActive;
            bool enabled=IsWindowEnabled(hwnd)!=FALSE;
            COLORREF accent=enabled ? pal.accent : pal.textDisabled;
            const float cy = (float)rc.bottom * 0.5f;
            if (rc.right>12) {
                const float trackL = 5.0f;
                const float trackR = (float)rc.right - 4.0f;
                const float trackH = 6.0f;
                const float trackY = cy - trackH * 0.5f;
                COLORREF trackColor = coverBar ? RGB(112,122,140) : pal.barTrack;
                FillRoundRectAA(dc, trackL, trackY, trackR - trackL, trackH, trackColor);
                int pos=(int)SendMessageW(hwnd,TBM_GETPOS,0,0);
                int minPos=(int)SendMessageW(hwnd,TBM_GETRANGEMIN,0,0);
                if (pos>minPos && x>5) {
                    float fillR = std::min(trackR, std::max(trackL + trackH, (float)x + 0.5f));
                    FillRoundRectAA(dc, trackL, trackY, fillR - trackL, trackH, accent);
                }
            }
            const float knobX = (float)x;
            FillCircleAA(dc, knobX, cy, 8.0f, accent);
            FillCircleAA(dc, knobX, cy, 5.0f,
                         coverBar ? RGB(255,255,255) : (enabled ? pal.surface : pal.barTrack));
            RestoreDC(dc,old);
            if (memDc) {
                BitBlt(winDc, 0, 0, rc.right, rc.bottom, memDc, 0, 0, SRCCOPY);
                SelectObject(memDc, oldBmp);
                DeleteObject(memBmp);
                DeleteDC(memDc);
            }
            if (msg==WM_PAINT) EndPaint(hwnd,&ps);
            return 0;
        }
        if (id==IDC_SLIDER_VOL && host) {
            if (msg==WM_MOUSEMOVE) {
                TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,hwnd,0};
                TrackMouseEvent(&track);
                host->VolumeHint();
            }
            if (msg==WM_MOUSELEAVE || msg==WM_CAPTURECHANGED)
                ShowWindow(host->m_staticVolPct,SW_HIDE);
        }
        if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            RECT thumb = {};
            SendMessageW(hwnd, TBM_GETTHUMBRECT, 0, (LPARAM)&thumb);
            if (!PtInRect(&thumb, pt)) {
                // 未抓滑块: 把点击横坐标换算成位置
                int min = (int)SendMessageW(hwnd, TBM_GETRANGEMIN, 0, 0);
                int max = (int)SendMessageW(hwnd, TBM_GETRANGEMAX, 0, 0);
                int cur = (int)SendMessageW(hwnd, TBM_GETPOS, 0, 0);

                // 实测滑块中心在两端的位置, 免去对轨道/滑块几何的假设
                RECT t = {};
                SendMessageW(hwnd, TBM_SETPOS, FALSE, min);
                SendMessageW(hwnd, TBM_GETTHUMBRECT, 0, (LPARAM)&t);
                int leftCenter = (t.left + t.right) / 2;
                SendMessageW(hwnd, TBM_SETPOS, FALSE, max);
                SendMessageW(hwnd, TBM_GETTHUMBRECT, 0, (LPARAM)&t);
                int rightCenter = (t.left + t.right) / 2;
                SendMessageW(hwnd, TBM_SETPOS, FALSE, cur);   // 还原
                if (rightCenter <= leftCenter) {              // 兜底: 退回轨道矩形
                    RECT ch = {};
                    SendMessageW(hwnd, TBM_GETCHANNELRECT, 0, (LPARAM)&ch);
                    leftCenter = ch.left;
                    rightCenter = ch.right;
                }

                int pos = cur;
                if (rightCenter > leftCenter) {
                    double ratio = (double)(pt.x - leftCenter) / (rightCenter - leftCenter);
                    if (ratio < 0.0) ratio = 0.0;
                    if (ratio > 1.0) ratio = 1.0;
                    pos = min + (int)(ratio * (max - min) + 0.5);
                }
                SendMessageW(hwnd, TBM_SETPOS, TRUE, pos);

                MainWindow* self = (MainWindow*)refData;
                if (self) {   // 复用 WM_HSCROLL 的跳转/设值逻辑
                    self->OnHScroll(MAKEWPARAM(TB_THUMBPOSITION, 0), (LPARAM)hwnd);
                }
                SetFocus(hwnd);
                InvalidateRect(hwnd,nullptr,FALSE);
                return 0;   // 吞掉默认翻页/捕获处理
            }
        }
        LRESULT result = DefSubclassProc(hwnd, msg, wp, lp);
        // 拖动、松开、捕获丢失、键盘调整后整条失效一次, 确保收尾重绘。
        // 普通划过/悬停不触发重绘: 鼠标移动本身不改变滑块位置, 反复刷新会产生频闪。
        if (msg==WM_LBUTTONDOWN || msg==WM_LBUTTONUP || msg==WM_LBUTTONDBLCLK ||
            msg==WM_CAPTURECHANGED || msg==WM_MOUSELEAVE ||
            msg==WM_KEYDOWN || msg==WM_ENABLE)
            InvalidateRect(hwnd,nullptr,FALSE);
        return result;
    }

    std::wstring& TimeText(HWND hwnd) {
        return hwnd == m_staticTime ? m_staticTimeText : m_endTimeText;
    }

    static void PaintBarTime(MainWindow* owner, HWND hwnd, HDC dc) {
        RECT rc{};
        GetClientRect(hwnd, &rc);
        int saved = SaveDC(dc);
        // 与“词”按钮一致: 直接复用底栏背景, 不保留原生静态控件背景
        bool painted = owner && owner->DrawBarBackground(dc, hwnd, rc.right, rc.bottom);
        const Theme::Palette& pal = owner ? owner->m_palette : Theme::Current();
        if (!painted) FillSolid(dc, rc, pal.barBg);
        std::wstring text;
        if (owner) text = owner->TimeText(hwnd);
        HFONT font = (HFONT)SendMessageW(hwnd, WM_GETFONT, 0, 0);
        HGDIOBJ old = font ? SelectObject(dc, font) : nullptr;
        SetBkMode(dc, TRANSPARENT);
        COLORREF color = pal.barText;
        if (owner && owner->m_nowPlayingActive) {
            color = pal.highContrast ? GetSysColor(COLOR_WINDOWTEXT) : RGB(234, 240, 250);
        }
        SetTextColor(dc, owner ? owner->LocalForeground(hwnd, rc, color) : color);
        Theme::DrawLabel(owner ? owner->BarTextStyle() : 0, dc, text.c_str(), (int)text.size(), &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (old) SelectObject(dc, old);
        RestoreDC(dc, saved);
    }

    static LRESULT CALLBACK BarTimeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                        UINT_PTR id, DWORD_PTR ref) {
        MainWindow* owner = reinterpret_cast<MainWindow*>(ref);
        if (msg == WM_NCDESTROY) {
            RemoveWindowSubclass(hwnd, &MainWindow::BarTimeProc, id);
            return DefSubclassProc(hwnd, msg, wp, lp);
        }
        if (msg == WM_ERASEBKGND) return 1;
        // 自己保存文本, 不交给原生 STATIC 处理 WM_SETTEXT: 原生 STATIC 在改文本时会立刻用
        // WM_CTLCOLORSTATIC 的浅色画刷自绘一遍, 把自定义的底栏背景/文字覆盖成原生方块。
        if (msg == WM_SETTEXT) {
            if (owner) {
                const wchar_t* s = reinterpret_cast<const wchar_t*>(lp);
                owner->TimeText(hwnd) = s ? s : L"";
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return TRUE;
        }
        if (msg == WM_GETTEXT) {
            std::wstring text = owner ? owner->TimeText(hwnd) : std::wstring();
            if (!lp || wp == 0) return 0;
            size_t n = std::min(text.size(), (size_t)wp - 1);
            if (n) memcpy(reinterpret_cast<wchar_t*>(lp), text.data(), n * sizeof(wchar_t));
            reinterpret_cast<wchar_t*>(lp)[n] = L'\0';
            return (LRESULT)n;
        }
        if (msg == WM_GETTEXTLENGTH) {
            return (LRESULT)(owner ? owner->TimeText(hwnd).size() : 0);
        }
        if (msg == WM_PAINT) {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            PaintBarTime(owner, hwnd, dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        if (msg == WM_PRINTCLIENT) {
            PaintBarTime(owner, hwnd, (HDC)wp);
            return 0;
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    static void FillSolid(HDC dc, const RECT& rc, COLORREF color) {
        HBRUSH br = CreateSolidBrush(color);
        FillRect(dc, &rc, br);
        DeleteObject(br);
    }

    static std::wstring& TopLabelText(MainWindow* owner, HWND hwnd) {
        return hwnd == owner->m_heading ? owner->m_headingText : owner->m_countText;
    }

    static void PaintTopLabel(MainWindow* owner, HWND hwnd, HDC dc) {
        RECT rc{};
        GetClientRect(hwnd, &rc);
        int saved = SaveDC(dc);
        bool painted = false;
        if (owner && !owner->m_nowPlayingActive && owner->m_wallpaper.Active()) {
            RECT wr{};
            if (GetWindowRect(hwnd, &wr)) {
                POINT pt{wr.left, wr.top};
                ScreenToClient(owner->m_hwnd, &pt);
                painted = owner->m_wallpaper.PaintRegion(dc, 0, 0, rc.right, rc.bottom, pt.x, pt.y);
            }
        }
        const Theme::Palette& pal = owner ? owner->m_palette : Theme::Current();
        if (!painted) FillSolid(dc, rc, owner ? pal.topBg : RGB(255, 255, 255));
        std::wstring text = owner ? TopLabelText(owner, hwnd) : std::wstring();
        HFONT font = (HFONT)SendMessageW(hwnd, WM_GETFONT, 0, 0);
        HGDIOBJ old = font ? SelectObject(dc, font) : nullptr;
        SetBkMode(dc, TRANSPARENT);
        COLORREF color = (owner && hwnd == owner->m_heading) ? pal.text : pal.textSecondary;
        if (painted) {
            RECT ink = rc;
            SIZE size{};
            GetTextExtentPoint32W(dc, text.c_str(), (int)text.size(), &size);
            ink.right = std::min(rc.right, rc.left + size.cx);
            color = owner->LocalForeground(hwnd, ink, color);
        }
        SetTextColor(dc, color);
        Theme::DrawLabel(pal.textStyle, dc, text.c_str(), (int)text.size(), &rc,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (old) SelectObject(dc, old);
        RestoreDC(dc, saved);
    }

    static LRESULT CALLBACK TopLabelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                         UINT_PTR id, DWORD_PTR ref) {
        MainWindow* owner = reinterpret_cast<MainWindow*>(ref);
        if (msg == WM_NCDESTROY) {
            RemoveWindowSubclass(hwnd, &MainWindow::TopLabelProc, id);
            return DefSubclassProc(hwnd, msg, wp, lp);
        }
        if (msg == WM_ERASEBKGND) return 1;
        if (msg == WM_SETTEXT) {
            if (owner) {
                const wchar_t* s = reinterpret_cast<const wchar_t*>(lp);
                TopLabelText(owner, hwnd) = s ? s : L"";
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return TRUE;
        }
        if (msg == WM_GETTEXT) {
            std::wstring text = owner ? TopLabelText(owner, hwnd) : std::wstring();
            if (!lp || wp == 0) return 0;
            size_t n = std::min(text.size(), (size_t)wp - 1);
            if (n) memcpy(reinterpret_cast<wchar_t*>(lp), text.data(), n * sizeof(wchar_t));
            reinterpret_cast<wchar_t*>(lp)[n] = L'\0';
            return (LRESULT)n;
        }
        if (msg == WM_GETTEXTLENGTH) {
            return (LRESULT)(owner ? TopLabelText(owner, hwnd).size() : 0);
        }
        if (msg == WM_PAINT) {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            PaintTopLabel(owner, hwnd, dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        if (msg == WM_PRINTCLIENT) {
            PaintTopLabel(owner, hwnd, (HDC)wp);
            return 0;
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    static LRESULT CALLBACK MarqueeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                        UINT_PTR id, DWORD_PTR ref) {
        auto* line = reinterpret_cast<MarqueeLine*>(ref);
        if (msg == WM_NCDESTROY) {
            RemoveWindowSubclass(hwnd, &MainWindow::MarqueeProc, id);
            return DefSubclassProc(hwnd, msg, wp, lp);
        }
        if (msg == WM_ERASEBKGND) return 1;
        if (msg == WM_PAINT || msg == WM_PRINTCLIENT) {
            PAINTSTRUCT ps{};
            HDC dc = msg == WM_PAINT ? BeginPaint(hwnd, &ps) : (HDC)wp;
            RECT rc{};
            GetClientRect(hwnd, &rc);
            int saved = SaveDC(dc);
            IntersectClipRect(dc, rc.left, rc.top, rc.right, rc.bottom);
            bool bgPainted = line && line->owner && line->owner->DrawBarBackground(dc, hwnd, rc.right, rc.bottom);
            if (!bgPainted) {
                FillSolid(dc, rc, line && line->owner ? line->owner->m_palette.barBg : RGB(249,250,252));
            }
            if (line && !line->text.empty()) {
                SetBkMode(dc, TRANSPARENT);
                COLORREF textColor = line->color;
                if (line->owner) {
                    if (line->owner->m_nowPlayingActive) {
                        if (line->owner->m_palette.highContrast) textColor = GetSysColor(COLOR_WINDOWTEXT);
                        else textColor = (hwnd == line->owner->m_staticSong) ? RGB(245,248,255) : RGB(196,206,222);
                    } else {
                        textColor = (hwnd == line->owner->m_staticSong)
                            ? line->owner->m_palette.barText : line->owner->m_palette.barSubText;
                    }
                }
                if (line->owner) {
                    RECT ink = rc;
                    ink.right = std::min(rc.right, rc.left + line->textWidth);
                    textColor = line->owner->LocalForeground(hwnd, ink, textColor);
                }
                SetTextColor(dc, textColor);
                HFONT font = (HFONT)SendMessageW(hwnd, WM_GETFONT, 0, 0);
                HGDIOBJ old = font ? SelectObject(dc, font) : nullptr;
                RECT draw = rc;
                int x = line->overflow ? line->x : 0;
                draw.left = rc.left + x;
                draw.right = draw.left + std::max(line->textWidth + 8, (int)(rc.right - rc.left) + 8);
                Theme::DrawLabel(line->owner ? line->owner->BarTextStyle() : 0, dc, line->text.c_str(), (int)line->text.size(), &draw,
                          DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
                if (old) SelectObject(dc, old);
            }
            RestoreDC(dc, saved);
            if (msg == WM_PAINT) EndPaint(hwnd, &ps);
            return 0;
        }
        if (msg == WM_MOUSEMOVE) {
            if (line && !line->hovered) {
                line->hovered = true;
                TRACKMOUSEEVENT tm{sizeof(tm), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tm);
            }
            return 0;
        }
        if (msg == WM_MOUSELEAVE) {
            if (line) line->hovered = false;
            return 0;
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_KEYDOWN) {
            if (HandleAccelerator((int)wp)) return 0;
        }
        switch (msg) {
            case WM_ERASEBKGND:
                PaintMainBackground((HDC)wp);
                return 1;
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC dc = BeginPaint(m_hwnd, &ps);
                PaintMainBackground(dc);
                EndPaint(m_hwnd, &ps);
                if (m_firstPaintMs < 0 && IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd)) {
                    m_firstPaintMs = LaunchMs();
                    if (m_windowReady) RecordTiming::Lifecycle(L"first_paint", m_firstPaintMs);
                }
                return 0;
            }
            case WM_SETTINGCHANGE:
            case WM_THEMECHANGED:
            case WM_SYSCOLORCHANGE:
                HandleSystemThemeChange();
                return 0;
            case WM_CREATE:            OnCreate();                  return 0;
            case LyricsController::ScanDone: m_lyricsCtl.FinishScan(); return 0;
            case ArtworkLoader::Ready: ArtworkReady(); return 0;
            case WM_APP+245: m_headingPending=false; Heading(); return 0;
            case WM_DRAWITEM: {
                const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
                if (item.hwndItem == m_cover) DrawCoverButton(item);
                else DrawControl(item);
                return TRUE;
            }
            case WM_CTLCOLORLISTBOX:
                if ((HWND)lp==m_sidebar.hwnd) {
                    SetBkMode((HDC)wp, TRANSPARENT);
                    return (LRESULT)GetStockObject(HOLLOW_BRUSH);
                }
                return DefWindowProcW(m_hwnd,msg,wp,lp);
            case WM_CTLCOLOREDIT: {
                HWND hCtrl = (HWND)lp;
                if (hCtrl == m_searchEdit) {
                    HDC dc = (HDC)wp;
                    SetTextColor(dc, m_palette.inputText);
                    SetBkColor(dc, m_palette.inputBg);
                    SetDCBrushColor(dc, m_palette.inputBg);
                    return (LRESULT)GetStockObject(DC_BRUSH);
                }
                return DefWindowProcW(m_hwnd, msg, wp, lp);
            }
            case WM_DESTROY:
                KillTimer(m_hwnd, TIMER_ID_FONT_WARMUP);
                m_fontWorker.request_stop();
                m_artwork.Stop();
                if (m_marqueeTimerOn) KillTimer(m_hwnd, TIMER_ID_MARQUEE);
                if (m_art) DeleteObject(m_art);
                DeleteObject(m_hFont);
                DeleteObject(m_titleFont);
                DeleteObject(m_iconFont);
                DestroyMenu(m_mainMenu);
                PostQuitMessage(0);          return 0;
            case WM_NCLBUTTONDOWN:
            case WM_NCLBUTTONDBLCLK:
            case WM_SYSCOMMAND:
                if (IsRepeatedCaptionClose(m_hwnd, msg, wp, lp)) return 0;
                return DefWindowProcW(m_hwnd, msg, wp, lp);
            case WM_CLOSE:             OnCloseRequest();            return 0;
            case WM_DPICHANGED: ChangeDpi(HIWORD(wp), *reinterpret_cast<RECT*>(lp)); return 0;
            case WM_SIZE:              OnSize(LOWORD(lp), HIWORD(lp)); return 0;
            case WM_WINDOWPOSCHANGED: {
                const bool showing = (reinterpret_cast<WINDOWPOS*>(lp)->flags & SWP_SHOWWINDOW) != 0;
                LRESULT result = DefWindowProcW(m_hwnd, msg, wp, lp);
                // WM_SHOWWINDOW precedes visibility. The list overlay and bar compositor
                // both require a visible parent, including when restoring without a resize.
                if (showing && IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd))
                    LayoutControls(false, true);
                return result;
            }
            case WM_SHOWWINDOW:
                if (m_nowPlaying.Hwnd())
                    m_nowPlaying.OnHostVisibilityChanged(wp != FALSE && !IsIconic(m_hwnd));
                SyncLyricClock(wp == FALSE);
                return 0;
            case WM_GETMINMAXINFO:     OnMinMaxInfo((MINMAXINFO*)lp);  return 0;
            case WM_CONTEXTMENU:
                if ((HWND)wp==m_btnMode) {
                    RECT rect{}; GetWindowRect(m_btnMode,&rect);
                    TrackPopupMenu(m_playSubMenu,TPM_BOTTOMALIGN,rect.left,rect.top,0,m_hwnd,nullptr);
                    return 0;
                }
                return DefWindowProcW(m_hwnd,msg,wp,lp);
            case WM_INITMENUPOPUP:
                if (GetMenuItemID(reinterpret_cast<HMENU>(wp), 0) == ID_SLEEP_STATUS)
                    RefreshSleepMenu(reinterpret_cast<HMENU>(wp));
                return DefWindowProcW(m_hwnd, msg, wp, lp);
            case WM_COMMAND:           OnCommand(wp, lp);            return 0;
            case WM_HSCROLL:           OnHScroll(wp, lp);            return 0;
            case WM_MOUSEWHEEL:        OnMouseWheel(wp);             return 0;
            case WM_TIMER:
                if (wp == TIMER_ID_SLEEP) { CheckSleepDeadline(); return 0; }
                if (wp == TIMER_ID_FONT_WARMUP) { TryWarmText(); return 0; }
                if (wp == TIMER_ID_LYRIC_SAVE) {
                    KillTimer(m_hwnd, TIMER_ID_LYRIC_SAVE);
                    if (!m_lyricsCtl.SaveOffsets()) Log(L"歌词时间偏移保存失败，稍后重试");
                } else if (wp == TIMER_ID_LYRIC_CLOCK) {
                    SyncLyricClock();
                    if (m_desktopClock) OnLyricClock();
                } else if (wp == TIMER_ID_SEEK) OnTimer();
                else if (wp == TIMER_ID_DURATION_SCAN) OnTimerDurationScan();
                else if (wp == TIMER_ID_MARQUEE) OnMarqueeTimer();
                else if (wp == TIMER_ID_WALLPAPER) { KillTimer(m_hwnd, TIMER_ID_WALLPAPER); OnWallpaperTimer(); }
                else if (wp == TIMER_ID_RESOURCE_SAMPLE) SampleResources(L"sample");
                else if (wp == TIMER_ID_RELEASE_WALLPAPER) {
                    KillTimer(m_hwnd, TIMER_ID_RELEASE_WALLPAPER);
                    if (m_nowPlayingActive) m_wallpaper.ReleaseCaches();
                }
                else m_tray.HandleTimer(wp);
                return 0;
            case WM_HOTKEY:            OnGlobalHotkey((int)wp);     return 0;
            case WM_POWERBROADCAST:
                // 合盖休眠时结束当前计时段, 避免休眠期间被计入听歌时长;
                // 唤醒后设备可能已被系统停掉, 需重新对账并在必要时恢复输出,
                // 再把界面/托盘刷成真实状态 (否则会一直显示休眠前的歌曲信息)
                if (wp == PBT_APMSUSPEND) {
                    // 若此刻正在暂停淡出, 休眠会让滑动同步回调永不触发: 先按"暂停"收尾,
                    // 把状态定死在休眠之前, 免得醒来后卡在"正在播放"
                    m_audio.FinishPendingPause();
                    StopListening();
                    SaveStats();
                } else if (wp == PBT_APMRESUMESUSPEND || wp == PBT_APMRESUMEAUTOMATIC) {
                    CheckSleepDeadline();
                    m_audio.ResumeAfterSuspend();
                    if (m_audio.IsPlaying())
                        StartListening();
                    UpdateUI();
                    UpdateTrayTip();
                    Log(L"唤醒: playing=%d paused=%d loaded=%d",
                        (int)m_audio.IsPlaying(), (int)m_audio.IsPaused(), (int)m_audio.IsLoaded());
                }
                return TRUE;
            case WM_NOTIFY: {
                auto nm=(NMHDR*)lp;
                if (nm->hwndFrom==m_playlistView.Hwnd()) {
                    if (nm->code==LVN_ITEMCHANGED && (((NMLISTVIEW*)lp)->uChanged & LVIF_STATE) && !m_headingPending) {
                        m_headingPending=true; PostMessageW(m_hwnd,WM_APP+245,0,0);
                    }
                }
                return m_playlistView.HandleNotify(lp);
            }
            case WM_CTLCOLORSTATIC: {
                HWND hCtrl = (HWND)lp;
                HDC hdc = (HDC)wp;
                if (hCtrl == m_staticVolPct) {
                    const auto colors = Theme::VolumeHintColors(m_palette, m_nowPlayingActive);
                    SetDCBrushColor(hdc, colors.background);
                    SetBkColor(hdc, colors.background);
                    SetBkMode(hdc, OPAQUE);
                    SetTextColor(hdc, colors.text);
                    return (LRESULT)GetStockObject(DC_BRUSH);
                }
                if (hCtrl == m_staticTime || hCtrl == m_endTime ||
                    hCtrl == m_staticSong || hCtrl == m_staticArtist) {
                    if (m_nowPlayingActive) {
                        COLORREF bg = RGB(40, 45, 60);
                        SetDCBrushColor(hdc, bg);
                        SetBkColor(hdc, bg);
                        SetTextColor(hdc, m_palette.highContrast ? GetSysColor(COLOR_WINDOWTEXT)
                                                                  : RGB(234, 240, 250));
                    } else {
                        SetDCBrushColor(hdc, m_palette.barBg);
                        SetBkColor(hdc, m_palette.barBg);
                        if (hCtrl == m_staticArtist) SetTextColor(hdc, m_palette.barSubText);
                        else SetTextColor(hdc, m_palette.barText);
                    }
                    return (LRESULT)GetStockObject(DC_BRUSH);
                }
                return DefWindowProcW(m_hwnd, msg, wp, lp);
            }
            case WM_CTLCOLORBTN: {
                // DrawControl paints the wallpaper or bar beneath each icon.
                if ((GetWindowLongPtrW((HWND)lp, GWL_STYLE) & BS_TYPEMASK) == BS_OWNERDRAW)
                    return (LRESULT)GetStockObject(HOLLOW_BRUSH);
                return DefWindowProcW(m_hwnd, msg, wp, lp);
            }
            default:
                if (msg == WM_USER_SONG_END) {
                    if (m_audio.MatchesStream(wp, lp)) {
                        const bool stop = m_sleep.Consume(GetTickCount64(), m_playback.CurrentPath());
                        if (stop) {
                            KillTimer(m_hwnd, TIMER_ID_SLEEP);
                            m_playback.ClearStopReservation();
                        }
                        m_playback.HandleSongEnded(stop);
                    }
                    return 0;
                }
                if (msg == WM_APP_TRAY) { OnTrayMessage(lp); return 0; }
                if (msg == WM_APP_FADE_DONE) { if (m_audio.MatchesStream(wp, lp)) m_playback.HandleFadeComplete(); return 0; }
                if (m_tray.HandleWindowMessage(msg)) return 0;
                return DefWindowProcW(m_hwnd, msg, wp, lp);
        }
    }

    void InitDefaultHotkeys() {
        m_hotkeyCount = 7;
        m_hotkeys[0] = { HKID_PLAYPAUSE, L"播放/暂停",     'P',   MOD_CONTROL };
        m_hotkeys[1] = { HKID_PREV,      L"上一首",         VK_LEFT,  MOD_CONTROL };
        m_hotkeys[2] = { HKID_NEXT,      L"下一首",         VK_RIGHT, MOD_CONTROL };
        m_hotkeys[3] = { HKID_VOLUP,     L"音量增加",       VK_UP,    MOD_CONTROL };
        m_hotkeys[4] = { HKID_VOLDN,     L"音量减小",       VK_DOWN,  MOD_CONTROL };
        m_hotkeys[5] = { HKID_RESTORE,   L"从托盘恢复",     'J',     MOD_CONTROL };
        m_hotkeys[6] = { HKID_MINIMIZE,  L"最小化到托盘",   'K',     MOD_CONTROL };
    }

    void OnCreate() {
        // 状态文件统一为 Data\*.mpdf: 先把旧版散落的 .<name>.txt 搬过去。
        // 必须早于任何读取, 否则首次启动会把老用户的设置/历史当成不存在
        MigrateLegacyStateFiles();
        if (GetDataDirectory() == GetExeDirectory())
            Log(L"数据目录 Data\\ 不可写, 状态文件回退到程序目录");

        m_tray.Init(m_hInst, m_hwnd);
        m_playback.SetListener(this);
        INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_WIN95_CLASSES | ICC_DATE_CLASSES };
        InitCommonControlsEx(&icc);
        CreateMenuBar();
        CreateControls();
        m_playlistView.SetListener(this);
        m_durationScan.SetListener(this);

        if (!m_audio.Initialize(m_hwnd)) {
            // 错误信息由音频引擎给出具体原因 (设备打开失败/文件不可读等)
            WriteLog(L"初始化音频引擎失败: %ls", m_audio.GetErrorMessage().c_str());
            MessageBoxW(m_hwnd,
                (L"无法初始化音频引擎。\n\n" + m_audio.GetErrorMessage()).c_str(),
                L"音频初始化失败", MB_OK | MB_ICONWARNING);
        }

        m_plays.Load(DataFile(L"valid_plays"), m_stateStore.LoadPlayCount());
        LoadSettings();
        m_playback.Rounds().Load(DataFile(L"shuffle"), m_settings.smartShuffle, &m_plays);
        UpdateSettingsMenu();
        UpdateModeUI();
        UpdateSpeedMenu();
        UpdateUndoMenuState();

        if (!m_store.Load()) MessageBoxW(m_hwnd, m_store.Error().c_str(), L"歌单", MB_ICONWARNING);
        else m_playback.Rounds().Prune(m_store.Data(), LibraryId);
        if (!LoadPlaylist() && GetFileAttributesW(DataFile(L"playlist").c_str()) == INVALID_FILE_ATTRIBUTES) {
            WriteLog(L"播放列表文件不存在或为空，尝试加载上次打开的文件夹");
            LoadFromLastFolder();
        }

        LoadVolume();
        m_history.Load(DataFile(L"history"));
        m_reportCoverage = AnnualReport::InitCoverage(m_history, m_plays, DataFile(L"report_coverage"), time(nullptr));
        m_audio.SetNotifyWindow(m_hwnd, WM_USER_SONG_END);
        m_audio.SetFadeNotify(m_hwnd, WM_APP_FADE_DONE);
        LyricsHost lyricsHost;
        lyricsHost.hInst = m_hInst;
        lyricsHost.owner = m_hwnd;
        lyricsHost.currentSongPath = [this]() -> std::wstring {
            return m_playback.CurrentPath();
        };
        lyricsHost.playbackPosition = [this]() { return m_audio.GetPosition(); };
        lyricsHost.navigate = [this](bool next) { if (next) m_playback.Next(); else m_playback.Prev(); };
        lyricsHost.persistSettings = [this]() { SaveSettings(); };
        lyricsHost.visibilityChanged = [this]() { SyncLyricClock(); UpdateLyricButton(); UpdateSettingsMenu(); };
        lyricsHost.library = [this] {
            std::vector<LyricMatch::Track> tracks;
            for (const auto& song : Library().GetSongs())
                tracks.push_back({song.filePath, song.title, song.artist});
            return tracks;
        };
        lyricsHost.lyricsChanged = [this] { UpdateNowPlayingLyrics(); };
        m_nowPlaying.SetTrack(L"", L"就绪", L"", false);
        m_lyricsCtl.Init(&m_settings, lyricsHost);
        m_lyricsCtl.LoadMap();

        bool startPlay = (m_settings.autoplay == 1);
        SongPaths initial;
        for (int i:m_playlistView.PlaybackOrder()) initial.push_back(m_playlist.GetFile(i));
        m_playback.SetQueue(0, std::move(initial));
        if (!(m_settings.rememberProgress && LoadLastSong()) && startPlay) {
            if (m_playback.Mode() == PlayMode::Shuffle) m_playback.Next();
            else m_playback.PlayAt(0);
        }
        Browse(m_stateStore.LoadView());
        m_sidebar.Reload(m_source);
        Heading();
        LayoutControls();
        ApplyRuntimePrefs(m_appliedPrefs, L"", false);

        RegisterHotKeys();
        m_tray.Add();
        // 桌面歌词: 同步按钮状态, 并按上次状态恢复显示
        UpdateLyricButton();
        if (m_settings.lyricsShow) {
            m_lyricsCtl.SetVisible(true);
        }
        UpdateUI();
        if (m_monitor.Enabled()) {
            SampleResources(L"start");
            SetTimer(m_hwnd, TIMER_ID_RESOURCE_SAMPLE, 1000, nullptr);
        }
    }

    void OnCloseRequest() {
        if (m_settings.trayMinimize) {
            m_tray.Minimize();
        } else {
            OnRealClose();
        }
    }

    void OnRealClose() {
        CancelSleep();
        TracePlayback(L"exit");
        StopListening();
        SaveStats();
        if (m_settings.rememberProgress) SaveLastSong();
        m_stateStore.SaveView(m_source);
        // 音乐库变更已即时原子写入，退出时不覆盖用户文件。
        SaveVolume();
        SaveSettings();
        UnregisterHotKeys();
        m_tray.Remove();
        KillTimer(m_hwnd, TIMER_ID_LYRIC_SAVE);
        KillTimer(m_hwnd, TIMER_ID_LYRIC_CLOCK);
        if (!m_lyricsCtl.SaveOffsets())
            MessageBoxW(m_hwnd, L"无法保存歌词时间偏移，原记录已保留。", L"歌词时间偏移", MB_ICONWARNING);
        m_nowPlaying.Destroy();
        m_lyricsCtl.Destroy();
        KillTimer(m_hwnd, TIMER_ID_RESOURCE_SAMPLE);
        KillTimer(m_hwnd, TIMER_ID_RELEASE_WALLPAPER);
        m_audio.Cleanup();
        SampleResources(L"exit");
        DestroyWindow(m_hwnd);
    }

    // Menu bar
    void CreateMenuBar() {
        HMENU bar = CreatePopupMenu();

        HMENU fileMenu = CreatePopupMenu();
        AppendMenuW(fileMenu, MF_STRING, ID_FILE_ADD_FOLDER, L"添加文件夹(&O)...");
        AppendMenuW(fileMenu, MF_STRING, ID_FILE_REPLACE_LIBRARY, L"替换音乐库(&R)...");
        AppendMenuW(fileMenu, MF_STRING, ID_FILE_ADDFILES, L"添加歌曲(&A)...");
        AppendMenuW(fileMenu, MF_STRING, ID_FILE_MATCH_LYRICS, L"扫描歌词(&M)");
        AppendMenuW(fileMenu, MF_STRING, ID_FILE_EXPORT_PLAYLIST, L"导出歌单(&E)...");
        AppendMenuW(fileMenu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(fileMenu, MF_STRING | MF_GRAYED, ID_UNDO_REMOVE, L"撤销移除(&U)");
        AppendMenuW(fileMenu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(fileMenu, MF_STRING, ID_FILE_EXIT, L"退出(&X)");
        AppendMenuW(bar, MF_POPUP, (UINT_PTR)fileMenu, L"文件(&F)");


        m_playSubMenu = CreatePopupMenu();
        AppendMenuW(m_playSubMenu, MF_STRING | MF_CHECKED, ID_PLAY_SEQUENTIAL, L"顺序播放(&S)");
        AppendMenuW(m_playSubMenu, MF_STRING, ID_PLAY_REPEATONE, L"单曲循环(&R)");
        AppendMenuW(m_playSubMenu, MF_STRING, ID_PLAY_SHUFFLE, L"随机播放(&H)");
        AppendMenuW(bar, MF_POPUP, (UINT_PTR)m_playSubMenu, L"播放模式");
        m_speedSubMenu = CreatePopupMenu();
        AppendMenuW(m_speedSubMenu, MF_STRING, ID_SPEED_025, L"0.25x");
        AppendMenuW(m_speedSubMenu, MF_STRING, ID_SPEED_050, L"0.5x");
        AppendMenuW(m_speedSubMenu, MF_STRING, ID_SPEED_075, L"0.75x");
        AppendMenuW(m_speedSubMenu, MF_STRING | MF_CHECKED, ID_SPEED_100, L"1x");
        AppendMenuW(m_speedSubMenu, MF_STRING, ID_SPEED_125, L"1.25x");
        AppendMenuW(m_speedSubMenu, MF_STRING, ID_SPEED_150, L"1.5x");
        AppendMenuW(m_speedSubMenu, MF_STRING, ID_SPEED_200, L"2x");
        AppendMenuW(m_speedSubMenu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m_speedSubMenu, MF_STRING, ID_SPEED_CUSTOM, L"自定义...");
        AppendMenuW(bar, MF_POPUP, (UINT_PTR)m_speedSubMenu, L"播放倍速");
        AppendSleepMenu(bar);
        AppendMenuW(bar, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(bar, MF_STRING, ID_SETTINGS_LYRICS, L"桌面歌词(&L)");
        AppendMenuW(bar, MF_STRING, ID_SETTINGS_STATS, L"播放统计");
        AppendMenuW(bar, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(bar, MF_STRING, ID_SETTINGS_WINDOW, L"设置(&S)…");
        AppendMenuW(bar, MF_STRING, ID_SETTINGS_ABOUT, L"关于…");

        m_mainMenu=bar;
    }

    void CreateFonts() {
        NONCLIENTMETRICSW ncm = { sizeof(ncm) };
        SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
        ncm.lfMenuFont.lfHeight=-m_px(16);
        m_hFont = CreateFontIndirectW(&ncm.lfMenuFont);
        ncm.lfMenuFont.lfHeight=-m_px(26);
        ncm.lfMenuFont.lfWeight=FW_BOLD;
        m_titleFont=CreateFontIndirectW(&ncm.lfMenuFont);
        m_iconFont=CreateFontW(-m_px(19),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI Symbol");
    }

    void ChangeDpi(int dpi, RECT bounds) {
        m_px = UiDpi(dpi);
        if (m_hFont) {
            HFONT body = m_hFont, title = m_titleFont, icon = m_iconFont;
            CreateFonts();
            for (HWND h = GetWindow(m_hwnd, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) {
                HFONT old = (HFONT)SendMessageW(h, WM_GETFONT, 0, 0);
                if (old == body || old == title)
                    SendMessageW(h, WM_SETFONT, (WPARAM)(old == body ? m_hFont : m_titleFont), FALSE);
            }
            SendMessageW(m_sidebar.hwnd, LB_SETITEMHEIGHT, 0, m_px(42));
            m_playlistView.SetFont(m_hFont);
            DeleteObject(body);
            DeleteObject(title);
            DeleteObject(icon);
        }
        SetWindowPos(m_hwnd, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                     bounds.bottom - bounds.top, SWP_NOACTIVATE | SWP_NOZORDER);
        LayoutControls();
    }

    void CreateControls() {
        m_px = UiDpi::For(m_hwnd);
        CreateFonts();
        m_sidebar.browse=[this](PlaylistId id){
            m_openSide=false;
            if (id!=m_source && id && m_store.Data().List(id)->paths.empty()) SetWindowTextW(m_searchEdit,L"");
            Browse(id);
            LayoutControls();
        };
        m_sidebar.play=[this](PlaylistId id){m_playback.StartQueue(id,SourcePaths(id));};
        m_sidebar.refresh=[this]{
            m_playback.Rounds().Prune(m_store.Data(), m_playback.Origin());
            Heading();
        };
        m_sidebar.Create(m_hwnd,m_hFont,m_store);

        m_playlistView.Create(m_hwnd, m_hInst);
        m_nowPlaying.Create(m_hwnd, m_hInst);
        m_nowPlaying.SetListener(this);

        auto label=[&](HFONT font){
            HWND h=CreateWindowW(L"STATIC",L"",WS_VISIBLE|WS_CHILD|SS_ENDELLIPSIS|SS_NOPREFIX,
                0,0,0,0,m_hwnd,nullptr,m_hInst,nullptr);
            SendMessageW(h,WM_SETFONT,(WPARAM)font,FALSE);
            return h;
        };
        m_heading=label(m_titleFont);
        m_count=label(m_hFont);
        m_endTime=label(m_hFont);
        SetWindowSubclass(m_heading, &MainWindow::TopLabelProc, 21, (DWORD_PTR)this);
        SetWindowSubclass(m_count, &MainWindow::TopLabelProc, 22, (DWORD_PTR)this);
        m_gear=NewButton(L"⚙",1031);
        m_find=NewButton(L"⚲",1032);
        m_nav=NewButton(L"☰",1033);
        m_more=NewButton(L"•••",1034);
        m_cover=NewButton(L"打开正在播放",1035);
        m_empty=NewButton(L"添加歌曲",1036);
        m_searchEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_LEFT,
            0, 0, 0, 0, m_hwnd, (HMENU)IDC_SEARCH_EDIT, m_hInst, NULL);
        DialogUi::AttachEdit(m_searchEdit);

        m_btnMode = CreateWindowExW(0, L"BUTTON", L"顺序播放",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            0, 0, 0, 0, m_hwnd, (HMENU)IDC_BTN_MODE, m_hInst, NULL);
        m_btnPrev = CreateWindowExW(0, L"BUTTON", L"⏮",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            0, 0, 0, 0, m_hwnd, (HMENU)IDC_BTN_PREV, m_hInst, NULL);
        m_btnPlay = CreateWindowExW(0, L"BUTTON", L"▶",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            0, 0, 0, 0, m_hwnd, (HMENU)IDC_BTN_PLAY, m_hInst, NULL);
        m_btnNext = CreateWindowExW(0, L"BUTTON", L"⏭",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            0, 0, 0, 0, m_hwnd, (HMENU)IDC_BTN_NEXT, m_hInst, NULL);

        m_btnLocate = CreateWindowExW(0, L"BUTTON", L"📍",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            0, 0, 0, 0, m_hwnd, (HMENU)IDC_BTN_LOCATE, m_hInst, NULL);

        m_btnRestart = CreateWindowExW(0, L"BUTTON", L"从头开始",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            0, 0, 0, 0, m_hwnd, (HMENU)IDC_BTN_RESTART, m_hInst, NULL);

        m_btnMute = CreateWindowExW(0, L"BUTTON", L"🔊",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            0, 0, 0, 0, m_hwnd, (HMENU)IDC_BTN_MUTE, m_hInst, NULL);

        m_btnLyrics = CreateWindowExW(0, L"BUTTON", L"词",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            0, 0, 0, 0, m_hwnd, (HMENU)IDC_BTN_LYRICS, m_hInst, NULL);

        m_staticVolPct = CreateWindowExW(0, L"STATIC", L"80%",
            WS_CHILD | WS_VISIBLE | SS_CENTER,
            0, 0, 0, 0, m_hwnd, (HMENU)IDC_STAT_VOL, m_hInst, NULL);

        m_sliderVol = CreateWindowExW(0, TRACKBAR_CLASSW, NULL,
            WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_FIXEDLENGTH | TBS_NOTICKS,
            0, 0, 0, 0, m_hwnd, (HMENU)IDC_SLIDER_VOL, m_hInst, NULL);
        SendMessageW(m_sliderVol, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        SendMessageW(m_sliderVol, TBM_SETPOS, TRUE, 80);
        SendMessageW(m_sliderVol, TBM_SETPAGESIZE, 0, 10);
        // 让点击轨道立即跳到该音量 (默认是翻页), 见 TrackbarClickProc
        SetWindowSubclass(m_sliderVol, &MainWindow::TrackbarClickProc, IDC_SLIDER_VOL, (DWORD_PTR)this);

        m_trackSeek = CreateWindowExW(0, TRACKBAR_CLASSW, NULL,
            WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_FIXEDLENGTH | TBS_NOTICKS,
            0, 0, 0, 0, m_hwnd, (HMENU)IDC_TRACK_SEEK, m_hInst, NULL);
        SendMessageW(m_trackSeek, TBM_SETRANGE, TRUE, MAKELPARAM(0, SEEK_RES));
        SendMessageW(m_trackSeek, TBM_SETPOS, TRUE, 0);
        SendMessageW(m_trackSeek, TBM_SETPAGESIZE, 0, SEEK_RES / 20);
        // 让点击轨道立即跳转 (默认是翻页), 见 TrackbarClickProc
        SetWindowSubclass(m_trackSeek, &MainWindow::TrackbarClickProc, IDC_TRACK_SEEK, (DWORD_PTR)this);

        m_staticTime = CreateWindowExW(0, L"STATIC", L"00:00",
            WS_CHILD | WS_VISIBLE, 0, 0, 0, 0,
            m_hwnd, (HMENU)IDC_STAT_TIME, m_hInst, NULL);
        m_staticSong = CreateWindowExW(0, L"STATIC", L"就绪",
            WS_CHILD | WS_VISIBLE | SS_NOPREFIX | SS_NOTIFY,
            0, 0, 0, 0, m_hwnd, (HMENU)IDC_STAT_SONG, m_hInst, NULL);
        m_staticArtist = CreateWindowExW(0, L"STATIC", L"",
            WS_CHILD | WS_VISIBLE | SS_NOPREFIX | SS_NOTIFY,
            0, 0, 0, 0, m_hwnd, (HMENU)IDC_STAT_ARTIST, m_hInst, NULL);
        m_marqueeTitle.hwnd = m_staticSong;
        m_marqueeTitle.owner = this;
        m_marqueeTitle.text = L"就绪";
        m_marqueeTitle.color = RGB(20,23,28);
        m_marqueeArtist.hwnd = m_staticArtist;
        m_marqueeArtist.owner = this;
        m_marqueeArtist.color = RGB(88,98,117);
        SetWindowSubclass(m_staticSong, &MainWindow::MarqueeProc, 1, (DWORD_PTR)&m_marqueeTitle);
        SetWindowSubclass(m_staticArtist, &MainWindow::MarqueeProc, 2, (DWORD_PTR)&m_marqueeArtist);
        SetWindowSubclass(m_staticTime, &MainWindow::BarTimeProc, 11, (DWORD_PTR)this);
        SetWindowSubclass(m_endTime, &MainWindow::BarTimeProc, 12, (DWORD_PTR)this);

        HWND ctls[] = { m_btnMode, m_btnPrev, m_btnPlay, m_btnNext, m_btnLocate, m_btnRestart, m_btnMute, m_btnLyrics,
                        m_sliderVol, m_trackSeek, m_staticVolPct,
                        m_staticTime, m_staticSong, m_staticArtist };
        for (auto c : ctls) {
            SendMessageW(c, WM_SETFONT, (WPARAM)m_hFont, TRUE);
            if (c!=m_staticTime && c!=m_staticSong && c!=m_staticArtist && c!=m_staticVolPct)
                SetWindowLongPtrW(c,GWL_STYLE,GetWindowLongPtrW(c,GWL_STYLE)|WS_TABSTOP);
        }
        SetWindowLongPtrW(m_playlistView.Hwnd(),GWL_STYLE,GetWindowLongPtrW(m_playlistView.Hwnd(),GWL_STYLE)|WS_TABSTOP);
        SendMessageW(m_searchEdit,WM_SETFONT,(WPARAM)m_hFont,TRUE);
        SendMessageW(m_searchEdit,EM_SETCUEBANNER,TRUE,(LPARAM)L"搜索音乐");
        m_playlistView.SetFont(m_hFont);
        m_tips=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,
            WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,CW_USEDEFAULT,CW_USEDEFAULT,
            CW_USEDEFAULT,CW_USEDEFAULT,m_hwnd,nullptr,m_hInst,nullptr);
        m_nowPlaying.SetTips(m_tips);
        auto tip=[&](HWND h,const wchar_t* text) {
            TOOLINFOW info{sizeof(info)};
            info.hwnd=m_hwnd;
            info.uFlags=TTF_IDISHWND|TTF_SUBCLASS;
            info.uId=(UINT_PTR)h;
            info.lpszText=const_cast<wchar_t*>(text);
            SendMessageW(m_tips,TTM_ADDTOOLW,0,(LPARAM)&info);
        };
        tip(m_find,L"搜索音乐 (Ctrl+F)");
        tip(m_nav,L"展开或收起歌单栏");
        tip(m_gear,L"文件、设置与个性化 (Alt+F / Alt+S / Alt+P)");
        tip(m_cover,L"打开/收起正在播放");
        m_modeTipText=L"顺序播放";
        tip(m_btnMode,m_modeTipText.c_str());
        tip(m_btnPrev,L"上一首");
        tip(m_btnPlay,L"播放 / 暂停");
        tip(m_btnNext,L"下一首");
        tip(m_btnRestart,L"从头开始");
        tip(m_btnLocate,L"定位当前歌曲");
        tip(m_btnLyrics,L"桌面歌词");
        tip(m_btnMute,L"静音 / 恢复音量");
        tip(m_more,L"更多播放操作");
        ShowWindow(m_staticVolPct,SW_HIDE);

        LayoutControls();
    }

    HWND NewButton(const wchar_t* text, int id) {
        auto h = CreateWindowW(L"BUTTON",text,WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,
            0,0,0,0,m_hwnd,(HMENU)(INT_PTR)id,m_hInst,nullptr);
        SendMessageW(h,WM_SETFONT,(WPARAM)m_hFont,FALSE);
        return h;
    }

    void Heading() {
        if (!m_heading) return;
        auto& data = m_store.Data();
        auto p = data.List(m_source);
        const std::wstring& name=p?p->name:data.libraryName;
        if (name != m_headingText) {
            SetWindowTextW(m_heading,name.c_str());
            LayoutControls();
            InvalidateRect(m_heading,nullptr,TRUE);
        }
        auto count = L"共 " + std::to_wstring(m_playlist.GetCount()) + L" 首";
        if (!m_playlistView.FilterQuery().empty())
            count += L" · 已查询到 " + std::to_wstring(m_playlistView.Visible().size()) + L" 首";
        int n = ListView_GetSelectedCount(m_playlistView.Hwnd());
        if (n > 1) count += L" · 已选 " + std::to_wstring(n) + L" 首";
        SetWindowTextW(m_count,count.c_str());
        ShowWindow(m_playlistView.Hwnd(),m_playlistView.Visible().empty()?SW_HIDE:SW_SHOWNA);
        if (!m_playlistView.Visible().empty()) ShowWindow(m_empty,SW_HIDE);
        else {
            SetWindowTextW(m_empty,!m_playlistView.FilterQuery().empty()? L"清空搜索" :
                m_source ? L"从音乐库添加" : L"添加歌曲");
            ShowWindow(m_empty,SW_SHOWNA);
            if (GetFocus()==nullptr && GetForegroundWindow()==m_hwnd) SetFocus(m_empty);
        }
    }

    void LayoutControls(bool sidebarOnly = false, bool showing = false) {
        RecordTiming::Scope layoutTime(RecordTiming::layout);
        if (!m_heading || !m_btnPlay) return;
        RECT rc{};
        GetClientRect(m_hwnd,&rc);
        int w = m_px.logical(rc.right), h = m_px.logical(rc.bottom);
        if (!w || !h) return;
        bool narrow = w<=780, compact=w<=900;
        if (!narrow) m_openSide=false;
        bool sidebarDocked = !narrow && !m_settings.sidebarCollapsed;
        int left=sidebarDocked?std::max(175,w*193/1000):0;
        int top=compact?62:80, panel=compact?72:84, y=h-panel;
        m_barTop = m_px(y); m_barHeight = rc.bottom - m_barTop;
        m_listLeft = m_px(left);
        m_listTop = m_px(top);
        m_sidebarWidth = narrow ? m_px(215) : m_listLeft;
        const bool switching = m_lastPageActive != m_nowPlayingActive;
        sidebarOnly = sidebarOnly && !switching && !m_nowPlayingActive && m_themeReady;
        if (sidebarOnly && narrow) {
            // The drawer overlays the list. Only its footprint changes.
            RECT drawer{0,m_px(top),m_px(215),m_barTop};
            SetWindowPos(m_sidebar.hwnd,HWND_TOP,0,drawer.top,drawer.right,drawer.bottom-drawer.top,
                         SWP_NOACTIVATE|SWP_NOREDRAW|SWP_NOCOPYBITS|
                         (m_openSide?SWP_SHOWWINDOW:SWP_HIDEWINDOW));
            if (m_openSide)
                RedrawWindow(m_sidebar.hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_FRAME|RDW_UPDATENOW);
            else
                RedrawWindow(m_hwnd,&drawer,nullptr,RDW_INVALIDATE|RDW_NOERASE|RDW_ALLCHILDREN|RDW_UPDATENOW);
            return;
        }
        if (switching && !m_nowPlayingActive && m_themeReady) ConfigureWallpaper(false);
        struct Move { HWND item; int x,y,w,h; UINT flags; };
        std::vector<Move> moves;
        auto position = [&](HWND item, int x, int y, int width, int height, UINT flags) {
            if (!item) return;
            flags |= SWP_NOACTIVATE | SWP_NOREDRAW;
            if (switching || sidebarOnly) flags |= SWP_NOCOPYBITS;
            if (switching || sidebarOnly) moves.push_back({item,x,y,width,height,flags});
            else SetWindowPos(item, nullptr, x,y,width,height,flags);
        };
        auto applyMoves = [&]() {
            RecordTiming::Scope timing(RecordTiming::moves);
            HDWP batch = BeginDeferWindowPos((int)moves.size());
            for (auto& p : moves) {
                if (!batch) break;
                batch = DeferWindowPos(batch,p.item,nullptr,p.x,p.y,p.w,p.h,p.flags);
            }
            if (!batch || !EndDeferWindowPos(batch)) {
                for (auto& p : moves)
                    SetWindowPos(p.item,nullptr,p.x,p.y,p.w,p.h,p.flags);
            }
        };
        auto place=[&](HWND item,int x,int y,int w,int h,bool show=true) {
            // 布局期间先不重绘, 所有窗口移动到位后统一整窗刷新,
            // 避免中途出现尚未绘制内容的白色窗口区域。
            position(item,m_px(x),m_px(y),m_px(x+w)-m_px(x),m_px(y+h)-m_px(y),
                         SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW|(show?SWP_SHOWWINDOW:SWP_HIDEWINDOW));
        };
        if (m_nowPlayingActive) {
            place(m_sidebar.hwnd,0,0,0,0,false);
            place(m_nav,0,0,0,0,false);
            place(m_heading,0,0,0,0,false);
            place(m_count,0,0,0,0,false);
            place(m_gear,0,0,0,0,false);
            place(m_find,0,0,0,0,false);
            place(m_searchEdit,0,0,0,0,false);
            place(m_empty,0,0,0,0,false);
            position(m_playlistView.Hwnd(),0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_HIDEWINDOW);
            bool fullPage = (w >= 900 && h >= 520);
            {
                RecordTiming::Scope timing(RecordTiming::pageLayout);
                m_nowPlaying.Layout(0,0,rc.right,m_barTop,fullPage,m_barHeight);
            }
            if (switching) {
                RecordTiming::Scope timing(RecordTiming::activate);
                m_nowPlaying.SetPageActive(true);
                position(m_nowPlaying.Hwnd(),0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);
            }
            if (m_nowPlaying.Hwnd()) m_nowPlaying.OnHostVisibilityChanged(IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd));
        } else {
            if (switching)
                position(m_nowPlaying.Hwnd(),0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_HIDEWINDOW);
            if (narrow)
                place(m_sidebar.hwnd,0,top,215,std::max(0,y-top),m_openSide);
            else
                place(m_sidebar.hwnd,0,0,left,y,!m_settings.sidebarCollapsed);
            if (narrow && m_openSide) BringWindowToTop(m_sidebar.hwnd);
            // 三横线按钮常驻在标题左侧：宽窗控制侧栏折叠/展开，窄窗控制临时覆盖栏
            place(m_nav,left+5,(top-40)/2,40,40,true);
            int x=left+48;
            bool search=GetFocus()==m_searchEdit || GetWindowTextLengthW(m_searchEdit)>0 || m_searchOpen;
            int searchWidth=search?(w-left)/3:40;
            // 按标题控件实际使用的字体测量当前文字, 宽度同时受右侧搜索/齿轮区域限制。
            HDC dc=GetDC(m_hwnd);
            HFONT headingFont=(HFONT)SendMessageW(m_heading,WM_GETFONT,0,0);
            if (!headingFont) headingFont=m_titleFont;
            HGDIOBJ old=headingFont?SelectObject(dc,headingFont):nullptr;
            SIZE titleSize{};
            int titleLen = (int)m_headingText.size();
            if (titleLen > 0) GetTextExtentPoint32W(dc, m_headingText.c_str(), titleLen, &titleSize);
            if (old) SelectObject(dc,old);
            ReleaseDC(m_hwnd,dc);
            int maxTitleWidth=std::max(0,(w-55-searchWidth-x)/2);
            int titleWidth=std::min(std::max(0,m_px.logical(titleSize.cx)+20),maxTitleWidth);
            place(m_heading,x,(top-36)/2,titleWidth,36);
            place(m_count,x+titleWidth,(top-24)/2,w-62-searchWidth-x-titleWidth,24);
            place(m_gear,w-50,(top-40)/2,40,40);
            place(m_find,w-55-searchWidth,(top-40)/2,40,40,!search);
            place(m_searchEdit,w-55-searchWidth,(top-30)/2,searchWidth,30,search);
            bool listVisible = !m_playlistView.Visible().empty();
            if (sidebarOnly) {
                // Move the list with the header controls. WM_SIZE fits the columns
                // and scroll overlay after the list has its final client width.
                const bool freezeList = listVisible && IsWindowVisible(m_playlistView.Hwnd());
                position(m_playlistView.Hwnd(),m_px(left+10),m_px(top),
                         rc.right-m_px(10)-m_px(left+10),m_barTop-m_px(top+5),
                         SWP_NOZORDER|(freezeList?0:listVisible?SWP_SHOWWINDOW:SWP_HIDEWINDOW));
                place(m_empty,(left+w)/2-78,(top+y)/2,156,38,!listVisible);
                if (freezeList) m_playlistView.SetLayoutRedraw(false);
                applyMoves();
                if (freezeList) m_playlistView.SetLayoutRedraw(true);
                SyncWallpaperColors();
                // Wallpaper coordinates and playback controls did not change.
                // The owner-drawn list box alone needs its background erased.
                RECT page{0,0,rc.right,m_barTop};
                RedrawWindow(m_hwnd,&page,nullptr,RDW_INVALIDATE|RDW_NOERASE|RDW_ALLCHILDREN);
                if (sidebarDocked) m_sidebar.RefreshAppearance();
                RedrawWindow(m_hwnd,&page,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
                return;
            }
            m_playlistView.Layout(m_px(left+10),m_px(top),rc.right-m_px(10)-m_px(left+10),m_barTop-m_px(top+5));
            position(m_playlistView.Hwnd(),0,0,0,0,
                         SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW|
                         (listVisible?SWP_SHOWWINDOW:SWP_HIDEWINDOW));
            place(m_empty,(left+w)/2-78,(top+y)/2,156,38,!listVisible);
            BringWindowToTop(m_empty);
            if (narrow && m_openSide) BringWindowToTop(m_sidebar.hwnd);
        }
        int mid=y+panel/2, cover=compact?36:48;
        place(m_cover,12,mid-cover/2,cover,cover);
        int info=w*19/100;
        int textWidth=std::max(0,info-cover-23);
        place(m_staticSong,20+cover,mid-22,textWidth,22);
        place(m_staticArtist,20+cover,mid,textWidth,22);
        RefreshMarqueeLines(false);
        int volume=w*16/100, bh=compact?34:42;
        int controls=w-volume-(narrow?4:7)*bh-12;
        place(m_staticTime,info,mid-11,53,22);
        place(m_trackSeek,info+54,mid-15,controls-info-110,30);
        place(m_endTime,controls-53,mid-11,53,22);
        int bx=controls;
        for(auto b:{m_btnMode,m_btnPrev,m_btnPlay,m_btnNext,m_btnRestart,m_btnLocate,m_btnLyrics,m_more}) {
            bool show=b==m_more?narrow:(!narrow||b==m_btnPrev||b==m_btnPlay||b==m_btnNext);
            int size=b==m_btnPlay?bh+8:bh;
            place(b,bx,mid-size/2,size,size,show);
            if (show) bx+=size;
        }
        place(m_btnMute,w-volume,mid-18,34,36);
        place(m_sliderVol,w-volume+34,mid-15,volume-45,30);
        position(m_staticVolPct,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_HIDEWINDOW);
        if (switching) applyMoves();
        const bool returningHome = switching && !m_nowPlayingActive;
        if (!m_themeReady && (m_nowPlayingActive || m_lastPageActive)) InvalidateBottomBar();
        m_lastPageActive = m_nowPlayingActive;
        InvalidateRect(m_hwnd,nullptr,!switching && !showing);
        if (m_themeReady) {
            {
                RecordTiming::Scope config(RecordTiming::wallpaper);
                if (!switching || m_nowPlayingActive) ConfigureWallpaper(!showing);
                SyncWallpaperColors();
            }
            // Present the new layout once, without erasing its children first.
            RECT page{0, 0, rc.right, m_barTop};
            bool composed = (switching || showing) && PresentBottomBar(rc, returningHome);
            if (!composed) InvalidateBottomBar();
            RecordTiming::Scope redrawTime(RecordTiming::redraw);
            RedrawWindow(m_hwnd,composed ? &page : nullptr,nullptr,
                         RDW_INVALIDATE|(returningHome || (!switching && !showing) ? RDW_ERASE : RDW_NOERASE)|
                         RDW_ALLCHILDREN|RDW_UPDATENOW);
        }
        // Release the record buffers after the synchronous home repaint.
        if (returningHome) m_nowPlaying.SetPageActive(false);
    }

    bool WallpaperShown() const {
        if (m_nowPlayingActive || m_palette.highContrast) return false;
        if (!m_runtimePrefs.wallpaperEnabled || m_runtimePrefs.wallpaperFile.empty()) return false;
        return m_wallpaper.Active();
    }

    std::wstring ResolveWallpaperSource(const Theme::Prefs& prefs,
                                        const std::wstring& overrideAbs) const {
        if (!prefs.wallpaperEnabled || prefs.wallpaperFile.empty() || m_palette.highContrast)
            return L"";
        if (!overrideAbs.empty()) return overrideAbs;
        return Wallpaper::ResourcePath(prefs.wallpaperFile);
    }

    void RebuildWallpaper() {
        const auto start = ResourceMonitor::Clock::now();
        m_wallpaper.Rebuild();
        m_monitor.wallpaper.Add(start);
    }

    void ConfigureWallpaper(bool debounce) {
        RECT rc{};
        GetClientRect(m_hwnd, &rc);
        if (rc.right <= 0 || rc.bottom <= 0) return;
        int panel = m_barHeight > 0 ? m_barHeight : m_px(rc.right <= m_px(900) ? 72 : 84);
        Wallpaper::Config cfg;
        cfg.sourcePath = ResolveWallpaperSource(m_runtimePrefs, m_previewSourceAbs);
        cfg.visible = m_runtimePrefs.wallpaperVisible;
        cfg.blur = m_runtimePrefs.wallpaperBlur;
        cfg.barBlur = m_runtimePrefs.barBlur;
        cfg.barVisible = m_runtimePrefs.barVisible;
        cfg.coverBar = m_runtimePrefs.wallpaperBar;
        cfg.dark = m_palette.dark;
        cfg.highContrast = m_palette.highContrast;
        cfg.baseBg = m_palette.windowBg;
        cfg.barBg = m_palette.barBg;
        cfg.clientW = rc.right;
        cfg.clientH = rc.bottom;
        cfg.barHeight = panel;
        cfg.zoomPermille = std::clamp(m_runtimePrefs.wallpaperZoomPermille,
                                      WallpaperCrop::kZoomMinPermille,
                                      WallpaperCrop::kZoomMaxPermille);
        cfg.centerXPpm = std::clamp(m_runtimePrefs.wallpaperCenterXPpm,
                                    WallpaperCrop::kCenterMinPpm,
                                    WallpaperCrop::kCenterMaxPpm);
        cfg.centerYPpm = std::clamp(m_runtimePrefs.wallpaperCenterYPpm,
                                    WallpaperCrop::kCenterMinPpm,
                                    WallpaperCrop::kCenterMaxPpm);
        m_wallpaper.Configure(cfg);
        KillTimer(m_hwnd, TIMER_ID_WALLPAPER);
        KillTimer(m_hwnd, TIMER_ID_RELEASE_WALLPAPER);
        if (m_nowPlayingActive) {
            // Keep an already built wallpaper only across short round trips.
            if (m_wallpaper.NeedsRebuild() ||
                !SetTimer(m_hwnd, TIMER_ID_RELEASE_WALLPAPER, 1200, nullptr))
                m_wallpaper.ReleaseCaches();
            return;
        }
        if (!m_wallpaper.Active() || !m_wallpaper.NeedsRebuild()) return;
        if (!debounce) {
            RebuildWallpaper();
        } else {
            SetTimer(m_hwnd, TIMER_ID_WALLPAPER, 80, nullptr);
        }
    }

    void OnWallpaperTimer() {
        if (m_nowPlayingActive) return;
        RebuildWallpaper();
        SyncWallpaperColors();
        InvalidateAllThemed();
    }

    void InvalidateAllThemed() {
        if (m_playlistView.Hwnd()) m_playlistView.RefreshAppearance();
        if (m_sidebar.hwnd) m_sidebar.RefreshAppearance();
        if (m_themeReady) InvalidateBottomBar();
        RedrawWindow(m_hwnd, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
    }

    void HandleSystemThemeChange() {
        if (!m_themeReady) return;
        bool sd = Theme::SystemDarkMode() != 0;
        bool hc = Theme::HighContrastActive();
        if (sd == m_systemDark && hc == m_hc) return;
        m_systemDark = sd;
        m_hc = hc;
        ApplyRuntimePrefs(m_runtimePrefs, m_previewSourceAbs, false);
    }

    bool DrawBarBackground(HDC dc, HWND child, int w, int h) {
        if (!child || w <= 0 || h <= 0) return false;
        RECT wr{};
        if (!GetWindowRect(child, &wr)) return false;
        POINT pt{wr.left, wr.top};
        ScreenToClient(m_hwnd, &pt);
        if (m_nowPlayingActive && m_nowPlaying.Hwnd())
            return m_nowPlaying.FillBarBackground(dc, 0, 0, pt.x, pt.y - m_barTop, w, h);
        if (WallpaperShown() && m_runtimePrefs.wallpaperBar && m_wallpaper.PaintRegion(dc, 0, 0, w, h, pt.x, pt.y))
            return true;
        RECT rc{0, 0, w, h};
        FillSolid(dc, rc, m_palette.barBg);
        return true;
    }

    bool DrawTopBackground(HDC dc, HWND child, int w, int h) {
        if (!child || w <= 0 || h <= 0) return false;
        RECT wr{};
        if (!GetWindowRect(child, &wr)) return false;
        POINT pt{wr.left, wr.top};
        ScreenToClient(m_hwnd, &pt);
        if (WallpaperShown() && m_wallpaper.PaintRegion(dc, 0, 0, w, h, pt.x, pt.y))
            return true;
        RECT rc{0, 0, w, h};
        FillSolid(dc, rc, m_palette.topBg);
        return true;
    }

    void PaintMainBackground(HDC dc) {
        if (!dc) return;
        RECT rc{};
        GetClientRect(m_hwnd, &rc);
        int w = rc.right, h = rc.bottom;
        if (w <= 0 || h <= 0) return;
        // Draw the final surface directly. A preliminary white fill can become
        // visible between the child-window batch and the wallpaper blit.
        int panel = m_barHeight > 0 ? m_barHeight : m_px(w <= m_px(900) ? 72 : 84);
        int barTop = h - panel;
        if (m_nowPlayingActive) {
            bool filled = false;
            if (m_nowPlaying.Hwnd())
                filled = m_nowPlaying.FillBarBackground(dc, 0, barTop, 0, 0, w, panel);
            if (!filled) {
                RECT bar{0, barTop, w, h};
                FillSolid(dc, bar, m_palette.barBg);
            }
            RECT line{0, barTop, w, barTop + 1};
            FillSolid(dc, line, m_palette.barBorder);
            return;
        }
        bool wp = WallpaperShown();
        bool painted = false;
        if (wp) {
            if (m_runtimePrefs.wallpaperBar)
                painted = m_wallpaper.PaintRegion(dc, 0, 0, w, h, 0, 0);
            else
                painted = m_wallpaper.PaintRegion(dc, 0, 0, w, barTop, 0, 0);
        }
        if (!(painted && m_runtimePrefs.wallpaperBar)) {
            RECT bar{0, barTop, w, h};
            FillSolid(dc, bar, m_palette.barBg);
        }
        if (!painted) {
            RECT body{0, 0, w, barTop};
            FillSolid(dc, body, m_palette.windowBg);
            int topH = m_px(w <= m_px(900) ? 62 : 80);
            RECT top{0, 0, w, std::min(topH, barTop)};
            FillSolid(dc, top, m_palette.topBg);
        }
        if (!(painted && m_runtimePrefs.wallpaperBar)) {
            RECT line{0, barTop, w, barTop + 1};
            FillSolid(dc, line, m_palette.barBorder);
        }
    }

    int BarTextStyle() const {
        return m_runtimePrefs.wallpaperBar && !m_nowPlayingActive ? m_palette.textStyle : 0;
    }

    COLORREF LocalForeground(HWND child, RECT area, COLORREF fallback) const {
        if (!WallpaperShown() || m_runtimePrefs.wallpaperForeground != 4) return fallback;
        MapWindowPoints(child, m_hwnd, reinterpret_cast<POINT*>(&area), 2);
        if (area.top >= m_barTop && !m_runtimePrefs.wallpaperBar) return fallback;
        COLORREF color = m_wallpaper.Foreground(area, m_runtimePrefs);
        return color == CLR_INVALID ? fallback : color;
    }

    // Only home controls receive wallpaper overrides. Leave the global theme intact.
    void SyncWallpaperColors() {
        m_palette = Theme::Current();
        Theme::Palette list = m_palette;
        COLORREF background = CLR_INVALID;
        if (WallpaperShown() && !m_wallpaper.NeedsRebuild()) {
            const auto& cfg = m_wallpaper.ConfigRef();
            const int w = cfg.clientW, h = cfg.clientH, bottom = h - cfg.barHeight;
            auto secondary = [](COLORREF fg) {
                return Theme::Blend(fg, Theme::ContrastText(fg), 0.14);
            };
            auto apply = [&](RECT r, COLORREF& primary, COLORREF& sub) {
                COLORREF fg = m_wallpaper.Foreground(r, m_runtimePrefs);
                if (fg != CLR_INVALID) {
                    primary = fg;
                    sub = secondary(fg);
                }
            };
            apply({m_listLeft, 0, w, m_listTop}, m_palette.text, m_palette.textSecondary);
            apply({m_listLeft, m_listTop, w, bottom}, list.text, list.textSecondary);
            background = m_wallpaper.AverageColor({m_listLeft, m_listTop, w, bottom});
            list.headerText = list.text;
            m_palette.textStyle = list.textStyle = m_runtimePrefs.wallpaperTextStyle;
            COLORREF side = m_wallpaper.Foreground(
                {0, m_listLeft ? 0 : m_listTop, m_sidebarWidth, bottom}, m_runtimePrefs);
            if (side != CLR_INVALID) m_palette.sidebarText = side;
            if (cfg.coverBar)
                apply({0, bottom, w, h}, m_palette.barText, m_palette.barSubText);
        }
        bool wp = WallpaperShown();
        auto painter = [this](HDC dc, int dx, int dy, int w, int h, int cx, int cy) -> bool {
            if (!WallpaperShown()) return false;
            return m_wallpaper.PaintRegion(dc, dx, dy, w, h, cx, cy);
        };
        Theme::LocalForeground local;
        if (wp && m_runtimePrefs.wallpaperForeground == 4)
            local = [this](HWND h, RECT area, COLORREF fallback) {
                return LocalForeground(h, area, fallback);
            };
        if (m_playlistView.Hwnd()) m_playlistView.SetAppearance(list, wp, painter, local, background);
        if (m_sidebar.hwnd) m_sidebar.SetAppearance(m_palette, wp, painter, local);
    }

    void ApplyRuntimePrefs(const Theme::Prefs& prefs, const std::wstring& sourceOverride,
                           bool debounceWallpaper) {
        m_runtimePrefs = prefs;
        m_previewSourceAbs = sourceOverride;
        m_systemDark = Theme::SystemDarkMode() != 0;
        m_hc = Theme::HighContrastActive();
        Theme::SetCurrentRuntime(prefs, m_systemDark, m_hc);
        m_palette = Theme::Current();
        m_themeReady = true;
        ConfigureWallpaper(debounceWallpaper);
        SyncWallpaperColors();
        m_nowPlaying.SetAccent(Theme::Blend(m_palette.accent, RGB(255, 255, 255), 0.35));
        InvalidateAllThemed();
        Theme::NotifyDialogs();
    }

    auto BarControls() const {
        return std::array{m_cover, m_staticSong, m_staticArtist, m_staticTime, m_endTime,
                          m_trackSeek, m_btnMode, m_btnPrev, m_btnPlay, m_btnNext,
                          m_btnRestart, m_btnLocate, m_btnLyrics, m_more, m_btnMute,
                          m_sliderVol, m_staticVolPct};
    }

    // For page or artwork changes. The normal parent DC excludes child windows, so
    // painting it and then each child exposes a mix of the two page palettes.
    bool PresentBottomBar(const RECT& client, bool includeHome = false) {
        RecordTiming::Scope barTime(RecordTiming::bottomBar);
        // On return, replace the entire record surface (including areas behind
        // child windows) in the same blit as the new bar. Only validate the bar:
        // the list, header and sidebar still need their normal foreground paint.
        const int top = includeHome ? 0 : m_barTop;
        const int width = client.right, height = client.bottom - top;
        if (width <= 0 || height <= 0 || !IsWindowVisible(m_hwnd) || IsIconic(m_hwnd)) return false;
        HDC target = GetDCEx(m_hwnd, nullptr, DCX_CACHE);
        if (!target) return false;
        HDC dc = CreateCompatibleDC(target);
        HBITMAP image = dc ? CreateCompatibleBitmap(target, width, height) : nullptr;
        HGDIOBJ old = image ? SelectObject(dc, image) : nullptr;
        bool ok = old != nullptr;
        if (ok) {
            RECT bar{0, m_barTop, width, client.bottom};
            SetViewportOrgEx(dc, 0, -top, nullptr);
            PaintMainBackground(dc);
            SetViewportOrgEx(dc, 0, 0, nullptr);
            for (HWND child : BarControls()) {
                if (!child || !IsWindowVisible(child) || child == m_staticVolPct) continue;
                RECT r{};
                GetClientRect(child, &r);
                if (IsRectEmpty(&r)) continue;
                POINT origin{};
                MapWindowPoints(child, m_hwnd, &origin, 1);
                int saved = SaveDC(dc);
                if (!saved) { ok = false; break; }
                SetViewportOrgEx(dc, origin.x, origin.y - top, nullptr);
                IntersectClipRect(dc, 0, 0, r.right, r.bottom);
                if (child == m_trackSeek || child == m_sliderVol || child == m_staticTime ||
                    child == m_endTime || child == m_staticSong || child == m_staticArtist) {
                    SendMessageW(child, WM_PRINTCLIENT, (WPARAM)dc, PRF_CLIENT);
                } else {
                    DRAWITEMSTRUCT item{};
                    item.hDC = dc;
                    item.hwndItem = child;
                    item.rcItem = r;
                    if (!IsWindowEnabled(child)) item.itemState |= ODS_DISABLED;
                    if (SendMessageW(child, BM_GETSTATE, 0, 0) & BST_PUSHED) item.itemState |= ODS_SELECTED;
                    DrawControl(item);
                }
                RestoreDC(dc, saved);
            }
            if (ok) ok = BitBlt(target, 0, top, width, height, dc, 0, 0, SRCCOPY) != FALSE;
            if (ok) RedrawWindow(m_hwnd, &bar, nullptr, RDW_VALIDATE | RDW_NOERASE | RDW_ALLCHILDREN);
            SelectObject(dc, old);
        }
        if (image) DeleteObject(image);
        if (dc) DeleteDC(dc);
        ReleaseDC(m_hwnd, target);
        return ok;
    }

    void InvalidateBottomBar() {
        for (HWND h : BarControls()) if (h && IsWindow(h)) InvalidateRect(h,nullptr,TRUE);
        RECT rc{};
        if (GetClientRect(m_hwnd,&rc) && m_barHeight>0) {
            RECT bar{0,rc.bottom-m_barHeight,rc.right,rc.bottom};
            InvalidateRect(m_hwnd,&bar,TRUE);
        }
    }

    // Native button press/release and focus notifications bypass PresentBottomBar.
    // Compose the corners and circular artwork together before touching the window.
    void DrawCoverButton(const DRAWITEMSTRUCT& item) {
        if (item.itemAction == ODA_FOCUS || IsRectEmpty(&item.rcItem)) return;
        const RECT& r = item.rcItem;
        const int w = r.right - r.left, h = r.bottom - r.top;
        HDC buffer = CreateCompatibleDC(item.hDC);
        HBITMAP image = buffer ? CreateCompatibleBitmap(item.hDC, w, h) : nullptr;
        HGDIOBJ old = image ? SelectObject(buffer, image) : nullptr;
        bool presented = false;
        if (old) {
            DRAWITEMSTRUCT copy = item;
            copy.hDC = buffer;
            copy.rcItem = {0, 0, w, h};
            DrawControl(copy);
            presented = BitBlt(item.hDC, r.left, r.top, w, h, buffer, 0, 0, SRCCOPY) != FALSE;
            SelectObject(buffer, old);
        }
        if (image) DeleteObject(image);
        if (buffer) DeleteDC(buffer);
        if (!presented) DrawControl(item);
    }

    void DrawControl(const DRAWITEMSTRUCT& d) {
        if (d.hwndItem==m_sidebar.hwnd) {m_sidebar.Draw(d);return;}
        auto dc=d.hDC;
        RECT rc=d.rcItem;
        const auto b=d.hwndItem;
        int state=SaveDC(dc);
        SelectObject(dc,GetStockObject(DC_BRUSH));
        SelectObject(dc,GetStockObject(NULL_PEN));
        SetBkMode(dc,TRANSPARENT);
        bool isTop = b==m_nav || b==m_find || b==m_gear;
        bool disabled = (d.itemState & ODS_DISABLED) != 0;
        bool selected = (d.itemState & ODS_SELECTED) != 0;

        if (b == m_empty) {
            RECT r = rc;
            InflateRect(&r, 2, 2);
            COLORREF bg = disabled ? m_palette.buttonDisabledBg
                                   : (selected ? m_palette.accentPressed : m_palette.accent);
            COLORREF fg = disabled ? m_palette.buttonDisabledText : m_palette.accentText;
            HBRUSH br = CreateSolidBrush(bg);
            HPEN pen = CreatePen(PS_SOLID, 1, bg);
            HGDIOBJ ob = SelectObject(dc, br);
            HGDIOBJ op = SelectObject(dc, pen);
            RoundRect(dc, r.left, r.top, r.right, r.bottom, 10, 10);
            SelectObject(dc, ob);
            SelectObject(dc, op);
            DeleteObject(br);
            DeleteObject(pen);
            wchar_t buf[100]{};
            GetWindowTextW(b, buf, 100);
            SelectObject(dc, m_hFont);
            SetTextColor(dc, fg);
            DrawTextW(dc, buf, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            RestoreDC(dc, state);
            return;
        }

        if (isTop) {
            DrawTopBackground(dc, b, rc.right - rc.left, rc.bottom - rc.top);
            if (selected) Theme::AlphaFillRect(dc, rc, m_palette.text, m_palette.dark ? 46 : 32);
        } else {
            bool bgPainted = DrawBarBackground(dc, b, rc.right - rc.left, rc.bottom - rc.top);
            if (!bgPainted) FillSolid(dc, rc, m_palette.barBg);
            if (selected && b != m_cover) {
                if (m_nowPlayingActive) Theme::AlphaFillRect(dc, rc, RGB(255, 255, 255), 40);
                else Theme::AlphaFillRect(dc, rc, m_palette.barSelBg, 90);
            }
        }
        wchar_t buf[100]{};
        GetWindowTextW(b,buf,100);
        std::wstring label=buf;
        SelectObject(dc,m_iconFont);
        COLORREF fg;
        if (disabled) fg = m_palette.textDisabled;
        else if (isTop) fg = m_palette.text;
        else if (m_nowPlayingActive) fg = m_palette.highContrast ? GetSysColor(COLOR_WINDOWTEXT) : RGB(236,242,252);
        else fg = m_palette.barText;
        if (!disabled) fg = LocalForeground(b, rc, fg);
        SetTextColor(dc,fg);
        if (b==m_find) {
            COLORREF penCol = fg;
            SelectObject(dc, GetStockObject(NULL_BRUSH));
            HPEN pen=CreatePen(PS_SOLID,2,penCol);
            SelectObject(dc,pen);
            Ellipse(dc,m_px(10),m_px(9),m_px(26),m_px(25));
            MoveToEx(dc,m_px(23),m_px(23),nullptr);
            LineTo(dc,m_px(30),m_px(30));
            SelectObject(dc,GetStockObject(NULL_PEN));
            DeleteObject(pen);
            label.clear();
        } else if (b==m_btnPlay || b==m_cover) {
            // Keep press feedback inside the round cover, including its fallback icon.
            const int inset = 2 + (b == m_cover && selected ? m_px(1) : 0);
            InflateRect(&rc, -inset, -inset);
            COLORREF circleColor = b==m_cover ? m_palette.accentSoft : m_palette.accent;
            bool artDrawn = b==m_cover && FillCoverArtAntiAliased(dc,rc,m_art);
            if (!artDrawn) FillCircleAntiAliased(dc,rc,circleColor);
            SetTextColor(dc, b==m_cover ? m_palette.accentOnSurface : m_palette.accentText);
            label=b==m_cover? L"♫" : m_audio.IsPlaying()&&!m_audio.IsFading()? L"" : L"▶";
            if (artDrawn) label.clear();
        } else if (b==m_btnMode) label=m_playback.Mode()==PlayMode::Sequential?L"≡":m_playback.Mode()==PlayMode::Shuffle?L"⤨":L"↻¹";
        else if (b==m_btnRestart) label=L"↺";
        else if (b==m_btnLocate) label=L"◎";
        else if (b==m_btnPrev) label=L"Ⅰ◀";
        else if (b==m_btnNext) label=L"▶Ⅰ";
        else if (b==m_btnLyrics && m_settings.lyricsShow) {
            COLORREF c = m_palette.accentOnSurface;
            if (m_nowPlayingActive)
                c = m_palette.highContrast ? GetSysColor(COLOR_HOTLIGHT)
                                           : Theme::Blend(m_palette.accent, RGB(255, 255, 255), 0.35);
            SetTextColor(dc, c);
        }
        DrawTextW(dc,label.c_str(),-1,&rc,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
        if (b==m_btnPlay && m_audio.IsPlaying() && !m_audio.IsFading())
            DrawPauseBars(dc,rc,m_palette.accentText,m_px(4),m_px(14),m_px(4));
        bool bottomBarButton = b==m_cover || b==m_btnMode || b==m_btnPrev || b==m_btnPlay ||
                               b==m_btnNext || b==m_btnRestart || b==m_btnLocate ||
                               b==m_btnLyrics || b==m_btnMute || b==m_more ||
                               b==m_nav || b==m_find || b==m_gear;
        if ((d.itemState&ODS_FOCUS) && !bottomBarButton) DrawFocusRect(dc,&rc);
        RestoreDC(dc,state);
    }

    void LoadArtwork(bool stopped = false) {
        m_artwork.Request(m_hwnd, stopped ? std::wstring{} : m_playback.CurrentPath());
        if (m_art) DeleteObject(m_art);
        m_art = nullptr;
    }

    void ArtworkReady() {
        auto result = m_artwork.Take();
        if (!result) return;
        ++m_monitor.artwork.count;
        m_monitor.artwork.totalMs += result->elapsedMs;
        if (!result->bitmap) return;
        if (m_art) DeleteObject(m_art);
        m_art = result->bitmap.release();
        PresentTrackArtwork();
    }

    // UpdateUI can synchronously draw individual buttons via WM_SETTEXT.
    // Keep the old backdrop until metadata, transport and times are all ready.
    void PresentTrackArtwork() {
        if (m_nowPlaying.Hwnd()) m_nowPlaying.SetCoverArt(m_art);
        if (!m_nowPlayingActive) {
            InvalidateRect(m_cover,nullptr,FALSE);
            return;
        }
        RECT client{};
        if (!GetClientRect(m_hwnd, &client) || !PresentBottomBar(client))
            InvalidateBottomBar();
    }
    void CenterWindow() {
        RECT rc;
        GetWindowRect(m_hwnd, &rc);
        int sw = GetSystemMetrics(SM_CXSCREEN);
        int sh = GetSystemMetrics(SM_CYSCREEN);
        SetWindowPos(m_hwnd, NULL,
            (sw - (rc.right - rc.left)) / 2,
            (sh - (rc.bottom - rc.top)) / 2,
            0, 0, SWP_NOSIZE | SWP_NOZORDER);
    }

    void OnSize(int w, int h) {
        LayoutControls();
        if (m_nowPlaying.Hwnd())
            m_nowPlaying.OnHostVisibilityChanged(w > 0 && h > 0 && IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd));
        SyncLyricClock();
    }
    void OnMinMaxInfo(MINMAXINFO* mmi) {
        mmi->ptMinTrackSize.x = m_px(MIN_W);
        mmi->ptMinTrackSize.y = m_px(MIN_H);
    }

    void ShowSearch() {
        m_searchOpen=true;
        LayoutControls();
        SetFocus(m_searchEdit);
        SendMessageW(m_searchEdit,EM_SETSEL,0,-1);
    }
    void ShowCommands(int group=-1) {
        if (group == 1) { ShowSettings(); return; }
        RECT r{};
        GetWindowRect(m_gear,&r);
        auto menu=group<0?m_mainMenu:GetSubMenu(m_mainMenu,group);
        if (menu) TrackPopupMenu(menu,TPM_RIGHTALIGN,r.right,r.bottom,0,m_hwnd,nullptr);
    }
    void More() {
        HMENU menu=CreatePopupMenu();
        AppendMenuW(menu,MF_STRING,1,L"播放模式");
        AppendMenuW(menu,MF_STRING,2,L"从头开始");
        AppendMenuW(menu,MF_STRING,3,L"定位当前歌曲");
        AppendMenuW(menu,MF_STRING,4,L"桌面歌词");
        RECT r{};
        GetWindowRect(m_more,&r);
        int cmd=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_BOTTOMALIGN,r.left,r.top,0,m_hwnd,nullptr);
        DestroyMenu(menu);
        HWND buttons[]={m_btnMode,m_btnRestart,m_btnLocate,m_btnLyrics};
        if (cmd) SendMessageW(buttons[cmd-1],BM_CLICK,0,0);
    }

public:
    bool FilterKey(const MSG& msg) {
        if (!m_warmClosed && RecordTiming::WarmEnabled() &&
            ((msg.message >= WM_MOUSEFIRST && msg.message <= WM_MOUSELAST) ||
             (msg.message >= WM_KEYFIRST && msg.message <= WM_KEYLAST)))
            m_lastPlayerInput = GetTickCount64();
        if (msg.message!=WM_KEYDOWN && msg.message!=WM_SYSKEYDOWN) return false;
        HWND h=msg.hwnd;
        if (h!=m_hwnd && GetParent(h)!=m_hwnd) return false;
        bool ctrl=GetKeyState(VK_CONTROL)<0;
        auto key=msg.wParam;
        if (msg.message==WM_SYSKEYDOWN && (key=='F'||key=='S'||key=='P')) {
            if (key=='P') ShowPersonalization();
            else ShowCommands(key=='F'?0:1);
            return true;
        }
        if (ctrl && key=='Z' && h==m_empty) { UndoRemove(); return true; }
        if (ctrl && key=='F') { ShowSearch(); return true; }
        if (key==VK_TAB) {
            auto next=GetNextDlgTabItem(m_hwnd,h==m_hwnd?nullptr:h,GetKeyState(VK_SHIFT)<0);
            if (next) SetFocus(next);
            return true;
        }
        if (h==m_trackSeek && key==VK_ESCAPE && m_userDraggingSeek) {
            m_userDraggingSeek=false;
            m_cancelSeek=true;
            ReleaseCapture();
            m_cancelSeek=false;
            UpdateTimeDisplay();
            UpdateSeekDisplay();
            return true;
        }
        if (m_nowPlayingActive) {
            if (key == VK_ESCAPE) { ExitNowPlaying(); return true; }
            if (ctrl && key == 'F') return true;
        }
        if (h==m_searchEdit) {
            if (key==VK_ESCAPE) {
                if (GetWindowTextLengthW(h)) SetWindowTextW(h,L"");
                else SetFocus(m_playlistView.Hwnd());
                return true;
            }
            if (key==VK_RETURN) {
                SetFocus(m_playlistView.Hwnd());
                m_playlistView.SelectPlaylistIndex(m_playlistView.PlaylistIndexAtRow(0));
                return true;
            }
            return false;
        }
        if (h==m_playlistView.Hwnd()) {
            if (ctrl && key=='Z') UndoRemove();
            else if (ctrl && key=='A') { ListView_SetItemState(h,-1,LVIS_SELECTED,LVIS_SELECTED); }
            else if (key==VK_ESCAPE) { ListView_SetItemState(h,-1,0,LVIS_SELECTED); }
            else if (key==VK_DELETE) RemoveSelected();
            else if (key==VK_RETURN || key==VK_APPS || (key==VK_F10 && GetKeyState(VK_SHIFT)<0)) {
                int row=ListView_GetNextItem(h,-1,LVNI_SELECTED|LVNI_FOCUSED);
                if (row<0) row=ListView_GetNextItem(h,-1,LVNI_SELECTED);
                if (row<0) return true;
                int i=m_playlistView.PlaylistIndexAtRow(row);
                if (key==VK_RETURN) OnPlaylistItemActivated(i);
                else {
                    RECT rc{};
                    ListView_GetItemRect(h,row,&rc,LVIR_BOUNDS);
                    POINT pt{30,rc.bottom};
                    ClientToScreen(h,&pt);
                    OnPlaylistContextMenu(i,pt);
                }
            } else return false;
            return true;
        }
        return false;
    }
private:

    void CancelSleep() {
        KillTimer(m_hwnd, TIMER_ID_SLEEP);
        m_sleep.Cancel();
        m_playback.ClearStopReservation();
        MarkPlaying();
    }

    void ClearStopAfter() {
        m_sleep.ClearTrack();
        m_playback.ClearStopReservation();
    }

    void ToggleStopAfter(const std::wstring& path) {
        if (m_sleep.Matches(path)) {
            ClearStopAfter();
        } else {
            if (!m_playback.TryScheduleStop(path)) {
                const auto previous = m_playback.ScheduledPath();
                const auto message = L"已预约下一首播放“" + previous.substr(previous.find_last_of(L"/\\") + 1)
                    + L"”。\n要将下一首替换为“" + path.substr(path.find_last_of(L"/\\") + 1)
                    + L"”并在播完后暂停吗？\n选择“否”将保留原设置。";
                if (MessageBoxW(m_hwnd, message.c_str(), L"替换下一首预约",
                                MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
                // Playback can advance while the modal dialog is open.
                if (!m_playback.TryScheduleStop(path, SamePath(previous, m_playback.ScheduledPath()))) return;
            }
            m_sleep.StopAfter(path);
        }
        MarkPlaying();
    }

    void SetSleepMinutes(unsigned minutes) {
        if (!minutes || minutes > SleepTimer::MaxMinutes) return;
        // WM_TIMER is just a wakeup. The monotonic deadline survives pauses and suspend.
        if (!SetTimer(m_hwnd, TIMER_ID_SLEEP, 1000, nullptr)) {
            CancelSleep();
            MessageBoxW(m_hwnd, L"无法启动倒计时，请重试。", L"定时停止播放", MB_ICONWARNING);
            return;
        }
        m_sleep.Start(minutes, GetTickCount64());
    }

    void CheckSleepDeadline() {
        if (!m_sleep.Consume(GetTickCount64())) return;
        m_playback.ClearStopReservation();
        MarkPlaying();
        KillTimer(m_hwnd, TIMER_ID_SLEEP);
        PauseImmediately();
    }

    void PauseImmediately() {
        if (!m_audio.IsLoaded() || m_audio.IsPaused()) return;
        CheckValidPlay();
        m_audio.Pause();
        StopListening();
        OnPlaybackStateChanged();
        UpdateTrayTip();
        if (m_settings.rememberProgress) SaveLastSong();
    }

    void RefreshSleepMenu(HMENU menu) {
        CheckSleepDeadline();
        std::wstring status = L"未设置定时";
        if (m_sleep.Counting()) {
            const auto seconds = (m_sleep.Remaining(GetTickCount64()) + 999) / 1000;
            wchar_t text[64];
            swprintf(text, 64, L"距暂停还剩 %02u:%02u:%02u", seconds / 3600, seconds / 60 % 60, seconds % 60);
            status = text;
            if (m_sleep.AfterTrack()) status += L" · 已设播完暂停";
        } else if (m_sleep.AfterTrack()) {
            status = L"已设播完暂停";
        }
        ModifyMenuW(menu, ID_SLEEP_STATUS, MF_BYCOMMAND | MF_STRING | MF_GRAYED,
                    ID_SLEEP_STATUS, status.c_str());
        CheckMenuItem(menu, ID_SLEEP_TRACK, m_sleep.Matches(m_playback.CurrentPath()) ? MF_CHECKED : MF_UNCHECKED);
        EnableMenuItem(menu, ID_SLEEP_TRACK, m_audio.IsLoaded() ? MF_ENABLED : MF_GRAYED);
        EnableMenuItem(menu, ID_SLEEP_CANCEL,
                       m_sleep.Counting() || m_sleep.AfterTrack() ? MF_ENABLED : MF_GRAYED);
    }

    void OnCommand(WPARAM wp, LPARAM lp) {
        WORD id = LOWORD(wp);
        HWND hCtrl = (HWND)lp;

        if (hCtrl == NULL) {
            switch (id) {
                case ID_FILE_ADD_FOLDER:      OpenFolder(true); break;
                case ID_FILE_REPLACE_LIBRARY: OpenFolder(false); break;
                case ID_FILE_ADDFILES:        AddFiles();   break;
                case ID_FILE_MATCH_LYRICS:    m_lyricsCtl.MatchAll(); break;
                case ID_FILE_EXPORT_PLAYLIST: ExportPlaylist(); break;
                case ID_UNDO_REMOVE:          UndoRemove();     break;
                case ID_FILE_EXIT:            OnRealClose(); break;
                case ID_SETTINGS_WINDOW: ShowSettings(); break;
                case ID_STARTUP_NOTHING:
                    m_settings.autoplay = 0;
                    UpdateSettingsMenu();
                    SaveSettings();
                    break;
                case ID_STARTUP_AUTOPLAY:
                    m_settings.autoplay = 1;
                    UpdateSettingsMenu();
                    SaveSettings();
                    break;
                case ID_SETTINGS_REMEMBER:
                    m_settings.rememberProgress = !m_settings.rememberProgress;
                    UpdateSettingsMenu();
                    break;
                case ID_SETTINGS_TRAY:
                    m_settings.trayMinimize = !m_settings.trayMinimize;
                    UpdateSettingsMenu();
                    break;
                case ID_SETTINGS_BALANCE:
                    m_settings.balanceEnabled = !m_settings.balanceEnabled;
                    m_audio.SetBalanceEnabled(m_settings.balanceEnabled);
                    UpdateSettingsMenu();
                    SaveSettings();
                    break;
                case ID_SETTINGS_LYRICS:
                    m_lyricsCtl.SetVisible(!m_settings.lyricsShow);
                    break;
                case ID_SETTINGS_LYRICS_OPTIONS:
                    m_lyricsCtl.ShowSettingsDialog();
                    break;
                case ID_SETTINGS_HOTKEYS:
                    ShowHotkeyDialog();
                    break;
                case ID_SETTINGS_STATS:
                    ShowStatsWindow();
                    break;
                case ID_SETTINGS_RESCAN_DURATIONS:
                    OnRescanDurations();
                    break;
                case ID_SETTINGS_ABOUT:
                    ShowAboutWindow();
                    break;
                case ID_SETTINGS_PERSONALIZE:
                    ShowPersonalization();
                    break;
                case ID_SLEEP_15: SetSleepMinutes(15); break;
                case ID_SLEEP_30: SetSleepMinutes(30); break;
                case ID_SLEEP_60: SetSleepMinutes(60); break;
                case ID_SLEEP_CUSTOM: {
                    const auto left = (m_sleep.Remaining(GetTickCount64()) + 59999) / 60000;
                    const auto minutes = ShowSleepMinutesDialog(m_hInst, m_hwnd, left ? left : 30);
                    if (minutes && IsWindow(m_hwnd)) SetSleepMinutes(minutes);
                    break;
                }
                case ID_SLEEP_TRACK:
                    if (m_audio.IsLoaded() && !m_playback.CurrentPath().empty()) {
                        ToggleStopAfter(m_playback.CurrentPath());
                    }
                    break;
                case ID_SLEEP_CANCEL: CancelSleep(); break;
                case ID_PLAY_SEQUENTIAL:
                    m_playback.SetMode(PlayMode::Sequential);
                    UpdateModeUI();
                    break;
                case ID_PLAY_REPEATONE:
                    m_playback.SetMode(PlayMode::RepeatOne);
                    UpdateModeUI();
                    break;
                case ID_PLAY_SHUFFLE:
                    m_playback.SetMode(PlayMode::Shuffle);
                    SyncShuffleAdditions();
                    UpdateModeUI();
                    break;
                case ID_SHUFFLE_CYCLE:
                case ID_SHUFFLE_SMART:
                    m_settings.smartShuffle = id == ID_SHUFFLE_SMART;
                    m_playback.Rounds().SetSmart(m_settings.smartShuffle);
                    SaveShuffle();
                    break;
                case ID_RESHUFFLE:
                    m_playback.Reshuffle();
                    SaveShuffle();
                    break;
                case ID_SPEED_025: ApplySpeed(0.25); break;
                case ID_SPEED_050: ApplySpeed(0.5);  break;
                case ID_SPEED_075: ApplySpeed(0.75); break;
                case ID_SPEED_100: ApplySpeed(1.0);  break;
                case ID_SPEED_125: ApplySpeed(1.25); break;
                case ID_SPEED_150: ApplySpeed(1.5);  break;
                case ID_SPEED_200: ApplySpeed(2.0);  break;
                case ID_SPEED_CUSTOM:
                    ShowSpeedInputDialog();
                    break;
                case ID_TRAY_PLAYPAUSE: TogglePlayback(); break;
                case ID_TRAY_PREV:      m_playback.Prev();        break;
                case ID_TRAY_NEXT:      m_playback.Next();        break;
                case ID_TRAY_RESTORE:
                    ShowWindow(m_hwnd, SW_RESTORE);
                    SetForegroundWindow(m_hwnd);
                    break;
                case ID_TRAY_MINIMIZE:
                    m_tray.Minimize();
                    break;
                case ID_TRAY_EXIT:
                    OnRealClose();
                    break;
            }
        } else {
            WORD code = HIWORD(wp);
            // 快速连续点击时 Windows 会把第二次点击作为 BN_DOUBLECLICKED 发送;
            // 与 BN_CLICKED 一样响应, 避免按钮出现"冷却"无法连续切换。
            if (code == BN_CLICKED || code == BN_DOUBLECLICKED) {
                if      (hCtrl == m_btnPlay) TogglePlayback();
                else if (hCtrl == m_btnPrev) m_playback.Prev();
                else if (hCtrl == m_btnNext) m_playback.Next();
                else if (hCtrl == m_btnMode) {
                    m_playback.CycleMode();
                    SyncShuffleAdditions();
                    UpdateModeUI();
                }
                else if (hCtrl == m_btnLocate) LocateCurrentSong();
                else if (hCtrl == m_btnRestart) RestartCurrentSong();
                else if (hCtrl == m_btnMute) ToggleMute();
                else if (hCtrl==m_btnLyrics) m_lyricsCtl.SetVisible(!m_settings.lyricsShow);
                else if (hCtrl==m_find) ShowSearch();
                else if (hCtrl==m_gear) ShowCommands();
                else if (hCtrl==m_nav) {
                    RECT cr{}; GetClientRect(m_hwnd,&cr);
                    const bool narrow = m_px.logical(cr.right)<=780;
                    if (narrow) m_openSide=!m_openSide;
                    else m_settings.sidebarCollapsed=!m_settings.sidebarCollapsed;
                    LayoutControls(true);
                    if (!narrow) SaveSettings();
                }
                else if (hCtrl==m_more) More();
                else if (hCtrl==m_cover) {
                    if (m_nowPlayingActive) ExitNowPlaying();
                    else EnterNowPlaying();
                }
                else if (hCtrl==m_empty) {
                    if (!m_playlistView.FilterQuery().empty()) SetWindowTextW(m_searchEdit,L"");
                    else if (m_source) Browse(0);
                    else AddFiles();
                }
            } else if (hCtrl==m_searchEdit && code==EN_KILLFOCUS) {
                m_searchOpen=false;
                PostMessageW(m_hwnd,WM_SIZE,0,0);
            } else if (code == EN_CHANGE && hCtrl == m_searchEdit) {
                OnSearchChanged();
            }
        }
    }

    // WM_HSCROLL
    void OnHScroll(WPARAM wp, LPARAM lp) {
        HWND hCtrl = (HWND)lp;
        WORD code = LOWORD(wp);

        if (hCtrl == m_trackSeek) {
            if (m_cancelSeek) return;
            int pos = (int)SendMessageW(m_trackSeek, TBM_GETPOS, 0, 0);
            double len = m_audio.GetLength();
            if (code == TB_THUMBTRACK) {
                m_userDraggingSeek = true;
                if (len > 0 && std::isfinite(len)) {
                    double p = len * pos / SEEK_RES;
                    SetWindowTextW(m_staticTime,FormatTime(p).c_str());
                    SetWindowTextW(m_endTime,FormatTime(len).c_str());
                }
            } else {
                m_userDraggingSeek = false;
                if (len > 0 && std::isfinite(len)) {
                    m_audio.SetPosition(len * pos / SEEK_RES);
                    UpdateTimeDisplay();
                    RefreshLyricPosition();
                }
                if (code == TB_ENDTRACK) {
                    if (m_settings.rememberProgress) SaveLastSong();
                }
            }
            InvalidateRect(m_trackSeek,nullptr,FALSE);
        } else if (hCtrl == m_sliderVol) {
            int vol = (int)SendMessageW(m_sliderVol, TBM_GETPOS, 0, 0);
            m_audio.SetVolume(vol);
            UpdateVolLabel();
            InvalidateRect(m_sliderVol,nullptr,FALSE);
        }
    }

    // WM_MOUSEWHEEL
    void OnMouseWheel(WPARAM wp) {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        int step = (delta > 0) ? 5 : -5;
        if (GetAsyncKeyState(VK_CONTROL) & 0x8000) step *= 2;
        int vol = (int)SendMessageW(m_sliderVol, TBM_GETPOS, 0, 0) + step;
        vol = (vol < 0) ? 0 : (vol > 100 ? 100 : vol);
        m_audio.SetVolume(vol);
        SendMessageW(m_sliderVol, TBM_SETPOS, TRUE, vol);
        UpdateVolLabel();
    }

    // ---- PlaylistViewListener ----
    PlaylistManager& Library() { return m_source ? m_library : m_playlist; }

    SongPaths SourcePaths(PlaylistId id) {
        if (auto p = m_store.Data().List(id)) return p->paths;
        SongPaths result;
        for (auto& song : Library().GetSongs()) result.push_back(song.filePath);
        return result;
    }

    void SyncShuffleAdditions() {
        if (m_playback.Mode() != PlayMode::Shuffle) return;
        auto id = m_playback.Origin();
        if (id && !m_store.Data().List(id)) return; // Deleted playlists keep playing their snapshot.
        auto paths = SourcePaths(id);
        if (paths.size() <= m_playback.Paths().size()) return;
        // Keep existing indices stable even if the view has been sorted differently.
        auto queue = m_playback.Paths();
        std::set<std::wstring, PathLess> known(queue.begin(),queue.end());
        for (auto& path : paths)
            if (known.insert(path).second) queue.push_back(std::move(path));
        m_playback.RestoreQueueOrder(std::move(queue));
        RefreshPreferences();
    }

    int FindInView(const std::wstring& path) const {
        if (!path.empty())
            for (int i = 0; i < m_playlist.GetCount(); ++i)
                if (SamePath(path, m_playlist.GetFile(i))) return i;
        return -1;
    }

    void MarkPlaying() {
        m_playlistView.Mark(FindInView(m_playback.CurrentPath()),
            !m_audio.IsPlaying() || m_audio.IsFading(), FindInView(m_playback.ScheduledPath()),
            FindInView(m_sleep.Target()));
    }

    void Browse(PlaylistId id) {
        if (id == m_source) return;
        auto target = m_store.Data().List(id);
        if (id && !target) return;
        m_sortBySource[m_source] = {m_playlistView.SortColumn(), m_playlistView.SortAscending()};
        if (!m_source) std::swap(m_library, m_playlist);
        m_playlist.Clear();
        if (!id) std::swap(m_playlist, m_library);
        else {
            std::map<std::wstring, const SongInfo*, PathLess> known;
            for (auto& song : m_library.GetSongs()) known.emplace(song.filePath, &song);
            for (auto& path : target->paths) {
                auto it = known.find(path);
                if (it != known.end()) m_playlist.GetSongs().push_back(*it->second);
                else m_playlist.AddFile(path);
            }
        }
        m_source = id;
        m_sidebar.Reload(id);
        ClearUndo();
        auto sort = m_sortBySource.try_emplace(id, 0, true).first->second;
        m_playlistView.SetSortState(sort.first, sort.second);
        m_playlistView.Refresh();
        MarkPlaying();
        UpdateUI();
    }

    void ClearUndo() {
        m_actions.Clear();
        UpdateUndoMenuState();
    }

    void TogglePlayback() {
        if (m_audio.IsLoaded() && !m_playback.CurrentPath().empty()) m_playback.TogglePause();
        else {
            auto selected = m_playlistView.Selected();
            if (!selected.empty()) OnPlaylistItemActivated(selected.front());
            else if (m_playback.Mode() == PlayMode::Shuffle) m_playback.StartQueue(m_source, SourcePaths(m_source));
            else if (!m_playlistView.Visible().empty()) OnPlaylistItemActivated(m_playlistView.Visible().front());
        }
    }

    void OnPlaylistItemActivated(int index) override {
        SongPaths paths;
        int at = -1;
        for (int i : m_playlistView.PlaybackOrder()) {
            if (index == i) at = (int)paths.size();
            paths.push_back(m_playlist.GetFile(i));
        }
        m_playback.PlayQueue(m_source, std::move(paths), at);
    }

    void OnPlaylistColumnClicked(int column) override {
        m_playlistView.ApplyColumnClick(column);
    }

    void OnPlaylistRefreshStarting() override { m_durationScan.ApplyCache(); }
    void OnPlaylistRefreshed() override {
        Heading();
        MarkPlaying();
        if (m_durationScan.EnqueueMissing())
            SetTimer(m_hwnd, TIMER_ID_DURATION_SCAN, 500, NULL);
        else
            KillTimer(m_hwnd, TIMER_ID_DURATION_SCAN);
    }

    void OnDurationUpdated(int playlistIndex) override {
        m_playlistView.UpdateRow(playlistIndex);
    }

    void OnPlaylistContextMenu(int index, POINT pt) override {
        const auto path = m_playlist.GetFile(index);
        SongPaths songs;
        for (int i : m_playlistView.Selected()) songs.push_back(m_playlist.GetFile(i));
        if (songs.empty()) songs.push_back(path);
        const bool single = songs.size() == 1;
        bool scheduled = SamePath(path, m_playback.ScheduledPath());
        bool marked = m_sleep.Matches(path);
        UINT playable = MF_STRING | (m_playlist.GetSong(index).missing ? MF_GRAYED : 0);
        HMENU menu = CreatePopupMenu();
        struct Speed { int id; const wchar_t* label; double value; };
        const Speed speeds[] = {
            {ID_SPEED_025,L"0.25x",0.25}, {ID_SPEED_050,L"0.5x",0.5},
            {ID_SPEED_075,L"0.75x",0.75}, {ID_SPEED_100,L"1x",1},
            {ID_SPEED_125,L"1.25x",1.25}, {ID_SPEED_150,L"1.5x",1.5},
            {ID_SPEED_200,L"2x",2}
        };
        if (single) {
            AppendMenuW(menu, playable, 3101, L"播放(&P)");
            AppendMenuW(menu, scheduled ? MF_STRING : playable, 3102,
                        scheduled ? L"取消预约" : L"下一首播放(&N)");
            AppendMenuW(menu, marked ? MF_STRING : playable, 3111,
                        marked ? L"取消播完暂停" : L"播完暂停");
            HMENU speed = CreatePopupMenu();
            for (auto& v : speeds)
                AppendMenuW(speed, MF_STRING | (m_audio.GetSpeed()==v.value ? MF_CHECKED : 0),v.id,v.label);
            AppendMenuW(speed, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(speed, MF_STRING, ID_SPEED_CUSTOM, L"自定义...");
            AppendMenuW(menu, MF_POPUP | playable, (UINT_PTR)speed, L"倍速播放");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
        AppendMenuW(menu, MF_STRING, 3107, L"添加到歌单…");
        if (single) {
            AppendMenuW(menu, playable, 3103, L"在文件管理器中定位(&L)");
        }
        HMENU lyrics = CreatePopupMenu();
        AppendMenuW(lyrics, single ? playable : MF_STRING, 3108, L"自动匹配歌词(&A)");
        if (single) {
            AppendMenuW(lyrics, playable, 3106, m_lyricsCtl.Bound(path) ?
                        L"重新匹配歌词(&M)…" : L"手动匹配歌词(&M)…");
            AppendMenuW(lyrics, m_lyricsCtl.Bound(path) ? MF_STRING : MF_GRAYED, 3109, L"取消匹配");
            AppendMenuW(lyrics, MF_STRING, 3110, L"在文件管理器中定位歌词");
        }
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)lyrics, L"歌词(&M)");
        if (single) {
            AppendMenuW(menu, playable, 3105, L"属性(&T)");
        }
        auto remove = std::wstring(m_source ? L"从歌单移除" : L"从列表中移除");
        if (!single) remove += L"（"+std::to_wstring(songs.size())+L" 首）";
        AppendMenuW(menu, MF_STRING, 3104, remove.c_str());
        AppendMenuW(menu, MF_STRING | (m_actions.CanUndo(m_source)?0:MF_GRAYED),
                    ID_UNDO_REMOVE, L"撤销移除(&U)");
        int cmd=TrackPopupMenu(menu,TPM_RETURNCMD,pt.x,pt.y,0,m_hwnd,nullptr);
        DestroyMenu(menu);
        switch (cmd) {
        case 3107:
            m_sidebar.AddTo(pt,songs,m_source);
            SyncShuffleAdditions();
            break;
        case 3101: OnPlaylistItemActivated(index); break;
        case 3102:
            if (scheduled) m_playback.SchedulePath(L"");
            else if (!m_audio.IsLoaded()) OnPlaylistItemActivated(index);
            else m_playback.SchedulePath(path);
            MarkPlaying();
            break;
        case 3111: ToggleStopAfter(path); break;
        case 3103: {
            auto param=L"/select,\""+path+L"\"";
            ShellExecuteW(m_hwnd,L"open",L"explorer.exe",param.c_str(),nullptr,SW_SHOWNORMAL);
            break;
        }
        case 3106: m_lyricsCtl.Manual(path); break;
        case 3109: m_lyricsCtl.Remove(path); break;
        case 3110: m_lyricsCtl.Locate(path); break;
        case 3108: {
            std::vector<LyricMatch::Track> tracks;
            auto selected = m_playlistView.Selected();
            if (selected.empty()) selected.push_back(index);
            for (int i : selected) {
                const auto& song = m_playlist.GetSong(i);
                if (!song.missing) tracks.push_back({song.filePath, song.title, song.artist});
            }
            m_lyricsCtl.ScanTracks(std::move(tracks));
            break;
        }
        case 3104: RemoveSelected(); break;
        case 3105: {
            SHELLEXECUTEINFOW sei{sizeof(sei)};
            sei.lpVerb=L"properties";
            sei.lpFile=path.c_str();
            sei.nShow=SW_SHOW;
            sei.fMask=SEE_MASK_INVOKEIDLIST;
            ShellExecuteExW(&sei);
            break;
        }
        case ID_UNDO_REMOVE: UndoRemove(); break;
        case ID_SPEED_CUSTOM: ShowSpeedInputDialog(); break;
        default:
            for (auto& v:speeds) if (cmd==v.id) {
                OnPlaylistItemActivated(index);
                if (SamePath(path,m_playback.CurrentPath())) ApplySpeed(v.value);
                break;
            }
        }
    }

    void ApplySharedPlayback(bool changed = false) {
        using Mode = Settings::SharedPlayback;
        if (changed) m_muteUntil = 0;
        const bool playing = m_audio.IsPlaying() && !m_audio.IsFading();
        const auto mode = playing ? OtherAppPolicy(m_settings) : Mode::Allow;
        if (mode == Mode::Mute) m_muteUntil = GetTickCount64() + 1200;
        if (mode == Mode::Pause) {
            m_muteUntil = 0;
            PauseImmediately();
        }
        m_audio.SetExternalMute(GetTickCount64() < m_muteUntil);
    }

    // Timer
    void OnTimer() {
        ApplySharedPlayback();
        CheckValidPlay();
        if (m_audio.IsLoaded() && !m_userDraggingSeek) {
            UpdateSeekDisplay();
            UpdateTimeDisplay();
            SyncLyricClock();
            // 兜底: 暂停淡出的同步回调若丢失(休眠/设备丢失), 到点主动收尾, 否则会一直卡在"正在播放"
            if (m_audio.IsFadeStuck()) {
                Log(L"暂停淡出超时未完成, 主动收尾为已暂停");
                m_audio.FinishPendingPause();
                StopListening();
                UpdateUI();
                UpdateTrayTip();
            }
            // 兜底对账: 设备丢失/休眠等导致播放状态与真实输出脱节时, 半秒内自愈并刷新界面与托盘
            if (m_audio.SyncState()) {
                if (m_audio.IsPlaying()) StartListening(); else StopListening();
                UpdateUI();
                UpdateTrayTip();
            }
            if (++m_saveTick >= 20) {
                m_saveTick = 0;
                if (m_settings.rememberProgress)
                    SaveLastSong();
                // Periodically flush session time to disk so forced shutdown
                // loses at most one interval (~10 s) of listening history
                if (m_listening) {
                    StopListening();
                    StartListening();
                }
                SaveStats();
            }
        }
    }

    // ---- NowPlayingViewListener ----
    void OnNowPlayingBack() override { ExitNowPlaying(); }
    void OnNowPlayingTogglePlayback() override { TogglePlayback(); }
    void OnNowPlayingToggleTranslation() override {
        m_lyricsCtl.OnTranslationChanged(!m_lyricsCtl.ShowTranslation());
    }

    void SyncLyricClock(bool hidden = false) {
        // The visible record page already samples on its animation timer.
        bool page = m_nowPlayingActive && !hidden && IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd);
        bool need = !page && m_lyricsCtl.Visible() && m_lyricsCtl.HasLyrics() &&
                    m_lyricsCtl.IsSynced() && m_audio.IsPlaying() && !m_audio.IsFading();
        if (need == m_desktopClock) return;
        if (need) m_desktopClock = SetTimer(m_hwnd, TIMER_ID_LYRIC_CLOCK, 55, nullptr) != 0;
        else {
            KillTimer(m_hwnd, TIMER_ID_LYRIC_CLOCK);
            m_desktopClock = false;
        }
    }
    void RefreshLyricPosition() {
        int index = m_lyricsCtl.Tick();
        if (m_nowPlayingActive) m_nowPlaying.SetCurrentLyric(index);
    }
    void OnLyricClock() override {
        if (!m_userDraggingSeek) RefreshLyricPosition();
    }
    void OnLyricOffset(int direction) override {
        if (!m_lyricsCtl.AdjustOffset(direction)) return;
        m_nowPlaying.SetOffset(m_lyricsCtl.Offset());
        RefreshLyricPosition();
        if (!SetTimer(m_hwnd, TIMER_ID_LYRIC_SAVE, 600, nullptr)) m_lyricsCtl.SaveOffsets();
    }
    void OnLyricSeek(int raw) override {
        if (!m_audio.IsLoaded()) return;
        double target = m_lyricsCtl.SeekTarget(raw, m_audio.GetLength());
        if (target < 0) return;
        m_audio.SetPosition(target);
        UpdateSeekDisplay();
        UpdateTimeDisplay();
        RefreshLyricPosition();
        m_nowPlaying.ResumeFollow();
        if (m_settings.rememberProgress) SaveLastSong();
    }

    void UpdateNowPlayingLyrics() {
        SyncLyricClock();
        m_nowPlaying.SetOffset(m_lyricsCtl.Offset());
        if (!m_nowPlaying.Hwnd()) return;
        m_nowPlaying.SetLyrics(m_lyricsCtl.Lines(), m_lyricsCtl.IsSynced(),
                               m_lyricsCtl.CurrentLine(), m_lyricsCtl.EmptyText(),
                               m_lyricsCtl.ShowTranslation());
    }

    void EnterNowPlaying() {
        if (m_nowPlayingActive) return;
        if (!m_warmClosed && RecordTiming::WarmEnabled()) {
            m_warmClosed = true;
            KillTimer(m_hwnd, TIMER_ID_FONT_WARMUP);
            m_warmTitle.clear();
            m_warmArtist.clear();
            if (!m_warmCount) RecordTiming::Lifecycle(L"warm_skipped_early_entry", LaunchMs());
        }
        RecordTiming trace(true, m_runtimePrefs.wallpaperEnabled);
        const auto start = ResourceMonitor::Clock::now();
        m_returnFocus = GetFocus();
        m_nowPlayingActive = true;
        {
            RecordTiming::Scope sync(RecordTiming::lyrics);
            UpdateNowPlayingLyrics();
        }
        LayoutControls();
        RecordTiming::Scope focusTime(RecordTiming::focus);
        if (m_nowPlaying.Hwnd()) {
            m_nowPlaying.SetPlaybackState(m_audio.IsPlaying() && !m_audio.IsFading());
            SetFocus(m_nowPlaying.Hwnd());
        }
        m_monitor.enter.Add(start);
    }

    void ExitNowPlaying(bool restoreFocus = true) {
        if (!m_nowPlayingActive) return;
        RecordTiming trace(false, m_runtimePrefs.wallpaperEnabled);
        const auto start = ResourceMonitor::Clock::now();
        m_nowPlayingActive = false;
        LayoutControls();
        SyncLyricClock();
        if (restoreFocus) {
            HWND target = m_returnFocus;
            if (!target || !IsWindow(target) || !IsWindowVisible(target))
                target = m_playlistView.Hwnd();
            if (target) SetFocus(target);
        }
        m_returnFocus = nullptr;
        m_monitor.leave.Add(start);
    }

    // ---- PlaybackListener ----
    void OnPlaybackLoadStarted(int) override {
        m_cancelSeek=true;
        if (GetCapture()==m_trackSeek) ReleaseCapture();
        m_cancelSeek=false;
        m_userDraggingSeek=false;
        KillTimer(m_hwnd, TIMER_ID_SEEK);
        InvalidateRect(m_trackSeek,nullptr,FALSE);
        StopListening();  // 关闭上一段计时，避免换歌/加载间隙被计入听歌时长
    }

    void OnSongLoaded(int) override {
        CheckValidPlay();
        m_plays.Begin(m_playback.CurrentPath(), m_audio.GetLength(), m_audio.GetRenderedMediaSeconds());
        LoadArtwork();
        m_lyricsCtl.LoadForCurrentSong();
    }

    void TracePlayback(const wchar_t* event) {
        if (m_monitor.Enabled())
            LogPlaybackEvent(event, m_playback.CurrentPath(), m_audio.GetPosition(), m_audio.GetLength());
    }

    void OnPlaybackStarted(int index) override {
        TracePlayback(L"start");
        StartListening();
        auto path = m_playback.CurrentPath();

        UpdateUI();
        int visible = FindInView(path);

        double len = m_audio.GetLength();
        MetadataParser::TrackTags fileTags;
        MetadataParser::ParseFileTags(path, fileTags);
        std::wstring artist = Utf8OrAnsiToWide(fileTags.artist);
        std::wstring title = Utf8OrAnsiToWide(fileTags.title);
        std::wstring album = Utf8OrAnsiToWide(fileTags.album);
        if (title.empty() && artist.empty()) {
            std::wstring meta = m_audio.GetFormattedMetadata();
            size_t dash = meta.find(L" - ");
            if (dash != std::wstring::npos) {
                artist = meta.substr(0, dash);
                title  = meta.substr(dash + 3);
            } else {
                title = meta;
            }
        }

        if (visible >= 0) m_playlist.UpdateMetadata(visible, artist, title, album, len);
        // 播放已知时长, 写入缓存供下次启动直接恢复
        if (len > 0)
            m_durationCache.Put(path, len);
        if (visible >= 0) m_playlistView.UpdateRow(visible);

        UpdateNowPlayingStatus(index);
        UpdateSeekDisplay();
        UpdateTimeDisplay();
        PresentTrackArtwork();
        SetTimer(m_hwnd, TIMER_ID_SEEK, 500, NULL);
        m_saveTick = 0;
        ApplySharedPlayback();
        UpdateTrayTip();
    }

    void OnPlaybackStateChanged() override {
        TracePlayback(m_audio.IsFading() || !m_audio.IsPlaying() ? L"pause" : L"resume");
        if (m_audio.IsFading() || !m_audio.IsPlaying()) {
            // 暂停淡出进行中: 状态先按"已暂停"显示, 托盘等淡出完成再刷
            UpdateNowPlayingStatus(m_playback.CurrentIndex());
        } else {
            StartListening();
            UpdateNowPlayingStatus(m_playback.CurrentIndex());
            SetTimer(m_hwnd, TIMER_ID_SEEK, 500, NULL);
            ApplySharedPlayback();
            UpdateTrayTip();
        }
        UpdateUI();
    }

    void OnFadeCompleted() override {
        StopListening();
        UpdateNowPlayingStatus(m_playback.CurrentIndex());
        UpdateUI();
        UpdateTrayTip();
    }

    void OnPlaybackEnded() override {
        TracePlayback(L"end");
        CheckValidPlay();
        KillTimer(m_hwnd, TIMER_ID_SEEK);
    }

    void OnPlaybackStopped() override {
        TracePlayback(L"stop");
        KillTimer(m_hwnd,TIMER_ID_SEEK);
        LoadArtwork(true);
        StopListening();  // 播放完毕，关闭计时，避免空闲时间被计入
        SetSongLines(L"播放完毕", L"");
        if (m_nowPlaying.Hwnd()) {
            m_nowPlaying.SetTrack(L"", L"播放完毕", L"", false);
            m_nowPlaying.SetPlaybackState(false);
        }
        UpdateSeekDisplay();
        UpdateTimeDisplay();
        EnableWindow(m_trackSeek, FALSE);
        UpdateUI();
        PresentTrackArtwork();
        UpdateTrayTip();  // 否则托盘会一直挂着刚放完的那首歌
    }

    void OnPlaybackFailed(int index, const std::wstring& error) override {
        std::wstring path;
        if (index >= 0 && index < m_playback.Count()) path = m_playback.Paths()[index];
        std::wstring displayName = PathUtil::DisplayName(path);
        LogPlaybackEvent(L"failed", path, 0, 0);
        WriteLog(L"加载文件失败 [%ls]: %ls", error.c_str(), path.c_str());
        if (!m_audio.IsLoaded())
            SetSongLines(L"无法加载: " + displayName + L" (" + error + L")", L"");
        MessageBoxW(m_hwnd,
            (L"无法加载文件:\n" + path + L"\n\n错误原因: " + error).c_str(),
            L"播放失败", MB_OK | MB_ICONWARNING);
    }

    void OnPlaybackRestored(int index, bool playing) override {
        TracePlayback(playing ? L"restore_playing" : L"restore_paused");
        UpdateUI();
        MarkPlaying();
        UpdateTimeDisplay();
        UpdateSeekDisplay();
        if (playing) {
            StartListening();
            UpdateNowPlayingStatus(index);
            SetTimer(m_hwnd, TIMER_ID_SEEK, 500, NULL);
            m_saveTick = 0;
            ApplySharedPlayback();
        } else {
            UpdateNowPlayingStatus(index);
        }
        PresentTrackArtwork();
        UpdateTrayTip();
    }

    int MeasureMarqueeLine(const MarqueeLine& line) {
        if (!line.hwnd || line.text.empty()) return 0;
        HDC dc = GetDC(line.hwnd);
        HFONT font = (HFONT)SendMessageW(line.hwnd, WM_GETFONT, 0, 0);
        HGDIOBJ old = font ? SelectObject(dc, font) : nullptr;
        SIZE sz{};
        GetTextExtentPoint32W(dc, line.text.c_str(), (int)line.text.size(), &sz);
        if (old) SelectObject(dc, old);
        ReleaseDC(line.hwnd, dc);
        return (int)sz.cx;
    }

    void RecalcMarqueeLine(MarqueeLine& line, bool resetPhase) {
        if (!line.hwnd) return;
        RECT rc{};
        GetClientRect(line.hwnd, &rc);
        int oldView = line.viewWidth;
        bool oldOverflow = line.overflow;
        line.viewWidth = std::max(0, (int)rc.right);
        line.textWidth = MeasureMarqueeLine(line);
        line.overflow = line.viewWidth > 0 && line.textWidth > line.viewWidth;
        if (resetPhase || oldView != line.viewWidth || oldOverflow != line.overflow) {
            line.phaseMs = 0;
            line.x = 0;
        } else if (line.overflow) {
            line.x = Marquee::OffsetAt(line.phaseMs, line.textWidth, line.viewWidth);
        }
        InvalidateRect(line.hwnd, nullptr, FALSE);
    }

    void UpdateMarqueeTimer() {
        bool need = (m_marqueeTitle.overflow || m_marqueeArtist.overflow) &&
                    !IsIconic(m_hwnd) && IsWindowVisible(m_hwnd);
        if (need && !m_marqueeTimerOn) {
            m_marqueeLastTick = GetTickCount64();
            SetTimer(m_hwnd, TIMER_ID_MARQUEE, Marquee::kFrameMs, nullptr);
            m_marqueeTimerOn = true;
        } else if (!need && m_marqueeTimerOn) {
            KillTimer(m_hwnd, TIMER_ID_MARQUEE);
            m_marqueeTimerOn = false;
        }
    }

    void RefreshMarqueeLines(bool resetPhase) {
        if (!m_staticSong) return;
        RecalcMarqueeLine(m_marqueeTitle, resetPhase);
        RecalcMarqueeLine(m_marqueeArtist, resetPhase);
        UpdateMarqueeTimer();
    }

    void OnMarqueeTimer() {
        unsigned long long now = GetTickCount64();
        unsigned long long dt = now - m_marqueeLastTick;
        m_marqueeLastTick = now;
        if (IsIconic(m_hwnd) || !IsWindowVisible(m_hwnd)) {
            UpdateMarqueeTimer();
            return;
        }
        for (MarqueeLine* line : {&m_marqueeTitle, &m_marqueeArtist}) {
            if (!line->overflow) continue;
            if (!line->hovered) line->phaseMs += dt;
            int nx = Marquee::OffsetAt(line->phaseMs, line->textWidth, line->viewWidth);
            if (nx != line->x) {
                line->x = nx;
                InvalidateRect(line->hwnd, nullptr, FALSE);
            }
        }
    }

    void SetMarqueeText(MarqueeLine& line, const std::wstring& text) {
        if (!line.hwnd) return;
        if (line.text == text) return;
        line.text = text;
        // Store the native caption for accessibility without STATIC's immediate
        // WM_CTLCOLORSTATIC repaint. MarqueeProc paints the actual bar backdrop.
        DefWindowProcW(line.hwnd, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(line.text.c_str()));
        RecalcMarqueeLine(line, true);
        UpdateMarqueeTimer();
    }

    void SetSongLines(const std::wstring& title, const std::wstring& artist) {
        SetMarqueeText(m_marqueeTitle, title);
        SetMarqueeText(m_marqueeArtist, artist);
    }

    void UpdateNowPlayingStatus(int index) {
        auto path = m_playback.CurrentPath();
        if (path.empty()) return;
        std::wstring meta = m_audio.GetFormattedMetadata();
        std::wstring title, artist;
        if (meta.empty()) {
            title = PathUtil::DisplayName(path);
        } else {
            auto dash = meta.find(L" - ");
            if (dash != std::wstring::npos) {
                artist = meta.substr(0, dash);
                title = meta.substr(dash + 3);
            } else {
                title = meta;
            }
        }
        if (title.empty()) title = PathUtil::DisplayName(path);
        double speed = m_audio.GetSpeed();
        std::wstring second = artist;
        if (std::isfinite(speed) && speed != 1.0) {
            wchar_t sb[24];
            swprintf(sb, 24, L"%.2gx", speed);
            std::wstring tag = L"(" + std::wstring(sb) + L")";
            if (!second.empty()) second += L" ";
            second += tag;
        }
        SetSongLines(title, second);
        if (m_nowPlaying.Hwnd())
            m_nowPlaying.SetTrack(path, title, second, true);
    }

    // Open folder
    void OpenFolder(bool append) {
        BROWSEINFOW bi = {};
        bi.hwndOwner = m_hwnd;
        bi.lpszTitle = append ? L"添加文件夹（保留已有歌曲）" : L"选择用于替换音乐库的文件夹";
        bi.ulFlags   = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_NONEWFOLDERBUTTON;

        LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
        if (!pidl) return;

        wchar_t path[MAX_PATH]{};
        bool valid = SHGetPathFromIDListW(pidl, path);
        CoTaskMemFree(pidl);
        if (!valid) return;
        if (append) {
            auto paths = SourcePaths(LibraryId);
            SongImport batch(paths);
            const auto errors = PlaylistManager::VisitFiles(path, [&](const auto& file) { batch.Append(file); });
            CommitAdditions(paths, batch, true, errors);
            return;
        }
        if (!Library().IsEmpty() && MessageBoxW(m_hwnd, L"替换音乐库？个人歌单和音乐文件会保留。",
            L"替换音乐库", MB_OKCANCEL|MB_DEFBUTTON2) != IDOK) return;

        PlaylistManager candidate;
        if (candidate.ScanFolder(path)) {
            MessageBoxW(m_hwnd, L"部分目录无法完整扫描，已保留原音乐库。", L"替换音乐库", MB_ICONWARNING);
            return;
        }
        if (candidate.IsEmpty()) {
            const auto msg = L"没有找到支持的音频文件，保留原音乐库。\n支持的文件类型为 " + AudioFormats::Patterns();
            MessageBoxW(m_hwnd,msg.c_str(),L"替换音乐库",MB_ICONINFORMATION);
            return;
        }
        SongPaths paths;
        for (auto& song:candidate.GetSongs()) paths.push_back(song.filePath);
        if (!m_stateStore.ReplacePlaylist(paths)) {
            MessageBoxW(m_hwnd,L"无法写入音乐库，原数据已保留。",L"替换音乐库",MB_ICONWARNING);
            return;
        }
        Browse(0);
        ClearUndo();
        SaveLastFolder(path);
        m_playlist=std::move(candidate);
        if (!m_playback.Origin() && FindInView(m_sleep.Target()) < 0) ClearStopAfter();
        m_lyricsCtl.MatchAll(true);
        m_playlistView.SetSortState(1,true);
        m_playlistView.Refresh();
        if (!m_playback.Origin() || !m_audio.IsLoaded()) m_playback.StartQueue(0,std::move(paths));
        UpdateUI();
    }

    // Add files
    void AddFiles() {
        wchar_t buf[65536] = {};

        OPENFILENAMEW ofn = {};
        ofn.lStructSize     = sizeof(ofn);
        ofn.hwndOwner       = m_hwnd;
        ofn.lpstrFile       = buf;
        ofn.nMaxFile        = 65536;
        const auto filter = AudioFormats::FileFilter();
        ofn.lpstrFilter     = filter.c_str();
        ofn.nFilterIndex    = 1;
        ofn.Flags           = OFN_ALLOWMULTISELECT | OFN_EXPLORER |
                              OFN_HIDEREADONLY | OFN_FILEMUSTEXIST |
                              OFN_LONGNAMES | OFN_NOCHANGEDIR;

        if (!GetOpenFileNameW(&ofn)) return;

        std::wstring dir = buf;
        size_t offset = dir.size()+1;
        auto paths=SourcePaths(LibraryId);
        SongImport batch(paths);
        if (!buf[offset]) batch.Append(dir);
        else while (buf[offset]) {
            batch.Append(dir+L"\\"+(buf+offset));
            offset+=wcslen(buf+offset)+1;
        }
        CommitAdditions(paths, batch, false, 0);
    }

    void CommitAdditions(SongPaths& paths, const SongImport& batch, bool folder, size_t errors) {
        const auto previous = paths.size() - batch.added;
        const auto summary = batch.Summary(folder, errors);
        const auto title = folder ? L"添加文件夹" : L"添加歌曲";
        if (!batch.added) {
            MessageBoxW(m_hwnd,summary.c_str(),title,MB_ICONINFORMATION);
            return;
        }
        if (!m_stateStore.ReplacePlaylist(paths)) {
            MessageBoxW(m_hwnd,L"无法写入音乐库，原数据已保留。",title,MB_ICONWARNING);
            return;
        }
        Browse(0);
        for (size_t i=previous;i<paths.size();++i) m_playlist.AddFile(paths[i]);
        m_lyricsCtl.MatchAll(true);
        m_playlistView.Refresh();
        if (previous==0 && !m_audio.IsLoaded()) m_playback.StartQueue(0,std::move(paths));
        else if (!m_playback.Origin()) SyncShuffleAdditions();
        UpdateUI();
        if (!summary.empty()) MessageBoxW(m_hwnd,summary.c_str(),title,MB_ICONINFORMATION);
    }

    // Export playlist to JSON file
    void ExportPlaylist() {
        if (m_playlist.IsEmpty()) {
            MessageBoxW(m_hwnd, L"播放列表为空，没有可导出的内容。", L"导出歌单", MB_OK | MB_ICONINFORMATION);
            return;
        }

        wchar_t filePath[MAX_PATH] = {};
        OPENFILENAMEW ofn = {};
        ofn.lStructSize  = sizeof(ofn);
        ofn.hwndOwner    = m_hwnd;
        ofn.lpstrFile    = filePath;
        ofn.nMaxFile     = MAX_PATH;
        ofn.lpstrFilter  = L"JSON 文件 (*.json)\0*.json\0所有文件 (*.*)\0*.*\0";
        ofn.nFilterIndex = 1;
        ofn.lpstrDefExt  = L"json";
        ofn.Flags        = OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;

        if (!GetSaveFileNameW(&ofn)) return;

        // Build JSON
        std::string json = "{\n";
        json += "  \"playlist\": [\n";
        for (int i = 0; i < m_playlist.GetCount(); i++) {
            const auto& song = m_playlist.GetSong(i);
            char fileBuf[1024], titleBuf[512], artistBuf[256], albumBuf[256];
            snprintf(fileBuf,  sizeof(fileBuf),  "%ls", song.filePath.c_str());
            snprintf(titleBuf, sizeof(titleBuf), "%ls", song.title.c_str());
            snprintf(artistBuf, sizeof(artistBuf), "%ls", song.artist.c_str());
            snprintf(albumBuf, sizeof(albumBuf),  "%ls", song.album.c_str());

            json += "    {\n";
            json += "      \"filePath\": \"" + EscapeJson(fileBuf) + "\",\n";
            json += "      \"title\": \""    + EscapeJson(titleBuf) + "\",\n";
            json += "      \"artist\": \""   + EscapeJson(artistBuf) + "\",\n";
            json += "      \"album\": \""    + EscapeJson(albumBuf) + "\",\n";
            json += "      \"duration\": "   + std::to_string(song.duration) + "\n";
            json += "    }";
            if (i < m_playlist.GetCount() - 1) json += ",";
            json += "\n";
        }
        json += "  ]\n";
        json += "}\n";

        HANDLE hFile = CreateFileW(filePath, GENERIC_WRITE, 0, NULL,
            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE) {
            MessageBoxW(m_hwnd, L"无法写入文件。", L"导出失败", MB_OK | MB_ICONERROR);
            return;
        }
        DWORD written;
        // Write UTF-8 BOM for compatibility
        const BYTE bomUtf8[] = { 0xEF, 0xBB, 0xBF };
        WriteFile(hFile, bomUtf8, 3, &written, NULL);
        WriteFile(hFile, json.c_str(), (DWORD)json.size(), &written, NULL);
        CloseHandle(hFile);

        std::wstring msg = L"成功导出 " + std::to_wstring(m_playlist.GetCount()) + L" 首歌曲。";
        MessageBoxW(m_hwnd, msg.c_str(), L"导出完成", MB_OK | MB_ICONINFORMATION);
    }

    static std::string EscapeJson(const std::string& s) {
        std::string out;
        out.reserve(s.size());
        for (char c : s) {
            switch (c) {
                case '\"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n";  break;
                case '\r': out += "\\r";  break;
                case '\t': out += "\\t";  break;
                default:
                    if ((unsigned char)c < 0x20) {
                        char buf[8];
                        snprintf(buf, sizeof(buf), "\\u%04x", (unsigned char)c);
                        out += buf;
                    } else {
                        out += c;
                    }
            }
        }
        return out;
    }

    // 播放控制逻辑已迁移到 PlaybackController; 这里只保留模式对应的界面刷新。
    void UpdateModeTooltip(const wchar_t* text) {
        if (!m_tips || !m_btnMode) return;
        m_modeTipText = text;
        TOOLINFOW info{sizeof(info)};
        info.hwnd = m_hwnd;
        info.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        info.uId = (UINT_PTR)m_btnMode;
        info.lpszText = m_modeTipText.data();
        SendMessageW(m_tips, TTM_UPDATETIPTEXTW, 0, (LPARAM)&info);
    }

    void UpdateModeUI() {
        RefreshPreferences();
        PlayMode pm = m_playback.Mode();
        const wchar_t* labels[] = { L"顺序播放", L"单曲循环", L"随机播放" };
        SetWindowTextW(m_btnMode, labels[(int)pm]);
        if (m_modeTipText != labels[(int)pm]) UpdateModeTooltip(labels[(int)pm]);
        InvalidateRect(m_btnMode,nullptr,FALSE);

        CheckMenuItem(m_playSubMenu, ID_PLAY_SEQUENTIAL,
            MF_BYCOMMAND | (pm == PlayMode::Sequential ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(m_playSubMenu, ID_PLAY_REPEATONE,
            MF_BYCOMMAND | (pm == PlayMode::RepeatOne ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(m_playSubMenu, ID_PLAY_SHUFFLE,
            MF_BYCOMMAND | (pm == PlayMode::Shuffle ? MF_CHECKED : MF_UNCHECKED));
    }

    void UpdateSpeedMenu() {
        RefreshPreferences();
        double s = m_audio.GetSpeed();
        int checkId = ID_SPEED_CUSTOM;
        if (s == 0.25) checkId = ID_SPEED_025;
        else if (s == 0.5)  checkId = ID_SPEED_050;
        else if (s == 0.75) checkId = ID_SPEED_075;
        else if (s == 1.0)  checkId = ID_SPEED_100;
        else if (s == 1.25) checkId = ID_SPEED_125;
        else if (s == 1.5)  checkId = ID_SPEED_150;
        else if (s == 2.0)  checkId = ID_SPEED_200;

        int ids[] = { ID_SPEED_025, ID_SPEED_050, ID_SPEED_075, ID_SPEED_100,
                      ID_SPEED_125, ID_SPEED_150, ID_SPEED_200 };
        for (int id : ids)
            CheckMenuItem(m_speedSubMenu, id, MF_BYCOMMAND | MF_UNCHECKED);
        CheckMenuItem(m_speedSubMenu, checkId, MF_BYCOMMAND | MF_CHECKED);
    }

    void ApplySpeed(double speed) {
        m_audio.SetSpeed(speed);
        UpdateSpeedMenu();
        UpdateNowPlayingStatus(m_playback.CurrentIndex());
        SaveSettings();
    }

    void UpdateUndoMenuState() {
        EnableMenuItem(m_mainMenu, ID_UNDO_REMOVE,
            MF_BYCOMMAND | (m_actions.CanUndo(m_source) ? MF_ENABLED : MF_GRAYED));
    }

    bool SaveSongs(const std::vector<SongInfo>& songs) {
        SongPaths paths;
        for (auto& s : songs) paths.push_back(s.filePath);
        if (m_source) {
            if (m_store.Edit([&](auto& c) {
                auto p = c.List(m_source);
                if (!p) return false;
                p->paths = std::move(paths);
                return true;
            })) return true;
        } else if (m_stateStore.ReplacePlaylist(paths)) return true;
        MessageBoxW(m_hwnd, L"无法保存列表，原数据已保留。", L"移除或撤销失败", MB_ICONWARNING);
        return false;
    }

    void RemoveSelected() {
        auto selected = m_playlistView.Selected();
        if (selected.empty()) return;
        std::set<int> targets(selected.begin(), selected.end());
        bool affects = m_source == m_playback.Origin();
        auto prompt = L"从“" + (m_source ? m_store.Data().List(m_source)->name : m_store.Data().libraryName) + L"”移除选中的 " + std::to_wstring(targets.size()) + L" 首歌曲？不会删除磁盘文件。";
        if (affects && targets.contains(FindInView(m_playback.CurrentPath())))
            prompt += L"\n当前歌曲将被移除，有后继时切歌，否则停止。";
        if (MessageBoxW(m_hwnd, prompt.c_str(), L"确认移除", MB_OKCANCEL | MB_DEFBUTTON2) != IDOK) return;
        const bool removeMark = affects && targets.contains(FindInView(m_sleep.Target()));
        if (!m_actions.Remove(m_source, m_playlist.GetSongs(), m_playback, targets,
            [this](const auto& songs){ return SaveSongs(songs); })) return;
        if (removeMark) ClearStopAfter();
        m_playlistView.Refresh();
        if (m_playlistView.Visible().empty()) SetFocus(m_empty);
        UpdateUndoMenuState();
        UpdateUI();
        UpdateTrayTip();
    }

    void UndoRemove() {
        std::vector<int> indices;
        if (!m_actions.Undo(m_source, m_playlist.GetSongs(), m_playback,
            [this](const auto& songs){ return SaveSongs(songs); }, indices)) return;
        SyncShuffleAdditions();
        UpdateUndoMenuState();
        m_playlistView.Refresh();
        m_playlistView.Select(indices);
        SetFocus(m_playlistView.Hwnd());
        UpdateUI();
    }

    void ShowSettings() {
        m_preferences.Show(m_hInst, m_hwnd, m_settings, m_speedSubMenu,
            [this](int command) {
                if (command) OnCommand(command, 0);
                else ApplySharedPlayback(true);
                SaveSettings();
                UpdateSettingsMenu();
            });
        UpdateSettingsMenu();
    }

    void UpdateSettingsMenu() {
        CheckMenuItem(m_mainMenu, ID_SETTINGS_LYRICS,
            MF_BYCOMMAND | (m_settings.lyricsShow ? MF_CHECKED : MF_UNCHECKED));
        RefreshPreferences();
    }

    void RefreshPreferences() {
        m_preferences.Refresh(static_cast<int>(m_playback.Mode()), m_audio.GetSpeed(),
                              m_playback.ShufflePlayed(), m_playback.Count());
    }


    // Speed input dialog

    void ShowSpeedInputDialog() {
        double v = ::ShowSpeedInputDialog(m_hInst, m_hwnd, m_audio.GetSpeed());
        if (v > 0) ApplySpeed(v);
    }


    // Search / Filter
    void OnSearchChanged() {
        wchar_t searchBuf[256] = {};
        if (m_searchEdit) GetWindowTextW(m_searchEdit, searchBuf, 256);
        m_playlistView.SetFilterQuery(searchBuf);
        UpdateUI();
        MarkPlaying();
    }

    
    // Keyboard shortcuts
    
    bool HandleAccelerator(int vk) {
        int heldMod = 0;
        if (GetAsyncKeyState(VK_CONTROL) & 0x8000) heldMod |= MOD_CONTROL;
        if (GetAsyncKeyState(VK_MENU) & 0x8000)    heldMod |= MOD_ALT;
        if (GetAsyncKeyState(VK_SHIFT) & 0x8000)   heldMod |= 0x0004; // MOD_SHIFT

        for (int i = 0; i < m_hotkeyCount; i++) {
            if (vk == m_hotkeys[i].vk && heldMod == m_hotkeys[i].mod) {
                // Don't trigger for plain key presses (no modifier) — let text through
                if (heldMod == 0) continue;
                ExecuteHotkey(i);
                return true;
            }
        }
        return false;
    }

    void OnGlobalHotkey(int id) {
        for (int i = 0; i < m_hotkeyCount; i++) {
            if (m_hotkeys[i].id == id || m_hotkeys[i].id + 1000 == id) {
                ExecuteHotkey(i); return;
            }
        }
    }

    void ExecuteHotkey(int idx) {
        switch (m_hotkeys[idx].id) {
            case HKID_PLAYPAUSE: TogglePlayback(); break;
            case HKID_PREV:      m_playback.Prev();        break;
            case HKID_NEXT:      m_playback.Next();        break;
            case HKID_VOLUP:     AdjustVolume(5);   break;
            case HKID_VOLDN:     AdjustVolume(-5);  break;
            case HKID_RESTORE:   ShowWindow(m_hwnd, SW_RESTORE); SetForegroundWindow(m_hwnd); break;
            case HKID_MINIMIZE:  m_tray.Minimize(); break;
        }
    }

    void RegisterHotKeys() {
        HWND h = m_hwnd;
        for (int i = 0; i < m_hotkeyCount; i++) {
            // In-app: user-configured modifiers (default: Ctrl)
            RegisterHotKey(h, m_hotkeys[i].id, m_hotkeys[i].mod, m_hotkeys[i].vk);
            // Global: auto-add Alt (default: Ctrl+Alt)
            int globalMod = m_hotkeys[i].mod | MOD_ALT;
            RegisterHotKey(h, m_hotkeys[i].id + 1000, globalMod, m_hotkeys[i].vk);
        }
    }

    void UnregisterHotKeys() {
        HWND h = m_hwnd;
        for (int i = 0; i < m_hotkeyCount; i++) {
            UnregisterHotKey(h, m_hotkeys[i].id);
            UnregisterHotKey(h, m_hotkeys[i].id + 1000);
        }
    }

    void AdjustVolume(int delta) {
        int vol = (int)SendMessageW(m_sliderVol, TBM_GETPOS, 0, 0) + delta;
        if (vol < 0) vol = 0;
        if (vol > 100) vol = 100;
        m_audio.SetVolume(vol);
        SendMessageW(m_sliderVol, TBM_SETPOS, TRUE, vol);
        UpdateVolLabel();
    }

    
    // Hotkey config dialog
    
    void ShowHotkeyDialog() {
        HotkeyBinding tmp[7];
        memcpy(tmp, m_hotkeys, sizeof(m_hotkeys));
        if (::ShowHotkeyDialog(m_hInst, m_hwnd, tmp, m_hotkeyCount)) {
            memcpy(m_hotkeys, tmp, sizeof(m_hotkeys));
            UnregisterHotKeys();
            RegisterHotKeys();
            SaveHotkeyBindings();
        }
    }


    void ShowAboutWindow() {
        ::ShowAboutDialog(m_hInst, m_hwnd, APP_VERSION, CHANGELOG);
    }

    void ShowStatsWindow() {
        CheckValidPlay();
        StatsData data;
        data.history = &m_history;
        data.plays = &m_plays;
        data.coverage = &m_reportCoverage;
        ::ShowStatsWindow(m_hInst, m_hwnd, data);
    }

    Theme::Prefs PrefsFromSettings() const {
        Theme::Prefs p;
        p.mode = std::clamp(m_settings.themeMode, 0, 2);
        p.accentPreset = std::clamp(m_settings.accentPreset, 0, 4);
        p.accentCustom = m_settings.accentCustom;
        p.wallpaperFile = m_settings.wallpaperFile;
        p.wallpaperEnabled = m_settings.wallpaperEnabled;
        p.wallpaperVisible = std::clamp(m_settings.wallpaperVisible, 0, 100);
        p.wallpaperBlur = std::clamp(m_settings.wallpaperBlur, 0, 100);
        p.wallpaperBar = m_settings.wallpaperBar;
        p.barVisible = m_settings.barVisible;
        p.barBlur = m_settings.barBlur;
        p.wallpaperTextStyle = m_settings.wallpaperTextStyle;
        p.wallpaperForeground = m_settings.wallpaperForeground;
        p.wallpaperColor = m_settings.wallpaperColor;
        p.wallpaperZoomPermille = std::clamp(m_settings.wallpaperZoomPermille,
                                             WallpaperCrop::kZoomMinPermille,
                                             WallpaperCrop::kZoomMaxPermille);
        p.wallpaperCenterXPpm = std::clamp(m_settings.wallpaperCenterXPpm,
                                           WallpaperCrop::kCenterMinPpm,
                                           WallpaperCrop::kCenterMaxPpm);
        p.wallpaperCenterYPpm = std::clamp(m_settings.wallpaperCenterYPpm,
                                           WallpaperCrop::kCenterMinPpm,
                                           WallpaperCrop::kCenterMaxPpm);
        return p;
    }

    void WritePrefsToSettings(const Theme::Prefs& p) {
        m_settings.themeMode = p.mode;
        m_settings.accentPreset = p.accentPreset;
        m_settings.accentCustom = p.accentCustom;
        m_settings.wallpaperFile = p.wallpaperFile;
        m_settings.wallpaperEnabled = p.wallpaperEnabled;
        m_settings.wallpaperVisible = p.wallpaperVisible;
        m_settings.wallpaperBlur = p.wallpaperBlur;
        m_settings.wallpaperBar = p.wallpaperBar;
        m_settings.barVisible = p.barVisible;
        m_settings.barBlur = p.barBlur;
        m_settings.wallpaperTextStyle = p.wallpaperTextStyle;
        m_settings.wallpaperForeground = p.wallpaperForeground;
        m_settings.wallpaperColor = p.wallpaperColor;
        m_settings.wallpaperZoomPermille = p.wallpaperZoomPermille;
        m_settings.wallpaperCenterXPpm = p.wallpaperCenterXPpm;
        m_settings.wallpaperCenterYPpm = p.wallpaperCenterYPpm;
    }

    static bool CanReadExistingFile(const std::wstring& path) {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        CloseHandle(h);
        return true;
    }

    bool CommitPersonalization(const Theme::Prefs& draftIn, PersonalizeApplyRequest& req) {
        Theme::Prefs draft = draftIn;
        draft.wallpaperVisible = std::clamp(draft.wallpaperVisible, 0, 100);
        draft.wallpaperBlur = std::clamp(draft.wallpaperBlur, 0, 100);
        draft.wallpaperZoomPermille = std::clamp(draft.wallpaperZoomPermille,
                                                 WallpaperCrop::kZoomMinPermille,
                                                 WallpaperCrop::kZoomMaxPermille);
        draft.wallpaperCenterXPpm = std::clamp(draft.wallpaperCenterXPpm,
                                               WallpaperCrop::kCenterMinPpm,
                                               WallpaperCrop::kCenterMaxPpm);
        draft.wallpaperCenterYPpm = std::clamp(draft.wallpaperCenterYPpm,
                                               WallpaperCrop::kCenterMinPpm,
                                               WallpaperCrop::kCenterMaxPpm);
        if (draft.wallpaperFile.empty()) draft.wallpaperEnabled = false;
        std::wstring dataDir = GetDataDirectory();
        std::wstring keep = draft.wallpaperFile;
        if (!keep.empty() && !Wallpaper::IsValidResourceName(keep)) {
            req.error = L"壁纸资源名无效";
            return false;
        }
        bool committedNew = false;
        if (!keep.empty() && !req.relName.empty() && keep == req.relName && !req.stagedFile.empty()) {
            if (!Wallpaper::CommitImport(req.stagedFile, dataDir, req.relName, req.error))
                return false;
            committedNew = true;
        }
        if (!keep.empty()) {
            std::wstring finalPath = Wallpaper::ResourcePath(keep);
            if (!CanReadExistingFile(finalPath)) {
                req.error = L"无法读取壁纸，请重新选择图片";
                if (committedNew) {
                    req.stagedFile = finalPath;
                    req.stagedCommitted = true;
                }
                return false;
            }
        }
        // 保留旧设置与旧资源, 先保存新设置; 失败时不清理任何旧文件
        Settings candidate = m_settings;
        candidate.themeMode = draft.mode;
        candidate.accentPreset = draft.accentPreset;
        candidate.accentCustom = draft.accentCustom;
        candidate.wallpaperFile = draft.wallpaperFile;
        candidate.wallpaperEnabled = draft.wallpaperEnabled;
        candidate.wallpaperVisible = draft.wallpaperVisible;
        candidate.wallpaperBlur = draft.wallpaperBlur;
        candidate.wallpaperBar = draft.wallpaperBar;
        candidate.barVisible = draft.barVisible;
        candidate.barBlur = draft.barBlur;
        candidate.wallpaperTextStyle = draft.wallpaperTextStyle;
        candidate.wallpaperForeground = draft.wallpaperForeground;
        candidate.wallpaperColor = draft.wallpaperColor;
        candidate.wallpaperZoomPermille = draft.wallpaperZoomPermille;
        candidate.wallpaperCenterXPpm = draft.wallpaperCenterXPpm;
        candidate.wallpaperCenterYPpm = draft.wallpaperCenterYPpm;
        if (!candidate.Save(DataFile(L"settings"))) {
            req.error = L"无法保存设置，请检查数据目录权限";
            if (committedNew) {
                req.stagedFile = Wallpaper::ResourcePath(keep);
                req.stagedCommitted = true;
                ApplyRuntimePrefs(draft, req.stagedFile, true);
            }
            return false;
        }
        m_settings = candidate;
        m_appliedPrefs = draft;
        if (m_appliedPrefs.wallpaperFile.empty()) m_appliedPrefs.wallpaperEnabled = false;
        RestoreAppliedAppearance();
        Wallpaper::CleanupUnused(dataDir, keep);
        return true;
    }

    void RestoreAppliedAppearance() {
        if (m_runtimePrefs != m_appliedPrefs || !m_previewSourceAbs.empty())
            ApplyRuntimePrefs(m_appliedPrefs, L"", false);
    }

    void ShowPersonalization() {
        PersonalizeCallbacks cb;
        cb.onPreview = [this](const Theme::Prefs& draft, const std::wstring& sourceOverride) {
            ApplyRuntimePrefs(draft, sourceOverride, true);
        };
        cb.onApply = [this](const Theme::Prefs& draft, PersonalizeApplyRequest& req) -> bool {
            return CommitPersonalization(draft, req);
        };
        cb.onCancel = [this]() {
            RestoreAppliedAppearance();
            Wallpaper::CleanupUnused(GetDataDirectory(), m_appliedPrefs.wallpaperFile);
        };
        cb.getTarget = [this](int& cw, int& ch, int& bh) -> bool {
            RECT rc{};
            if (!GetClientRect(m_hwnd, &rc) || rc.right <= 0 || rc.bottom <= 0) return false;
            cw = rc.right;
            ch = rc.bottom;
            bh = m_barHeight > 0 ? m_barHeight : m_px(rc.right <= m_px(900) ? 72 : 84);
            return true;
        };
        ::ShowPersonalizationDialog(m_hInst, m_hwnd, m_appliedPrefs, cb);
    }

    void StartListening() {
        if (!m_listening) {
            m_listening = true;
            m_listenStart = std::chrono::steady_clock::now();
            m_listenStartWall = time(NULL);
        }
    }

    void StopListening() {
        CheckValidPlay();
        if (m_listening) {
            auto now = std::chrono::steady_clock::now();
            double elapsed = std::chrono::duration<double>(now - m_listenStart).count();
            if (elapsed > 0.5) // ignore sub-second glitches
                m_history.AddSession(elapsed, m_listenStartWall);
            m_listening = false;
        }
    }


    // UI helpers
    
    void UpdateUI() {
        SyncLyricClock();
        bool loaded = m_audio.IsLoaded();
        MarkPlaying();
        InvalidateRect(m_btnPlay,nullptr,FALSE);
        bool hasItems = m_playback.Count() > 0;
        EnableWindow(m_btnPlay, loaded || !m_playlistView.Visible().empty());
        EnableWindow(m_btnPrev,  hasItems);
        EnableWindow(m_btnNext,  hasItems);
        EnableWindow(m_btnRestart, loaded);
        EnableWindow(m_trackSeek, loaded);
        EnableWindow(m_sliderVol, TRUE);
        EnableWindow(m_btnMute, TRUE);
        if (loaded) {
            SetWindowTextW(m_btnPlay, m_audio.IsPlaying() ? L"⏸" : L"▶");
        }
        UpdateModeUI();
        UpdateVolLabel();
        if (m_nowPlaying.Hwnd())
            m_nowPlaying.SetPlaybackState(m_audio.IsPlaying() && !m_audio.IsFading());
        if (!loaded) {
            UpdateSeekDisplay();
            UpdateTimeDisplay();
        }
    }

    // 从头开始: 当前歌曲无论进度, 跳回 00:00 继续播放(若处于暂停/淡出中则恢复播放)
    void RestartCurrentSong() {
        if (!m_audio.IsLoaded()) return;
        m_playback.Restart();
        UpdateSeekDisplay();
        UpdateTimeDisplay();
        UpdateUI();
    }

    void LocateCurrentSong() {
        auto path = m_playback.CurrentPath();
        if (path.empty()) return;
        if (m_nowPlayingActive) ExitNowPlaying(false);
        if (FindInView(path) < 0) {
            auto p = m_store.Data().List(m_playback.Origin());
            Browse(p ? p->id : LibraryId);
            if (FindInView(path) < 0) Browse(0);
        }
        int index = FindInView(path);
        if (index < 0) { MessageBoxW(m_hwnd,L"当前曲目已不在原来源或音乐库中。",L"定位",MB_ICONINFORMATION); return; }
        if (m_playlistView.RowForPlaylistIndex(index) < 0) SetWindowTextW(m_searchEdit, L"");
        ListView_EnsureVisible(m_playlistView.Hwnd(), m_playlistView.RowForPlaylistIndex(index), FALSE);
        if (m_nowPlayingActive) ExitNowPlaying(false);
        SetFocus(m_playlistView.Hwnd());
    }


    void VolumeHint() {
        if (!m_staticVolPct) return;
        RECT r{};
        SendMessageW(m_sliderVol,TBM_GETTHUMBRECT,0,(LPARAM)&r);
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(m_sliderVol,&pt);
        if (!PtInRect(&r,pt) && GetCapture()!=m_sliderVol) {
            if (IsWindowVisible(m_staticVolPct)) ShowWindow(m_staticVolPct,SW_HIDE);
            return;
        }
        POINT pos{(r.left+r.right)/2-m_px(24),-m_px(24)};
        MapWindowPoints(m_sliderVol,m_hwnd,&pos,1);
        RECT rc{};
        GetClientRect(m_hwnd,&rc);
        int x=std::min((int)pos.x,(int)rc.right-m_px(50)), y=(int)pos.y;
        RECT cur{};
        GetWindowRect(m_staticVolPct,&cur);
        POINT curPt{cur.left,cur.top};
        ScreenToClient(m_hwnd,&curPt);
        bool same = IsWindowVisible(m_staticVolPct) && curPt.x==x && curPt.y==y &&
                    cur.right-cur.left==m_px(48) && cur.bottom-cur.top==m_px(23);
        if (!same)
            SetWindowPos(m_staticVolPct,HWND_TOP,x,y,m_px(48),m_px(23),SWP_SHOWWINDOW|SWP_NOACTIVATE);
    }

    void UpdateVolLabel() {
        int vol = (int)SendMessageW(m_sliderVol, TBM_GETPOS, 0, 0);
        wchar_t buf[16];
        swprintf(buf, 16, L"%d%%", vol);
        SetWindowTextW(m_staticVolPct, buf);
        if (IsWindowVisible(m_staticVolPct)) VolumeHint();
        if (m_btnMute) SetWindowTextW(m_btnMute, vol == 0 ? L"🔇" : L"🔊");
    }

    void ToggleMute() {
        int vol = (int)SendMessageW(m_sliderVol, TBM_GETPOS, 0, 0);
        if (vol > 0) {
            m_lastVol = vol;
            vol = 0;
        } else {
            if (m_lastVol <= 0) m_lastVol = 80;
            vol = m_lastVol;
        }
        m_audio.SetVolume(vol);
        SendMessageW(m_sliderVol, TBM_SETPOS, TRUE, vol);
        InvalidateRect(m_sliderVol,nullptr,FALSE);
        UpdateVolLabel();
    }

    void UpdateSeekDisplay() {
        double len = m_audio.GetLength();
        double pos = m_audio.GetPosition();
        int value = 0;
        if (std::isfinite(len) && len > 0 && std::isfinite(pos)) {
            double ratio = std::clamp(pos / len, 0.0, 1.0);
            value = (int)(ratio * SEEK_RES + 0.5);
        }
        value = std::clamp(value, 0, SEEK_RES);
        SendMessageW(m_trackSeek, TBM_SETPOS, TRUE, value);
        InvalidateRect(m_trackSeek,nullptr,FALSE);
    }

    void UpdateTimeDisplay() {
        double len = m_audio.GetLength();
        double pos = m_audio.GetPosition();
        if (!std::isfinite(len) || len < 0) len = 0;
        if (!std::isfinite(pos) || pos < 0) pos = 0;
        SetWindowTextW(m_staticTime,FormatTime(pos).c_str());
        SetWindowTextW(m_endTime,FormatTime(len).c_str());
    }

    // ---- Duration cache (Data\durations.mpdf) & progressive scan ----

    // 重新统计歌曲时长: 全量重扫, 但逐首对比文件信息(size+mtime)与缓存, 一致则跳过
    void OnRescanDurations() {
        if (m_durationScan.IsFullScanRunning()) {
            MessageBoxW(m_hwnd, L"正在统计歌曲时长，请稍候", L"提示", MB_OK | MB_ICONINFORMATION);
            return;
        }
        if (!m_durationScan.StartFullRescan()) return;
        SetTimer(m_hwnd, TIMER_ID_DURATION_SCAN, 500, NULL);
    }

    // 每个 tick 处理一首歌
    void OnTimerDurationScan() {
        if (!m_durationScan.Step())
            KillTimer(m_hwnd, TIMER_ID_DURATION_SCAN);
    }


    // Hotkey bindings persistence
    
    // Hotkey bindings persistence (Data\hotkeys.mpdf)
    
    void SaveHotkeyBindings() {
        std::wstring filePath = DataFile(L"hotkeys");
        HANDLE hFile = CreateFileW(filePath.c_str(), GENERIC_WRITE, 0, NULL,
            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE) return;
        DWORD written;
        for (int i = 0; i < m_hotkeyCount; i++) {
            std::wstring code = BindingToCode(m_hotkeys[i].vk, m_hotkeys[i].mod);
            char line[128];
            sprintf(line, "hk_%s=%S\n", HK_KEY_NAMES[i], code.c_str());
            WriteFile(hFile, line, (DWORD)strlen(line), &written, NULL);
        }
        CloseHandle(hFile);
    }

    void LoadHotkeyBindings() {
        std::wstring filePath = DataFile(L"hotkeys");
        HANDLE hFile = CreateFileW(filePath.c_str(), GENERIC_READ,
            FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE) return;

        DWORD size = GetFileSize(hFile, NULL);
        if (size > 0 && size < 1024) {
            char buf[1024] = {};
            DWORD read;
            ReadFile(hFile, buf, size, &read, NULL);
            char* p = buf;
            while (*p) {
                char* nl = strchr(p, '\n');
                if (!nl) nl = p + strlen(p);
                char* end = nl;
                while (end > p && *(end - 1) == '\r') --end;
                char saved = *end;
                *end = '\0';
                if (strncmp(p, "hk_", 3) == 0) {
                    char* eq = strchr(p, '=');
                    if (eq) {
                        *eq = '\0';
                        const char* keyName = p + 3;
                        const char* codeStr = eq + 1;
                        // Find position by key name
                        for (int i = 0; i < m_hotkeyCount; i++) {
                            if (strcmp(keyName, HK_KEY_NAMES[i]) == 0) {
                                wchar_t codeW[64];
                                swprintf(codeW, 64, L"%S", codeStr);
                                int vk, mod;
                                if (CodeToBinding(codeW, vk, mod)) {
                                    m_hotkeys[i].vk = vk;
                                    m_hotkeys[i].mod = mod;
                                }
                                break;
                            }
                        }
                    }
                }
                *end = saved;
                p = nl + 1;
            }
        }
        CloseHandle(hFile);
    }

    
    // Settings persistence (Data\settings.mpdf)
    
    void SaveSettings() {
        SaveHotkeyBindings();
        WritePrefsToSettings(m_appliedPrefs);
        m_settings.playMode = (int)m_playback.Mode();
        m_settings.playSpeed = m_audio.GetSpeed();
        m_settings.Save(DataFile(L"settings"));
    }

    void LoadSettings() {
        LoadHotkeyBindings();
        m_settings.Load(DataFile(L"settings"));
        m_audio.SetBalanceEnabled(m_settings.balanceEnabled);
        m_playback.SetMode(static_cast<PlayMode>(m_settings.playMode));
        m_audio.SetSpeed(m_settings.playSpeed);
        m_appliedPrefs = PrefsFromSettings();
        m_runtimePrefs = m_appliedPrefs;
    }


    // Desktop lyrics

    // 同步「词」按钮勾选状态
    void UpdateLyricButton() {
        if (m_btnLyrics) {
            SendMessageW(m_btnLyrics, BM_SETCHECK, m_settings.lyricsShow ? BST_CHECKED : BST_UNCHECKED, 0);
            InvalidateRect(m_btnLyrics, NULL, TRUE);
        }
    }

    // Tray icon

    void UpdateTrayTip() {
        TrayNowPlaying info;
        int current = m_playback.CurrentIndex();
        if (current >= 0 && current < m_playback.Count()) {
            info.loaded = m_audio.IsLoaded();
            info.playing = m_audio.IsPlaying();
            info.name = m_audio.GetFormattedMetadata();
            if (info.name.empty())
                info.name = PathUtil::DisplayName(m_playback.CurrentPath());
        }
        m_tray.UpdateNowPlaying(info);
    }

    void OnTrayMessage(LPARAM lp) {
        TrayMenuState state;
        state.playing = m_audio.IsPlaying();
        state.mode = m_playback.Mode();
        state.lyricsVisible = m_settings.lyricsShow;
        m_tray.HandleClick(lp, state);
    }

    
    // Last song progress
    void SaveLastSong() {
        int current = m_playback.CurrentIndex();
        if (current < 0 || !m_audio.IsLoaded()) return;
        PlaybackProgress progress;
        progress.index = current;
        progress.position = m_audio.GetPosition();
        progress.path = m_playback.CurrentPath();
        progress.origin = m_playback.Origin();
        m_stateStore.SaveProgress(progress);
    }

    bool LoadLastSong() {
        auto saved = m_stateStore.LoadProgress();
        if (!saved) return false;

        if (m_store.Data().List(saved->origin)) m_playback.SetQueue(saved->origin, SourcePaths(saved->origin));
        int target = saved->path.empty() ? saved->index : -1;
        for (int i = 0; i < m_playback.Count(); ++i)
            if (SamePath(m_playback.Paths()[i], saved->path)) { target = i; break; }
        return target >= 0 && m_playback.Restore(target, saved->position, m_settings.autoplay == 1);
    }

    
    void CheckValidPlay() {
        if (m_plays.Update(m_audio.GetRenderedMediaSeconds(), time(nullptr)))
            RefreshPlayRankings(m_hwnd);
    }

    void SaveShuffle() {
        if (!m_playback.Rounds().Save()) Log(L"保存随机播放进度失败");
    }

    void SaveStats() {
        SaveShuffle();
        m_history.Save(DataFile(L"history"));
        if (!m_plays.Save()) Log(L"保存有效播放记录失败");
    }

    // Playlist persistence


    bool LoadPlaylist() {
        m_playback.ClearHistory();
        m_playlist.Clear();
        for (const std::wstring& path : m_stateStore.LoadPlaylist())
            m_playlist.AddFile(path);
        bool loaded = !m_playlist.IsEmpty();
        if (loaded) {
            m_playlistView.SetSortState(1, true);
        }
        m_playlistView.Refresh();
        if (loaded)
            SetSongLines(L"已加载 " + std::to_wstring(m_playlist.GetCount()) + L" 首歌曲", L"");
        return loaded;
    }


    // Last folder persistence
    void SaveLastFolder(const std::wstring& folderPath) {
        m_stateStore.SaveLastFolder(folderPath);
    }

    bool LoadFromLastFolder() {
        auto savedFolder = m_stateStore.LoadLastFolder();
        if (!savedFolder) return false;
        const std::wstring& folder = *savedFolder;
        if (GetFileAttributesW(folder.c_str()) == INVALID_FILE_ATTRIBUTES ||
            !(GetFileAttributesW(folder.c_str()) & FILE_ATTRIBUTE_DIRECTORY)) {
            return false;
        }
        m_playback.ClearHistory();
        m_playlist.ScanFolder(folder);
        m_playlistView.SetSortState(1, true);
        m_playlistView.Refresh();
        if (m_playlist.IsEmpty()) return false;
        SetSongLines(L"已加载 " + std::to_wstring(m_playlist.GetCount()) + L" 首歌曲", L"");
        return true;
    }

    // Volume persistence
    void SaveVolume() {
        int vol = (int)SendMessageW(m_sliderVol, TBM_GETPOS, 0, 0);
        m_stateStore.SaveVolume(vol);
    }

    void LoadVolume() {
        int vol = m_stateStore.LoadVolume(80);
        m_audio.SetVolume(vol);
        SendMessageW(m_sliderVol, TBM_SETPOS, TRUE, vol);
        UpdateVolLabel();
    }
};

// WinMain
int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow) {
    const auto launch = ResourceMonitor::Clock::now();
    // Single-instance check: a named mutex ensures only one process runs.
    const wchar_t MUTEX_NAME[] = L"Local\\MusicPlayer_SingleInstance";
    HANDLE hMutex = CreateMutexW(NULL, FALSE, MUTEX_NAME);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND hWnd = FindWindowW(CLASS_NAME, NULL);
        if (hWnd) {
            if (IsIconic(hWnd)) ShowWindow(hWnd, SW_RESTORE);
            SetForegroundWindow(hWnd);
        }
        CloseHandle(hMutex);
        return 0;
    }

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    InitCommonControls();

    MainWindow win;
    if (!win.Create(hInst, nCmdShow, launch)) {
        CoUninitialize();
        return 1;
    }

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        if (win.FilterKey(msg)) continue;
        HWND root = msg.hwnd ? GetAncestor(msg.hwnd, GA_ROOT) : nullptr;
        if (root && GetPropW(root, L"MusicPlayerThemedDialog")) {
            if (DialogUi::FilterDialogKey(root, msg)) continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    CoUninitialize();
    return (int)msg.wParam;
}
