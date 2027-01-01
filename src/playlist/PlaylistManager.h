// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <string>
#include <vector>
#include <functional>

// SongInfo - 单曲信息 (列表初始化时从文件标签读取, 无标签回退到文件名)
struct SongInfo {
    std::wstring filePath;
    std::wstring title;     // 显示标题 (来自内嵌标签, 回退到文件名)
    std::wstring artist;    // 歌手
    std::wstring album;     // 专辑
    double       duration;  // 时长(秒), 0 = 未知 (播放时通过音频引擎获取)
    bool missing = false;
};

// PlaylistManager - 播放列表管理器
class PlaylistManager {
public:
    PlaylistManager();

    // 返回无法完整枚举的目录数。回调接收所有普通文件，调用方决定如何过滤。
    using FileVisitor = std::function<void(const std::wstring&)>;
    static size_t VisitFiles(const std::wstring& folder, const FileVisitor& visit);
    size_t ScanFolder(const std::wstring& folderPath);
    void AddFile(const std::wstring& filePath);
    void Clear();
    void RemoveAt(int index);
    void InsertAt(int index, const SongInfo& song);

    int  GetCount() const { return (int)m_songs.size(); }
    bool IsEmpty() const { return m_songs.empty(); }

    // 兼容旧接口: 返回文件路径
    const std::wstring& GetFile(int index) const;
    // 新的SongInfo接口
    const SongInfo& GetSong(int index) const;
    std::vector<SongInfo>& GetSongs() { return m_songs; }

    // 播放后从音频引擎/标签更新元数据和时长
    void UpdateMetadata(int index, const std::wstring& artist,
                        const std::wstring& title,
                        const std::wstring& album,
                        double duration);

    // 排序 (column: 0=序号, 1=标题, 2=专辑, 3=时长)
    void Sort(int column, bool ascending);

    static bool IsAudioExtension(const std::wstring& extension);

private:

    // 读取文件标签 (MP3 ID3v2/ID3v1、FLAC Vorbis、WAV INFO/ID3), 标题为空时回退文件名
    static void ReadFileTags(const std::wstring& filePath, SongInfo& info);

    std::vector<SongInfo> m_songs;
};
