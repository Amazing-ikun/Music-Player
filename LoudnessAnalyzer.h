// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <vector>

// ============================================
// EBU R128 / BS.1770 响度测量
// ============================================
// 每个声道级联 K-weighting 高通 + 高频搁架两个双二阶滤波器,
// 按 400ms 分块计算均方, 再做绝对门限 (-70 LUFS) 与相对门限 (-10 LU) 的两遍门控。
// 不依赖 BASS: 调用方负责解码并提供交错的 float PCM。
class LoudnessAnalyzer {
public:
    static constexpr double kSilenceLUFS = -70.0;

    // channels 只取前两个声道 (与旧实现一致); sampleRate <= 0 时按 44100
    void Reset(int sampleRate, int channels);

    // 输入交错 float 帧, 帧数为 frames, 声道数与 Reset 一致
    void AddFrames(const float* interleaved, int frames);

    // 结束分析并返回集成响度 (LUFS); 无有效音频返回 -70
    double Result();

    // 目标响度 -14 LUFS (与主流播放器一致), 增益限幅 ±15 dB。
    // 抬升方向上限 1.0: 单曲音量不能超过满音量。
    static float ComputeGain(double lufs);

private:
    struct Biquad {
        double b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        double Process(double x);
    };
    struct ChannelFilter {
        Biquad hp;
        Biquad hs;
    };

    void FinalizeBlock();

    int m_sampleRate = 0;
    int m_channels = 0;
    int m_blockFrames = 0;
    int m_currentFrames = 0;
    std::vector<ChannelFilter> m_filters;
    std::vector<double> m_blockZ;   // 每个 400ms 块的均方和
    std::vector<double> m_sumSq;    // 当前块内各声道滤波后的平方和
};
