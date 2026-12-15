// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <map>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// 启动恢复所需的播放进度 (对应 Data\lastsong.mpdf)
struct PlaybackProgress {
    int index = -1;
    double position = 0.0;
    std::wstring path;
    std::uint64_t origin = 0;
};

// ============================================
// 应用状态文件读写 (Data\*.mpdf)
// ============================================
// 职责: 歌单、播放次数、上次进度、上次文件夹、音量的有类型读写。
// 只负责 I/O 与格式, 不持有运行时状态、不更新 UI。
// 文件格式与历史版本保持一致, 统一使用 TextFile 的 UTF-8 读写。
class StateStore {
public:
    StateStore();                              // 使用 GetDataDirectory()
    explicit StateStore(std::wstring dataDir); // 便于测试指定目录

    // 歌单: 一行一个路径; 读取时过滤掉已不存在的文件。
    // 写入空列表时保持旧文件不变 (与旧行为一致)。
    std::vector<std::wstring> LoadPlaylist() const;
    bool ReplacePlaylist(const std::vector<std::wstring>& paths) const;
    void SavePlaylist(const std::vector<std::wstring>& paths) const;

    // 播放次数: "路径=次数", 只保留次数 > 0 的项
    std::map<std::wstring, int> LoadPlayCount() const;
    void SavePlayCount(const std::map<std::wstring, int>& counts) const;

    std::uint64_t LoadView() const;
    void SaveView(std::uint64_t id) const;

    // 下标 / 秒 / 路径 / 来源，兼容旧三行
    std::optional<PlaybackProgress> LoadProgress() const;
    void SaveProgress(const PlaybackProgress& progress) const;

    // 上次打开的文件夹: 一行路径 (目录有效性由调用方判断)
    std::optional<std::wstring> LoadLastFolder() const;
    void SaveLastFolder(const std::wstring& folder) const;

    // 音量: 0~100; 文件缺失或内容无效时返回 fallback
    int LoadVolume(int fallback) const;
    void SaveVolume(int volume) const;

private:
    std::wstring File(const wchar_t* name) const;

    std::wstring m_dataDir;
};
