// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Settings.h"
#include <functional>
#include <vector>

class SettingsWindow {
public:
    void Show(HINSTANCE instance, HWND owner, Settings& settings, HMENU speeds,
              std::function<void(int)> apply);
    void Refresh(int mode, double speed, int played, int count);
private:
    HWND window{}, list{};
    HFONT font{}, title{};
    Settings* prefs{};
    HMENU speedMenu{};
    std::function<void(int)> dispatch;
    std::vector<std::pair<HWND, int>> pages;
    std::vector<std::wstring> paths;
    bool choosing = false;
    int progress = -1;
    void Build(HINSTANCE instance);
    void Navigate(int page);
    void Populate(bool running);
    void EditRule(const std::wstring& path);
    void Command(int id);
    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
};
