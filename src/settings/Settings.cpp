// SPDX-License-Identifier: GPL-3.0-only
#include "Settings.h"
#include "TextFile.h"
#include "WallpaperCrop.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <string>
#include <vector>

bool ParseColor(const std::wstring& input, COLORREF& out) {
    std::wstring s = input;
    size_t b = 0, e = s.size();
    while (b < e && iswspace(s[b])) b++;
    while (e > b && iswspace(s[e - 1])) e--;
    s = s.substr(b, e - b);
    if (s.empty()) return false;
    if (s[0] == L'#') s = s.substr(1);
    if (s.empty()) return false;

    // RGB: r,g,b 或 r g b
    int r = 0, g = 0, bl = 0;
    if (swscanf(s.c_str(), L"%d,%d,%d", &r, &g, &bl) == 3 ||
        swscanf(s.c_str(), L"%d %d %d", &r, &g, &bl) == 3) {
        if (r < 0 || r > 255 || g < 0 || g > 255 || bl < 0 || bl > 255) return false;
        out = RGB(r, g, bl);
        return true;
    }
    // 十六进制: 6 位 RRGGBB
    if (s.size() == 6) {
        unsigned v = 0;
        bool ok = true;
        for (wchar_t c : s) {
            if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F'))) { ok = false; break; }
            v = v * 16 + (c >= L'0' && c <= L'9' ? c - L'0' : (towlower(c) - L'a' + 10));
        }
        if (ok) {
            out = RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
            return true;
        }
    }
    return false;
}

std::wstring ColorToHex(COLORREF c) {
    wchar_t buf[16];
    swprintf(buf, 16, L"#%02X%02X%02X", GetRValue(c), GetGValue(c), GetBValue(c));
    return buf;
}

namespace {

bool ParseStrictInt(const char* s, long long& out) {
    if (!s || !*s) return false;
    const char* p = s;
    bool neg = false;
    if (*p == '-') { neg = true; ++p; }
    if (!*p) return false;
    long long v = 0;
    int digits = 0;
    while (*p) {
        if (*p < '0' || *p > '9') return false;
        if (++digits > 12) return false;
        v = v * 10 + (*p - '0');
        ++p;
    }
    out = neg ? -v : v;
    return true;
}

bool ParseCropInt(const std::string& line, const char* prefix, long long lo, long long hi,
                  int& value, bool& seen, bool& invalid) {
    size_t plen = strlen(prefix);
    if (line.size() < plen || line.compare(0, plen, prefix) != 0) return false;
    seen = true;
    long long v = 0;
    if (!ParseStrictInt(line.c_str() + plen, v) || v < lo || v > hi) {
        invalid = true;
        return true;
    }
    value = (int)v;
    return true;
}

void AppendInt(std::string& out, const char* key, long long value) {
    char buf[96];
    int n = snprintf(buf, sizeof(buf), "%s=%lld\n", key, value);
    if (n > 0) out.append(buf, (size_t)n);
}

void AppendString(std::string& out, const char* key, const std::string& value) {
    out += key;
    out += '=';
    out += value;
    out += '\n';
}

}  // namespace

void Settings::Load(const std::wstring& path) {
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
        NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER fsz{};
    std::string content;
    if (GetFileSizeEx(hFile, &fsz) && fsz.QuadPart > 0 && fsz.QuadPart <= 4 * 1024 * 1024) {
        content.resize((size_t)fsz.QuadPart);
        size_t total = 0;
        bool ok = true;
        while (total < content.size()) {
            DWORD got = 0;
            DWORD want = (DWORD)std::min<size_t>(content.size() - total, 1u << 20);
            if (!ReadFile(hFile, &content[total], want, &got, NULL) || got == 0) {
                ok = false;
                break;
            }
            total += got;
        }
        if (!ok) content.clear();
    }
    CloseHandle(hFile);
    if (content.empty()) return;

    appRules.clear();
    int shared = 0, smart = 0;
    int iRemember = 0, iTray = 0, iSidebar = 0, iBalance = 0, iLyricsShow = 0, iLyricsLocked = 0, iLyricsTranslation = 0;
    int iThemeMode = 0, iAccentPreset = 0, iWallpaperEnabled = 0, iWallpaperBar = 0;
    int visibilityVersion = 1, color = 0;
    bool visibilitySeen = false;
    int savedBarVisible = -1, savedBarBlur = -1, savedStyle = -1;
    int savedForeground = 0;
    int accentSchemeVersion = 0;
    bool zoomSeen = false, centerXSeen = false, centerYSeen = false, cropInvalid = false;
    int cropZoom = WallpaperCrop::kDefaultZoomPermille;
    int cropCx = WallpaperCrop::kDefaultCenterPpm;
    int cropCy = WallpaperCrop::kDefaultCenterPpm;

    size_t pos = 0;
    while (pos < content.size()) {
        size_t nl = content.find('\n', pos);
        if (nl == std::string::npos) nl = content.size();
        std::string line = content.substr(pos, nl - pos);
        pos = (nl < content.size()) ? nl + 1 : content.size();
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        const char* p = line.c_str();
        if (strncmp(p, "hk_", 3) == 0) continue;

        if (sscanf(p, "autoplay=%d", &autoplay) == 1) {}
        else if (sscanf(p, "smart_shuffle=%d", &smart) == 1) smartShuffle = smart == 1;
        else if (sscanf(p, "settings_page=%d", &settingsPage) == 1) {}
        else if (line.starts_with("app_rule=") && line.size() > 11 &&
                 p[9] >= '0' && p[9] <= '2' && p[10] == '|') {
            auto path = Utf8ToWide(line.substr(11));
            if (!path.empty() && path.find_first_of(L"\r\n|") == std::wstring::npos &&
                path.find(L'\0') == std::wstring::npos)
                appRules[path] = static_cast<SharedPlayback>(p[9] - '0');
        }
        else if (sscanf(p, "remember_progress=%d", &iRemember) == 1) { rememberProgress = (iRemember != 0); }
        else if (sscanf(p, "tray_minimize=%d", &iTray) == 1) { trayMinimize = (iTray != 0); }
        else if (sscanf(p, "shared_playback=%d", &shared) == 1) {
            sharedPlayback = shared == 1 ? SharedPlayback::Pause :
                             shared == 2 ? SharedPlayback::Mute : SharedPlayback::Allow;
        }
        else if (sscanf(p, "sidebar_collapsed=%d", &iSidebar) == 1) { sidebarCollapsed = (iSidebar != 0); }
        else if (sscanf(p, "loudness_balance=%d", &iBalance) == 1) { balanceEnabled = (iBalance != 0); }
        else if (sscanf(p, "lyrics_show=%d", &iLyricsShow) == 1) { lyricsShow = (iLyricsShow != 0); }
        else if (line.compare(0, 13, "lyrics_color=") == 0) {
            std::wstring hex;
            for (const char* q = p + 13; *q; ++q) hex += (wchar_t)(unsigned char)*q;
            ParseColor(hex, lyricsColor);
        }
        else if (line.compare(0, 17, "lyrics_nextcolor=") == 0) {
            std::wstring hex;
            for (const char* q = p + 17; *q; ++q) hex += (wchar_t)(unsigned char)*q;
            ParseColor(hex, lyricsNextColor);
        }
        else if (sscanf(p, "lyrics_locked=%d", &iLyricsLocked) == 1) { lyricsLocked = (iLyricsLocked != 0); }
        else if (sscanf(p, "lyrics_translation=%d", &iLyricsTranslation) == 1) { lyricsTranslation = (iLyricsTranslation != 0); }
        else if (sscanf(p, "lyrics_fontsize=%d", &lyricsFontSize) == 1) {
            if (lyricsFontSize < 12) lyricsFontSize = 12;
            if (lyricsFontSize > 72) lyricsFontSize = 72;
        }
        else if (sscanf(p, "lyrics_secondfontsize=%d", &lyricsSecondFontSize) == 1) {
            if (lyricsSecondFontSize < 12) lyricsSecondFontSize = 12;
            if (lyricsSecondFontSize > 72) lyricsSecondFontSize = 72;
        }
        else if (sscanf(p, "play_mode=%d", &playMode) == 1) {
            if (playMode < 0) playMode = 0;
            if (playMode > 2) playMode = 2;
        }
        else if (sscanf(p, "play_speed=%lf", &playSpeed) == 1) {
            if (playSpeed < 0.1) playSpeed = 0.1;
            if (playSpeed > 10.0) playSpeed = 10.0;
        }
        else if (sscanf(p, "theme_mode=%d", &iThemeMode) == 1) {
            themeMode = (iThemeMode >= 0 && iThemeMode <= 2) ? iThemeMode : 0;
        }
        else if (sscanf(p, "accent_scheme_version=%d", &accentSchemeVersion) == 1) {}
        else if (sscanf(p, "accent_preset=%d", &iAccentPreset) == 1) {
            accentPreset = (iAccentPreset >= 0 && iAccentPreset <= 4) ? iAccentPreset : 1;
        }
        else if (line.compare(0, 14, "accent_custom=") == 0) {
            std::wstring hex;
            for (const char* q = p + 14; *q; ++q) hex += (wchar_t)(unsigned char)*q;
            ParseColor(hex, accentCustom);
        }
        else if (sscanf(p, "wallpaper_enabled=%d", &iWallpaperEnabled) == 1) {
            wallpaperEnabled = (iWallpaperEnabled != 0);
        }
        else if (line.compare(0, 15, "wallpaper_file=") == 0) {
            std::string raw = p + 15;
            if (raw.size() <= 255 && raw.find('\\') == std::string::npos &&
                raw.find('/') == std::string::npos && raw.find("..") == std::string::npos)
                wallpaperFile.assign(raw.begin(), raw.end());
        }
        else if (sscanf(p, "wallpaper_visible=%d", &wallpaperVisible) == 1) {
            visibilitySeen = true;
            if (wallpaperVisible < 0) wallpaperVisible = 0;
            if (wallpaperVisible > 100) wallpaperVisible = 100;
        }
        else if (sscanf(p, "wallpaper_visibility_version=%d", &visibilityVersion) == 1) {}
        else if (sscanf(p, "wallpaper_foreground=%d", &savedForeground) == 1) {}
        else if (sscanf(p, "wallpaper_text_style=%d", &savedStyle) == 1) {}
        else if (sscanf(p, "bar_visible=%d", &savedBarVisible) == 1) {}
        else if (sscanf(p, "bar_blur=%d", &savedBarBlur) == 1) {}
        else if (sscanf(p, "wallpaper_color=%d", &color) == 1) {
            if (color >= 0 && color <= 0xffffff) wallpaperColor = static_cast<COLORREF>(color);
        }
        else if (sscanf(p, "wallpaper_blur=%d", &wallpaperBlur) == 1) {
            if (wallpaperBlur < 0) wallpaperBlur = 0;
            if (wallpaperBlur > 100) wallpaperBlur = 100;
        }
        else if (sscanf(p, "wallpaper_bar=%d", &iWallpaperBar) == 1) {
            wallpaperBar = (iWallpaperBar != 0);
        }
        else if (ParseCropInt(line, "wallpaper_zoom_permille=",
                              WallpaperCrop::kZoomMinPermille, WallpaperCrop::kZoomMaxPermille,
                              cropZoom, zoomSeen, cropInvalid)) {}
        else if (ParseCropInt(line, "wallpaper_center_x_ppm=",
                              WallpaperCrop::kCenterMinPpm, WallpaperCrop::kCenterMaxPpm,
                              cropCx, centerXSeen, cropInvalid)) {}
        else if (ParseCropInt(line, "wallpaper_center_y_ppm=",
                              WallpaperCrop::kCenterMinPpm, WallpaperCrop::kCenterMaxPpm,
                              cropCy, centerYSeen, cropInvalid)) {}
    }

    // Read the version after parsing so file order cannot cause double conversion.
    if (visibilitySeen && visibilityVersion < 2)
        wallpaperVisible = (wallpaperVisible * 80 + 50) / 100;
    barVisible = savedBarVisible < 0 ? wallpaperVisible : std::min(100, savedBarVisible);
    barBlur = savedBarBlur < 0 ? wallpaperBlur : std::min(100, savedBarBlur);
    // Early 2.9 builds used foreground 0 for white with a black outline.
    wallpaperForeground = savedForeground >= 1 && savedForeground <= 4 ? savedForeground : 2;
    wallpaperTextStyle = savedStyle >= 0 && savedStyle <= 2 ? savedStyle : (savedForeground == 0 ? 1 : 0);
    if (zoomSeen && centerXSeen && centerYSeen && !cropInvalid) {
        wallpaperZoomPermille = cropZoom;
        wallpaperCenterXPpm = cropCx;
        wallpaperCenterYPpm = cropCy;
    } else {
        wallpaperZoomPermille = WallpaperCrop::kDefaultZoomPermille;
        wallpaperCenterXPpm = WallpaperCrop::kDefaultCenterPpm;
        wallpaperCenterYPpm = WallpaperCrop::kDefaultCenterPpm;
    }
    // 旧版本未写入 accent_scheme_version: 当时 accent_preset=0 是旧默认蓝色,
    // 迁移为新默认青绿; 新版本显式选择“蔚蓝”(0) 会带版本号, 保持蓝色不变。
    if (accentSchemeVersion < 2 && accentPreset == 0) accentPreset = 1;
}

bool Settings::Save(const std::wstring& path) const {
    std::string wpFile;
    for (wchar_t c : wallpaperFile) {
        if (c > 0 && c < 128) wpFile += (char)c;
    }
    double speed = std::isfinite(playSpeed) ? playSpeed : 1.0;
    int zoom = std::clamp(wallpaperZoomPermille,
                          WallpaperCrop::kZoomMinPermille, WallpaperCrop::kZoomMaxPermille);
    int cx = std::clamp(wallpaperCenterXPpm,
                        WallpaperCrop::kCenterMinPpm, WallpaperCrop::kCenterMaxPpm);
    int cy = std::clamp(wallpaperCenterYPpm,
                        WallpaperCrop::kCenterMinPpm, WallpaperCrop::kCenterMaxPpm);

    std::string out;
    out.reserve(1024);
    AppendInt(out, "autoplay", autoplay);
    AppendInt(out, "remember_progress", rememberProgress ? 1 : 0);
    AppendInt(out, "tray_minimize", trayMinimize ? 1 : 0);
    AppendInt(out, "shared_playback", static_cast<int>(sharedPlayback));
    AppendInt(out, "settings_page", settingsPage);
    for (const auto& [path, mode] : appRules)
        AppendString(out, "app_rule", std::to_string(static_cast<int>(mode)) + "|" + WideToUtf8(path));
    AppendInt(out, "sidebar_collapsed", sidebarCollapsed ? 1 : 0);
    AppendInt(out, "play_mode", playMode);
    AppendInt(out, "smart_shuffle", smartShuffle);
    {
        char buf[64];
        int n = snprintf(buf, sizeof(buf), "play_speed=%.2f\n", speed);
        if (n > 0) out.append(buf, (size_t)n);
    }
    AppendInt(out, "loudness_balance", balanceEnabled ? 1 : 0);
    AppendInt(out, "lyrics_show", lyricsShow ? 1 : 0);
    {
        char buf[96];
        int n = snprintf(buf, sizeof(buf), "lyrics_color=#%02X%02X%02X\n",
                         (unsigned)GetRValue(lyricsColor), (unsigned)GetGValue(lyricsColor),
                         (unsigned)GetBValue(lyricsColor));
        if (n > 0) out.append(buf, (size_t)n);
        n = snprintf(buf, sizeof(buf), "lyrics_nextcolor=#%02X%02X%02X\n",
                     (unsigned)GetRValue(lyricsNextColor), (unsigned)GetGValue(lyricsNextColor),
                     (unsigned)GetBValue(lyricsNextColor));
        if (n > 0) out.append(buf, (size_t)n);
    }
    AppendInt(out, "lyrics_locked", lyricsLocked ? 1 : 0);
    AppendInt(out, "lyrics_translation", lyricsTranslation ? 1 : 0);
    AppendInt(out, "lyrics_fontsize", lyricsFontSize);
    AppendInt(out, "lyrics_secondfontsize", lyricsSecondFontSize);
    AppendInt(out, "theme_mode", themeMode);
    AppendInt(out, "accent_scheme_version", 2);
    AppendInt(out, "accent_preset", accentPreset);
    {
        char buf[64];
        int n = snprintf(buf, sizeof(buf), "accent_custom=#%02X%02X%02X\n",
                         (unsigned)GetRValue(accentCustom), (unsigned)GetGValue(accentCustom),
                         (unsigned)GetBValue(accentCustom));
        if (n > 0) out.append(buf, (size_t)n);
    }
    AppendInt(out, "wallpaper_enabled", wallpaperEnabled ? 1 : 0);
    AppendString(out, "wallpaper_file", wpFile);
    AppendInt(out, "wallpaper_visibility_version", 2);
    AppendInt(out, "wallpaper_text_style", wallpaperTextStyle);
    AppendInt(out, "bar_visible", barVisible);
    AppendInt(out, "bar_blur", barBlur);
    AppendInt(out, "wallpaper_foreground", wallpaperForeground);
    AppendInt(out, "wallpaper_color", wallpaperColor);
    AppendInt(out, "wallpaper_visible", wallpaperVisible);
    AppendInt(out, "wallpaper_blur", wallpaperBlur);
    AppendInt(out, "wallpaper_bar", wallpaperBar ? 1 : 0);
    AppendInt(out, "wallpaper_zoom_permille", zoom);
    AppendInt(out, "wallpaper_center_x_ppm", cx);
    AppendInt(out, "wallpaper_center_y_ppm", cy);

    std::wstring tmp = path + L".tmp";
    DeleteFileW(tmp.c_str());
    HANDLE hFile = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, NULL,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    size_t total = 0;
    bool ok = true;
    while (total < out.size()) {
        DWORD wrote = 0;
        DWORD want = (DWORD)std::min<size_t>(out.size() - total, 1u << 20);
        if (!WriteFile(hFile, out.data() + total, want, &wrote, NULL) || wrote == 0) {
            ok = false;
            break;
        }
        total += wrote;
    }
    if (ok) ok = FlushFileBuffers(hFile) != FALSE;
    CloseHandle(hFile);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}
