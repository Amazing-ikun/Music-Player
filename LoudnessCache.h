// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <cstdint>
#include <map>
#include <string>

// 单曲响度缓存项 (lufs + 文件大小/修改时间, 用于失效判断)
struct LoudnessEntry {
    double   lufs = -70.0;
    uint64_t size = 0;
    uint32_t mtimeHigh = 0;
    uint32_t mtimeLow = 0;
};

// ============================================
// 响度缓存 (Data\loudness.mpdf)
// ============================================
// 文件格式: lufs<TAB>size<TAB>timeHigh<TAB>timeLow<TAB>path(UTF-8)
// 只负责缓存读写与命中判断, 不依赖 BASS。
class LoudnessCache {
public:
    LoudnessCache() = default;                       // 首次使用时解析 Data\loudness
    explicit LoudnessCache(std::wstring filePath);   // 便于测试指定路径

    // 清空并重新读取; 文件不存在/不可读时返回 false (缓存为空)
    bool Load();

    // 命中且 size/mtime 完全一致时返回 true
    bool Get(const std::wstring& trackPath, uint64_t size,
             uint32_t mtimeHigh, uint32_t mtimeLow, double& lufs);

    // 写入并立即落盘 (保持旧行为: 每次新增测量都整表重写)
    void Put(const std::wstring& trackPath, double lufs, uint64_t size,
             uint32_t mtimeHigh, uint32_t mtimeLow);

    bool Save() const;
    size_t Size() const { return m_entries.size(); }

private:
    void EnsureLoaded();
    std::wstring ResolvePath() const;

    std::wstring m_filePath;
    bool m_loaded = false;
    std::map<std::wstring, LoudnessEntry> m_entries;
};
