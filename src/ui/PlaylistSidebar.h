// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "UserPlaylistStore.h"
#include "Theme.h"
#include <windows.h>
#include <functional>

class PlaylistSidebar {
public:
    HWND hwnd = nullptr;
    std::function<void(PlaylistId)> browse, play;
    std::function<void()> refresh;
    using WallpaperPainter = std::function<bool(HDC, int, int, int, int, int, int)>;
    void Create(HWND owner, HFONT font, UserPlaylistStore& store);
    void Reload(PlaylistId source);
    void Draw(const DRAWITEMSTRUCT& d);
    void AddTo(POINT pt, const SongPaths& songs, PlaylistId source);
    void SetAppearance(const Theme::Palette& palette, bool wallpaper, WallpaperPainter painter, Theme::LocalForeground foreground);
    void RefreshAppearance();
private:
    Theme::Palette palette;
    bool useWallpaper = false;
    WallpaperPainter wallpaperPainter;
    Theme::LocalForeground localForeground;
    int hover = -1;
    bool hoverTrack = false;
    struct Row {
        PlaylistId id, parent;
        bool folder, expanded;
        std::wstring label;   // 原始名称, 绘制层负责加图标前缀
        size_t order;
    };
    std::vector<Row> rows;
    UserPlaylistStore* store = nullptr;
    HWND owner = nullptr;
    PlaylistId active = 0;
    int pressed = -1, drop = -1;
    POINT start{};
    bool dragging = false;
    void Action(int row, int command);
    void Menu(int row, POINT pt);
    void Name(PlaylistId id, bool folder, PlaylistId parent = 0, const SongPaths* songs = nullptr);
    void ReportError();
    int Hit(POINT pt);
    void Move(POINT pt);
    void Cancel();
    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
};
