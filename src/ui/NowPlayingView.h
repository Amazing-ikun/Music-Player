// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <memory>
#include <string>
#include <vector>
#include "LyricParser.h"

// ============================================
// 正在播放页 (唱片 + 歌词)
// ============================================
// 职责: 绘制当前曲目唱片、可旋转封面、唱针动画、右侧/全幅歌词与背景。
// 宿主负责开关页面、底部播放栏、命令接线与数据来源。
class NowPlayingViewListener {
public:
    virtual ~NowPlayingViewListener() = default;
    virtual void OnLyricOffset(int direction) = 0;
    virtual void OnLyricSeek(int raw) = 0;
    virtual void OnLyricClock() = 0;
    virtual void OnNowPlayingBack() = 0;
    virtual void OnNowPlayingTogglePlayback() = 0;
    virtual void OnNowPlayingToggleTranslation() = 0;
};

class NowPlayingView {
public:
    struct WarmRequest {
        std::wstring title, artist;
        int dpi = 96, width = 0;
    };
    WarmRequest SnapshotHeading(int dpi, int width) const;
    static bool WarmText(const WarmRequest& request);
    NowPlayingView();
    ~NowPlayingView();
    NowPlayingView(const NowPlayingView&) = delete;
    NowPlayingView& operator=(const NowPlayingView&) = delete;

    bool Create(HWND parent, HINSTANCE hInst);
    void Destroy();
    HWND Hwnd() const { return m_hwnd; }
    void SetListener(NowPlayingViewListener* listener);

    void Layout(int x, int y, int w, int h, bool fullLayout, int barHeight = 0);
    void SetPageActive(bool active); // Host batches native visibility with sibling controls.
    void SetOffset(int ms);
    void SetTips(HWND tips);
    void ResumeFollow();
    bool Visible() const;

    void SetTrack(const std::wstring& path, const std::wstring& title,
                  const std::wstring& artist, bool hasSong);
    void SetCoverArt(HBITMAP art);
    void SetAccent(COLORREF accent);
    void SetPlaybackState(bool rotating);
    void SetLyrics(const std::vector<LyricLine>& lines, bool synced,
                   int currentIndex, const std::wstring& emptyText,
                   bool showTranslation);
    void SetCurrentLyric(int currentIndex);
    void OnHostVisibilityChanged(bool visible);
    // 底栏背景复用同一封面 + 更浅暗色遮罩; src 坐标为底栏内部坐标
    bool FillBarBackground(HDC dc, int dstX, int dstY, int srcX, int srcY, int w, int h);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    HWND m_hwnd = nullptr;
};
