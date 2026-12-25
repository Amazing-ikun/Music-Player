// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "UiDpi.h"
#include "Dialogs.h"
#include "DialogHost.h"
#include "DialogUi.h"
#include "Hotkey.h"

#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace {

constexpr int IDC_HOTKEY_FIRST_DISPLAY = 100;
constexpr int IDC_HOTKEY_FIRST_BUTTON  = 200;

struct HKDlgCtx {
    HWND hDlg = nullptr;
    HFONT hFont = nullptr;
    HFONT hTitleFont = nullptr;
    HFONT hSmallFont = nullptr;
    std::vector<HotkeyBinding> work;
    HotkeyBinding* out = nullptr;
    int recording = -1;
    int backupVk = 0, backupMod = 0;
    int count = 0;
    int result = 0;
    HWND hBadges[16]{};
    HWND hButtons[16]{};
    HWND hConflict[16]{};
    HWND hPrompt = nullptr;
    HWND hOk = nullptr, hCancel = nullptr;
    std::vector<std::wstring> conflicts;
};

std::wstring KeyText(const HKDlgCtx* c, int idx) {
    return HotkeyToString(c->work[idx].vk, c->work[idx].mod);
}

void UpdateConflicts(HKDlgCtx* ctx) {
    ctx->conflicts.assign(ctx->count, L"");
    for (int i = 0; i < ctx->count; ++i) {
        for (int j = 0; j < ctx->count; ++j) {
            if (i == j) continue;
            if (ctx->work[i].vk == ctx->work[j].vk && ctx->work[i].mod == ctx->work[j].mod) {
                if (!ctx->conflicts[i].empty()) ctx->conflicts[i] += L"、";
                ctx->conflicts[i] += L"与“";
                ctx->conflicts[i] += ctx->work[j].actionName;
                ctx->conflicts[i] += L"”冲突";
            }
        }
    }
    for (int i = 0; i < ctx->count; ++i) {
        if (!ctx->hConflict[i]) continue;
        SetWindowTextW(ctx->hConflict[i], ctx->conflicts[i].c_str());
        DialogUi::SetTextRole(ctx->hConflict[i],
                              ctx->conflicts[i].empty() ? DialogUi::RoleMuted : DialogUi::RoleDanger);
        InvalidateRect(ctx->hConflict[i], nullptr, TRUE);
    }
}

bool HasAnyConflict(const HKDlgCtx* ctx) {
    for (const auto& s : ctx->conflicts) if (!s.empty()) return true;
    return false;
}

void StopRecordingVisual(HKDlgCtx* ctx) {
    if (ctx->recording < 0) return;
    int idx = ctx->recording;
    ctx->recording = -1;
    if (ctx->hBadges[idx]) {
        SetWindowTextW(ctx->hBadges[idx], KeyText(ctx, idx).c_str());
        DialogUi::SetBadgeActive(ctx->hBadges[idx], false);
        InvalidateRect(ctx->hBadges[idx], nullptr, TRUE);
    }
    SetWindowTextW(ctx->hPrompt, L"点击“更改”后按下新的按键组合，Esc 取消当前录入");
}

void CancelRecording(HKDlgCtx* ctx) {
    if (ctx->recording < 0) return;
    int idx = ctx->recording;
    ctx->work[idx].vk = ctx->backupVk;
    ctx->work[idx].mod = ctx->backupMod;
    StopRecordingVisual(ctx);
    UpdateConflicts(ctx);
    if (GetCapture() == ctx->hDlg) ReleaseCapture();
}

void StartRecording(HKDlgCtx* ctx, int idx) {
    if (idx < 0 || idx >= ctx->count) return;
    if (ctx->recording >= 0) CancelRecording(ctx);
    ctx->recording = idx;
    ctx->backupVk = ctx->work[idx].vk;
    ctx->backupMod = ctx->work[idx].mod;
    if (ctx->hBadges[idx]) {
        SetWindowTextW(ctx->hBadges[idx], L"[按下新按键...]");
        DialogUi::SetBadgeActive(ctx->hBadges[idx], true);
        InvalidateRect(ctx->hBadges[idx], nullptr, TRUE);
    }
    std::wstring prompt = L"正在为“";
    prompt += ctx->work[idx].actionName;
    prompt += L"”录入快捷键，按 Esc 取消";
    SetWindowTextW(ctx->hPrompt, prompt.c_str());
    SetCapture(ctx->hDlg);
}

void ApplyCapture(HKDlgCtx* ctx, int vk, int mod) {
    int idx = ctx->recording;
    if (idx < 0) return;
    int conflict = -1;
    for (int j = 0; j < ctx->count; ++j) {
        if (j == idx) continue;
        if (ctx->work[j].vk == vk && ctx->work[j].mod == mod) { conflict = j; break; }
    }
    if (conflict >= 0) {
        std::wstring msg = L"与“";
        msg += ctx->work[conflict].actionName;
        msg += L"”冲突，请重新录入";
        if (ctx->hConflict[idx]) {
            SetWindowTextW(ctx->hConflict[idx], msg.c_str());
            DialogUi::SetTextRole(ctx->hConflict[idx], DialogUi::RoleDanger);
            InvalidateRect(ctx->hConflict[idx], nullptr, TRUE);
        }
        std::wstring prompt = L"该组合已被“";
        prompt += ctx->work[conflict].actionName;
        prompt += L"”使用，请重新录入，Esc 取消";
        SetWindowTextW(ctx->hPrompt, prompt.c_str());
        return;
    }
    ctx->work[idx].vk = vk;
    ctx->work[idx].mod = mod;
    if (ctx->hConflict[idx]) {
        SetWindowTextW(ctx->hConflict[idx], L"");
        DialogUi::SetTextRole(ctx->hConflict[idx], DialogUi::RoleMuted);
        InvalidateRect(ctx->hConflict[idx], nullptr, TRUE);
    }
    StopRecordingVisual(ctx);
    UpdateConflicts(ctx);
    if (GetCapture() == ctx->hDlg) ReleaseCapture();
}

void RefreshAllBadges(HKDlgCtx* ctx) {
    for (int i = 0; i < ctx->count; ++i) {
        if (ctx->hBadges[i]) {
            SetWindowTextW(ctx->hBadges[i], KeyText(ctx, i).c_str());
            InvalidateRect(ctx->hBadges[i], nullptr, TRUE);
        }
    }
    UpdateConflicts(ctx);
}

LRESULT CALLBACK HotkeyDlgProc(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* ctx = (HKDlgCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    if (msg == WM_ERASEBKGND) {
        DialogUi::PaintDialogBackground(hDlg, (HDC)wp);
        return 1;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hDlg, &ps);
        DialogUi::PaintDialogBackground(hDlg, dc);
        const auto& p = Theme::Current();
        RECT cr{};
        GetClientRect(hDlg, &cr);
        const auto px = UiDpi::For(hDlg);
        HBRUSH br = CreateSolidBrush(p.divider);
        int sy = DialogUi::DialogScrollY(hDlg);
        RECT line1{px(24), px(106) - sy, cr.right - px(24), px(107) - sy};
        RECT line2{px(24), px(492) - sy, cr.right - px(24), px(493) - sy};
        FillRect(dc, &line1, br);
        FillRect(dc, &line2, br);
        DeleteObject(br);
        EndPaint(hDlg, &ps);
        return 0;
    }
    if (msg == Theme::kMsgThemeChanged) {
        RedrawWindow(hDlg, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
        return 0;
    }
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORBTN) {
        if (HBRUSH br = DialogUi::HandleCtlColor(msg, wp, lp)) return (LRESULT)br;
    }
    if (msg == WM_DRAWITEM) {
        auto* d = (DRAWITEMSTRUCT*)lp;
        if (d && d->CtlType == ODT_BUTTON) {
            DialogUi::DrawButton(*d);
            return TRUE;
        }
    }
    if (!ctx) return DefWindowProcW(hDlg, msg, wp, lp);
    if (msg == WM_VSCROLL) {
        DialogUi::HandleDialogScroll(hDlg, msg, wp, lp);
        return 0;
    }
    if (msg == WM_CAPTURECHANGED) {
        if (ctx->recording >= 0 && (HWND)lp != hDlg) {
            // 焦点/捕获丢失: 放弃当前录入并恢复原值
            int idx = ctx->recording;
            ctx->work[idx].vk = ctx->backupVk;
            ctx->work[idx].mod = ctx->backupMod;
            ctx->recording = -1;
            if (ctx->hBadges[idx]) {
                SetWindowTextW(ctx->hBadges[idx], KeyText(ctx, idx).c_str());
                DialogUi::SetBadgeActive(ctx->hBadges[idx], false);
                InvalidateRect(ctx->hBadges[idx], nullptr, TRUE);
            }
            SetWindowTextW(ctx->hPrompt, L"点击“更改”后按下新的按键组合，Esc 取消当前录入");
            UpdateConflicts(ctx);
        }
        return 0;
    }
    if (msg == WM_CLOSE) { DestroyWindow(hDlg); return 0; }
    if (msg == WM_NCDESTROY) {
        DialogUi::DestroyFont(ctx->hFont);
        DialogUi::DestroyFont(ctx->hTitleFont);
        DialogUi::DestroyFont(ctx->hSmallFont);
        return DefWindowProcW(hDlg, msg, wp, lp);
    }
    if (msg == WM_COMMAND) {
        int ctrlId = LOWORD(wp);
        if (ctrlId >= IDC_HOTKEY_FIRST_BUTTON && ctrlId < IDC_HOTKEY_FIRST_BUTTON + ctx->count) {
            StartRecording(ctx, ctrlId - IDC_HOTKEY_FIRST_BUTTON);
            return 0;
        }
        if (ctrlId == IDOK) {
            if (ctx->recording >= 0) {
                CancelRecording(ctx);
                return 0;
            }
            UpdateConflicts(ctx);
            if (HasAnyConflict(ctx)) {
                SetWindowTextW(ctx->hPrompt, L"存在冲突的快捷键，请重新录入");
                for (int i = 0; i < ctx->count; ++i)
                    if (!ctx->conflicts[i].empty() && ctx->hButtons[i]) {
                        SetFocus(ctx->hButtons[i]);
                        break;
                    }
                return 0;
            }
            if (ctx->out && ctx->count > 0)
                std::copy(ctx->work.begin(), ctx->work.end(), ctx->out);
            ctx->result = 1;
            DestroyWindow(hDlg);
            return 0;
        }
        if (ctrlId == IDCANCEL) {
            if (ctx->recording >= 0) CancelRecording(ctx);
            DestroyWindow(hDlg);
            return 0;
        }
        return 0;
    }
    return DefWindowProcW(hDlg, msg, wp, lp);
}

bool HotkeyMsgFilter(HWND hDlg, const MSG& msg) {
    auto* c = (HKDlgCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);
    if (!c || c->recording < 0) return false;
    if (msg.message == WM_HOTKEY) return true;
    if (msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN) return false;
    int idx = c->recording;
    if (idx < 0 || idx >= c->count) return false;
    int vk = (int)msg.wParam;
    if (vk == VK_CONTROL || vk == VK_MENU || vk == VK_SHIFT ||
        vk == VK_LWIN || vk == VK_RWIN) {
        return true;
    }
    if (vk == VK_ESCAPE) { CancelRecording(c); return true; }
    if (vk == VK_RETURN || vk == VK_TAB) return true;
    int mod = 0;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mod |= MOD_CONTROL;
    if (GetAsyncKeyState(VK_MENU) & 0x8000)    mod |= MOD_ALT;
    if (mod == 0) mod = MOD_CONTROL;
    ApplyCapture(c, vk, mod);
    return true;
}

void AddLabel(HWND dlg, HINSTANCE hi, HKDlgCtx* ctx, const wchar_t* text, HFONT font,
              int x, int y, int w, int h, int role, int id = 0) {
    HWND s = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                             x, y, w, h, dlg, (HMENU)(INT_PTR)id, hi, nullptr);
    if (font) SendMessageW(s, WM_SETFONT, (WPARAM)font, TRUE);
    DialogUi::SetTextRole(s, role);
    (void)ctx;
}

}  // namespace

bool ShowHotkeyDialog(HINSTANCE hInst, HWND owner, HotkeyBinding* bindings, int count) {
    const wchar_t DLG_CLASS[] = L"HotkeyConfigDlg";
    constexpr int clientW = 620, clientH = 584;
    constexpr int rowStartY = 122;
    constexpr int rowH = 48;

    auto* ctx = new HKDlgCtx();
    ctx->work.assign(bindings, bindings + count);
    ctx->out = bindings;
    ctx->count = count;
    ctx->conflicts.assign(count, L"");
    ctx->hFont = DialogUi::CreateFontPx(14);
    ctx->hTitleFont = DialogUi::CreateFontPx(20, true);
    ctx->hSmallFont = DialogUi::CreateFontPx(12);

    DialogWindowSpec spec;
    spec.hInst = hInst;
    spec.owner = owner;
    spec.className = DLG_CLASS;
    spec.title = L"配置快捷键";
    spec.proc = HotkeyDlgProc;
    DWORD styleFlags = WS_CAPTION | WS_SYSMENU;
    RECT wr{0, 0, clientW, clientH};
    AdjustWindowRectEx(&wr, styleFlags, FALSE, 0);
    spec.width = wr.right - wr.left;
    spec.height = wr.bottom - wr.top;
    spec.style = styleFlags | WS_VISIBLE;
    spec.context = ctx;

    HWND hDlg = CreateDialogWindow(spec);
    if (!hDlg) {
        DialogUi::DestroyFont(ctx->hFont);
        DialogUi::DestroyFont(ctx->hTitleFont);
        DialogUi::DestroyFont(ctx->hSmallFont);
        delete ctx;
        return false;
    }
    ctx->hDlg = hDlg;

    AddLabel(hDlg, hInst, ctx, L"配置快捷键", ctx->hTitleFont, 24, 16, 400, 30, DialogUi::RolePrimary);
    AddLabel(hDlg, hInst, ctx, L"点击“更改”后按下新的按键组合，Esc 取消当前录入", ctx->hFont,
             24, 50, 560, 22, DialogUi::RoleSecondary);
    AddLabel(hDlg, hInst, ctx, L"操作", ctx->hSmallFont, 24, 84, 150, 20, DialogUi::RoleSecondary);
    AddLabel(hDlg, hInst, ctx, L"当前组合", ctx->hSmallFont, 196, 84, 200, 20, DialogUi::RoleSecondary);
    AddLabel(hDlg, hInst, ctx, L"更改", ctx->hSmallFont, 474, 84, 80, 20, DialogUi::RoleSecondary);

    for (int i = 0; i < count && i < 16; ++i) {
        int y = rowStartY + i * rowH;
        AddLabel(hDlg, hInst, ctx, ctx->work[i].actionName, ctx->hFont,
                 24, y + 6, 160, 26, DialogUi::RolePrimary);
        ctx->hBadges[i] = DialogUi::CreateButton(hDlg, hInst, KeyText(ctx, i).c_str(),
                                                 IDC_HOTKEY_FIRST_DISPLAY + i,
                                                 196, y + 2, 240, 30, DialogUi::KindBadge,
                                                 ctx->hFont, 0, false);
        ctx->hButtons[i] = DialogUi::CreateButton(hDlg, hInst, L"更改",
                                                  IDC_HOTKEY_FIRST_BUTTON + i,
                                                  474, y + 2, 108, 30, DialogUi::KindPush,
                                                  ctx->hFont);
        ctx->hConflict[i] = CreateWindowExW(0, L"STATIC", L"",
                                            WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                            196, y + 34, 380, 14, hDlg, nullptr, hInst, nullptr);
        SendMessageW(ctx->hConflict[i], WM_SETFONT, (WPARAM)ctx->hSmallFont, TRUE);
        DialogUi::SetTextRole(ctx->hConflict[i], DialogUi::RoleMuted);
    }

    ctx->hPrompt = CreateWindowExW(0, L"STATIC",
                                   L"点击“更改”后按下新的按键组合，Esc 取消当前录入",
                                   WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                   24, 502, 572, 22, hDlg, nullptr, hInst, nullptr);
    SendMessageW(ctx->hPrompt, WM_SETFONT, (WPARAM)ctx->hFont, TRUE);
    DialogUi::SetTextRole(ctx->hPrompt, DialogUi::RoleSecondary);

    ctx->hOk = DialogUi::CreateButton(hDlg, hInst, L"确定", IDOK, clientW - 24 - 96 - 12 - 96,
                                      540, 96, 34, DialogUi::KindPush, ctx->hFont,
                                      DialogUi::kFlagPrimary);
    ctx->hCancel = DialogUi::CreateButton(hDlg, hInst, L"取消", IDCANCEL,
                                          clientW - 24 - 96, 540, 96, 34,
                                          DialogUi::KindPush, ctx->hFont);

    RefreshAllBadges(ctx);
    InitDialogDpi(hDlg, false, clientH);
    RunModalDialog(hDlg, owner, nullptr, HotkeyMsgFilter);

    bool ok = (ctx->result == 1);
    delete ctx;
    UnregisterDialogClass(hInst, DLG_CLASS);
    return ok;
}
