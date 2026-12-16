// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <windows.h>
#include <commctrl.h>
#include <string>
#include <vector>
#include "Theme.h"

// ============================================
// 对话框共用主题控件绘制与子类化
// ============================================
// 所有对话框共用 Theme::Current() 色板; 本模块提供自绘按钮/复选/单选、
// 主题化输入框边框、列表/表头、滑块以及统一的 WM_CTLCOLOR 处理。
namespace DialogUi {

enum ButtonType {
    KindPush = 0,
    KindCheck = 1,
    KindRadio = 2,
    KindBadge = 3,
    KindSwatch = 4,
};
constexpr int kFlagPrimary = 0x10;
constexpr int kFlagDanger  = 0x20;

enum TextRole {
    RolePrimary = 0,
    RoleSecondary = 1,
    RoleAccent = 2,
    RoleDanger = 3,
    RoleMuted = 4,
};

HFONT CreateFontPx(int px, bool bold = false);
void SetTextRole(HWND ctrl, int role);
void FillBackground(HDC dc, const RECT& rc, COLORREF color);

// 对话框处理 WM_CTLCOLORSTATIC/EDIT/LISTBOX 时调用; 未处理返回 nullptr
HBRUSH HandleCtlColor(UINT msg, WPARAM wp, LPARAM lp);

// 对话框 WM_ERASEBKGND / WM_PAINT 时填充主题表面背景
void PaintDialogBackground(HWND hwnd, HDC dc);
void DrawButton(const DRAWITEMSTRUCT& d);

HWND CreateButton(HWND parent, HINSTANCE hi, const wchar_t* text, int id,
                  int x, int y, int w, int h, int kind, HFONT font,
                  int flags = 0, bool tabstop = true);
void SetButtonKind(HWND b, int kind, int flags);
void SetBadgeActive(HWND b, bool active);
void SetButtonColor(HWND b, COLORREF color);
bool IsChecked(HWND b);
void SetChecked(HWND b, bool on);
void ToggleCheck(HWND b);
void SelectRadio(const std::vector<HWND>& group, HWND chosen);

HWND CreateSwatch(HWND parent, int x, int y, int w, int h);
void SetSwatchColor(HWND sw, COLORREF color);

// 给 EDIT 加上主题边框 (需带 WS_BORDER, 无 WS_EX_CLIENTEDGE)
void AttachEdit(HWND edit);

// ListView 主题化: 基础颜色 + 表头自绘子类 + 父窗口自定义绘制回调
void AttachHeader(HWND header);
void AttachListView(HWND lv);
void ApplyListViewTheme(HWND lv);
// 在对话框 WM_NOTIFY 开头调用; 返回 true 表示已处理并填写 result
bool HandleListCustomDraw(LPARAM lp, LRESULT& result);
// 表头自绘 (由 AttachListView 子类内部使用, 也供 PlaylistView 复用)
bool PaintHeaderCustomDraw(NMCUSTOMDRAW* cd, LRESULT& result);

// 滑块 (TRACKBAR_CLASS) 主题化绘制与点击轨道跳转
void AttachTrackbar(HWND tb);

// 删除对话框 GDI 对象与字体时使用
void DestroyFont(HFONT& f);

// 通用键盘导航: Tab 切换焦点, Enter 触发默认/焦点按钮, Esc 触发取消
bool FilterDialogKey(HWND top, const MSG& msg);
bool MoveDialogFocus(HWND top, bool backward);

// 小屏幕垂直滚动: 内容高度大于客户区高度时加滚动条并滚动子控件
void EnableDialogScroll(HWND hDlg, int contentHeight);
bool HandleDialogScroll(HWND hDlg, UINT msg, WPARAM wp, LPARAM lp);
int  DialogScrollY(HWND hDlg);

}  // namespace DialogUi
