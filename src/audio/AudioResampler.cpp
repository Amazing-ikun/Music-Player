// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "AudioResampler.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr int kRadius = 16;

inline double Sinc(double x) {
    if (std::fabs(x) < 1e-12) return 1.0;
    constexpr double kPi = 3.14159265358979323846;
    return std::sin(kPi * x) / (kPi * x);
}

// Blackman 窗 (|x| <= 1; 边界处为 0)
inline double Blackman(double x) {
    if (x <= -1.0 || x >= 1.0) return 0.0;
    constexpr double kPi = 3.14159265358979323846;
    return 0.42 + 0.5 * std::cos(kPi * x) + 0.08 * std::cos(2.0 * kPi * x);
}

}  // namespace

void AudioResampler::Configure(uint32_t inRate, uint32_t outRate, uint32_t channels) {
    m_inRate = inRate > 0 ? inRate : 48000;
    m_outRate = outRate > 0 ? outRate : 48000;
    m_channels = std::clamp<uint32_t>(channels, 1, 8);
    m_step = (double)m_inRate / (double)m_outRate;
    Reset();
}

void AudioResampler::Reset() {
    m_buf.clear();
    m_buf.shrink_to_fit();
    m_bufBase = 0;
    m_totalIn = 0;
    m_nextOut = 0;
}

void AudioResampler::Push(const float* frames, uint32_t frameCount) {
    if (!frames || frameCount == 0 || m_channels == 0) return;
    size_t old = m_buf.size();
    m_buf.resize(old + (size_t)frameCount * m_channels);
    std::memcpy(m_buf.data() + old, frames, (size_t)frameCount * m_channels * sizeof(float));
    m_totalIn += frameCount;
}

uint32_t AudioResampler::Process(float* out, uint32_t maxOutFrames, bool inputEnded) {
    if (!out || maxOutFrames == 0 || m_channels == 0) return 0;
    // 下采样时降低截止频率避免混叠；上采样保持单位截止频率
    double cutoff = 1.0;
    if (m_outRate < m_inRate) cutoff = (double)m_outRate / (double)m_inRate;
    cutoff *= 0.96;
    if (m_outRate >= m_inRate) cutoff = 0.96;   // 轻微抑制奈奎斯特附近镜像

    float* dst = out;
    uint32_t produced = 0;
    while (produced < maxOutFrames) {
        if (m_totalIn == 0) break;
        const double pos = (double)m_nextOut * m_step;
        if (inputEnded) {
            if (!(pos < (double)m_totalIn)) break;
        } else {
            long long need = (long long)std::floor(pos) + kRadius;
            if (need >= (long long)m_totalIn) break;
        }
        const long long base = (long long)std::floor(pos);
        const int first = (int)base - kRadius + 1;
        const int count = 2 * kRadius;
        double sumW = 0.0;
        double acc[2] = {0.0, 0.0};
        for (int j = 0; j < count; ++j) {
            int idx = first + j;
            double w = 0.0;
            if (idx >= 0 && (uint64_t)idx < m_totalIn &&
                idx >= (long long)m_bufBase) {
                double x = (double)idx - pos;
                if (x > -kRadius && x < kRadius) {
                    double arg = cutoff * x;
                    w = cutoff * Sinc(arg) * Blackman(x / kRadius);
                }
                if (w != 0.0) {
                    const float* sp = m_buf.data() + (size_t)(idx - (long long)m_bufBase) * m_channels;
                    int chs = (int)std::min<uint32_t>(m_channels, 2);
                    for (int c = 0; c < chs; ++c) acc[c] += w * (double)sp[c];
                }
            }
            sumW += w;
        }
        // 归一化保证直流/通带增益为 1，也避免边界处帧幅度下陷
        double norm = sumW > 1e-6 ? 1.0 / sumW : 0.0;
        for (uint32_t c = 0; c < m_channels; ++c) {
            double v = (c < 2) ? acc[c] * norm : 0.0;
            // 保留超过 ±1 的浮点峰值：音量/响度平衡/淡变在消费端施加，
            // 最终输出端再统一限幅；这里只过滤非有限值 (NaN/Inf)。
            if (!std::isfinite(v)) v = 0.0;
            float f = (float)v;
            if (!std::isfinite(f)) f = 0.0f;
            dst[c] = f;
        }
        dst += m_channels;
        ++produced;
        ++m_nextOut;
    }

    // 丢弃不再需要的旧输入帧
    if (!m_buf.empty()) {
        const double nextPos = (double)m_nextOut * m_step;
        if (inputEnded && !(nextPos < (double)m_totalIn)) {
            m_buf.clear();
            m_bufBase = m_totalIn;
        } else {
            long long keepFrom = (long long)std::floor(nextPos) - kRadius + 1;
            if (keepFrom < 0) keepFrom = 0;
            if (keepFrom > (long long)m_bufBase) {
                uint64_t available = m_totalIn - m_bufBase;
                uint64_t wantDrop = (uint64_t)(keepFrom - (long long)m_bufBase);
                uint64_t drop = std::min<uint64_t>(wantDrop, available);
                if (drop > 0) {
                    size_t dropSamples = (size_t)drop * m_channels;
                    if (dropSamples >= m_buf.size()) {
                        m_buf.clear();
                    } else {
                        size_t remain = m_buf.size() - dropSamples;
                        std::memmove(m_buf.data(), m_buf.data() + dropSamples, remain * sizeof(float));
                        m_buf.resize(remain);
                    }
                    m_bufBase += drop;
                }
            }
        }
    }
    return produced;
}
