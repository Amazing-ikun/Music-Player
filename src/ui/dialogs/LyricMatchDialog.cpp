// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "LyricMatchDialog.h"
#include "DialogHost.h"
#include "DialogUi.h"
#include "LyricParser.h"
#include <shlobj.h>
#include <algorithm>

namespace LyricMatch {
namespace {
struct Panel {
    Options* draft = nullptr;
    const std::vector<Path>* items = nullptr;
    bool preview = false;
    HWND list{}, text{};
    int result = IDCANCEL, index = -1;

    void Refresh(int selected) {
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        for (auto& path : *items)
            SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)path.c_str());
        SendMessageW(list, LB_SETHORIZONTALEXTENT, 4096, 0);
        SendMessageW(list, LB_SETCURSEL, selected, 0);
        Select();
    }
    void Select() {
        index = (int)SendMessageW(list, LB_GETCURSEL, 0, 0);
        HWND dlg = GetParent(list);
        EnableWindow(GetDlgItem(dlg, draft ? 103 : IDOK), index >= 0);
        if (!preview || index < 0) return;
        LyricParser parser;
        Path content;
        if (Valid(items->at(index), parser)) {
            content = parser.IsSynced() ? L"同步歌词" : L"纯文本歌词";
            content += L"    " + parser.Title() + L"    " + parser.Artist() + L"\r\n\r\n";
            for (auto& line : parser.Lines()) {
                content += line.text + L"\r\n";
                if (content.size() > 16000) break;
            }
        } else content = L"歌词已失效，请重新选择。";
        SetWindowTextW(text, content.c_str());
    }
    void Add(HWND h) {
        BROWSEINFOW bi{};
        bi.hwndOwner = h;
        bi.lpszTitle = L"选择本地歌词目录";
        bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
        auto id = SHBrowseForFolderW(&bi);
        if (!id) return;
        wchar_t path[MAX_PATH]{};
        bool ok = SHGetPathFromIDListW(id, path);
        CoTaskMemFree(id);
        if (!ok) return;
        for (auto& root : draft->roots) if (!_wcsicmp(root.c_str(), path)) return;
        draft->roots.emplace_back(path);
        Refresh((int)items->size() - 1);
    }
};

LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto* p = (Panel*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (msg == WM_ERASEBKGND) { DialogUi::PaintDialogBackground(h, (HDC)wp); return 1; }
    if (msg == WM_DRAWITEM) { DialogUi::DrawButton(*(DRAWITEMSTRUCT*)lp); return TRUE; }
    if (msg >= WM_CTLCOLORMSGBOX && msg <= WM_CTLCOLORSTATIC)
        if (auto b = DialogUi::HandleCtlColor(msg, wp, lp)) return (LRESULT)b;
    if (msg == WM_VSCROLL && DialogUi::HandleDialogScroll(h, msg, wp, lp)) return 0;
    if (msg == WM_COMMAND && p) {
        int id = LOWORD(wp);
        if (id == 101 && HIWORD(wp) == LBN_SELCHANGE) p->Select();
        if (id == 101 && HIWORD(wp) == LBN_DBLCLK && !p->draft) id = IDOK;
        if (id == 102) p->Add(h);
        if (id == 103 && p->index >= 0) {
            p->draft->roots.erase(p->draft->roots.begin() + p->index);
            p->Refresh(0);
        }
        if (id == IDOK || id == IDYES || id == IDCANCEL || id == 108) {
            if (p->draft) {
                p->draft->recursive = IsDlgButtonChecked(h, 104) == BST_CHECKED;
                p->draft->enabled = IsDlgButtonChecked(h, 105) == BST_CHECKED;
                p->draft->simplify = IsDlgButtonChecked(h, 106) == BST_CHECKED;
            }
            p->result = id;
            DestroyWindow(h);
        }
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int Run(HWND owner, Panel& p, const Path& title) {
    auto hi = GetModuleHandleW(nullptr);
    constexpr auto cls = L"MusicPlayerLyricSelection";
    int height = p.preview ? 480 : 380;
    RECT rect{0, 0, 610, height};
    DWORD style = WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
    AdjustWindowRect(&rect, style, FALSE);
    HWND h = CreateDialogWindow({hi, owner, cls, title.c_str(), Proc,
        int(rect.right - rect.left), int(rect.bottom - rect.top), style, nullptr, &p});
    if (!h) return IDCANCEL;
    auto font = DialogUi::CreateFontPx(14);
    auto control = [&](LPCWSTR kind, LPCWSTR label, DWORD flags, int id, int y, int size) {
        auto c = CreateWindowExW(0, kind, label, WS_CHILD | WS_VISIBLE | flags, 20, y, 570,
                                 size, h, (HMENU)(INT_PTR)id, hi, nullptr);
        SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
        return c;
    };
    auto button = [&](LPCWSTR label, int id, int x, int y, int width) {
        DialogUi::CreateButton(h, hi, label, id, x, y, width, 34, DialogUi::KindPush,
                               font, id == IDOK ? DialogUi::kFlagPrimary : 0);
    };
    control(L"STATIC", p.draft ? L"歌词搜索目录" : p.preview ? L"选择文件预览歌词，确认后将保存为手动匹配"
            : L"选择一首歌曲查看候选歌词", SS_NOPREFIX, 100, 18, 24);
    p.list = control(L"LISTBOX", L"", WS_BORDER | WS_HSCROLL | WS_VSCROLL | WS_TABSTOP |
                     LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 101, 48, p.draft ? 110 : p.preview ? 128 : 255);
    if (p.draft) {
        button(L"添加文件夹", 102, 20, 167, 120);
        button(L"移除", 103, 150, 167, 80);
        auto check = [&](LPCWSTR label, int id, int y, bool on) {
            control(L"BUTTON", label, WS_TABSTOP | BS_AUTOCHECKBOX, id, y, 27);
            CheckDlgButton(h, id, on ? BST_CHECKED : BST_UNCHECKED);
        };
        check(L"包含子文件夹", 104, 209, p.draft->recursive);
        check(L"添加歌曲或更改搜索目录后自动匹配", 105, 242, p.draft->enabled);
        check(L"忽略音质、双语等附加标记", 106, 275, p.draft->simplify);
        button(L"保存，退出设置后扫描", IDYES, 20, height - 54, 195);
    } else if (p.preview) {
        p.text = control(L"EDIT", L"", WS_TABSTOP | ES_MULTILINE | ES_READONLY |
                         ES_AUTOVSCROLL | WS_VSCROLL | WS_BORDER, 107, 188, 220);
        button(L"手动选择文件…", 108, 20, height - 54, 148);
    }
    button(p.draft ? L"保存" : p.preview ? L"确认匹配" : L"查看候选", IDOK, 350, height - 54, 120);
    button(L"取消", IDCANCEL, 482, height - 54, 108);
    p.Refresh(0);
    InitDialogDpi(h, false, height);
    SetFocus(p.list);
    RunModalDialog(h, owner);
    DialogUi::DestroyFont(font);
    UnregisterDialogClass(hi, cls);
    return p.result;
}
} // namespace

int Configure(HWND owner, Options& draft) {
    Panel p{&draft, &draft.roots};
    return Run(owner, p, L"本地歌词匹配");
}
int Choose(HWND owner, const Path& title, const std::vector<Path>& items, bool preview) {
    Panel p{nullptr, &items, preview};
    int result = Run(owner, p, title);
    if (result == 108) return -2;
    return result == IDOK ? p.index : -1;
}
}
