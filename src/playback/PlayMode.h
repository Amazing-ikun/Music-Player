// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// 播放模式属于播放编排 (PlaybackController), 不再由 AudioEngine 持有。
enum class PlayMode {
    Sequential,     // 顺序播放
    RepeatOne,      // 单曲循环
    Shuffle         // 随机播放
};
