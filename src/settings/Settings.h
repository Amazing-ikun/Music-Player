// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <string>
#include <map>

// ============================================
// 设置持久化 (Data\settings.mpdf)
// ============================================
// 职责: 统一管理所有标量设置的读取与写入, 供 MainWindow 加载后应用到
//       音频引擎 / 歌词悬浮窗等模块。
// ============================================

// 解析颜色: 支持 #RRGGBB / RRGGBB / R,G,B / R G B; 失败返回 false
bool ParseColor(const std::wstring& input, COLORREF& out);
// COLORREF → "#RRGGBB" 十六进制字符串
std::wstring ColorToHex(COLORREF c);

struct Settings {
    // ---- 通用 ----
    int  autoplay = 1;             // 0=不进行操作, 1=自动播放
    bool rememberProgress = true;
    bool trayMinimize = true;
    enum class SharedPlayback { Allow, Pause, Mute };
    SharedPlayback sharedPlayback = SharedPlayback::Allow;
    struct PathLess {
        bool operator()(const std::wstring& a, const std::wstring& b) const {
            return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
        }
    };
    std::map<std::wstring, SharedPlayback, PathLess> appRules;
    int settingsPage = 0;
    SharedPlayback ResolvePlayback(const std::wstring& path) const {
        auto it = appRules.find(path);
        return it == appRules.end() ? sharedPlayback : it->second;
    }
    static SharedPlayback Combine(SharedPlayback a, SharedPlayback b) {
        if (a == SharedPlayback::Pause || b == SharedPlayback::Pause) return SharedPlayback::Pause;
        return a == SharedPlayback::Mute ? a : b;
    }
    bool sidebarCollapsed = false;
    bool balanceEnabled = true;
    int  playMode = 0;             // 0=顺序 1=单曲 2=随机
    bool smartShuffle = false;
    double playSpeed = 1.0;

    // ---- 桌面歌词 ----
    bool lyricsShow = false;
    bool lyricsLocked = false;
    bool lyricsTranslation = false;
    COLORREF lyricsColor = RGB(255, 255, 255);        // 首行颜色
    COLORREF lyricsNextColor = RGB(150, 150, 150);    // 次行颜色
    int lyricsFontSize = 30;                          // 首行字号
    int lyricsSecondFontSize = 20;                    // 次行字号

    // ---- 个性化 (主题 / 强调色 / 壁纸) ----
    int  themeMode = 0;                               // 0=浅色 1=深色 2=跟随系统
    int  accentPreset = 1;                            // 0=蔚蓝 1=青绿(默认) 2=紫罗兰 3=暖琥珀, 4=自定义
    COLORREF accentCustom = RGB(7, 90, 255);
    bool wallpaperEnabled = false;
    std::wstring wallpaperFile;                       // Data 目录下的相对资源文件名
    int  wallpaperVisible = 80;
    int wallpaperForeground = 2;     // 1 黑, 2 白, 3 自定义, 4 局部取色
    int wallpaperTextStyle = 1;      // 0 无阴影, 1 细描边, 2 柔和阴影
    int barVisible = 80;
    int barBlur = 0;
    COLORREF wallpaperColor = RGB(255, 255, 255);
    int  wallpaperBlur = 0;                           // 0..100
    bool wallpaperBar = false;                        // 同时覆盖底部播放栏
    int  wallpaperZoomPermille = 1000;                // 1000..5000 (100%..500%)
    int  wallpaperCenterXPpm = 500000;                // 0..1000000
    int  wallpaperCenterYPpm = 500000;                // 0..1000000

    void Load(const std::wstring& path);
    bool Save(const std::wstring& path) const;
};
