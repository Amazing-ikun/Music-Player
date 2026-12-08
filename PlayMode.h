// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once

// 播放模式属于播放编排 (PlaybackController), 不再由 AudioEngine 持有。
enum class PlayMode {
    Sequential,     // 顺序播放
    RepeatOne,      // 单曲循环
    Shuffle         // 随机播放
};
