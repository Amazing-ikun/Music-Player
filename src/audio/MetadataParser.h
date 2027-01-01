// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <string>
#include <vector>

// 音频元数据标签解析 (不依赖音频引擎 / HWND / 播放状态)
// 直接读取文件内嵌标签, 供播放元数据与音乐列表共用。
namespace MetadataParser {

struct TrackTags {
    std::string artist;   // UTF-8 (ID3v1 为系统编码, 由调用方转换)
    std::string title;    // UTF-8
    std::string album;    // UTF-8
};

// Vorbis comment: 以 '\0' 分隔的 KEY=VALUE 列表, 以双 '\0' 结束; 只填空字段
void ParseVorbis(const char* comments, TrackTags& tags);

// ID3v2.3 / v2.4 标签块 (以 "ID3" 开头); 找到的 TIT2/TPE1/TALB 会覆盖对应字段。
// 返回 false 表示不是有效 ID3v2 头。
bool ParseId3v2(const char* tag, TrackTags& tags);

// ID3v1: 128 字节标签, 以 "TAG" 开头; 只填空字段。返回 false 表示无效。
bool ParseId3v1(const char* tag, TrackTags& tags);

// 直接从文件读取标签:
// 按文件头识别 MP4 / FLAC / ID3v2+ID3v1 / WAV(RIFF INFO 与内嵌 ID3 块),
// 不信任扩展名 (例如扩展名为 .mp3 的 FLAC 文件也能正确解析)。
// 只填充空白字段, 找不到任何标签时返回 false。
bool ParseFileTags(const std::wstring& path, TrackTags& tags);

// 仅读取 MP4 covr 项，不在音乐库批量扫描时加载图片。
std::vector<uint8_t> ReadMp4Cover(const std::wstring& path);

}  // namespace MetadataParser
