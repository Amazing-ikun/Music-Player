// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <algorithm>
#include <cmath>

// ============================================
// 壁纸取景几何 (无 HWND / 无解码依赖, 供渲染与编辑器共用)
// ============================================
// 坐标系: 先按 EXIF 纠正方向后的完整图片左上角为原点 (W × H);
// 状态保存相对整图的中心 (cx, cy) 与相对"最小铺满比例"的缩放 zoom。
namespace WallpaperCrop {

constexpr int kZoomMinPermille = 1000;
constexpr int kZoomMaxPermille = 5000;
constexpr int kCenterMinPpm = 0;
constexpr int kCenterMaxPpm = 1000000;
constexpr int kDefaultZoomPermille = 1000;
constexpr int kDefaultCenterPpm = 500000;

struct State {
    double cx = 0.5;      // 0..1
    double cy = 0.5;      // 0..1
    double zoom = 1.0;    // 1..5 (100%..500%)
};

struct Rect {
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
};

inline bool Finite(double v) { return std::isfinite(v); }

inline double ClampZoom(double z) {
    if (!Finite(z)) return 1.0;
    return std::clamp(z, 1.0, 5.0);
}

inline State NormalizeState(State s) {
    if (!Finite(s.cx)) s.cx = 0.5;
    if (!Finite(s.cy)) s.cy = 0.5;
    s.cx = std::clamp(s.cx, 0.0, 1.0);
    s.cy = std::clamp(s.cy, 0.0, 1.0);
    s.zoom = ClampZoom(s.zoom);
    return s;
}

inline bool ValidGeometry(double targetW, double targetH, double imageW, double imageH) {
    return Finite(targetW) && Finite(targetH) && Finite(imageW) && Finite(imageH) &&
           targetW > 0.0 && targetH > 0.0 && imageW > 0.0 && imageH > 0.0;
}

// 源图取景矩形 (完整图片坐标, 左闭右开语义由调用方取整处理)
inline Rect ComputeCrop(double targetW, double targetH, double imageW, double imageH,
                        const State& in) {
    Rect out{};
    if (!ValidGeometry(targetW, targetH, imageW, imageH)) return out;
    State s = NormalizeState(in);
    const double baseScale = std::max(targetW / imageW, targetH / imageH);
    const double scale = baseScale * s.zoom;
    if (!(scale > 0.0) || !Finite(scale)) return out;
    const double rw = std::min(imageW, targetW / scale);
    const double rh = std::min(imageH, targetH / scale);
    if (!(rw > 0.0) || !(rh > 0.0)) return out;
    const double maxLeft = std::max(0.0, imageW - rw);
    const double maxTop = std::max(0.0, imageH - rh);
    out.x = std::clamp(s.cx * imageW - rw * 0.5, 0.0, maxLeft);
    out.y = std::clamp(s.cy * imageH - rh * 0.5, 0.0, maxTop);
    out.width = rw;
    out.height = rh;
    return out;
}

// 按预览像素位移移动画面 (dx>0 表示指针/画面向右拖), 先限位再从矩形求新中心
inline Rect PanPreview(State& state, double targetW, double targetH,
                       double imageW, double imageH,
                       double dxPreview, double dyPreview,
                       double previewW, double previewH) {
    Rect cur = ComputeCrop(targetW, targetH, imageW, imageH, state);
    if (cur.width <= 0.0 || cur.height <= 0.0 || !(previewW > 0.0) || !(previewH > 0.0) ||
        !Finite(dxPreview) || !Finite(dyPreview)) {
        return cur;
    }
    const double maxLeft = std::max(0.0, imageW - cur.width);
    const double maxTop = std::max(0.0, imageH - cur.height);
    const double left = std::clamp(cur.x - dxPreview * cur.width / previewW, 0.0, maxLeft);
    const double top = std::clamp(cur.y - dyPreview * cur.height / previewH, 0.0, maxTop);
    state.cx = std::clamp((left + cur.width * 0.5) / imageW, 0.0, 1.0);
    state.cy = std::clamp((top + cur.height * 0.5) / imageH, 0.0, 1.0);
    return ComputeCrop(targetW, targetH, imageW, imageH, state);
}

// 以预览框内相对位置 (u,v) 为锚点缩放到 newZoom
inline Rect ZoomPreview(State& state, double targetW, double targetH,
                        double imageW, double imageH,
                        double newZoom, double u, double v) {
    Rect cur = ComputeCrop(targetW, targetH, imageW, imageH, state);
    if (cur.width <= 0.0 || cur.height <= 0.0) return cur;
    if (!Finite(newZoom) || !Finite(u) || !Finite(v)) return cur;
    u = std::clamp(u, 0.0, 1.0);
    v = std::clamp(v, 0.0, 1.0);
    const double z = ClampZoom(newZoom);
    const double baseScale = std::max(targetW / imageW, targetH / imageH);
    const double scale = baseScale * z;
    if (!(scale > 0.0) || !Finite(scale)) return cur;
    const double rw = std::min(imageW, targetW / scale);
    const double rh = std::min(imageH, targetH / scale);
    if (!(rw > 0.0) || !(rh > 0.0)) return cur;
    const double anchorX = cur.x + u * cur.width;
    const double anchorY = cur.y + v * cur.height;
    const double maxLeft = std::max(0.0, imageW - rw);
    const double maxTop = std::max(0.0, imageH - rh);
    const double left = std::clamp(anchorX - u * rw, 0.0, maxLeft);
    const double top = std::clamp(anchorY - v * rh, 0.0, maxTop);
    state.zoom = z;
    state.cx = std::clamp((left + rw * 0.5) / imageW, 0.0, 1.0);
    state.cy = std::clamp((top + rh * 0.5) / imageH, 0.0, 1.0);
    return ComputeCrop(targetW, targetH, imageW, imageH, state);
}

inline void FromConfigInts(int zoomPermille, int centerXPpm, int centerYPpm, State& out) {
    out.zoom = ClampZoom(zoomPermille / 1000.0);
    out.cx = std::clamp(centerXPpm / 1000000.0, 0.0, 1.0);
    out.cy = std::clamp(centerYPpm / 1000000.0, 0.0, 1.0);
}

inline void ToConfigInts(const State& in, int& zoomPermille, int& centerXPpm, int& centerYPpm) {
    State s = NormalizeState(in);
    zoomPermille = std::clamp((int)std::lround(s.zoom * 1000.0),
                              kZoomMinPermille, kZoomMaxPermille);
    centerXPpm = std::clamp((int)std::lround(s.cx * 1000000.0),
                            kCenterMinPpm, kCenterMaxPpm);
    centerYPpm = std::clamp((int)std::lround(s.cy * 1000000.0),
                            kCenterMinPpm, kCenterMaxPpm);
}

inline bool IsDefault(const State& in) {
    State s = NormalizeState(in);
    return std::fabs(s.cx - 0.5) < 1e-9 && std::fabs(s.cy - 0.5) < 1e-9 &&
           std::fabs(s.zoom - 1.0) < 1e-9;
}

}  // namespace WallpaperCrop
