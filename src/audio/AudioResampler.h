// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <cstdint>
#include <vector>

// ============================================
// 流式窗口 sinc 重采样器 (f32 交错 PCM)
// ============================================
// 输入速率 → 输出速率 (播放设备固定 48kHz)。输出帧 n 对应输入位置 n*inRate/outRate，
// 无额外输出延迟；输入结束时补齐尾部。仅由工作线程调用。
class AudioResampler {
public:
    AudioResampler() = default;

    void Configure(uint32_t inRate, uint32_t outRate, uint32_t channels = 2);
    void Reset();
    void Push(const float* frames, uint32_t frameCount);
    // 返回实际写入 out 的帧数；inputEnded=false 时等待足够的前瞻输入，
    // inputEnded=true 时按已推入总帧数排空全部可输出帧。
    // 输出保留 >1 的浮点峰值（限幅由消费端在施加全部增益后统一完成）；
    // NaN/Inf 等非有限值在本层清零，不传入后续 PCM 环路。
    uint32_t Process(float* out, uint32_t maxOutFrames, bool inputEnded);

    uint64_t ProducedFrames() const { return m_nextOut; }
    uint64_t TotalInputFrames() const { return m_totalIn; }
    uint64_t BufferedFrames() const { return m_totalIn >= m_bufBase ? m_totalIn - m_bufBase : 0; }

private:
    uint32_t m_inRate = 48000;
    uint32_t m_outRate = 48000;
    uint32_t m_channels = 2;
    double m_step = 1.0;
    std::vector<float> m_buf;   // 尚未丢弃的输入帧 (交错)
    uint64_t m_bufBase = 0;     // m_buf[0] 的绝对输入帧序号
    uint64_t m_totalIn = 0;     // 已 Push 的总输入帧数
    uint64_t m_nextOut = 0;     // 下一输出帧序号
};
