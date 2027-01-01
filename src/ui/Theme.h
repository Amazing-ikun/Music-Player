// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <string>
#include <functional>

// ============================================
// 主题与配色 (界面模式 / 强调色 / 运行时色板)
// ============================================
// 主题偏好保存在 Settings; 本模块负责按「模式 × 强调色」派生完整色板,
// 读取系统浅色/深色与高对比度状态, 并把当前运行时色板广播给主窗口与已打开对话框。
namespace Theme {

enum class Mode : int { Light = 0, Dark = 1, System = 2 };
enum class AccentPreset : int { Blue = 0, Teal = 1, Violet = 2, Amber = 3, Custom = 4 };

struct Prefs {
    int mode = 0;                     // 0=浅色 1=深色 2=跟随系统
    int accentPreset = 1;             // 0=蔚蓝 1=青绿(默认) 2=紫罗兰 3=暖琥珀, 4=自定义
    COLORREF accentCustom = RGB(7, 90, 255);
    std::wstring wallpaperFile;       // Data 目录下的资源文件名 (相对路径), 空=未设置
    bool wallpaperEnabled = false;
    int wallpaperVisible = 80;
    int wallpaperForeground = 2;     // 1 黑, 2 白, 3 自定义, 4 局部取色
    int wallpaperTextStyle = 1;      // 0 无阴影, 1 细描边, 2 柔和阴影
    int barVisible = 80;
    int barBlur = 0;
    COLORREF wallpaperColor = RGB(255, 255, 255);
    int wallpaperBlur = 0;            // 0..100
    bool wallpaperBar = false;        // 同时覆盖底部播放栏
    int wallpaperZoomPermille = 1000; // 1000..5000 (100%..500%)
    int wallpaperCenterXPpm = 500000; // 0..1000000
    int wallpaperCenterYPpm = 500000; // 0..1000000

    bool operator==(const Prefs& o) const {
        return mode == o.mode && accentPreset == o.accentPreset &&
               accentCustom == o.accentCustom && wallpaperFile == o.wallpaperFile &&
               wallpaperEnabled == o.wallpaperEnabled &&
               wallpaperVisible == o.wallpaperVisible && wallpaperBlur == o.wallpaperBlur &&
               wallpaperBar == o.wallpaperBar &&
               barVisible == o.barVisible && barBlur == o.barBlur &&
               wallpaperTextStyle == o.wallpaperTextStyle &&
               wallpaperForeground == o.wallpaperForeground && wallpaperColor == o.wallpaperColor &&
               wallpaperZoomPermille == o.wallpaperZoomPermille &&
               wallpaperCenterXPpm == o.wallpaperCenterXPpm &&
               wallpaperCenterYPpm == o.wallpaperCenterYPpm;
    }
    bool operator!=(const Prefs& o) const { return !(*this == o); }
};

// Sample a client rectangle in the given child window. Return the supplied
// fallback when the wallpaper is unavailable or automatic contrast is off.
using LocalForeground = std::function<COLORREF(HWND, RECT, COLORREF)>;

struct Palette {
    bool dark = false;
    bool highContrast = false;

    // 强调色派生
    COLORREF accent = RGB(7, 90, 255);
    COLORREF accentHover = RGB(46, 116, 255);
    COLORREF accentPressed = RGB(5, 72, 214);
    COLORREF accentText = RGB(255, 255, 255);      // 强调色底上的文字/图标
    COLORREF accentOnSurface = RGB(7, 90, 255);    // 浅色表面上的强调色文字/图标
    COLORREF accentSoft = RGB(199, 222, 255);      // 选中/高亮底色

    // 主界面表面
    COLORREF windowBg = RGB(255, 255, 255);
    COLORREF topBg = RGB(255, 255, 255);
    int textStyle = 0;
    COLORREF sidebarBg = RGB(238, 243, 250);
    COLORREF sidebarActiveBg = RGB(199, 222, 255);
    COLORREF sidebarHoverBg = RGB(230, 238, 249);
    COLORREF sidebarText = RGB(28, 39, 55);
    COLORREF sidebarActiveText = RGB(7, 80, 215);
    COLORREF sidebarSubText = RGB(88, 98, 117);

    // 底部播放栏
    COLORREF barBg = RGB(249, 250, 252);
    COLORREF barBorder = RGB(228, 233, 240);
    COLORREF barText = RGB(20, 23, 28);
    COLORREF barSubText = RGB(88, 98, 117);
    COLORREF barTrack = RGB(214, 220, 230);
    COLORREF barSelBg = RGB(222, 234, 252);
    COLORREF barSelText = RGB(7, 90, 255);

    // 通用文字 / 列表 / 表头
    COLORREF text = RGB(20, 23, 28);
    COLORREF textSecondary = RGB(88, 98, 117);
    COLORREF textDisabled = RGB(149, 155, 167);
    COLORREF listBg = RGB(255, 255, 255);
    COLORREF rowHoverBg = RGB(242, 246, 252);
    COLORREF rowSelectedBg = RGB(7, 90, 255);
    COLORREF rowSelectedText = RGB(255, 255, 255);
    COLORREF headerBg = RGB(248, 249, 251);
    COLORREF headerText = RGB(20, 23, 28);
    COLORREF headerBorder = RGB(224, 230, 238);

    // 输入 / 表面 / 边框
    COLORREF surface = RGB(255, 255, 255);
    COLORREF surfaceAlt = RGB(245, 247, 250);
    COLORREF inputBg = RGB(255, 255, 255);
    COLORREF inputText = RGB(20, 23, 28);
    COLORREF inputBorder = RGB(205, 213, 224);
    COLORREF border = RGB(221, 227, 235);
    COLORREF divider = RGB(236, 240, 245);

    // 按钮 / 对话框控件
    COLORREF buttonBg = RGB(255, 255, 255);
    COLORREF buttonHover = RGB(244, 247, 252);
    COLORREF buttonPressed = RGB(230, 236, 246);
    COLORREF buttonText = RGB(20, 23, 28);
    COLORREF buttonDisabledBg = RGB(244, 246, 249);
    COLORREF buttonDisabledText = RGB(160, 167, 178);
    COLORREF buttonBorder = RGB(200, 208, 220);
    COLORREF controlBg = RGB(249, 250, 252);
    COLORREF controlHover = RGB(238, 242, 248);
    COLORREF controlPressed = RGB(224, 231, 242);
    COLORREF danger = RGB(196, 48, 48);
};

// 系统状态读取
int  SystemDarkMode();              // 返回 0=浅色 1=深色; 读取失败回退浅色
bool HighContrastActive();
bool EnsureGdiplus();

// 预设与配色工具
const wchar_t* PresetName(int preset);
COLORREF PresetColor(int preset);
COLORREF Blend(COLORREF a, COLORREF b, double t);   // t=0 → a, t=1 → b
double Luminance(COLORREF c);
COLORREF ContrastText(COLORREF bg);
struct HintColors { COLORREF background, text; };
HintColors VolumeHintColors(const Palette& palette, bool nowPlaying);
COLORREF AdjustAccent(COLORREF base, bool darkTheme);

// 由偏好与系统状态生成完整色板
Palette Build(const Prefs& prefs, bool systemDark, bool highContrast);

// 当前运行时色板 (主窗口应用/预览/系统变化时更新; 对话框与子控件读取)
void SetCurrentRuntime(const Prefs& prefs, bool systemDark, bool highContrast);
const Palette& Current();
const Prefs& CurrentPrefs();
bool IsDark();
bool IsHighContrast();

// 通知所有已登记的主题对话框刷新外观
void NotifyDialogs();

void DrawLabel(int style, HDC dc, const wchar_t* text, int count, RECT* rect, UINT format);

// 以指定不透明度叠加纯色遮罩 (AlphaBlend)
void AlphaFillRect(HDC dc, const RECT& rc, COLORREF color, BYTE alpha);

constexpr UINT kMsgThemeChanged = WM_APP + 210;

}  // namespace Theme
