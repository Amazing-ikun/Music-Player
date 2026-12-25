// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "LyricsController.h"
#include "Settings.h"
#include "TextFile.h"
#include "Dialogs.h"
#include "PathUtil.h"
#include <commdlg.h>
#include <shellapi.h>
#include "LyricMatchDialog.h"
#include <algorithm>

namespace {

// 忽略大小写, 只要一方文件名包含另一方即视为「匹配」(不弹确认)
bool NamesDifferTooMuch(const std::wstring& song, const std::wstring& lrc) {
    std::wstring a = song, b = lrc;
    for (auto& c : a) c = towlower(c);
    for (auto& c : b) c = towlower(c);
    if (a.empty() || b.empty()) return false;
    return (a.find(b) == std::wstring::npos && b.find(a) == std::wstring::npos);
}

}  // namespace

LyricsController::~LyricsController() {
    Destroy();
}

void LyricsController::Init(Settings* settings, LyricsHost host) {
    m_settings = settings;
    m_host = host;
    m_window.SetListener(this);
    if (settings) {
        m_window.SetLocked(settings->lyricsLocked);
        m_window.SetShowTranslation(settings->lyricsTranslation);
    }
    ApplyStyle();
}

void LyricsController::Destroy() {
    StopScan();
    m_window.SetListener(nullptr);
    m_window.Destroy();
}

double LyricsController::CurrentPosition() const {
    return m_host.playbackPosition ? m_host.playbackPosition() : 0.0;
}

bool LyricsController::ShowTranslation() const {
    return m_settings && m_settings->lyricsTranslation;
}

// 切歌时加载当前歌曲的 .lrc 歌词并刷新悬浮窗
void LyricsController::LoadForCurrentSong() {
    m_parser.Clear();
    std::wstring emptyText = L"暂无歌词";
    std::wstring songPath = m_host.currentSongPath ? m_host.currentSongPath() : std::wstring();
    if (m_loadedSong != songPath) {
        SaveOffsets();
        m_loadedSong = songPath;
        m_offset = m_offsets.Get(songPath);
    }
    if (!songPath.empty()) {
        auto file = LyricMatch::Resolve(m_map, songPath);
        if (!file.empty() && !m_parser.LoadFile(file))
            emptyText = L"未找到歌词/无效的歌词";
    }
    m_emptyText = emptyText;
    m_window.SetEmptyText(emptyText);
    m_window.SetLyrics(m_parser);
    m_window.SetCurrentIndex(CurrentLine());
    if (m_host.lyricsChanged) m_host.lyricsChanged();
}

// 显示桌面歌词悬浮窗 (首次时创建)
void LyricsController::ShowWindowInternal() {
    if (!m_window.Hwnd() && !m_window.Create(m_host.hInst)) return;
    m_window.SetLyrics(m_parser);
    m_window.SetCurrentIndex(CurrentLine());
    m_window.Show();
}

int LyricsController::Tick() {
    int index = CurrentLine();
    if (m_window.Visible()) m_window.SetCurrentIndex(index);
    return index;
}

bool LyricsController::AdjustOffset(int direction) {
    if (m_loadedSong.empty() || !HasLyrics() || !IsSynced()) return false;
    int next = LyricOffset::Adjust(m_offset, direction);
    if (next == m_offset) return false;
    m_offset = next;
    m_offsets.Set(m_loadedSong, next);
    return true;
}

bool LyricsController::SaveOffsets() {
    return m_offsets.Save(DataFile(L"lyrics_offset"));
}

double LyricsController::SeekTarget(int raw, double length) const {
    if (!IsSynced() || raw < 0 || raw >= (int)Lines().size() ||
        !std::isfinite(length) || length <= 0 || !std::isfinite(m_parser.OffsetSeconds())) return -1;
    return LyricOffset::Target(Lines()[raw].timeMs, m_parser.OffsetSeconds(), m_offset, length);
}

// 统一设置桌面歌词显示状态 (按钮/菜单/托盘/右键共用)
void LyricsController::SetVisible(bool on) {
    if (m_settings) m_settings->lyricsShow = on;
    if (on) ShowWindowInternal();
    else m_window.Hide();
    if (m_host.visibilityChanged) m_host.visibilityChanged();
}

void LyricsController::ApplyStyle() {
    if (!m_settings) return;
    m_window.SetColor(m_settings->lyricsColor);
    m_window.SetNextColor(m_settings->lyricsNextColor);
    m_window.SetFontSize(m_settings->lyricsFontSize);
    m_window.SetSecondFontSize(m_settings->lyricsSecondFontSize);
}

void LyricsController::LoadMap() {
    m_offsets.Load(DataFile(L"lyrics_offset"));
    m_map = LyricMatch::ReadMap(DataFile(L"lyrics_map"));
    m_options = {};
    for (auto& line : ReadLinesAuto(DataFile(L"lyrics_search"))) {
        if (line.starts_with(L"dir=")) m_options.roots.push_back(line.substr(4));
        if (line == L"recursive=0") m_options.recursive = false;
        if (line == L"enabled=0") m_options.enabled = false;
        if (line == L"simplify=0") m_options.simplify = false;
    }
}

bool LyricsController::Commit(LyricMatch::Map draft) {
    if (draft == m_map) return true;
    if (!LyricMatch::SaveMap(DataFile(L"lyrics_map"), draft)) {
        MessageBoxW(m_host.owner, L"无法保存歌词关联，已保留原记录。", L"匹配歌词", MB_ICONERROR);
        return false;
    }
    m_map.swap(draft);
    return true;
}

bool LyricsController::Configure(HWND owner, bool& scan) {
    auto draft = m_options;
    int result = LyricMatch::Configure(owner, draft);
    if (result != IDOK && result != IDYES) return false;
    std::wstring text;
    if (!draft.recursive) text += L"recursive=0\n";
    if (!draft.enabled) text += L"enabled=0\n";
    if (!draft.simplify) text += L"simplify=0\n";
    for (auto& path : draft.roots) text += L"dir=" + path + L"\n";
    if (!WriteAtomicFile(DataFile(L"lyrics_search"), WideToUtf8(text))) {
        MessageBoxW(owner, L"无法保存搜索设置，已保留原设置。", L"本地歌词匹配", MB_ICONERROR);
        return false;
    }
    StopScan();
    m_options = std::move(draft);
    scan = scan || result == IDYES;
    return true;
}

void LyricsController::Manual(const std::wstring& song, std::wstring file) {
    if (song.empty()) return;
    if (file.empty()) {
        wchar_t buf[32768]{};
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = m_host.owner;
        ofn.lpstrFilter = L"歌词文件 (*.lrc)\0*.lrc\0";
        ofn.lpstrFile = buf;
        ofn.nMaxFile = 32768;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        ofn.lpstrTitle = L"选择歌词文件";
        if (!GetOpenFileNameW(&ofn)) return;
        file = buf;
    }
    LyricParser parser;
    if (!LyricMatch::Valid(file, parser)) {
        MessageBoxW(m_host.owner, L"无法读取有效歌词，请选择含歌词正文的 .lrc 文件（最大 4 MB）。",
                    L"匹配歌词", MB_ICONWARNING);
        return;
    }
    auto base = PathUtil::BaseNameNoExt(song);
    if (Bound(song) || NamesDifferTooMuch(base, PathUtil::BaseNameNoExt(file))) {
        auto msg = base + (Bound(song) ? L"\n已有匹配记录，确认替换为以下歌词？\n" :
                                        L"\n文件名不一致，仍要匹配以下歌词？\n") + file;
        if (MessageBoxW(m_host.owner, msg.c_str(), L"匹配歌词",
                        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    }
    auto draft = m_map;
    draft[song] = {file, false};
    if (!Commit(std::move(draft))) return;
    if (m_worker.joinable()) m_editedDuringScan.insert(song);
    if (m_host.currentSongPath && !_wcsicmp(m_host.currentSongPath().c_str(), song.c_str()))
        LoadForCurrentSong();
    MessageBoxW(m_host.owner, L"歌词匹配成功。", L"匹配歌词", MB_ICONINFORMATION);
}

void LyricsController::Remove(const std::wstring& song) {
    if (!Bound(song) || MessageBoxW(m_host.owner,
        L"解除关联后将恢复同目录同名歌词查找，原文件会保留。继续吗？", L"取消匹配",
        MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    auto draft = m_map;
    draft.erase(song);
    if (!Commit(std::move(draft))) return;
    if (m_worker.joinable()) m_editedDuringScan.insert(song);
    if (m_host.currentSongPath && !_wcsicmp(m_host.currentSongPath().c_str(), song.c_str()))
        LoadForCurrentSong();
}

void LyricsController::Locate(const std::wstring& song) {
    auto file = LyricMatch::Resolve(m_map, song);
    auto param = L"/select,\"" + file + L"\"";
    if (file.empty() || GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES ||
        (INT_PTR)ShellExecuteW(m_host.owner, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOW) <= 32)
        MessageBoxW(m_host.owner, L"未找到歌词文件，请重新匹配。", L"定位歌词", MB_ICONWARNING);
}

void LyricsController::StopScan() {
    if (!m_worker.joinable()) return;
    m_worker.request_stop();
    m_worker.join();
    m_scanTracks = {};
    MSG msg;
    while (PeekMessageW(&msg, m_host.owner, ScanDone, ScanDone, PM_REMOVE)) {}
    m_editedDuringScan.clear();
    m_report = {};
    m_rescan = false;
}

void LyricsController::MatchAll(bool silent) {
    if (silent && (!m_options.enabled || m_options.roots.empty())) return;
    ScanTracks(m_host.library(), silent);
}

void LyricsController::ScanTracks(std::vector<LyricMatch::Track> tracks, bool silent) {
    if (silent && (!m_options.enabled || m_options.roots.empty())) return;
    if (tracks.empty()) {
        if (!silent) MessageBoxW(m_host.owner, L"音乐库为空。", L"扫描歌词", MB_ICONINFORMATION);
        return;
    }
    if (m_worker.joinable()) {
        if (silent) m_rescan = true;
        else MessageBoxW(m_host.owner, L"正在扫描歌词，请稍后再试。", L"扫描歌词", MB_ICONINFORMATION);
        return;
    }
    m_scanTracks = std::move(tracks);
    m_silent = silent;
    m_failed = false;
    try {
        m_worker = std::jthread([this, opts = m_options,
                                 map = m_map, owner = m_host.owner](std::stop_token stop) {
            try { m_report = LyricMatch::Scan(opts, m_scanTracks, map, stop); }
            catch (...) { m_failed = true; }
            PostMessageW(owner, ScanDone, 0, 0);
        });
    } catch (...) {
        m_scanTracks = {};
        MessageBoxW(m_host.owner, L"无法启动歌词扫描。", L"扫描歌词", MB_ICONERROR);
    }
}

void LyricsController::Review(LyricMatch::Review& item) {
    auto title = L"匹配歌词 · " + PathUtil::BaseNameNoExt(item.song);
    int i = LyricMatch::Choose(m_host.owner, title, item.files, true);
    if (i >= 0) Manual(item.song, item.files[i]);
    else if (i == -2) Manual(item.song);
}

void LyricsController::FinishScan() {
    if (!m_worker.joinable()) return;
    m_worker.join();
    auto report = std::move(m_report);
    // User edits made while the worker had a snapshot always win.
    for (const auto& song : m_editedDuringScan) report.matches.erase(song);
    std::erase_if(report.pending, [&](auto& item) { return m_editedDuringScan.contains(item.song); });
    m_editedDuringScan.clear();
    bool silent = m_silent, retry = m_rescan;
    m_rescan = false;
    // Match the track playing at completion, even if playback advanced during the scan.
    const auto total = m_scanTracks.size();
    const auto current = m_host.currentSongPath ? m_host.currentSongPath() : std::wstring{};
    const bool refresh = !current.empty() && std::any_of(m_scanTracks.begin(), m_scanTracks.end(),
        [&](const auto& t) { return !_wcsicmp(t.path.c_str(), current.c_str()); });
    std::vector<LyricMatch::Track>().swap(m_scanTracks);
    if (m_failed) {
        MessageBoxW(m_host.owner, L"扫描失败，原关联已保留。", L"扫描歌词", MB_ICONWARNING);
        return;
    }
    auto draft = m_map;
    int added = 0;
    for (const auto& [song, binding] : report.matches) {
        auto it = draft.find(song);
        if (it != draft.end() && (!it->second.automatic || it->second == binding)) continue;
        draft[song] = binding;
        ++added;
    }
    if (added && !Commit(std::move(draft))) return;
    // Same path does not imply same content: editors often replace an LRC in place.
    if (refresh) LoadForCurrentSong();
    if (retry) MatchAll(true);
    if (silent) return;
    auto& pending = report.pending;
    if (total == 1 && !pending.empty()) { Review(pending.front()); return; }
    using std::to_wstring;
    auto msg = L"共扫描 " + to_wstring(total) + L" 首歌曲\n\n手动匹配    " + to_wstring(report.manual)
        + L"\n同目录同名    " + to_wstring(report.local)
        + L"\n自动匹配    " + to_wstring(report.matches.size()) + L"（新增或更新 " + to_wstring(added) + L"）"
        + L"\n待确认    " + to_wstring(pending.size()) + L"\n未找到    " + to_wstring(report.missing)
        + L"\n失效或无效    " + to_wstring(report.broken)
        + L"\n目录或候选读取异常    " + to_wstring(report.errors);
    if (m_options.roots.empty()) msg += L"\n\n可在「歌词设置 → 本地歌词匹配」添加搜索目录。";
    if (!pending.empty()) msg += L"\n\n现在查看待确认歌曲吗？";
    if (MessageBoxW(m_host.owner, msg.c_str(), L"歌词扫描完成",
                    MB_ICONINFORMATION | (pending.empty() ? MB_OK : MB_YESNO)) != IDYES) return;
    std::vector<std::wstring> songs;
    for (auto& item : pending) songs.push_back(item.song);
    while (!songs.empty()) {
        int i = LyricMatch::Choose(m_host.owner, L"待确认歌曲", songs, false);
        if (i < 0) break;
        Review(pending[i]);
        auto it = m_map.find(songs[i]);
        if (it != m_map.end() && !it->second.automatic) {
            songs.erase(songs.begin() + i);
            pending.erase(pending.begin() + i);
        }
    }
}

// 歌词设置对话框: 颜色(十六进制/RGB) + 字号
void LyricsController::ShowSettingsDialog() {
    if (!m_settings) return;
    LyricsStyle style;
    style.firstColor = m_settings->lyricsColor;
    style.secondColor = m_settings->lyricsNextColor;
    style.firstFontSize = m_settings->lyricsFontSize;
    style.secondFontSize = m_settings->lyricsSecondFontSize;
    bool scan = false, changed = false;
    bool ok = ::ShowLyricsSettingsDialog(m_host.hInst, m_host.owner, style,
        [&](HWND owner) { if (Configure(owner, scan)) changed = true; });
    if (scan || changed) MatchAll(!scan);
    if (!ok) return;
    m_settings->lyricsColor = style.firstColor;
    m_settings->lyricsNextColor = style.secondColor;
    m_settings->lyricsFontSize = style.firstFontSize;
    m_settings->lyricsSecondFontSize = style.secondFontSize;
    ApplyStyle();
    if (m_host.persistSettings) m_host.persistSettings();
}

void LyricsController::OnHidden() {
    SetVisible(false);
}

void LyricsController::OnFontSizeChanged(int first, int second) {
    if (!m_settings) return;
    m_settings->lyricsFontSize = first;
    m_settings->lyricsSecondFontSize = second;
    if (m_host.persistSettings) m_host.persistSettings();
}

void LyricsController::OnLockedChanged(bool locked) {
    if (m_settings) m_settings->lyricsLocked = locked;
    if (m_host.persistSettings) m_host.persistSettings();
}

void LyricsController::OnTranslationChanged(bool show) {
    if (m_settings) m_settings->lyricsTranslation = show;
    m_window.SetShowTranslation(show);
    if (m_host.persistSettings) m_host.persistSettings();
    if (m_host.lyricsChanged) m_host.lyricsChanged();
}

void LyricsController::OnPrevNext(bool next) {
    if (m_host.navigate) m_host.navigate(next);
}
