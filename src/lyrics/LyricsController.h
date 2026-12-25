// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <windows.h>
#include <functional>
#include "LyricMatch.h"
#include "LyricOffset.h"
#include <thread>
#include <set>
#include <string>
#include "LyricParser.h"
#include "LyricWindow.h"

struct Settings;

// ============================================
// 桌面歌词编排
// ============================================
// 职责: 把 LyricParser(解析) + LyricWindow(悬浮窗) + 歌曲→歌词映射表 编排在一起,
//       对外只暴露「切歌/定时器/显示开关/匹配/样式设置」几个动作, 供 MainWindow 调用。
//       顺带实现 LyricWindowListener, 把悬浮窗的用户操作转发给宿主。
// 依赖: 宿主通过 LyricsHost 回调提供当前歌曲/播放位置/上一首下一首/持久化等能力,
//       控制器本身不依赖 MainWindow 或 AudioEngine。
// ============================================

// 宿主(MainWindow)需提供的外部能力; 未设置的回调按空操作处理
struct LyricsHost {
    HINSTANCE hInst = nullptr;                          // 创建悬浮窗 / 样式对话框
    HWND      owner = nullptr;                          // 消息框、文件选择框的父窗口
    std::function<std::wstring()>    currentSongPath;   // 当前歌曲全路径, 无歌返回空串
    std::function<double()>          playbackPosition;  // 当前播放位置(秒)
    std::function<void(bool)>        navigate;          // true=下一首, false=上一首
    std::function<void()>            persistSettings;   // 歌词设置变化后落盘
    std::function<void()>            visibilityChanged; // 显示状态变化 → 同步按钮/菜单
    std::function<std::vector<LyricMatch::Track>()> library;
    std::function<void()>            lyricsChanged;     // 歌词内容/显示设置变化
};

class LyricsController : public LyricWindowListener {
public:
    ~LyricsController();

    // 绑定设置对象与宿主能力, 并把当前歌词设置应用到悬浮窗
    void Init(Settings* settings, LyricsHost host);
    void Destroy();

    void LoadMap();                 // 读取 Data\lyrics_map.mpdf
    void LoadForCurrentSong();      // 切歌: 加载当前歌曲歌词并刷新悬浮窗
    int Tick();                    // 定时器: 按播放位置刷新高亮行
    void SetVisible(bool on);
    bool Visible() const { return m_window.Visible(); }

    // 只读状态供正在播放页复用同一份解析结果
    const std::vector<LyricLine>& Lines() const { return m_parser.Lines(); }
    bool IsSynced() const { return m_parser.IsSynced(); }
    bool HasLyrics() const { return m_parser.IsLoaded(); }
    const std::wstring& EmptyText() const { return m_emptyText; }
    int CurrentLine() const { return m_parser.FindIndex(LyricOffset::Query(CurrentPosition(), m_offset)); }
    int Offset() const { return m_offset; }
    bool AdjustOffset(int direction);
    bool SaveOffsets();
    double SeekTarget(int raw, double length) const;
    bool ShowTranslation() const;

    static constexpr UINT ScanDone = WM_APP + 298;
    void MatchAll(bool silent = false);
    void ScanTracks(std::vector<LyricMatch::Track> tracks, bool silent = false);
    void FinishScan();
    void Manual(const std::wstring& song, std::wstring file = {});
    void Remove(const std::wstring& song);
    void Locate(const std::wstring& song);
    bool Bound(const std::wstring& song) const { return m_map.contains(song); }
    void ShowSettingsDialog();      // 颜色/字号设置对话框

    // LyricWindowListener
    void OnHidden() override;
    void OnFontSizeChanged(int first, int second) override;
    void OnLockedChanged(bool locked) override;
    void OnTranslationChanged(bool show) override;
    void OnPrevNext(bool next) override;

private:
    void ShowWindowInternal();
    void ApplyStyle();
    bool Commit(LyricMatch::Map draft);
    void Review(LyricMatch::Review& item);
    bool Configure(HWND owner, bool& scan);
    void StopScan();
    double CurrentPosition() const;

    Settings*  m_settings = nullptr;
    LyricsHost m_host;
    LyricOffset::Store m_offsets;
    std::wstring m_loadedSong;
    int m_offset = 0;
    LyricParser m_parser;
    LyricWindow m_window;
    std::wstring m_emptyText = L"暂无歌词";
    LyricMatch::Map m_map;
    LyricMatch::Options m_options;
    LyricMatch::Report m_report;
    std::set<std::wstring, LyricMatch::Less> m_editedDuringScan;
    bool m_silent = false, m_rescan = false, m_failed = false;
    std::vector<LyricMatch::Track> m_scanTracks;
    std::jthread m_worker;
};
