// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <cmath>

// 长文本缓慢滚动（右向左）的共享时间函数：
// 初始显示开头并停顿，滚到末尾后停顿，再从右侧重新进入并循环。
namespace Marquee {
constexpr int kFrameMs = 30;
constexpr int kSpeedPxPerSec = 30;
constexpr int kDwellMs = 1200;

inline int OffsetAt(unsigned long long elapsedMs, int textWidth, int viewWidth,
                    bool initialDwell = true) {
    if (viewWidth <= 0 || textWidth <= viewWidth) return 0;
    const double pxPerMs = kSpeedPxPerSec / 1000.0;
    const int endX = viewWidth - textWidth;   // 末尾对齐视口右侧时的左偏移
    unsigned long long t = elapsedMs;
    if (initialDwell) {
        if (t < (unsigned long long)kDwellMs) return 0;
        t -= kDwellMs;
    }
    const unsigned long long scrollFirst =
        (unsigned long long)std::llround((textWidth - viewWidth) / pxPerMs);
    if (t < scrollFirst) return (int)std::llround(-(double)t * pxPerMs);
    t -= scrollFirst;
    if (t < (unsigned long long)kDwellMs) return endX;
    t -= kDwellMs;
    const unsigned long long scrollLoop =
        (unsigned long long)std::llround(textWidth / pxPerMs);
    const unsigned long long cycle = scrollLoop + (unsigned long long)kDwellMs;
    if (cycle == 0) return 0;
    t %= cycle;
    if (t < scrollLoop) return (int)std::llround(viewWidth - (double)t * pxPerMs);
    return endX;
}
}
