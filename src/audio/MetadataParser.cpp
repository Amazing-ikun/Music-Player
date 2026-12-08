// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "MetadataParser.h"
#include "TextFile.h"

#include <windows.h>
#include <cstring>
#include <string>

namespace {

// 解码 ID3v2 文本帧内容 (data[0] 为编码字节)
std::wstring DecodeId3Text(const char* data, uint32_t size) {
    if (size == 0) return L"";
    BYTE enc = (BYTE)data[0];
    const char* p = data + 1;
    uint32_t n = size - 1;
    std::wstring out;

    if (enc == 0x01 || enc == 0x02) {          // UTF-16: 01 带 BOM, 02 大端
        bool be = (enc == 0x02);
        if (enc == 0x01 && n >= 2) {
            if ((BYTE)p[0] == 0xFF && (BYTE)p[1] == 0xFE) { be = false; p += 2; n -= 2; }
            else if ((BYTE)p[0] == 0xFE && (BYTE)p[1] == 0xFF) { be = true; p += 2; n -= 2; }
        }
        out.resize(n / 2);
        for (size_t i = 0; i < out.size(); ++i) {
            BYTE a = (BYTE)p[i * 2], b = (BYTE)p[i * 2 + 1];
            out[i] = be ? (wchar_t)((a << 8) | b) : (wchar_t)((b << 8) | a);
        }
        while (!out.empty() && out.back() == L'\0') out.pop_back();
        return out;
    }

    // 单字节编码: 03 = UTF-8; 00 规范上是 ISO-8859-1, 但实际文件多为系统编码,
    // 与 ID3v1 的处理保持一致按 ANSI 解
    std::string s(p, n);
    size_t nul = s.find('\0');
    if (nul != std::string::npos) s.resize(nul);
    if (s.empty()) return L"";
    UINT cp = (enc == 0x03) ? CP_UTF8 : CP_ACP;
    int len = MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), NULL, 0);
    if (len <= 0) return L"";
    out.resize(len);
    MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), &out[0], len);
    return out;
}

std::string TrimId3Field(const char* data, int maxLen) {
    std::string s;
    s.reserve(maxLen);
    for (int i = 0; i < maxLen && data[i] && data[i] != '\0'; ++i) {
        if (data[i] != ' ' || !s.empty()) s += data[i];
    }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

}  // namespace

namespace MetadataParser {

void ParseVorbis(const char* comments, TrackTags& tags) {
    if (!comments || !*comments) return;
    while (*comments) {
        const char* eq = strchr(comments, '=');
        if (eq) {
            std::string key(comments, eq - comments);
            std::string val(eq + 1);
            if (_stricmp(key.c_str(), "ARTIST") == 0 && tags.artist.empty()) {
                tags.artist = val;
            } else if (_stricmp(key.c_str(), "TITLE") == 0 && tags.title.empty()) {
                tags.title = val;
            }
        }
        comments += strlen(comments) + 1;
    }
}

bool ParseId3v2(const char* tag, TrackTags& tags) {
    if (!tag || memcmp(tag, "ID3", 3) != 0) return false;

    BYTE version = (BYTE)tag[3];
    uint32_t size = ((uint32_t)(BYTE)tag[6] << 21) | ((uint32_t)(BYTE)tag[7] << 14)
                  | ((uint32_t)(BYTE)tag[8] << 7) | (BYTE)tag[9];
    const char* p = tag + 10;
    const char* end = p + size;

    while (p + 10 <= end) {
        if (p[0] == '\0') break;                       // 其后为填充
        char id[5] = { p[0], p[1], p[2], p[3], '\0' };
        uint32_t fsz;
        if (version >= 4)                              // v2.4: syncsafe
            fsz = ((uint32_t)(BYTE)p[4] << 21) | ((uint32_t)(BYTE)p[5] << 14)
                | ((uint32_t)(BYTE)p[6] << 7) | (BYTE)p[7];
        else                                           // v2.3: 大端
            fsz = ((uint32_t)(BYTE)p[4] << 24) | ((uint32_t)(BYTE)p[5] << 16)
                | ((uint32_t)(BYTE)p[6] << 8) | (BYTE)p[7];
        const char* data = p + 10;
        if (fsz == 0 || data + fsz > end) break;

        if (strcmp(id, "TIT2") == 0 || strcmp(id, "TPE1") == 0) {
            std::wstring text = DecodeId3Text(data, fsz);
            if (!text.empty()) {
                std::string utf8 = WideToUtf8(text);
                if (strcmp(id, "TIT2") == 0) tags.title = utf8;
                else                         tags.artist = utf8;
            }
        }
        p = data + fsz;
    }
    return true;
}

bool ParseId3v1(const char* tag, TrackTags& tags) {
    if (!tag || memcmp(tag, "TAG", 3) != 0) return false;

    std::string artist = TrimId3Field(tag + 33, 30);
    std::string title = TrimId3Field(tag + 3, 30);
    if (artist.empty() && title.empty()) return false;

    if (tags.artist.empty()) tags.artist = artist;
    if (tags.title.empty()) tags.title = title;
    return true;
}

}  // namespace MetadataParser
