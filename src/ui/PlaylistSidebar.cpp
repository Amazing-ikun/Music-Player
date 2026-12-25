// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#define UNICODE
#define _UNICODE
#include "UiDpi.h"
#include "PlaylistSidebar.h"
#include "Resource.h"
#include <commctrl.h>
#include <windowsx.h>
#include <algorithm>
#include <gdiplus.h>

namespace {
struct Prompt {
    std::wstring title, value;
    std::function<bool(const std::wstring&)> submit;
};
INT_PTR CALLBACK NameProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        auto p = reinterpret_cast<Prompt*>(lp);
        SetWindowLongPtrW(dlg, DWLP_USER, lp);
        SetWindowTextW(dlg, p->title.c_str());
        SetDlgItemTextW(dlg, IDOK, L"确定");
        SetDlgItemTextW(dlg, IDCANCEL, L"取消");
        SetDlgItemTextW(dlg, 322, p->value.c_str());
        SendDlgItemMessageW(dlg, 322, EM_SETLIMITTEXT, 100, 0);
        SendDlgItemMessageW(dlg, 322, EM_SETSEL, 0, -1);
        RECT parent{}, rc{};
        GetWindowRect(GetParent(dlg), &parent);
        GetWindowRect(dlg, &rc);
        SetWindowPos(dlg, nullptr, (parent.left+parent.right-rc.right+rc.left)/2,
            (parent.top+parent.bottom-rc.bottom+rc.top)/2, 0, 0, SWP_NOSIZE|SWP_NOZORDER);
        return TRUE;
    }
    if (msg != WM_COMMAND) return FALSE;
    if (LOWORD(wp) == IDOK) {
        wchar_t value[101]{};
        GetDlgItemTextW(dlg, 322, value, 101);
        auto p = reinterpret_cast<Prompt*>(GetWindowLongPtrW(dlg, DWLP_USER));
        if (p->submit(value)) EndDialog(dlg, IDOK);
        return TRUE;
    }
    if (LOWORD(wp) == IDCANCEL) { EndDialog(dlg, IDCANCEL); return TRUE; }
    return FALSE;
}
enum { Open = 1, NewFolder, NewList, Rename, Remove, PlayAll };
int Choose(HWND owner, HMENU menu, POINT pt) {
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD|TPM_RIGHTBUTTON, pt.x, pt.y, 0, owner, nullptr);
    DestroyMenu(menu);
    return cmd;
}
std::wstring Label(std::wstring s) {
    for (size_t pos=0; (pos=s.find(L'&', pos))!=s.npos; pos+=2) s.insert(pos,1,L'&');
    return s;
}
}

void PlaylistSidebar::Create(HWND parent, HFONT font, UserPlaylistStore& data) {
    owner = parent;
    store = &data;
    hwnd = CreateWindowExW(0,L"LISTBOX",nullptr, WS_VISIBLE|WS_CHILD|WS_TABSTOP|WS_VSCROLL|
        LBS_OWNERDRAWFIXED|LBS_NOINTEGRALHEIGHT|LBS_HASSTRINGS,0,0,0,0,parent,(HMENU)1030,
        GetModuleHandleW(nullptr), nullptr);
    SendMessageW(hwnd, WM_SETFONT, (WPARAM)font, FALSE);
    SendMessageW(hwnd, LB_SETITEMHEIGHT, 0, UiDpi::For(hwnd)(42));
    SetWindowSubclass(hwnd, Proc, 1, (DWORD_PTR)this);
    Reload(0);
}

void PlaylistSidebar::Reload(PlaylistId source) {
    if (!hwnd) return;
    Cancel();
    active = source;
    int top = (int)SendMessageW(hwnd, LB_GETTOPINDEX,0,0);
    SendMessageW(hwnd, WM_SETREDRAW,FALSE,0);
    SendMessageW(hwnd, LB_RESETCONTENT,0,0);
    auto& data = store->Data();
    rows = {{0,0,false,false,data.libraryName,0}};
    size_t group = 0;
    for (auto& f : data.folders) {
        rows.push_back({f.id,0,true,f.expanded,f.name,group++});
        size_t pos = 0;
        if (f.expanded) for (auto& p : f.playlists)
            rows.push_back({p.id,f.id,false,false,p.name,pos++});
    }
    int focus = 0;
    for (int i=0; i<(int)rows.size(); ++i) {
        SendMessageW(hwnd, LB_ADDSTRING,0,(LPARAM)rows[i].label.c_str());
        if (rows[i].id == active) focus = i;
    }
    SendMessageW(hwnd, LB_SETCURSEL,focus,0);
    SendMessageW(hwnd, LB_SETTOPINDEX,top,0);
    SendMessageW(hwnd, WM_SETREDRAW,TRUE,0);
    InvalidateRect(hwnd,nullptr,TRUE);
}

void PlaylistSidebar::SetAppearance(const Theme::Palette& p, bool wallpaper, WallpaperPainter painter) {
    palette = p;
    useWallpaper = wallpaper;
    wallpaperPainter = std::move(painter);
    RefreshAppearance();
}

void PlaylistSidebar::RefreshAppearance() {
    if (hwnd) InvalidateRect(hwnd, nullptr, TRUE);
}

void PlaylistSidebar::Draw(const DRAWITEMSTRUCT& d) {
    if (d.itemID >= rows.size()) return;
    auto& r=rows[d.itemID];
    RECT rc=d.rcItem;
    SetBkMode(d.hDC,TRANSPARENT);
    bool activeRow = r.id == active;
    bool hoverRow = (int)d.itemID == hover && !activeRow;
    bool painted = false;
    if (useWallpaper && wallpaperPainter && owner) {
        POINT origin{rc.left, rc.top};
        MapWindowPoints(hwnd, owner, &origin, 1);
        painted = wallpaperPainter(d.hDC, rc.left, rc.top, rc.right - rc.left,
                                   rc.bottom - rc.top, origin.x, origin.y);
    }
    if (painted) {
        Theme::AlphaFillRect(d.hDC, rc, palette.sidebarBg, Theme::IsDark() ? 96 : 64);
    } else {
        SetDCBrushColor(d.hDC, palette.sidebarBg);
        FillRect(d.hDC,&rc,(HBRUSH)GetStockObject(DC_BRUSH));
    }
    if (activeRow) {
        SetDCBrushColor(d.hDC, palette.sidebarActiveBg);
        FillRect(d.hDC,&rc,(HBRUSH)GetStockObject(DC_BRUSH));
    } else if (hoverRow) {
        SetDCBrushColor(d.hDC, palette.sidebarHoverBg);
        FillRect(d.hDC,&rc,(HBRUSH)GetStockObject(DC_BRUSH));
    }
    SetTextColor(d.hDC, activeRow ? palette.sidebarActiveText : palette.sidebarText);
    if (!r.parent) {
        RECT plus = rc;
        plus.left = plus.right-UiDpi::For(hwnd)(34);
        DrawTextW(d.hDC, r.folder ? L"＋" : L"⊞",-1,&plus,DT_SINGLELINE|DT_CENTER|DT_VCENTER);
        rc.right -= UiDpi::For(hwnd)(34);
    }
    rc.left += UiDpi::For(hwnd)(r.parent ? 30 : 12);
    auto text = r.folder ? (r.expanded ? L"⌄  " : L"›  ") + r.label : L"♫  "+r.label;
    DrawTextW(d.hDC,text.c_str(),-1,&rc,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
    if (d.itemState & ODS_FOCUS) DrawFocusRect(d.hDC,&d.rcItem);
    if (dragging && drop==(int)d.itemID) {
        RECT line=d.rcItem;
        if (drop>pressed) line.top=line.bottom-2;
        else line.bottom=line.top+2;
        SetDCBrushColor(d.hDC,palette.accent);
        FillRect(d.hDC,&line,(HBRUSH)GetStockObject(DC_BRUSH));
    }
    // 右侧分隔线
    RECT border{rc.right + (r.parent ? 0 : 0), d.rcItem.top, d.rcItem.right, d.rcItem.bottom};
    (void)border;
}

void PlaylistSidebar::ReportError() {
    MessageBoxW(GetLastActivePopup(owner),store->Error().c_str(),L"个人歌单",MB_ICONWARNING);
}
void PlaylistSidebar::Name(PlaylistId id, bool folder, PlaylistId parent, const SongPaths* songs) {
    bool rename = !folder && !parent && !songs;
    if (folder) rename = id != 0;
    auto& data = store->Data();
    std::wstring value;
    if (rename) {
        if (!id) value=data.libraryName;
        else if (folder) {
            for (auto& f:data.folders) if (f.id==id) value=f.name;
        } else value=data.List(id)->name;
    }
    PlaylistId created=0;
    Prompt prompt{rename ? L"重命名" : folder ? L"新建文件夹" : L"新建歌单",value,
        [&](const std::wstring& n){
            if (store->Edit([&](auto& c){
                if (rename) return c.Rename(id,n);
                if (folder) created=c.CreateFolder(n);
                else created=c.CreateList(parent,n,songs ? *songs : SongPaths{});
                return created!=0;
            })) return true;
            ReportError();
            return false;
        }};
    if (DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(321),owner,NameProc,(LPARAM)&prompt)!=IDOK) return;
    if (created && !folder && !songs) browse(created);
    else { Reload(active); refresh(); }
}

void PlaylistSidebar::Action(int index, int command) {
    if (command == NewFolder) { Name(0,true); return; }
    if (index < 0 || index >= (int)rows.size()) return;
    auto r=rows[index];
    if (command == NewList) { Name(0,false,r.id); return; }
    if (command == Rename) { Name(r.id,r.folder); return; }
    if (command == PlayAll) { play(r.id); return; }
    if (command == Open && !r.folder) { browse(r.id); return; }
    if (command == Remove && r.id) {
        auto msg = L"删除“"+r.label+L"”？";
        if (r.folder) for (auto& f:store->Data().folders)
            if (f.id==r.id) msg+=L"将同时删除其中的 "+std::to_wstring(f.playlists.size())+L" 个歌单。";
        msg+=L"\n保留磁盘文件及当前播放队列。删除后无法撤销。";
        if (MessageBoxW(owner,msg.c_str(),L"确认删除",MB_OKCANCEL|MB_DEFBUTTON2)!=IDOK) return;
        if (!store->Edit([&](auto& c){return c.Erase(r.id);})) { ReportError(); return; }
        if (active && !store->Data().List(active)) browse(0);
    } else if (command==Open && r.folder) {
        if (!store->Edit([&](auto& c){auto f=c.Folder(r.id);f->expanded=!f->expanded;return true;}))
            ReportError();
    } else return;
    Reload(active);
    if (command==Open) SendMessageW(hwnd,LB_SETCURSEL,index,0);
    refresh();
}

void PlaylistSidebar::Menu(int index, POINT pt) {
    HMENU menu=CreatePopupMenu();
    if (index>=0) {
        auto& r=rows[index];
        if (r.folder) AppendMenuW(menu,MF_STRING,NewList,L"新建歌单…");
        else AppendMenuW(menu,MF_STRING,PlayAll,L"播放全部");
        if (!r.id) {
            AppendMenuW(menu,MF_STRING,ID_FILE_OPENFOLDER,L"打开文件夹…");
            AppendMenuW(menu,MF_STRING,ID_FILE_ADDFILES,L"添加歌曲…");
        }
        AppendMenuW(menu,MF_STRING,Rename,L"重命名\tF2");
        if (r.id) AppendMenuW(menu,MF_STRING,Remove,r.folder ? L"删除文件夹…" : L"删除歌单…");
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    }
    AppendMenuW(menu,MF_STRING,NewFolder,L"新建文件夹…");
    int cmd=Choose(owner,menu,pt);
    if (cmd==ID_FILE_OPENFOLDER || cmd==ID_FILE_ADDFILES) PostMessageW(owner,WM_COMMAND,cmd,0);
    else Action(index,cmd);
}

void PlaylistSidebar::AddTo(POINT pt, const SongPaths& songs, PlaylistId source) {
    if (songs.empty()) return;
    if (store->Data().folders.empty()) {
        Name(0,true);
        if (store->Data().folders.empty()) return;
    }
    HMENU menu=CreatePopupMenu();
    std::vector<std::pair<PlaylistId,bool>> choices;
    for (auto& f:store->Data().folders) {
        HMENU group=CreatePopupMenu();
        for (auto& p:f.playlists) if (p.id!=source) {
            choices.emplace_back(p.id,false);
            AppendMenuW(group,MF_STRING,choices.size(),Label(p.name).c_str());
        }
        choices.emplace_back(f.id,true);
        AppendMenuW(group,MF_STRING,choices.size(),L"新建歌单并添加…");
        AppendMenuW(menu,MF_POPUP,(UINT_PTR)group,Label(f.name).c_str());
    }
    int cmd=Choose(owner,menu,pt);
    if (!cmd) return;
    auto [id,create]=choices[cmd-1];
    if (create) { Name(0,false,id,&songs); return; }
    size_t count=0;
    if (!store->Edit([&](auto& c){ count=c.List(id)->Append(songs);return true; })) ReportError();
    else MessageBoxW(owner,(L"已添加 "+std::to_wstring(count)+L" 首，跳过 "+
        std::to_wstring(songs.size()-count)+L" 首重复歌曲").c_str(),L"添加到歌单",MB_OK);
}

int PlaylistSidebar::Hit(POINT pt) {
    auto hit=SendMessageW(hwnd,LB_ITEMFROMPOINT,0,MAKELPARAM(pt.x,pt.y));
    RECT rc{};
    if (HIWORD(hit) || SendMessageW(hwnd,LB_GETITEMRECT,LOWORD(hit),(LPARAM)&rc)==LB_ERR ||
        !PtInRect(&rc,pt)) return -1;
    return LOWORD(hit);
}
void PlaylistSidebar::Cancel() {
    pressed=drop=-1;
    dragging=false;
    KillTimer(hwnd,1);
    if (GetCapture()==hwnd) ReleaseCapture();
    InvalidateRect(hwnd,nullptr,FALSE);
}
void PlaylistSidebar::Move(POINT pt) {
    int target=Hit(pt);
    if (target>0 && rows[pressed].folder)
        while (target>0 && rows[target].parent) --target;
    drop=target>0 && rows[target].parent==rows[pressed].parent ? target : -1;
    SetCursor(LoadCursorW(nullptr,drop<0?IDC_NO:IDC_SIZEALL));
    InvalidateRect(hwnd,nullptr,FALSE);
}
LRESULT CALLBACK PlaylistSidebar::Proc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR ref) {
    auto& self=*reinterpret_cast<PlaylistSidebar*>(ref);
    POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
    switch(msg) {
    case WM_ERASEBKGND: {
        HDC dc = (HDC)w;
        RECT cr{};
        GetClientRect(h, &cr);
        bool painted = false;
        if (self.useWallpaper && self.wallpaperPainter && self.owner) {
            POINT org{0, 0};
            MapWindowPoints(h, self.owner, &org, 1);
            painted = self.wallpaperPainter(dc, 0, 0, cr.right, cr.bottom, org.x, org.y);
        }
        if (painted) {
            Theme::AlphaFillRect(dc, cr, self.palette.sidebarBg, Theme::IsDark() ? 96 : 64);
        } else {
            HBRUSH br = CreateSolidBrush(self.palette.sidebarBg);
            FillRect(dc, &cr, br);
            DeleteObject(br);
        }
        return 1;
    }
    case WM_LBUTTONDBLCLK: return 0;
    case WM_LBUTTONDOWN: {
        SetFocus(h);
        int i=self.Hit(pt);
        if (i<0) return 0;
        SendMessageW(h,LB_SETCURSEL,i,0);
        RECT rc{};
        GetClientRect(h,&rc);
        if (pt.x>=rc.right-UiDpi::For(h)(34) && !self.rows[i].parent) {
            self.Action(i,i ? NewList : NewFolder);
            return 0;
        }
        self.start=pt;
        self.pressed=i;
        SetCapture(h);
        if (i) SetTimer(h,1,400,nullptr);
        return 0;
    }
    case WM_TIMER:
        if (w==1 && self.pressed>0) {
            self.dragging=true;
            GetCursorPos(&pt);
            ScreenToClient(h,&pt);
            RECT rc{};
            GetClientRect(h,&rc);
            int top=(int)SendMessageW(h,LB_GETTOPINDEX,0,0);
            if (pt.y<14 || pt.y>rc.bottom-14)
                SendMessageW(h,LB_SETTOPINDEX,std::max(0,top+(pt.y<14?-1:1)),0);
            self.Move(pt);
            SetTimer(h,1,120,nullptr);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (self.dragging) self.Move(pt);
        else if (self.pressed>=0 && (abs(pt.x-self.start.x)>6 || abs(pt.y-self.start.y)>6)) self.Cancel();
        if (!self.hoverTrack) {
            TRACKMOUSEEVENT tm{sizeof(tm), TME_LEAVE, h, 0};
            TrackMouseEvent(&tm);
            self.hoverTrack = true;
        }
        {
            int hov = self.Hit(pt);
            if (hov != self.hover) {
                self.hover = hov;
                InvalidateRect(h, nullptr, FALSE);
            }
        }
        break;
    case WM_MOUSELEAVE:
        self.hoverTrack = false;
        if (self.hover >= 0) {
            self.hover = -1;
            InvalidateRect(h, nullptr, FALSE);
        }
        break;
    case WM_LBUTTONUP: {
        if (self.pressed<0) return 0;
        int from=self.pressed;
        if (self.dragging) self.Move(pt);
        int to=self.drop;
        bool drag=self.dragging;
        self.Cancel();
        if (drag && to>=0 && to!=from) {
            if (!self.store->Edit([&](auto& c){return c.Move(self.rows[from].id,self.rows[to].order);}))
                self.ReportError();
            self.Reload(self.active);
        } else if (!drag && self.Hit(pt)==from) self.Action(from,Open);
        return 0;
    }
    case WM_CAPTURECHANGED: case WM_CANCELMODE: self.Cancel(); break;
    case WM_RBUTTONUP: {
        int i=self.Hit(pt);
        ClientToScreen(h,&pt);
        self.Menu(i,pt);
        return 0;
    }
    case WM_KEYDOWN: {
        int i=(int)SendMessageW(h,LB_GETCURSEL,0,0);
        if (w==VK_ESCAPE) { self.Cancel(); return 0; }
        if (w==VK_RETURN || w==VK_DELETE || w==VK_F2) {
            self.Action(i,w==VK_RETURN?Open:w==VK_DELETE?Remove:Rename);
            return 0;
        }
        if (w==VK_APPS || (w==VK_F10 && GetKeyState(VK_SHIFT)<0)) {
            RECT rc{};
            SendMessageW(h,LB_GETITEMRECT,i,(LPARAM)&rc);
            POINT pos{rc.left+20,rc.bottom};
            ClientToScreen(h,&pos);
            self.Menu(i,pos);
            return 0;
        }
        break;
    }
    }
    return DefSubclassProc(h,msg,w,l);
}
