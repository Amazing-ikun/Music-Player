// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <cstdint>
#include <string>

// 音频元数据标签解析 (不依赖 BASS / HWND / 播放状态)
// AudioEngine 负责从 BASS 取原始 tag 指针, 这里只做纯解析。
namespace MetadataParser {

struct TrackTags {
    std::string artist;   // UTF-8 (ID3v1 为系统编码, 由调用方转换)
    std::string title;    // UTF-8
};

// Vorbis comment: 以 '\0' 分隔的 KEY=VALUE 列表, 以双 '\0' 结束; 只填空字段
void ParseVorbis(const char* comments, TrackTags& tags);

// ID3v2.3 / v2.4 标签块 (以 "ID3" 开头); 找到的 TIT2/TPE1 会覆盖对应字段。
// 返回 false 表示不是有效 ID3v2 头。
bool ParseId3v2(const char* tag, TrackTags& tags);

// ID3v1: 128 字节标签, 以 "TAG" 开头; 只填空字段。返回 false 表示无效。
bool ParseId3v1(const char* tag, TrackTags& tags);

}  // namespace MetadataParser
