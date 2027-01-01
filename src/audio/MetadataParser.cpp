// SPDX-License-Identifier: GPL-3.0-only
#include "MetadataParser.h"
#include "TextFile.h"

#include <windows.h>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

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
            } else if (_stricmp(key.c_str(), "ALBUM") == 0 && tags.album.empty()) {
                tags.album = val;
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

        if (strcmp(id, "TIT2") == 0 || strcmp(id, "TPE1") == 0 || strcmp(id, "TALB") == 0) {
            std::wstring text = DecodeId3Text(data, fsz);
            if (!text.empty()) {
                std::string utf8 = WideToUtf8(text);
                if (strcmp(id, "TIT2") == 0) tags.title = utf8;
                else if (strcmp(id, "TPE1") == 0) tags.artist = utf8;
                else tags.album = utf8;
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
    std::string album = TrimId3Field(tag + 63, 30);
    if (artist.empty() && title.empty() && album.empty()) return false;

    if (tags.artist.empty()) tags.artist = artist;
    if (tags.title.empty()) tags.title = title;
    if (tags.album.empty()) tags.album = album;
    return true;
}

namespace {

bool ReadAt(HANDLE h, unsigned long long offset, void* buf, DWORD len) {
    LARGE_INTEGER li{};
    li.QuadPart = (LONGLONG)offset;
    if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN)) return false;
    DWORD total = 0;
    while (total < len) {
        DWORD got = 0;
        if (!ReadFile(h, (BYTE*)buf + total, len - total, &got, nullptr) || got == 0)
            return false;
        total += got;
    }
    return true;
}

unsigned long long FileSizeOf(HANDLE h) {
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz)) return 0;
    return (unsigned long long)sz.QuadPart;
}

std::string TrimBytes(std::string s) {
    while (!s.empty() && (s.back() == '\0' || s.back() == ' ' || s.back() == '\r' || s.back() == '\n'))
        s.pop_back();
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t')) ++b;
    return s.substr(b);
}

// Only follow moov/[udta/]meta/ilst. Skip mdat and unrelated tracks by size.
struct Mp4Reader {
    HANDLE file;
    TrackTags* tags;
    std::vector<uint8_t>* cover;
    std::string albumArtist;
    unsigned remaining = 4096;

    static uint32_t Big32(const BYTE* p) {
        return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    }

    void Data(std::string_view key, uint64_t start, uint64_t size) {
        BYTE header[8];
        if (size <= 8 || !ReadAt(file, start, header, 8)) return;
        const auto type = Big32(header) & 0xffffff;
        start += 8;
        size -= 8;
        if (cover) {
            if (key != "covr" || size > 8 * 1024 * 1024 || size < 8) return;
            BYTE sig[8];
            if (!ReadAt(file, start, sig, 8)) return;
            const bool jpeg = type == 13 && !memcmp(sig, "\xff\xd8\xff", 3);
            const bool png = type == 14 && !memcmp(sig, "\x89PNG\r\n\x1a\n", 8);
            if (!jpeg && !png) return;
            cover->resize(size);
            if (!ReadAt(file, start, cover->data(), DWORD(size))) cover->clear();
            return;
        }
        if (size > 65536 || (type != 1 && type != 2)) return;
        std::string* field = nullptr;
        if (key == "\xa9nam") field = &tags->title;
        if (key == "\xa9" "ART") field = &tags->artist;
        if (key == "\xa9" "alb") field = &tags->album;
        if (key == "aART") field = &albumArtist;
        if (!field || !field->empty()) return;
        std::string value(size, '\0');
        if (!ReadAt(file, start, value.data(), DWORD(size))) return;
        if (type == 2) {
            if (size % 2) return;
            const bool le = size >= 2 && !memcmp(value.data(), "\xff\xfe", 2);
            std::wstring wide;
            for (size_t i = 0; i < size; i += 2) {
                auto a = BYTE(value[i]), b = BYTE(value[i + 1]);
                wchar_t ch = le ? (b << 8 | a) : (a << 8 | b);
                if (!ch) break;
                if (i || ch != 0xfeff) wide += ch;
            }
            value = WideToUtf8(wide);
        } else {
            if (value.starts_with("\xef\xbb\xbf")) value.erase(0, 3);
            if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), int(value.size()), nullptr, 0))
                return;
        }
        *field = TrimBytes(value.substr(0, value.find('\0')));
    }

    enum class Level { Root, Movie, UserData, Meta, List, Item };
    void Walk(uint64_t at, uint64_t end, Level level, std::string_view key = {}) {
        while (end - at >= 8 && remaining && (!cover || cover->empty())) {
            --remaining;
            BYTE header[16];
            if (!ReadAt(file, at, header, 8)) return;
            const std::string_view name(reinterpret_cast<char*>(header + 4), 4);
            uint64_t size = Big32(header);
            unsigned prefix = 8;
            if (size == 1) {
                if (end - at < 16 || !ReadAt(file, at + 8, header + 8, 8)) return;
                size = uint64_t(Big32(header + 8)) << 32 | Big32(header + 12);
                prefix = 16;
            } else if (!size) size = end - at;
            if (size < prefix || size > end - at) return;
            const auto body = at + prefix;
            at += size;
            if (level == Level::Root && name == "moov") Walk(body, at, Level::Movie);
            else if (level == Level::Movie && name == "udta") Walk(body, at, Level::UserData);
            else if ((level == Level::Movie || level == Level::UserData) && name == "meta" && at - body >= 4)
                Walk(body + 4, at, Level::Meta);
            else if (level == Level::Meta && name == "ilst") Walk(body, at, Level::List);
            else if (level == Level::List && (name == "covr") == (cover != nullptr))
                Walk(body, at, Level::Item, name);
            else if (level == Level::Item && name == "data") Data(key, body, at - body);
        }
    }
};

void ParseVorbisBlock(const BYTE* block, DWORD size, TrackTags& tags) {
    if (!block || size < 8) return;
    DWORD pos = 0;
    auto rd32 = [&](DWORD& out) -> bool {
        if (pos + 4 > size) return false;
        out = (DWORD)block[pos] | ((DWORD)block[pos + 1] << 8) |
              ((DWORD)block[pos + 2] << 16) | ((DWORD)block[pos + 3] << 24);
        pos += 4;
        return true;
    };
    DWORD vendorLen = 0;
    if (!rd32(vendorLen) || vendorLen > size - pos) return;
    pos += vendorLen;
    DWORD count = 0;
    if (!rd32(count)) return;
    for (DWORD i = 0; i < count; ++i) {
        DWORD len = 0;
        if (!rd32(len) || len > size - pos) return;
        std::string entry((const char*)block + pos, len);
        pos += len;
        size_t eq = entry.find('=');
        if (eq == std::string::npos) continue;
        std::string key = entry.substr(0, eq);
        std::string val = entry.substr(eq + 1);
        if (_stricmp(key.c_str(), "ARTIST") == 0 && tags.artist.empty()) tags.artist = val;
        else if (_stricmp(key.c_str(), "TITLE") == 0 && tags.title.empty()) tags.title = val;
        else if (_stricmp(key.c_str(), "ALBUM") == 0 && tags.album.empty()) tags.album = val;
    }
}

bool ParseFlacFile(HANDLE h, unsigned long long fileSize, TrackTags& tags) {
    unsigned long long off = 4;
    bool any = false;
    while (off + 4 <= fileSize) {
        BYTE hdr[4]{};
        if (!ReadAt(h, off, hdr, 4)) break;
        off += 4;
        bool last = (hdr[0] & 0x80) != 0;
        int type = hdr[0] & 0x7F;
        DWORD len = ((DWORD)hdr[1] << 16) | ((DWORD)hdr[2] << 8) | hdr[3];
        if (off + len > fileSize) break;
        if (type == 4) {  // VORBIS_COMMENT
            if (len <= 4u * 1024 * 1024) {
                std::vector<BYTE> block(len);
                if (ReadAt(h, off, block.data(), len)) {
                    ParseVorbisBlock(block.data(), len, tags);
                    any = true;
                }
            }
        }
        off += len;
        if (last) break;
    }
    return any;
}

bool ParseWavFile(HANDLE h, unsigned long long fileSize, TrackTags& tags) {
    unsigned long long off = 12;
    bool any = false;
    while (off + 8 <= fileSize) {
        BYTE ch[8]{};
        if (!ReadAt(h, off, ch, 8)) break;
        DWORD len = (DWORD)ch[4] | ((DWORD)ch[5] << 8) | ((DWORD)ch[6] << 16) | ((DWORD)ch[7] << 24);
        unsigned long long dataOff = off + 8;
        if (dataOff + len > fileSize) len = (DWORD)(fileSize - dataOff);
        if (memcmp(ch, "id3 ", 4) == 0 || memcmp(ch, "ID3 ", 4) == 0) {
            if (len > 10 && len <= 16u * 1024 * 1024) {
                std::vector<char> block(len);
                if (ReadAt(h, dataOff, block.data(), len) && memcmp(block.data(), "ID3", 3) == 0) {
                    if (ParseId3v2(block.data(), tags)) any = true;
                }
            }
        } else if (memcmp(ch, "LIST", 4) == 0 && len >= 4 && len <= 4u * 1024 * 1024) {
            std::vector<BYTE> block(len);
            if (ReadAt(h, dataOff, block.data(), len) && memcmp(block.data(), "INFO", 4) == 0) {
                DWORD pos = 4;
                while (pos + 8 <= len) {
                    const BYTE* sub = block.data() + pos;
                    DWORD slen = (DWORD)sub[4] | ((DWORD)sub[5] << 8) |
                                 ((DWORD)sub[6] << 16) | ((DWORD)sub[7] << 24);
                    pos += 8;
                    if (slen > len - pos) break;
                    std::string val = TrimBytes(std::string((const char*)block.data() + pos, slen));
                    if (!val.empty()) {
                        if (memcmp(sub, "INAM", 4) == 0 && tags.title.empty()) { tags.title = val; any = true; }
                        else if (memcmp(sub, "IART", 4) == 0 && tags.artist.empty()) { tags.artist = val; any = true; }
                        else if (memcmp(sub, "IPRD", 4) == 0 && tags.album.empty()) { tags.album = val; any = true; }
                    }
                    pos += slen + (slen & 1);
                }
            }
        }
        off = dataOff + len + (len & 1);
    }
    return any;
}

}  // namespace

std::vector<uint8_t> ReadMp4Cover(const std::wstring& path) {
    std::vector<uint8_t> bytes;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        Mp4Reader reader{h, nullptr, &bytes};
        reader.Walk(0, FileSizeOf(h), Mp4Reader::Level::Root);
        CloseHandle(h);
    }
    return bytes;
}

bool ParseFileTags(const std::wstring& path, TrackTags& tags) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    unsigned long long fileSize = FileSizeOf(h);
    BYTE head[12]{};
    bool any = false;
    if (fileSize >= 12 && ReadAt(h, 0, head, 12)) {
        if (!memcmp(head + 4, "ftyp", 4)) {
            TrackTags parsed;
            Mp4Reader reader{h, &parsed, nullptr};
            reader.Walk(0, fileSize, Mp4Reader::Level::Root);
            CloseHandle(h);
            if (parsed.artist.empty()) parsed.artist = reader.albumArtist;
            if (tags.title.empty()) tags.title = parsed.title;
            if (tags.artist.empty()) tags.artist = parsed.artist;
            if (tags.album.empty()) tags.album = parsed.album;
            return !parsed.title.empty() || !parsed.artist.empty() || !parsed.album.empty();
        }
        if (memcmp(head, "fLaC", 4) == 0) {
            any = ParseFlacFile(h, fileSize, tags);
        } else if (memcmp(head, "ID3", 3) == 0) {
            BYTE hdr[10]{};
            if (ReadAt(h, 0, hdr, 10)) {
                DWORD size = ((DWORD)(hdr[6] & 0x7F) << 21) | ((DWORD)(hdr[7] & 0x7F) << 14) |
                             ((DWORD)(hdr[8] & 0x7F) << 7) | (DWORD)(hdr[9] & 0x7F);
                if (size > 0 && size <= 16u * 1024 * 1024) {
                    std::vector<char> block(10 + (size_t)size);
                    if (ReadAt(h, 0, block.data(), (DWORD)block.size())) {
                        any = ParseId3v2(block.data(), tags);
                    }
                }
            }
        } else if (memcmp(head, "RIFF", 4) == 0 && memcmp(head + 8, "WAVE", 4) == 0) {
            any = ParseWavFile(h, fileSize, tags);
        }
    }
    // ID3v1 兜底: 仅补空字段 (MP3 末尾 128 字节)
    if (fileSize >= 128 && (tags.title.empty() || tags.artist.empty() || tags.album.empty())) {
        BYTE tail[128]{};
        if (ReadAt(h, fileSize - 128, tail, 128) && memcmp(tail, "TAG", 3) == 0) {
            if (ParseId3v1((const char*)tail, tags)) any = true;
        }
    }
    CloseHandle(h);
    return any;
}

}  // namespace MetadataParser
