// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "LoudnessAnalyzer.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr double kPi = 3.14159265358979323846;

struct BiquadCoeffs {
    double b0, b1, b2, a1, a2;
};

BiquadCoeffs MakeKHighpass(double fs) {
    const double f0 = 38.13547087602444;
    double w0 = 2.0 * kPi * f0 / fs;
    double alpha = sin(w0) / 2.0;
    double cs = cos(w0);
    double a0 = 1.0 + alpha;
    BiquadCoeffs f;
    f.b0 = (1.0 + cs) / 2.0 / a0;
    f.b1 = -(1.0 + cs) / a0;
    f.b2 = (1.0 + cs) / 2.0 / a0;
    f.a1 = -2.0 * cs / a0;
    f.a2 = (1.0 - alpha) / a0;
    return f;
}

BiquadCoeffs MakeKHighShelf(double fs) {
    const double f0 = 1681.974450955533;
    const double gdB = 4.0;
    double A = pow(10.0, gdB / 40.0);
    double w0 = 2.0 * kPi * f0 / fs;
    double alpha = sin(w0) / 2.0 * sqrt(2.0);   // S = 1
    double cs = cos(w0);
    double t1 = A + 1.0, t2 = A - 1.0;
    double sqrtA = sqrt(A);
    double a0 = t1 - t2 * cs + 2.0 * sqrtA * alpha;
    BiquadCoeffs f;
    f.b0 = A * (t1 + t2 * cs + 2.0 * sqrtA * alpha) / a0;
    f.b1 = -2.0 * A * (t2 + t1 * cs) / a0;
    f.b2 = A * (t1 + t2 * cs - 2.0 * sqrtA * alpha) / a0;
    f.a1 = 2.0 * (t2 - t1 * cs) / a0;
    f.a2 = (t1 - t2 * cs - 2.0 * sqrtA * alpha) / a0;
    return f;
}

}  // namespace

double LoudnessAnalyzer::Biquad::Process(double x) {
    double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
    x2 = x1; x1 = x; y2 = y1; y1 = y;
    return y;
}

void LoudnessAnalyzer::Reset(int sampleRate, int channels) {
    if (sampleRate <= 0) sampleRate = 44100;
    if (channels < 1) channels = 1;
    if (channels > 2) channels = 2;   // 与旧实现一致: 多声道只取前两声道

    m_sampleRate = sampleRate;
    m_channels = channels;
    m_blockFrames = (int)(0.4 * sampleRate);
    if (m_blockFrames < 1) m_blockFrames = 1;

    m_filters.assign(channels, ChannelFilter{});
    for (int c = 0; c < channels; c++) {
        BiquadCoeffs hp = MakeKHighpass((double)sampleRate);
        BiquadCoeffs hs = MakeKHighShelf((double)sampleRate);
        m_filters[c].hp = { hp.b0, hp.b1, hp.b2, hp.a1, hp.a2 };
        m_filters[c].hs = { hs.b0, hs.b1, hs.b2, hs.a1, hs.a2 };
    }

    m_blockZ.clear();
    m_sumSq.assign(channels, 0.0);
    m_currentFrames = 0;
}

void LoudnessAnalyzer::FinalizeBlock() {
    if (m_currentFrames <= 0) return;
    double z = 0.0;
    for (int c = 0; c < m_channels; c++)
        z += m_sumSq[c] / m_currentFrames;
    m_blockZ.push_back(z);
    std::fill(m_sumSq.begin(), m_sumSq.end(), 0.0);
    m_currentFrames = 0;
}

void LoudnessAnalyzer::AddFrames(const float* interleaved, int frames) {
    if (!interleaved || frames <= 0 || m_channels <= 0) return;

    int i = 0;
    while (i < frames) {
        for (; i < frames && m_currentFrames < m_blockFrames; ++i, ++m_currentFrames) {
            const float* frame = interleaved + (size_t)i * m_channels;
            for (int c = 0; c < m_channels; c++) {
                double y = m_filters[c].hs.Process(
                    m_filters[c].hp.Process((double)frame[c]));
                m_sumSq[c] += y * y;
            }
        }
        if (m_currentFrames == m_blockFrames) FinalizeBlock();
    }
}

double LoudnessAnalyzer::Result() {
    FinalizeBlock();
    if (m_blockZ.empty()) return kSilenceLUFS;

    const double absGate = pow(10.0, -70.0 / 10.0);   // 绝对门限 -70 LUFS

    double sum = 0;
    int n = 0;
    for (double z : m_blockZ) {
        if (z > absGate) { sum += z; n++; }
    }
    if (n == 0) return kSilenceLUFS;
    double absMean = sum / n;

    double relGate = absMean * pow(10.0, -10.0 / 10.0);   // 相对门限 -10 LU
    sum = 0;
    n = 0;
    for (double z : m_blockZ) {
        if (z > relGate) { sum += z; n++; }
    }
    double finalMean = (n > 0) ? sum / n : absMean;

    double lufs = -0.691 + 10.0 * log10(finalMean);
    if (lufs < kSilenceLUFS) lufs = kSilenceLUFS;
    return lufs;
}

float LoudnessAnalyzer::ComputeGain(double lufs) {
    const double targetLUFS = -14.0;
    double gainDb = targetLUFS - lufs;
    if (gainDb > 15.0) gainDb = 15.0;
    if (gainDb < -15.0) gainDb = -15.0;
    double lin = pow(10.0, gainDb / 20.0);
    if (lin < 0.01) lin = 0.01;
    if (lin > 1.0) lin = 1.0;
    return (float)lin;
}
