// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <functional>
#include <map>
#include <string>
#include "Theme.h"

// ============================================
// 对话框模块
// ============================================
// 职责: 封装各对话框, 通过参数/返回值与调用方交互, 不再反向依赖 MainWindow。
// ============================================

class ListeningHistory;
class PlayHistory;
struct ReportCoverage;
struct HotkeyBinding;

// 歌词样式 (歌词设置对话框的结果)
struct LyricsStyle {
    COLORREF firstColor;
    COLORREF secondColor;
    int firstFontSize;
    int secondFontSize;
};

// 统计窗口的数据源 (只读)
struct StatsData {
    ListeningHistory* history;
    const PlayHistory* plays;
    const ReportCoverage* coverage = nullptr;
};

// 倍速输入对话框: 返回输入值, 取消返回 -1
double ShowSpeedInputDialog(HINSTANCE hInst, HWND owner, double current);
unsigned ShowSleepMinutesDialog(HINSTANCE hInst, HWND owner, unsigned current);

// 歌词设置对话框: 返回 true 表示确定 (style 为 in/out), false 表示取消
bool ShowLyricsSettingsDialog(HINSTANCE hInst, HWND owner, LyricsStyle& style, std::function<void(HWND)> matching);

// 关于对话框 (无模式)
void ShowAboutDialog(HINSTANCE hInst, HWND owner, const wchar_t* version, const wchar_t* changelog);

// 统计窗口 (无模式)
void ShowStatsWindow(HINSTANCE hInst, HWND owner, const StatsData& data);
void RefreshPlayRankings(HWND owner);
void ShowAnnualReport(HINSTANCE instance, HWND owner, const StatsData& data);

// 快捷键对话框: 返回 true 表示确定 (bindings 为 in/out), false 表示取消
bool ShowHotkeyDialog(HINSTANCE hInst, HWND owner, HotkeyBinding* bindings, int count);

// 个性化设置窗口 (模态): draft 为窗口内部草稿; 预览/应用/取消由宿主回调处理。
struct PersonalizeApplyRequest {
    std::wstring stagedFile;       // 输入: 待提交暂存路径; 失败时可能更新为可读资源路径
    std::wstring relName;
    bool stagedCommitted = false;  // 输出: stagedFile 已提交为正式资源(非临时暂存)
    std::wstring error;            // 输出: 具体失败原因
};

struct PersonalizeCallbacks {
    // 草稿变化时实时预览 (sourceOverride 非空表示预览暂存的新壁纸路径)
    std::function<void(const Theme::Prefs& draft, const std::wstring& sourceOverride)> onPreview;
    // 应用当前草稿
    std::function<bool(const Theme::Prefs& draft, PersonalizeApplyRequest& req)> onApply;
    // 取消/关闭窗口时恢复到上次已应用状态
    std::function<void()> onCancel;
    // 获取主窗口实际壁纸目标区域 (客户区宽高、实际播放栏高度)
    std::function<bool(int& clientW, int& clientH, int& barHeight)> getTarget;
};
void ShowPersonalizationDialog(HINSTANCE hInst, HWND owner, const Theme::Prefs& applied,
                               const PersonalizeCallbacks& callbacks);
