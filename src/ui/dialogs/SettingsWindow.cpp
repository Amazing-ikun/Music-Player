// SPDX-License-Identifier: GPL-3.0-only
#define UNICODE
#define _UNICODE
#include "SettingsWindow.h"
#include "DialogHost.h"
#include "DialogUi.h"
#include "Resource.h"
#include "UiDpi.h"
#include "OtherAudio.h"
#include <commdlg.h>
#include <tlhelp32.h>
#include <algorithm>
#include <set>

namespace {
enum Page { General, Playback, Apps, Audio, Lyrics, Appearance, Keys, About, PageCount };
constexpr const wchar_t* names[] = {L"常规", L"播放", L"应用例外", L"音频", L"歌词", L"个性化", L"快捷键", L"关于"};
constexpr const wchar_t* policies[] = {L"允许", L"暂停", L"仅静音"};
constexpr int Nav = 100, Reset = 140;
enum Control { Speed = 120, Allow, Block, Pause, Mute, Manage,
               Running, Browse, Edit, Remove, Rules, Hint, Progress, StrategyHint };
using Mode = Settings::SharedPlayback;

int Popup(HWND parent, HWND control, HMENU menu) {
    RECT r{};
    GetWindowRect(control, &r);
    return TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, r.left, r.bottom, 0, parent, nullptr);
}

std::set<std::wstring, Settings::PathLess> RunningApps() {
    std::set<std::wstring, Settings::PathLess> paths;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return paths;
    PROCESSENTRY32W item{sizeof(item)};
    if (Process32FirstW(snapshot, &item)) do {
        if (item.th32ProcessID == GetCurrentProcessId()) continue;
        auto path = AppPath(item.th32ProcessID);
        if (!path.empty()) paths.insert(path);
    } while (Process32NextW(snapshot, &item));
    CloseHandle(snapshot);
    return paths;
}
}

void SettingsWindow::Show(HINSTANCE instance, HWND owner, Settings& settings, HMENU speeds,
                          std::function<void(int)> apply) {
    if (!window) {
        prefs = &settings;
        speedMenu = speeds;
        dispatch = std::move(apply);
        DialogWindowSpec spec{instance, owner, L"MusicPlayerPreferences", L"设置", Proc,
                              770, 500, WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, nullptr, this};
        window = CreateDialogWindow(spec);
        if (!window) return;
        Build(instance);
        InitDialogDpi(window, false, 440);
        Navigate(std::clamp(settings.settingsPage, 0, int(PageCount)-1));
    }
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
    SetFocus(GetDlgItem(window, Nav + settings.settingsPage));
}

void SettingsWindow::Build(HINSTANCE instance) {
    using namespace DialogUi;
    font = CreateFontPx(16);
    title = CreateFontPx(23, true);
    int page = -1;
    auto button = [&](int id, const wchar_t* text, int x, int y, int w, int kind = KindPush) {
        auto h = CreateButton(window, instance, text, id, x,y,w,36,kind,font);
        if (page >= 0) pages.emplace_back(h,page);
    };
    auto label = [&](const wchar_t* text, int y, int role = RolePrimary, int id = 0) {
        auto h = CreateWindowW(L"STATIC",text,WS_CHILD | SS_NOPREFIX,
            190,y,538,32,window,(HMENU)(INT_PTR)id,instance,nullptr);
        SendMessageW(h,WM_SETFONT,(WPARAM)(y == 24 ? title : font),FALSE);
        SetTextRole(h,role);
        pages.emplace_back(h,page);
    };
    for (int i=0; i<PageCount; ++i) button(Nav+i,names[i],16,22+i*45,132,KindBadge);
    button(IDCANCEL,L"关闭",16,397,132);
    for (page=0; page<PageCount; ++page) label(names[page],24);

    page = General;
    label(L"启动后",78);
    button(ID_STARTUP_NOTHING,L"不进行操作",190,110,155,KindRadio);
    button(ID_STARTUP_AUTOPLAY,L"自动播放",363,110,150,KindRadio);
    button(ID_SETTINGS_REMEMBER,L"记住播放进度",190,165,260,KindCheck);
    button(ID_SETTINGS_TRAY,L"最小化到托盘",190,212,260,KindCheck);
    label(L"音乐库",280);
    button(ID_SETTINGS_RESCAN_DURATIONS,L"重新统计歌曲时长",190,316,205);
    button(Reset+General,L"恢复本页默认值",190,397,164);

    page = Playback;
    button(Speed,L"播放倍速",526,20,190);
    button(ID_PLAY_SEQUENTIAL,L"顺序播放",190,64,145,KindRadio);
    button(ID_PLAY_REPEATONE,L"单曲循环",345,64,145,KindRadio);
    button(ID_PLAY_SHUFFLE,L"随机播放",500,64,145,KindRadio);
    button(ID_SHUFFLE_CYCLE,L"循环随机",190,111,145,KindBadge);
    button(ID_SHUFFLE_SMART,L"智能随机",345,111,145,KindBadge);
    button(ID_RESHUFFLE,L"重新洗牌",569,111,147);
    label(L"",159,RoleSecondary,StrategyHint);
    label(L"",195,RoleAccent,Progress);
    label(L"与其他应用同时播放",254);
    button(Allow,L"允许",190,288,98,KindRadio);
    button(Block,L"不允许",293,288,111,KindRadio);
    button(Pause,L"暂停",453,288,98,KindRadio);
    button(Mute,L"仅静音",563,288,130,KindRadio);
    label(L"暂停后需手动继续。仅静音时，其他应用安静后自动恢复声音。",337,RoleSecondary);
    button(Reset+Playback,L"恢复本页默认值",190,397,164);
    button(Manage,L"管理应用例外…",552,397,164);

    page = Apps;
    label(L"",69,RoleSecondary,Hint);
    button(Running,L"从运行中选择",190,108,164);
    button(Browse,L"浏览程序…",365,108,142);
    list = CreateWindowW(WC_LISTVIEWW,L"",WS_CHILD | WS_TABSTOP | LVS_REPORT |
        LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,190,158,526,219,
        window,(HMENU)(INT_PTR)Rules,instance,nullptr);
    pages.emplace_back(list,page);
    SendMessageW(list,WM_SETFONT,(WPARAM)font,FALSE);
    ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    int col = 0;
    for (auto text : {L"程序",L"策略",L"完整路径"}) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.pszText = const_cast<wchar_t*>(text);
        c.cx = UiDpi::For(window)(col == 0 ? 160 : col == 1 ? 90 : 249);
        ListView_InsertColumn(list,col,&c);
        ++col;
    }
    AttachListView(list);
    button(Edit,L"设置策略…",190,397,142);
    button(Remove,L"移除例外",345,397,130);

    page = Audio;
    button(ID_SETTINGS_BALANCE,L"音量平衡",190,80,220,KindCheck);
    label(L"减小不同歌曲之间的音量差异。",131,RoleSecondary);
    button(Reset+Audio,L"恢复本页默认值",190,397,164);
    page = Lyrics;
    button(ID_SETTINGS_LYRICS,L"桌面歌词",190,80,225,KindCheck);
    label(L"调整两行歌词的字号、颜色和歌词匹配方式。",136,RoleSecondary);
    button(ID_SETTINGS_LYRICS_OPTIONS,L"歌词设置…",190,180,180);
    page = Appearance;
    label(L"设置浅色或深色模式、强调色、背景壁纸和播放栏外观。",85,RoleSecondary);
    button(ID_SETTINGS_PERSONALIZE,L"编辑个性化设置…",190,130,205);
    page = Keys;
    label(L"配置播放、切歌和音量控制等全局快捷键。",85,RoleSecondary);
    button(ID_SETTINGS_HOTKEYS,L"配置快捷键…",190,130,180);
    page = About;
    label(L"MusicPlayer",85);
    button(ID_SETTINGS_ABOUT,L"版本与更新日志…",190,130,210);
}

void SettingsWindow::Navigate(int page) {
    prefs->settingsPage = page;
    InvalidateRect(window,nullptr,FALSE);
    for (int i=0; i<PageCount; ++i)
        DialogUi::SetBadgeActive(GetDlgItem(window,Nav+i),i==page);
    for (auto [h,p] : pages) ShowWindow(h,p==page ? SW_SHOWNA : SW_HIDE);
    if (page == Apps) Populate(false);
    SetFocus(GetDlgItem(window,Nav+page));
}

void SettingsWindow::Refresh(int mode, double speed, int played, int count) {
    if (!window) return;
    auto check = [&](int id,bool on) { DialogUi::SetChecked(GetDlgItem(window,id),on); };
    check(ID_STARTUP_NOTHING,!prefs->autoplay);
    check(ID_STARTUP_AUTOPLAY,prefs->autoplay);
    check(ID_SETTINGS_REMEMBER,prefs->rememberProgress);
    check(ID_SETTINGS_TRAY,prefs->trayMinimize);
    check(ID_SETTINGS_BALANCE,prefs->balanceEnabled);
    check(ID_SETTINGS_LYRICS,prefs->lyricsShow);
    for (int i=0;i<3;++i) check(ID_PLAY_SEQUENTIAL+i,mode==i);
    wchar_t text[64]{};
    swprintf_s(text,L"播放倍速    %g×  ▾",speed);
    SetDlgItemTextW(window,Speed,text);
    DialogUi::SetBadgeActive(GetDlgItem(window,ID_SHUFFLE_CYCLE),!prefs->smartShuffle);
    DialogUi::SetBadgeActive(GetDlgItem(window,ID_SHUFFLE_SMART),prefs->smartShuffle);
    SetDlgItemTextW(window,StrategyHint,prefs->smartShuffle ?
        L"每轮不重复，优先播放次数少或近期没听过的歌曲。" :
        L"每轮随机播放全部歌曲，切换歌单或重启后接着播。");
    const bool active = mode == 2 && count > 0;
    EnableWindow(GetDlgItem(window,ID_RESHUFFLE),active);
    progress = active ? static_cast<int>(100LL * played / count) : -1;
    if (active) swprintf_s(text,L"本轮已播   %d / %d 首     %d%%",played,count,progress);
    SetDlgItemTextW(window,Progress,active ? text : mode == 2 ? L"当前队列为空" : L"选择「随机播放」后启用");
    if (prefs->settingsPage == Playback) InvalidateRect(window,nullptr,FALSE);
    auto policy = prefs->sharedPlayback;
    check(Allow,policy==Mode::Allow);
    check(Block,policy!=Mode::Allow);
    check(Pause,policy==Mode::Pause);
    check(Mute,policy==Mode::Mute);
    for (int id : {Pause,Mute}) EnableWindow(GetDlgItem(window,id),policy!=Mode::Allow);
}

void SettingsWindow::Populate(bool running) {
    choosing = running;
    ListView_DeleteAllItems(list);
    paths.clear();
    if (running) {
        auto apps = RunningApps();
        paths.assign(apps.begin(),apps.end());
    } else {
        for (auto& entry : prefs->appRules) paths.push_back(entry.first);
    }
    auto name = [](const std::wstring& path) { return path.c_str()+(path.find_last_of(L"\\/")+1); };
    std::sort(paths.begin(),paths.end(),[&](auto& a, auto& b) { return _wcsicmp(name(a),name(b))<0; });
    for (int i=0; i<(int)paths.size(); ++i) {
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = i;
        item.pszText = const_cast<wchar_t*>(name(paths[i]));
        ListView_InsertItem(list,&item);
        auto rule = prefs->appRules.find(paths[i]);
        auto policy = rule==prefs->appRules.end() ? L"跟随全局" : policies[(int)rule->second];
        ListView_SetItemText(list,i,1,const_cast<wchar_t*>(policy));
        ListView_SetItemText(list,i,2,paths[i].data());
    }
    SetDlgItemTextW(window,Hint,running ? L"选择运行中的程序，双击设置策略。" :
        paths.empty() ? L"尚无例外。可选择运行中的应用，或浏览 .exe 文件。" :
        L"按完整路径匹配。多个应用发声时，暂停优先于仅静音和允许。");
    SetDlgItemTextW(window,Running,running ? L"返回例外列表" : L"从运行中选择");
    ShowWindow(GetDlgItem(window,Remove),running ? SW_HIDE : SW_SHOWNA);
    if (!paths.empty()) ListView_SetItemState(list,0,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
    EnableWindow(GetDlgItem(window,Edit),!paths.empty());
    EnableWindow(GetDlgItem(window,Remove),!paths.empty());
}

void SettingsWindow::EditRule(const std::wstring& path) {
    HMENU menu = CreatePopupMenu();
    auto rule = prefs->appRules.find(path);
    int selected = rule == prefs->appRules.end() ? 4 : 1+(int)rule->second;
    std::wstring name = path.substr(path.find_last_of(L"\\/")+1);
    AppendMenuW(menu,MF_GRAYED,0,name.c_str());
    for (int i=0;i<3;++i) AppendMenuW(menu,MF_STRING,i+1,policies[i]);
    AppendMenuW(menu,MF_STRING,4,L"跟随全局（移除例外）");
    CheckMenuRadioItem(menu,1,4,selected,MF_BYCOMMAND);
    int choice = Popup(window,GetDlgItem(window,Edit),menu);
    DestroyMenu(menu);
    if (!choice) return;
    if (choice==4) prefs->appRules.erase(path);
    else prefs->appRules[path] = static_cast<Mode>(choice-1);
    dispatch(0);
    Populate(false);
}

void SettingsWindow::Command(int id) {
    if (id==IDCANCEL) { CloseModelessDialog(window); return; }
    if (id>=Nav && id<Nav+PageCount) { Navigate(id-Nav); return; }
    if (id==Manage) { Navigate(Apps); return; }
    if (id==Running) { Populate(!choosing); return; }
    if (id==Browse) {
        wchar_t file[32768]{};
        OPENFILENAMEW open{sizeof(open)};
        open.hwndOwner = window;
        open.lpstrFilter = L"应用程序 (*.exe)\0*.exe\0";
        open.lpstrFile = file;
        open.nMaxFile = std::size(file);
        open.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
        if (GetOpenFileNameW(&open)) EditRule(file);
        return;
    }
    if (id==Edit || id==Remove) {
        int index = ListView_GetNextItem(list,-1,LVNI_SELECTED);
        if (index<0 || index>=(int)paths.size()) return;
        auto path = paths[index];
        if (id==Edit) EditRule(path);
        else {
            prefs->appRules.erase(path);
            dispatch(0);
            Populate(false);
        }
        return;
    }
    if (id==Reset+General) {
        dispatch(ID_STARTUP_AUTOPLAY);
        if (!prefs->rememberProgress) dispatch(ID_SETTINGS_REMEMBER);
        if (!prefs->trayMinimize) dispatch(ID_SETTINGS_TRAY);
        return;
    }
    if (id==Reset+Audio) {
        if (!prefs->balanceEnabled) dispatch(ID_SETTINGS_BALANCE);
        return;
    }
    if (id==Reset+Playback) {
        dispatch(ID_PLAY_SEQUENTIAL);
        dispatch(ID_SHUFFLE_CYCLE);
        dispatch(ID_SPEED_100);
        id = Allow;
    }
    if (id>=Allow && id<=Mute) {
        if (id==Allow) prefs->sharedPlayback = Mode::Allow;
        else if (id==Mute) prefs->sharedPlayback = Mode::Mute;
        else if (id==Pause || prefs->sharedPlayback==Mode::Allow) prefs->sharedPlayback = Mode::Pause;
        dispatch(0);
        return;
    }
    if (id==Speed) id = Popup(window,GetDlgItem(window,Speed),speedMenu);
    if (!id) return;
    // Existing editors run their own message loop with the player as owner.
    bool editor = id==ID_SPEED_CUSTOM || id==ID_SETTINGS_PERSONALIZE ||
        id==ID_SETTINGS_HOTKEYS || id==ID_SETTINGS_LYRICS_OPTIONS ||
        id==ID_SETTINGS_RESCAN_DURATIONS;
    if (editor) EnableWindow(window,FALSE);
    dispatch(id);
    if (editor && window) {
        EnableWindow(window,TRUE);
        SetForegroundWindow(window);
    }
}

LRESULT CALLBACK SettingsWindow::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if (!self) return DefWindowProcW(h,msg,wp,lp);
    if (DialogUi::HandleDialogScroll(h,msg,wp,lp)) return 0;
    if (msg==Theme::kMsgThemeChanged) {
        DialogUi::ApplyListViewTheme(self->list);
        RedrawWindow(h,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_ERASE);
        return 0;
    }
    switch (msg) {
    case WM_CLOSE: CloseModelessDialog(h); return 0;
    case WM_COMMAND:
        if (HIWORD(wp)==BN_CLICKED && IsWindowEnabled(h)) self->Command(LOWORD(wp));
        return 0;
    case WM_NOTIFY: {
        LRESULT result{};
        if (DialogUi::HandleListCustomDraw(lp,result)) return result;
        auto hdr = reinterpret_cast<NMHDR*>(lp);
        if (hdr->hwndFrom==self->list && (hdr->code==NM_DBLCLK || hdr->code==NM_RETURN))
            PostMessageW(h,WM_COMMAND,Edit,0);
        break;
    }
    case WM_DRAWITEM:
        DialogUi::DrawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));
        return TRUE;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
        if (auto b = DialogUi::HandleCtlColor(msg,wp,lp)) return (LRESULT)b;
        break;
    case WM_ERASEBKGND: return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(h,&ps);
        DialogUi::PaintDialogBackground(h,dc);
        auto px = UiDpi::For(h);
        RECT r{};
        GetClientRect(h,&r);
        r.right = px(164);
        DialogUi::FillBackground(dc,r,Theme::Current().sidebarBg);
        if (self->prefs->settingsPage == Playback && self->progress >= 0) {
            int y = px(230) - DialogUi::DialogScrollY(h);
            RECT track{px(190),y,px(716),y+px(5)};
            DialogUi::FillBackground(dc,track,Theme::Current().barTrack);
            track.right = track.left + (track.right-track.left)*self->progress/100;
            DialogUi::FillBackground(dc,track,Theme::Current().accent);
        }
        EndPaint(h,&ps);
        return 0;
    }
    case WM_NCDESTROY:
        self->pages.clear();
        self->paths.clear();
        DialogUi::DestroyFont(self->font);
        DialogUi::DestroyFont(self->title);
        self->window = self->list = nullptr;
        SetWindowLongPtrW(h,GWLP_USERDATA,0);
        break;
    }
    return DefWindowProcW(h,msg,wp,lp);
}
