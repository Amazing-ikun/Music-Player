// SPDX-License-Identifier: GPL-3.0-only
// 轻量单元测试入口: 不依赖第三方框架, 失败时返回非 0。
// 覆盖不依赖 HWND 的纯逻辑与离线音频渲染, 供架构迁移期间做行为回归。
#include "UserPlaylistStore.h"
#include "PlaylistActions.h"
#include "Settings.h"
#include "Hotkey.h"
#include "PlaylistManager.h"
#include "PlaylistOrder.h"
#include "SongImport.h"
#include "ListeningHistory.h"
#include "AnnualReport.h"
#include <ctime>
#include "PathUtil.h"
#include "AppInfo.h"
#include "Version.h"
#include "StateStore.h"
#include "TextFile.h"
#include "PlaybackController.h"
#include "SleepTimer.h"
#include "StatusBadges.h"
#include "AudioEngine.h"
#include "Decoder.h"
#include "ResourceMonitor.h"
#include "Logger.h"
#include "AudioResampler.h"
#include "MetadataParser.h"
#include "EmbeddedCover.h"
#include "ArtworkLoader.h"
#include "LoudnessCache.h"
#include "TimeFormat.h"
#include "LoudnessAnalyzer.h"
#include "TrayController.h"
#include "DurationScanService.h"
#include "DurationCache.h"
#include "Marquee.h"
#include "Theme.h"
#include "WallpaperCrop.h"
#include "WallpaperEffects.h"
#include "UiDpi.h"
#include "LyricLayout.h"
#include "LyricMatch.h"
#include "LyricOffset.h"
#include "LyricParser.h"
#include "TextFile.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <vector>
#include <windows.h>

namespace {

int g_failures = 0;
int g_checks = 0;

void Fail(const char* expr, const char* file, int line) {
    ++g_failures;
    std::printf("FAIL %s:%d  %s\n", file, line, expr);
}

void FailW(const char* expr, const char* file, int line,
           const std::wstring& actual, const std::wstring& expected) {
    ++g_failures;
    std::printf("FAIL %s:%d  %s\n", file, line, expr);
    std::printf("  actual  : %ls\n", actual.c_str());
    std::printf("  expected: %ls\n", expected.c_str());
}

#define CHECK(expr) do { ++g_checks; if (!(expr)) Fail(#expr, __FILE__, __LINE__); } while (0)
#define CHECK_W_EQ(actual, expected) do { \
    ++g_checks; \
    const std::wstring a_ = (actual); \
    const std::wstring e_ = (expected); \
    if (a_ != e_) FailW(#actual " == " #expected, __FILE__, __LINE__, a_, e_); \
} while (0)
#define CHECK_STR_CONTAINS(haystack, needle) do { \
    ++g_checks; \
    const std::string h_ = (haystack); \
    if (h_.find(needle) == std::string::npos) Fail(#haystack " contains " #needle, __FILE__, __LINE__); \
} while (0)

void TestParseColor() {
    COLORREF c = 0;
    CHECK(ParseColor(L"#FF8000", c));
    CHECK(c == RGB(255, 128, 0));
    CHECK(ParseColor(L"255,128,0", c));
    CHECK(c == RGB(255, 128, 0));
    CHECK(ParseColor(L"255 128 0", c));
    CHECK(c == RGB(255, 128, 0));
    CHECK(ParseColor(L"  #00ff00  ", c));
    CHECK(c == RGB(0, 255, 0));
    CHECK(!ParseColor(L"", c));
    CHECK(!ParseColor(L"#GGGGGG", c));
    CHECK(!ParseColor(L"256,0,0", c));
}

void TestColorToHex() {
    CHECK_W_EQ(ColorToHex(RGB(255, 128, 0)), L"#FF8000");
    CHECK_W_EQ(ColorToHex(RGB(0, 0, 0)), L"#000000");
    CHECK_W_EQ(ColorToHex(RGB(18, 52, 86)), L"#123456");
}

void TestHotkeyEncoding() {
    CHECK_W_EQ(HotkeyToString(VK_LEFT, MOD_CONTROL), L"Ctrl+Left");
    CHECK_W_EQ(HotkeyToString(VK_UP, MOD_CONTROL | MOD_ALT), L"Ctrl+Alt+Up");
    CHECK_W_EQ(HotkeyToString('A', MOD_ALT), L"Alt+A");
    CHECK_W_EQ(BindingToCode(VK_LEFT, MOD_CONTROL), L"C+Left");
    CHECK_W_EQ(BindingToCode(VK_LEFT, MOD_CONTROL | MOD_ALT), L"CA+Left");
    CHECK_W_EQ(BindingToCode('P', 0), L"P");

    int vk = 0, mod = 0;
    CHECK(CodeToBinding(L"C+Left", vk, mod));
    CHECK(vk == VK_LEFT);
    CHECK(mod == MOD_CONTROL);

    CHECK(CodeToBinding(L"CA+P", vk, mod));
    CHECK(vk == 'P');
    CHECK(mod == (MOD_CONTROL | MOD_ALT));

    CHECK(!CodeToBinding(L"Left", vk, mod));  // 无修饰键前缀
    CHECK(!CodeToBinding(L"C+", vk, mod));    // 无键名
    CHECK(!CodeToBinding(L"C+NoSuchKey", vk, mod));  // 未知键名不能崩溃

    // 名称表之外的虚拟键 (如 F1) 通过 "VK_<十进制>" 持久化, 必须能解析回来
    CHECK_W_EQ(BindingToCode(VK_F1, MOD_CONTROL), L"C+VK_112");
    CHECK(CodeToBinding(L"C+VK_112", vk, mod));
    CHECK(vk == VK_F1);
    CHECK(mod == MOD_CONTROL);
}

void TestAppInfo() {
    CHECK(APP_VERSION != nullptr);
    CHECK(CHANGELOG != nullptr);

    // 版本号只有一个来源: CMakeLists.txt 的 project(VERSION) → Version.h
    const std::string expected =
        std::to_string(APP_VERSION_MAJOR) + "." +
        std::to_string(APP_VERSION_MINOR) + "." +
        std::to_string(APP_VERSION_PATCH) + APP_VERSION_PRERELEASE;
    CHECK(std::string(APP_VERSION_STRING) == expected);
    CHECK_W_EQ(std::wstring(APP_VERSION ? APP_VERSION : L""),
               std::wstring(APP_VERSION_STRING_W));

    // About 对话框顶部的更新记录必须包含当前版本
    CHECK(std::wstring(CHANGELOG ? CHANGELOG : L"").find(
              std::wstring(L"v") + APP_VERSION_STRING_W) != std::wstring::npos);
}

void TestPathUtil() {
    CHECK_W_EQ(PathUtil::DisplayName(L"C:\\Music\\Artist - Song.mp3"), L"Artist - Song");
    CHECK_W_EQ(PathUtil::DisplayName(L"/home/user/song.FLAC"), L"song");
    CHECK_W_EQ(PathUtil::DisplayName(L"song.wav"), L"song");
    CHECK_W_EQ(PathUtil::DisplayName(L"song.ogg"), L"song.ogg");
    CHECK_W_EQ(PathUtil::DisplayName(L"C:\\dir.name\\file"), L"file");
    CHECK_W_EQ(PathUtil::DisplayName(L"noext"), L"noext");
    CHECK_W_EQ(PathUtil::DisplayName(L""), L"");

    CHECK_W_EQ(PathUtil::BaseNameNoExt(L"a.b.mp3"), L"a.b");
    CHECK_W_EQ(PathUtil::BaseNameNoExt(L"C:\\x\\y.flac"), L"y");
    CHECK_W_EQ(PathUtil::BaseNameNoExt(L"C:\\dir.with.dot\\file"), L"file");
    CHECK_W_EQ(PathUtil::BaseNameNoExt(L"noext"), L"noext");

    CHECK(PathUtil::HasExtension(L"a.mp3", L".mp3"));
    CHECK(PathUtil::HasExtension(L"a.MP3", L".mp3"));
    CHECK(PathUtil::HasExtension(L"a.mp3", L".MP3"));
    CHECK(!PathUtil::HasExtension(L"a.mp3.bak", L".mp3"));
    CHECK(!PathUtil::HasExtension(L"a", L".mp3"));
    CHECK(!PathUtil::HasExtension(L"a", L""));
}

void TestAudioExtension() {
    CHECK(PlaylistManager::IsAudioExtension(L".mp3"));
    CHECK(PlaylistManager::IsAudioExtension(L".MP3"));
    CHECK(PlaylistManager::IsAudioExtension(L".flac"));
    CHECK(PlaylistManager::IsAudioExtension(L".wav"));
    CHECK(PlaylistManager::IsAudioExtension(L".M4A"));
    CHECK(!PlaylistManager::IsAudioExtension(L".ogg"));
    CHECK(!PlaylistManager::IsAudioExtension(L"mp3"));
    CHECK(!PlaylistManager::IsAudioExtension(L""));
}

std::wstring MakeTempDir() {
    wchar_t base[MAX_PATH] = {};
    if (GetTempPathW(MAX_PATH, base) == 0) return L"";
    std::wstring dir = std::wstring(base) + L"MusicPlayerStateTest_" +
                       std::to_wstring(GetCurrentProcessId()) + L"_" +
                       std::to_wstring(GetTickCount64());
    if (!CreateDirectoryW(dir.c_str(), nullptr)) return L"";
    return dir;
}

void TouchFile(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
}

void RemoveTestDir(const std::wstring& dir) {
    const wchar_t* stateFiles[] = {
        L"playlist.mpdf", L"playcount.mpdf", L"valid_plays.mpdf", L"lastsong.mpdf",
        L"lastfolder.mpdf", L"lastview.mpdf", L"volume.mpdf"
    };
    for (const wchar_t* name : stateFiles)
        DeleteFileW((dir + L"\\" + name).c_str());
    RemoveDirectoryW(dir.c_str());
}

void TestSongImport() {
    const auto filter = AudioFormats::FileFilter();
    constexpr wchar_t expected[] = L"音频文件 (*.mp3;*.flac;*.wav;*.m4a)\0*.mp3;*.flac;*.wav;*.m4a\0所有文件 (*.*)\0*.*\0";
    CHECK(filter == std::wstring(expected, sizeof(expected) / sizeof(wchar_t) - 1));
    SongPaths paths{L"C:\\A.mp3"};
    SongImport rejected(paths);
    rejected.Append(L"C:\\未支持.OPUS");
    rejected.Append(L"C:\\dir.mp3\\noextension");
    CHECK(rejected.unsupported == 2 && rejected.added == 0 && paths.size() == 1);
    CHECK(rejected.Summary().find(L"未支持.OPUS") != std::wstring::npos);
    SongImport mixed(paths);
    mixed.Append(L"C:\\a.MP3");
    mixed.Append(L"C:\\B.flac");
    mixed.Append(L"C:\\b.FLAC");
    mixed.Append(L"C:\\C.opus");
    CHECK(mixed.added == 1 && mixed.duplicates == 2 && mixed.unsupported == 1);
    CHECK(paths.size() == 2 && paths.back() == L"C:\\B.flac");
    CHECK(!mixed.Summary().empty());
    SongImport repeated(paths);
    repeated.Append(paths.front());
    CHECK(repeated.duplicates == 1 && !repeated.Summary().empty());
    SongImport clean(paths);
    clean.Append(L"C:\\D.Wav");
    CHECK(clean.added == 1 && clean.Summary().empty());

    const auto dir = MakeTempDir();
    CHECK(!dir.empty());
    if (dir.empty()) return;
    const auto wav = dir + L"\\测试.WAV";
    const auto m4a = dir + L"\\测试.m4a";
    const auto opus = dir + L"\\测试.opus";
    TouchFile(opus);
    PlaylistManager list;
    list.ScanFolder(dir);
    CHECK(list.IsEmpty());
    TouchFile(m4a);
    list.ScanFolder(dir);
    CHECK(list.GetCount() == 1 && list.GetSong(0).title == L"测试");
    DeleteFileW(m4a.c_str());
    TouchFile(wav);
    list.ScanFolder(dir);
    CHECK(list.GetCount() == 1 && list.GetSong(0).title == L"测试");
    DeleteFileW(wav.c_str());
    DeleteFileW(opus.c_str());
    RemoveDirectoryW(dir.c_str());
}

void TestStateStore() {
    std::wstring dir = MakeTempDir();
    CHECK(!dir.empty());
    if (dir.empty()) return;

    std::wstring f1 = dir + L"\\歌曲一.mp3";
    std::wstring f2 = dir + L"\\song2.flac";
    TouchFile(f1);
    TouchFile(f2);
    StateStore store(dir);

    CHECK(store.LoadPlaylist().empty());
    store.SavePlaylist({ f1, f2 });
    auto playlist = store.LoadPlaylist();
    CHECK(playlist.size() == 2);
    CHECK(std::find(playlist.begin(), playlist.end(), f1) != playlist.end());
    CHECK(std::find(playlist.begin(), playlist.end(), f2) != playlist.end());

    // 空歌单不覆盖旧文件 (保持旧行为)
    store.SavePlaylist({});
    CHECK(store.LoadPlaylist().size() == 2);

    // 已不存在的文件在读取时被过滤
    store.SavePlaylist({ f1, dir + L"\\missing.mp3" });
    CHECK(store.LoadPlaylist().size() == 1);

    std::map<std::wstring, int> counts{ { f1, 3 }, { f2, 1 } };
    store.SavePlayCount(counts);
    auto loadedCounts = store.LoadPlayCount();
    CHECK(loadedCounts.size() == 2);
    CHECK(loadedCounts[f1] == 3);
    CHECK(loadedCounts[f2] == 1);

    PlaybackProgress progress;
    progress.index = 1;
    progress.position = 12.345;
    CHECK(store.LoadView() == 0);
    store.SaveView(12345678901ULL);
    CHECK(store.LoadView()==12345678901ULL);
    CHECK(WriteTextUtf8(dir+L"\\lastsong.mpdf",L"0\n1.25\n"+f2+L"\n"));
    CHECK(store.LoadProgress() && store.LoadProgress()->origin==0);
    progress.origin = 88;
    progress.path = f2;
    store.SaveProgress(progress);
    auto loadedProgress = store.LoadProgress();
    CHECK(loadedProgress.has_value());
    if (loadedProgress) {
        CHECK(loadedProgress->index == 1);
        CHECK(loadedProgress->origin == 88);
        CHECK(std::fabs(loadedProgress->position - 12.345) < 0.001);
        CHECK_W_EQ(loadedProgress->path, f2);
    }

    // 无效进度不覆盖已有数据
    store.SaveProgress(PlaybackProgress{ -1, 0.0, L"" });
    auto stillThere = store.LoadProgress();
    CHECK(stillThere.has_value());
    if (stillThere) CHECK(stillThere->index == 1);

    store.SaveLastFolder(L"C:\\Music\\中文");
    auto folder = store.LoadLastFolder();
    CHECK(folder.has_value());
    if (folder) CHECK_W_EQ(*folder, L"C:\\Music\\中文");

    store.SaveVolume(80);
    CHECK(store.LoadVolume(50) == 80);
    store.SaveVolume(0);
    CHECK(store.LoadVolume(50) == 0);
    store.SaveVolume(150);
    CHECK(store.LoadVolume(50) == 100);

    WriteTextUtf8(dir + L"\\volume.mpdf", L"abc");
    CHECK(store.LoadVolume(50) == 0);   // 与旧 atoi 行为一致
    WriteTextUtf8(dir + L"\\volume.mpdf", L"999");
    CHECK(store.LoadVolume(50) == 50);
    DeleteFileW((dir + L"\\volume.mpdf").c_str());
    CHECK(store.LoadVolume(50) == 50);

    DeleteFileW(f1.c_str());
    DeleteFileW(f2.c_str());
    RemoveTestDir(dir);
}

std::vector<char> MakeId3Frame(const char* id, const std::vector<char>& payload) {
    std::vector<char> frame;
    frame.insert(frame.end(), id, id + 4);
    uint32_t size = (uint32_t)payload.size();
    frame.push_back((char)((size >> 24) & 0xFF));
    frame.push_back((char)((size >> 16) & 0xFF));
    frame.push_back((char)((size >> 8) & 0xFF));
    frame.push_back((char)(size & 0xFF));
    frame.push_back(0);   // flags
    frame.push_back(0);
    frame.insert(frame.end(), payload.begin(), payload.end());
    return frame;
}

std::vector<char> MakeId3v2Tag(uint8_t version,
                               const std::vector<std::vector<char>>& frames) {
    std::vector<char> body;
    for (const auto& frame : frames)
        body.insert(body.end(), frame.begin(), frame.end());

    std::vector<char> tag = { 'I', 'D', '3', (char)version, 0, 0 };
    uint32_t size = (uint32_t)body.size();
    tag.push_back((char)((size >> 21) & 0x7F));
    tag.push_back((char)((size >> 14) & 0x7F));
    tag.push_back((char)((size >> 7) & 0x7F));
    tag.push_back((char)(size & 0x7F));
    tag.insert(tag.end(), body.begin(), body.end());
    return tag;
}

void TestMetadataParser() {
    // Vorbis comments: KEY=VALUE，以 '\0' 分隔，双 '\0' 结束
    const char vorbis[] = "ARTIST=Artist\0TITLE=Song\0\0";
    MetadataParser::TrackTags t;
    MetadataParser::ParseVorbis(vorbis, t);
    CHECK(t.artist == "Artist");
    CHECK(t.title == "Song");

    // Vorbis 不应覆盖已有字段
    t.artist = "Keep";
    MetadataParser::ParseVorbis(vorbis, t);
    CHECK(t.artist == "Keep");

    // ID3v2.3 UTF-8 帧
    std::vector<char> utf8Title = { 0x03, 'S', 'o', 'n', 'g' };
    std::vector<char> utf8Artist = { 0x03, 'A', 'r', 't', 'i', 's', 't' };
    auto id3v23 = MakeId3v2Tag(3, {
        MakeId3Frame("TIT2", utf8Title),
        MakeId3Frame("TPE1", utf8Artist),
    });
    MetadataParser::TrackTags t2;
    CHECK(MetadataParser::ParseId3v2(id3v23.data(), t2));
    CHECK(t2.title == "Song");
    CHECK(t2.artist == "Artist");

    // ID3v2.4 UTF-16LE (带 BOM)
    std::vector<char> utf16Title = {
        0x01, (char)0xFF, (char)0xFE,
        'S', 0, 'o', 0, 'n', 0, 'g', 0
    };
    auto id3v24 = MakeId3v2Tag(4, { MakeId3Frame("TIT2", utf16Title) });
    MetadataParser::TrackTags t3;
    CHECK(MetadataParser::ParseId3v2(id3v24.data(), t3));
    CHECK(t3.title == "Song");

    // ID3v2.3 UTF-16BE (无 BOM, 编码 0x02)
    std::vector<char> utf16beTitle = {
        0x02, 0, 'S', 0, 'o', 0, 'n', 0, 'g'
    };
    auto id3v23be = MakeId3v2Tag(3, { MakeId3Frame("TIT2", utf16beTitle) });
    MetadataParser::TrackTags t4;
    CHECK(MetadataParser::ParseId3v2(id3v23be.data(), t4));
    CHECK(t4.title == "Song");

    // 无效头
    char bad[10] = { 'X', 'X', 'X', 3, 0, 0, 0, 0, 0, 0 };
    CHECK(!MetadataParser::ParseId3v2(bad, t4));

    // ID3v1: TAG + 标题(30) + 歌手(30)
    std::vector<char> id3v1(128, ' ');
    memcpy(id3v1.data(), "TAG", 3);
    memcpy(id3v1.data() + 3, "Song", 4);
    memcpy(id3v1.data() + 33, "Artist", 6);
    MetadataParser::TrackTags t5;
    CHECK(MetadataParser::ParseId3v1(id3v1.data(), t5));
    CHECK(t5.title == "Song");
    CHECK(t5.artist == "Artist");

    // ID3v1 只填空字段, 不覆盖已有标签
    t5.artist = "Keep";
    t5.title.clear();
    CHECK(MetadataParser::ParseId3v1(id3v1.data(), t5));
    CHECK(t5.artist == "Keep");
    CHECK(t5.title == "Song");

    // 无效 ID3v1
    char notTag[4] = { 'X', 'X', 'X', 0 };
    CHECK(!MetadataParser::ParseId3v1(notTag, t5));

    // 专辑字段: Vorbis / ID3v2(TALB) / ID3v1
    const char vorbisAlbum[] = "ARTIST=A\0TITLE=T\0ALBUM=Album Name\0\0";
    MetadataParser::TrackTags ta;
    MetadataParser::ParseVorbis(vorbisAlbum, ta);
    CHECK(ta.album == "Album Name");
    std::vector<char> utf8Album = { 0x03, 'A', 'l', 'b', 'u', 'm' };
    auto id3Album = MakeId3v2Tag(3, { MakeId3Frame("TALB", utf8Album) });
    MetadataParser::TrackTags tb;
    CHECK(MetadataParser::ParseId3v2(id3Album.data(), tb));
    CHECK(tb.album == "Album");
    std::vector<char> id3v1Album(128, ' ');
    memcpy(id3v1Album.data(), "TAG", 3);
    memcpy(id3v1Album.data() + 3, "Song", 4);
    memcpy(id3v1Album.data() + 33, "Artist", 6);
    memcpy(id3v1Album.data() + 63, "Record", 6);
    MetadataParser::TrackTags tc;
    CHECK(MetadataParser::ParseId3v1(id3v1Album.data(), tc));
    CHECK(tc.album == "Record");

    // 直接读文件: ID3v2、扩展名错误的 FLAC、WAV(INFO)
    std::wstring dir = MakeTempDir();
    CHECK(!dir.empty());
    if (!dir.empty()) {
        auto writeBytes = [&](const std::wstring& path, const std::vector<unsigned char>& bytes) {
            std::string raw(bytes.begin(), bytes.end());
            CHECK(WriteAtomicFile(path, raw));
        };
        auto utf8Frame = [](const char* id, const char* text) {
            std::vector<char> data = { 0x03 };
            data.insert(data.end(), text, text + strlen(text));
            return MakeId3Frame(id, data);
        };
        auto id3 = MakeId3v2Tag(3, {
            utf8Frame("TIT2", "File Title"),
            utf8Frame("TPE1", "File Artist"),
            utf8Frame("TALB", "File Album"),
        });
        std::wstring id3Path = dir + L"\\id3.mp3";
        writeBytes(id3Path, std::vector<unsigned char>(id3.begin(), id3.end()));
        MetadataParser::TrackTags ft;
        CHECK(MetadataParser::ParseFileTags(id3Path, ft));
        CHECK(ft.title == "File Title");
        CHECK(ft.artist == "File Artist");
        CHECK(ft.album == "File Album");

        // FLAC 伪装成 .mp3 扩展名, 仍应按文件头识别
        std::vector<unsigned char> flac;
        const unsigned char sig[] = { 'f','L','a','C' };
        flac.insert(flac.end(), sig, sig + 4);
        flac.insert(flac.end(), { 0x00, 0x00, 0x00, 0x22 });
        flac.insert(flac.end(), 34, 0);
        std::vector<unsigned char> vc;
        auto put32 = [&](std::vector<unsigned char>& v, uint32_t x) {
            v.push_back((unsigned char)(x & 0xFF));
            v.push_back((unsigned char)((x >> 8) & 0xFF));
            v.push_back((unsigned char)((x >> 16) & 0xFF));
            v.push_back((unsigned char)((x >> 24) & 0xFF));
        };
        put32(vc, 0);
        put32(vc, 3);
        const char* entries[] = { "ARTIST=Flac Artist", "TITLE=Flac Title", "ALBUM=Flac Album" };
        for (const char* e : entries) {
            put32(vc, (uint32_t)strlen(e));
            vc.insert(vc.end(), e, e + strlen(e));
        }
        flac.push_back((unsigned char)(0x80 | 4));
        flac.push_back((unsigned char)((vc.size() >> 16) & 0xFF));
        flac.push_back((unsigned char)((vc.size() >> 8) & 0xFF));
        flac.push_back((unsigned char)(vc.size() & 0xFF));
        flac.insert(flac.end(), vc.begin(), vc.end());
        std::wstring flacPath = dir + L"\\fake.mp3";
        writeBytes(flacPath, flac);
        MetadataParser::TrackTags ff;
        CHECK(MetadataParser::ParseFileTags(flacPath, ff));
        CHECK(ff.title == "Flac Title");
        CHECK(ff.artist == "Flac Artist");
        CHECK(ff.album == "Flac Album");

        // WAV: LIST/INFO 子块
        std::vector<unsigned char> wav = { 'R','I','F','F', 0,0,0,0, 'W','A','V','E' };
        std::vector<unsigned char> info = { 'I','N','F','O' };
        auto addInfo = [&](const char* id, const char* val) {
            info.insert(info.end(), id, id + 4);
            uint32_t len = (uint32_t)strlen(val) + 1;
            put32(info, len);
            info.insert(info.end(), val, val + strlen(val));
            info.push_back(0);
            if (len & 1) info.push_back(0);
        };
        addInfo("INAM", "Wav Title");
        addInfo("IART", "Wav Artist");
        addInfo("IPRD", "Wav Album");
        wav.insert(wav.end(), { 'L','I','S','T' });
        put32(wav, (uint32_t)info.size());
        wav.insert(wav.end(), info.begin(), info.end());
        std::wstring wavPath = dir + L"\\info.wav";
        writeBytes(wavPath, wav);
        MetadataParser::TrackTags fw;
        CHECK(MetadataParser::ParseFileTags(wavPath, fw));
        CHECK(fw.title == "Wav Title");
        CHECK(fw.artist == "Wav Artist");
        CHECK(fw.album == "Wav Album");

        DeleteFileW(id3Path.c_str());
        DeleteFileW(flacPath.c_str());
        DeleteFileW(wavPath.c_str());
        RemoveDirectoryW(dir.c_str());
    }
}

void TestThemePalette() {
    Theme::Prefs light;
    Theme::Palette pl = Theme::Build(light, true /* 系统深色但显式浅色 */, false);
    CHECK(!pl.dark);
    CHECK(pl.accent == RGB(0, 127, 119));   // 默认强调色: 青绿
    CHECK(pl.windowBg == RGB(255, 255, 255));
    CHECK(pl.accentText == RGB(255, 255, 255));

    Theme::Prefs dark;
    dark.mode = 1;
    Theme::Palette pd = Theme::Build(dark, false, false);
    CHECK(pd.dark);
    CHECK(pd.windowBg == RGB(18, 20, 26));
    CHECK(pd.text != pd.windowBg);

    Theme::Prefs sys;
    sys.mode = 2;
    CHECK(!Theme::Build(sys, 0, false).dark);
    CHECK(Theme::Build(sys, 1, false).dark);

    CHECK(Theme::PresetColor(0) == RGB(7, 90, 255));
    CHECK(Theme::PresetColor(1) == RGB(0, 127, 119));
    CHECK(Theme::PresetColor(2) == RGB(119, 85, 200));
    CHECK(Theme::PresetColor(3) == RGB(166, 90, 18));
    Theme::Prefs customLight;
    customLight.accentPreset = 4;
    customLight.accentCustom = RGB(250, 250, 250);
    Theme::Palette pc = Theme::Build(customLight, 0, false);
    CHECK(pc.accent == Theme::AdjustAccent(RGB(250, 250, 250), false));
    CHECK(pc.accentText != RGB(255, 255, 255));
    Theme::Prefs customDark;
    customDark.mode = 1;
    customDark.accentPreset = 4;
    customDark.accentCustom = RGB(4, 4, 4);
    Theme::Palette pcd = Theme::Build(customDark, 0, false);
    CHECK(pcd.accent != RGB(4, 4, 4));
    CHECK(pcd.accentText == Theme::ContrastText(pcd.accent));

    Theme::Palette ph = Theme::Build(light, 0, true);
    CHECK(ph.highContrast);
    auto wallpaper = pc;
    wallpaper.barText = RGB(255, 255, 255);
    const auto hint = Theme::VolumeHintColors(wallpaper, false);
    CHECK(hint.background == pc.barBg && hint.text != wallpaper.barText);
    for (const auto& palette : {wallpaper, pd}) {
        for (bool record : {false, true}) {
            auto colors = Theme::VolumeHintColors(palette, record);
            double a = Theme::Luminance(colors.background), b = Theme::Luminance(colors.text);
            CHECK((std::max(a,b) + 0.05) / (std::min(a,b) + 0.05) >= 4.5);
        }
    }
    CHECK(Theme::VolumeHintColors(ph, false).text == GetSysColor(COLOR_INFOTEXT));
    CHECK(Theme::VolumeHintColors(ph, true).background == GetSysColor(COLOR_INFOBK));
    CHECK(ph.windowBg == GetSysColor(COLOR_WINDOW));
    CHECK(ph.text == GetSysColor(COLOR_WINDOWTEXT));
    CHECK(ph.accent == GetSysColor(COLOR_HIGHLIGHT));
}

void TestWallpaperOutline() {
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bitmap = CreateBitmap(96, 40, 1, 32, nullptr);
    CHECK(dc && bitmap);
    if (dc && bitmap) {
        auto old = SelectObject(dc, bitmap);
        RECT rect{0,0,96,40};
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255,255,255));
        for (int style : {0, 1, 2}) {
            SetDCBrushColor(dc, RGB(128,128,128));
            FillRect(dc, &rect, (HBRUSH)GetStockObject(DC_BRUSH));
            Theme::DrawLabel(style, dc, L"Music", -1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            CHECK(GetTextColor(dc) == RGB(255,255,255));
            int dark = 0, bright = 0, shaded = 0;
            for (int y = 0; y < 40; ++y) {
                for (int x = 0; x < 96; ++x) {
                    BYTE value = GetGValue(GetPixel(dc, x, y));
                    dark += value < 64;
                    shaded += value < 126;
                    bright += value > 224;
                }
            }
            CHECK(bright > 0);
            if (style == 2) CHECK(shaded > 0);
            else CHECK((dark > 0) == (style == 1));
        }
        SelectObject(dc, old);
    }
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);
}

void TestWallpaperEffects() {
    constexpr COLORREF black = RGB(0,0,0), white = RGB(255,255,255);
    const BYTE source[] = {0,0,0,255, 0,0,0,255};
    BYTE out[8]{};
    auto render = [&](int visibility) {
        Wallpaper::Composite(source, out, 1, 2, 1, visibility, false, white, white);
    };
    render(0);
    CHECK(out[0] == 255 && out[4] == 255);
    render(80);
    CHECK(out[0] == 158 && out[4] == 212);
    render(90);
    CHECK(out[0] == 79 && out[4] == 106);
    Wallpaper::Composite(source, out, 1, 2, 1, 100, false, white, white, 0);
    CHECK(out[0] == 0 && out[4] == 255);
    Wallpaper::Composite(source, out, 1, 2, 1, 0, false, white, white, 100);
    CHECK(out[0] == 255 && out[4] == 0);
    for (int page : {0,100}) {
        BYTE pattern[8*8*4]{};
        pattern[4*8] = pattern[4*8*6] = 255;
        Wallpaper::BlurRegions(pattern, 8, 8, 4, page, 100-page);
        CHECK((pattern[4*8] == 255) == (page == 0));
        CHECK((pattern[4*8*6] == 255) == (page != 0));
    }
    render(100);
    CHECK(std::equal(out, out + 8, source));
    BYTE preview[] = {255,255,255,255, 3,20,91,255};
    Wallpaper::Composite(preview, preview, 1, 2, 1, 100, true, black, black);
    CHECK(preview[0] == 255 && preview[4] == 3 && preview[5] == 20 && preview[6] == 91);
    Theme::Prefs prefs;
    auto pick = [&](int y) {
        return Wallpaper::ChooseForeground(preview, 1, {0,y,1,y+1}, prefs);
    };
    CHECK(pick(0) == white && pick(1) == white);
    prefs.wallpaperForeground = 4;
    CHECK(pick(0) == black && pick(1) == white);
    // Dark title and pale artist on the same row need opposite foregrounds.
    const BYTE row[] = {80,35,10,255, 100,45,18,255, 255,245,210,255, 252,244,201,255};
    CHECK(Wallpaper::ChooseForeground(row, 4, {0,0,2,1}, prefs) == white);
    CHECK(Wallpaper::ChooseForeground(row, 4, {2,0,4,1}, prefs) == black);
    prefs.wallpaperForeground = 1;
    CHECK(pick(1) == black);
    prefs.wallpaperForeground = 2;
    CHECK(pick(0) == white);
    prefs.wallpaperForeground = 3;
    prefs.wallpaperColor = RGB(1,2,3);
    CHECK(pick(0) == prefs.wallpaperColor && pick(1) == prefs.wallpaperColor);
}

void TestThemeSettings() {
    std::wstring dir = MakeTempDir();
    CHECK(!dir.empty());
    if (dir.empty()) return;
    std::wstring file = dir + L"\\settings.mpdf";
    Settings s;
    CHECK(s.sharedPlayback == Settings::SharedPlayback::Allow);
    s.sharedPlayback = Settings::SharedPlayback::Mute;
    using Policy = Settings::SharedPlayback;
    s.appRules[L"D:\\游戏\\Game.exe"] = Policy::Allow;
    s.appRules[L"C:\\Browser.exe"] = Policy::Pause;
    s.settingsPage = 3;
    CHECK(!s.smartShuffle);
    s.smartShuffle = true;
    s.themeMode = 2;
    s.accentPreset = 4;
    s.accentCustom = RGB(12, 34, 56);
    s.wallpaperEnabled = true;
    s.wallpaperFile = L"wallpaper_0123456789ab.png";
    s.wallpaperVisible = 77;
    s.barVisible = 97;
    s.barBlur = 56;
    s.wallpaperTextStyle = 2;
    s.wallpaperForeground = 3;
    s.wallpaperColor = RGB(12, 65, 240);
    s.wallpaperBlur = 33;
    s.wallpaperBar = true;
    s.wallpaperZoomPermille = 2500;
    s.wallpaperCenterXPpm = 750000;
    s.wallpaperCenterYPpm = 123456;
    CHECK(s.Save(file));
    Settings loaded;
    loaded.Load(file);
    CHECK(loaded.sharedPlayback == Settings::SharedPlayback::Mute);
    CHECK(loaded.settingsPage == 3);
    CHECK(loaded.smartShuffle);
    CHECK(loaded.ResolvePlayback(L"d:\\游戏\\GAME.exe") == Policy::Allow);
    CHECK(loaded.ResolvePlayback(L"C:\\Browser.exe") == Policy::Pause);
    CHECK(loaded.ResolvePlayback(L"D:\\Browser.exe") == Policy::Mute);
    CHECK(Settings::Combine(Policy::Mute, Policy::Pause) == Policy::Pause);
    CHECK(Settings::Combine(Policy::Allow, Policy::Mute) == Policy::Mute);
    CHECK(Settings::Combine(Policy::Pause, Policy::Allow) == Policy::Pause);
    CHECK(loaded.themeMode == 2);
    CHECK(loaded.accentPreset == 4);
    CHECK(loaded.accentCustom == RGB(12, 34, 56));
    CHECK(loaded.wallpaperEnabled);
    CHECK_W_EQ(loaded.wallpaperFile, L"wallpaper_0123456789ab.png");
    CHECK(loaded.wallpaperVisible == 77);
    CHECK(loaded.barVisible == 97 && loaded.barBlur == 56 && loaded.wallpaperTextStyle == 2);
    CHECK(loaded.wallpaperForeground == 3 && loaded.wallpaperColor == s.wallpaperColor);
    CHECK(loaded.wallpaperBlur == 33);
    CHECK(loaded.wallpaperBar);
    CHECK(loaded.wallpaperZoomPermille == 2500);
    CHECK(loaded.wallpaperCenterXPpm == 750000);
    CHECK(loaded.wallpaperCenterYPpm == 123456);

    CHECK(WriteTextUtf8(file, L"wallpaper_visible=100\n"));
    Settings migrated;
    migrated.Load(file);
    CHECK(migrated.wallpaperVisible == 80 && migrated.wallpaperForeground == 2);
    CHECK(migrated.barVisible == 80 && migrated.wallpaperTextStyle == 1);
    CHECK(migrated.Save(file));
    Settings reread;
    reread.Load(file);
    CHECK(reread.wallpaperVisible == 80);
    CHECK(WriteTextUtf8(file, L"wallpaper_visible=100\nwallpaper_visibility_version=2\n"));
    reread.Load(file);
    CHECK(reread.wallpaperVisible == 100);

    // 旧配置默认居中铺满，可见度按 80% 比例迁移。
    CHECK(WriteTextUtf8(file,
        L"theme_mode=1\naccent_preset=2\nwallpaper_enabled=1\n"
        L"wallpaper_file=wallpaper_0123456789ab.png\nwallpaper_visible=66\n"));
    Settings legacyWallpaper;
    legacyWallpaper.Load(file);
    CHECK(legacyWallpaper.themeMode == 1);
    CHECK(legacyWallpaper.accentPreset == 2);
    CHECK(legacyWallpaper.wallpaperVisible == 53);
    CHECK(legacyWallpaper.wallpaperZoomPermille == 1000);
    CHECK(legacyWallpaper.wallpaperCenterXPpm == 500000);
    CHECK(legacyWallpaper.wallpaperCenterYPpm == 500000);

    // 取景字段缺项/非法/溢出/尾随字符/越界: 整组回退默认, 其他设置保留
    const wchar_t* badCropCases[] = {
        L"wallpaper_zoom_permille=1500\nwallpaper_center_x_ppm=600000\n",
        L"wallpaper_zoom_permille=1500abc\nwallpaper_center_x_ppm=600000\nwallpaper_center_y_ppm=400000\n",
        L"wallpaper_zoom_permille=999999999999999\nwallpaper_center_x_ppm=600000\nwallpaper_center_y_ppm=400000\n",
        L"wallpaper_zoom_permille=5001\nwallpaper_center_x_ppm=600000\nwallpaper_center_y_ppm=400000\n",
        L"wallpaper_zoom_permille=1500\nwallpaper_center_x_ppm=-1\nwallpaper_center_y_ppm=400000\n",
        L"wallpaper_zoom_permille=1500\nwallpaper_center_x_ppm=600000\nwallpaper_center_y_ppm=1000001\n",
        L"wallpaper_zoom_permille=1500\nwallpaper_center_x_ppm=600000\nwallpaper_center_y_ppm=400000x\n",
    };
    for (const wchar_t* cropText : badCropCases) {
        CHECK(WriteTextUtf8(file, std::wstring(L"theme_mode=1\naccent_preset=2\n") + cropText));
        Settings badCrop;
        badCrop.Load(file);
        CHECK(badCrop.themeMode == 1);
        CHECK(badCrop.accentPreset == 2);
        CHECK(badCrop.wallpaperZoomPermille == 1000);
        CHECK(badCrop.wallpaperCenterXPpm == 500000);
        CHECK(badCrop.wallpaperCenterYPpm == 500000);
    }

    // 超过旧固定 4096 字节缓冲的配置文件也能完整读取
    {
        std::wstring big;
        for (int i = 0; i < 700; ++i) big += L"hk_key" + std::to_wstring(i) + L"=1\n";
        big += L"wallpaper_zoom_permille=1750\nwallpaper_center_x_ppm=250000\n"
               L"wallpaper_center_y_ppm=750000\nwallpaper_visible=55\n";
        CHECK(WriteTextUtf8(file, big));
        Settings bigLoaded;
        bigLoaded.Load(file);
        CHECK(bigLoaded.wallpaperZoomPermille == 1750);
        CHECK(bigLoaded.wallpaperCenterXPpm == 250000);
        CHECK(bigLoaded.wallpaperCenterYPpm == 750000);
        CHECK(bigLoaded.wallpaperVisible == 44);
    }

    // 不可写路径返回失败
    Settings saveFail;
    CHECK(!saveFail.Save(dir + L"\\no_such_subdir\\settings.mpdf"));
    // 目标只读时原子替换失败且不报告成功
    CHECK(saveFail.Save(file));
    SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_READONLY);
    CHECK(!saveFail.Save(file));
    SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_NORMAL);

    CHECK(WriteTextUtf8(file,
        L"theme_mode=9\naccent_preset=8\nwallpaper_visible=999\nwallpaper_blur=-4\n"
        L"wallpaper_file=..\\evil.png\n"));
    Settings bad;
    bad.Load(file);
    CHECK(bad.themeMode == 0);
    CHECK(bad.accentPreset == 1);
    CHECK(bad.wallpaperVisible == 80);
    CHECK(bad.wallpaperBlur == 0);
    CHECK(bad.wallpaperFile.empty());

    // 旧版本 settings 没有 accent_scheme_version: accent_preset=0 视为旧默认蓝 -> 迁移到青绿
    CHECK(WriteTextUtf8(file, L"accent_preset=0\n"));
    Settings legacy;
    legacy.Load(file);
    CHECK(legacy.accentPreset == 1);
    // 新版本显式保存蔚蓝(0) 时会写入版本号, 重新加载保持蔚蓝
    Settings blue;
    blue.accentPreset = 0;
    blue.Save(file);
    Settings blueLoaded;
    blueLoaded.Load(file);
    CHECK(blueLoaded.accentPreset == 0);

    DeleteFileW(file.c_str());
    RemoveDirectoryW(dir.c_str());
}

void TestTrayTip() {
    CHECK_W_EQ(BuildTrayTip(TrayNowPlaying{}), L"本地音乐播放器");

    TrayNowPlaying info;
    info.loaded = true;
    info.playing = true;
    info.name = L"Artist - Song";
    CHECK_W_EQ(BuildTrayTip(info), L"正在播放: Artist - Song");

    info.playing = false;
    CHECK_W_EQ(BuildTrayTip(info), L"已暂停: Artist - Song");

    info.name.clear();
    CHECK_W_EQ(BuildTrayTip(info), L"本地音乐播放器");

    TrayNowPlaying notLoaded;
    notLoaded.name = L"Song";
    CHECK_W_EQ(BuildTrayTip(notLoaded), L"本地音乐播放器");
}

void TestTimeFormat() {
    CHECK_W_EQ(FormatTime(0.0), L"00:00");
    CHECK_W_EQ(FormatTime(65.9), L"01:05");
    CHECK_W_EQ(FormatTime(3661.0), L"1:01:01");
    CHECK_W_EQ(FormatTime(-5.0), L"00:00");
    CHECK_W_EQ(FormatDuration(0.0), L"--:--");
    CHECK_W_EQ(FormatDuration(-1.0), L"--:--");
    CHECK_W_EQ(FormatDuration(65.0), L"01:05");
}

void TestLoudnessCache() {
    std::wstring dir = MakeTempDir();
    CHECK(!dir.empty());
    if (dir.empty()) return;
    std::wstring file = dir + L"\\loudness.mpdf";

    LoudnessCache cache(file);
    double lufs = 0.0;
    CHECK(!cache.Get(L"C:\\a.mp3", 100, 1, 2, lufs));

    cache.Put(L"C:\\a.mp3", -13.5, 100, 1, 2);
    CHECK(cache.Size() == 1);
    CHECK(cache.Get(L"C:\\a.mp3", 100, 1, 2, lufs));
    CHECK(std::fabs(lufs + 13.5) < 0.01);

    // 大小/时间任一变化都不命中
    CHECK(!cache.Get(L"C:\\a.mp3", 101, 1, 2, lufs));
    CHECK(!cache.Get(L"C:\\a.mp3", 100, 2, 2, lufs));
    CHECK(!cache.Get(L"C:\\a.mp3", 100, 1, 3, lufs));

    // 重新从磁盘加载
    LoudnessCache reloaded(file);
    CHECK(reloaded.Load());
    CHECK(reloaded.Get(L"C:\\a.mp3", 100, 1, 2, lufs));
    CHECK(std::fabs(lufs + 13.5) < 0.01);

    // 中文路径
    const std::wstring unicodePath = L"C:\\音乐\\歌曲.flac";
    cache.Put(unicodePath, -20.25, 999, 5, 6);
    LoudnessCache unicodeCache(file);
    CHECK(unicodeCache.Load());
    CHECK(unicodeCache.Get(unicodePath, 999, 5, 6, lufs));
    CHECK(std::fabs(lufs + 20.25) < 0.01);

    // 兼容旧格式
    WriteTextUtf8(file, L"-14.50\t123\t111\t222\tC:\\legacy.mp3\n");
    LoudnessCache legacy(file);
    CHECK(legacy.Load());
    CHECK(legacy.Get(L"C:\\legacy.mp3", 123, 111, 222, lufs));
    CHECK(std::fabs(lufs + 14.5) < 0.01);

    DeleteFileW(file.c_str());
    RemoveDirectoryW(dir.c_str());
}

void TestLoudnessAnalyzer() {
    // 增益: 目标 -14 LUFS, 抬升方向封顶 1.0
    CHECK(std::fabs(LoudnessAnalyzer::ComputeGain(-14.0) - 1.0f) < 1e-6);
    CHECK(std::fabs(LoudnessAnalyzer::ComputeGain(0.0) - 0.199526f) < 1e-4);
    CHECK(LoudnessAnalyzer::ComputeGain(-60.0) >= LoudnessAnalyzer::ComputeGain(0.0));
    CHECK(LoudnessAnalyzer::ComputeGain(-60.0) <= 1.0f);

    // 静音 → -70 LUFS
    {
        LoudnessAnalyzer a;
        a.Reset(44100, 1);
        std::vector<float> zeros(44100, 0.0f);
        a.AddFrames(zeros.data(), (int)zeros.size());
        CHECK(a.Result() <= -69.99);
    }

    const int fs = 44100;
    const int seconds = 5;
    std::vector<float> sine((size_t)fs * seconds);
    for (size_t i = 0; i < sine.size(); i++)
        sine[i] = (float)(0.5 * std::sin(2.0 * 3.14159265358979323846 * 1000.0 * i / fs));

    LoudnessAnalyzer single;
    single.Reset(fs, 1);
    single.AddFrames(sine.data(), (int)sine.size());
    double singleLufs = single.Result();
    CHECK(singleLufs > -70.0);
    CHECK(singleLufs < 0.0);

    // 分块输入与一次性输入结果一致
    LoudnessAnalyzer chunked;
    chunked.Reset(fs, 1);
    for (size_t pos = 0; pos < sine.size(); pos += 1000) {
        int n = (int)std::min<size_t>(1000, sine.size() - pos);
        chunked.AddFrames(sine.data() + pos, n);
    }
    CHECK(std::fabs(chunked.Result() - singleLufs) < 1e-6);

    // 更小的振幅必须得到更低的响度
    std::vector<float> quiet(sine.size());
    for (size_t i = 0; i < quiet.size(); i++) quiet[i] = sine[i] * 0.1f;
    LoudnessAnalyzer quietAnalyzer;
    quietAnalyzer.Reset(fs, 1);
    quietAnalyzer.AddFrames(quiet.data(), (int)quiet.size());
    CHECK(quietAnalyzer.Result() < singleLufs);

    // 立体声不崩溃且结果有效
    std::vector<float> stereo((size_t)fs * seconds * 2);
    for (size_t i = 0; i < (size_t)fs * seconds; i++) {
        stereo[i * 2] = sine[i];
        stereo[i * 2 + 1] = sine[i];
    }
    LoudnessAnalyzer stereoAnalyzer;
    stereoAnalyzer.Reset(fs, 2);
    stereoAnalyzer.AddFrames(stereo.data(), fs * seconds);
    double stereoLufs = stereoAnalyzer.Result();
    CHECK(stereoLufs > -70.0);
    CHECK(stereoLufs < 0.0);
    // 两个相同声道相加, 响度应比单声道高约 3.01 dB
    CHECK(std::fabs((stereoLufs - singleLufs) - 3.0103) < 0.02);
}

void TestBatchActions() {
    AudioEngine audio;
    PlaybackController queue(audio);
    PlaylistActions actions;
    PlaylistActions::Songs songs;
    SongPaths paths;
    for (int i=0;i<734;i++) {
        paths.push_back(L"C:\\tracks\\"+std::to_wstring(i)+L".wav");
        songs.push_back({paths.back()});
    }
    UserPlaylist list{11,L"长歌单"};
    CHECK(list.Append(paths)==734);
    CHECK(list.Append(paths)==0);
    CHECK(list.paths==paths);
    queue.SetQueue(11,paths);
    queue.SchedulePath(paths[3]);
    auto ok = [](const auto&){return true;};
    auto fail = [](const auto&){return false;};
    std::vector<int> indices;
    CHECK(!actions.Remove(11,songs,queue,{1,3},fail));
    CHECK(!actions.CanUndo(11) && songs.size()==734 && queue.Count()==734);
    CHECK(actions.Remove(11,songs,queue,{0,3,733},ok));
    CHECK(actions.CanUndo(11) && songs.size()==731 && queue.Count()==731);
    CHECK(songs.front().filePath==paths[1] && songs.back().filePath==paths[732]);
    CHECK(queue.ScheduledPath().empty());
    CHECK(!actions.Undo(12,songs,queue,ok,indices));
    CHECK(!actions.Undo(11,songs,queue,fail,indices));
    CHECK(actions.CanUndo(11) && queue.Count()==731);
    CHECK(actions.Undo(11,songs,queue,ok,indices));
    CHECK(indices==std::vector<int>({0,3,733}) && queue.Paths()==paths);
    CHECK(!actions.CanUndo(11) && queue.ScheduledPath().empty());
    CHECK(actions.Remove(12,songs,queue,{3},ok));
    CHECK(queue.Paths()==paths);
    CHECK(actions.Undo(12,songs,queue,ok,indices));
    CHECK(actions.Remove(11,songs,queue,{5},ok));
    queue.SetQueue(11,{paths[2]});
    CHECK(actions.Undo(11,songs,queue,ok,indices));
    CHECK(queue.Count()==1 && queue.Paths()[0]==paths[2]);
    CHECK(!actions.Remove(11,songs,queue,{-1},ok));
}

void TestQueueSnapshot() {
    AudioEngine audio;
    PlaybackController player(audio);
    SongPaths original{L"C:\\a.mp3",L"C:\\b.mp3",L"C:\\c.mp3"};
    player.SetQueue(7, original);
    auto generation = player.Generation();
    player.SchedulePath(L"C:\\B.mp3");
    CHECK(player.NextScheduled() == 1);
    player.RemovePaths({L"C:\\A.mp3"});
    CHECK(player.NextScheduled() == 0);
    CHECK(player.Count() == 2);
    player.RestoreQueueOrder(original);
    CHECK(player.NextScheduled() == 1);
    player.RemovePaths({original[1]});
    CHECK(player.ScheduledPath().empty());
    player.SchedulePath(L"C:\\outside.mp3");
    CHECK(player.ScheduledPath() == L"C:\\outside.mp3");
    CHECK(!player.PlayQueue(8, {}, 0));
    CHECK(!player.PlayQueue(9, {L"missing"}, 0));
    CHECK(player.Generation() == generation && player.Origin() == 7);
    player.Reset();
    CHECK(player.Count() == 0 && player.ScheduledPath().empty());
    CHECK(player.Generation() != generation);

    // 可选集成测试：由调用方提供三首至少数秒的 WAV 文件，常规测试不依赖音频设备。
    wchar_t dir[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"MUSICPLAYER_TEST_WAV_DIR",dir,MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    SongPaths clips;
    for (int i=0; i<3; ++i) clips.push_back(std::wstring(dir)+L"\\"+std::to_wstring(i)+L".wav");
    if (!audio.Initialize(nullptr)) { CHECK(false); return; }
    CHECK(player.PlayQueue(6, clips, 0));
    player.SetMode(PlayMode::Sequential);
    CHECK(player.TryScheduleStop(clips[2]) && player.ScheduledPath().empty());
    for (auto mode : {PlayMode::RepeatOne, PlayMode::Shuffle}) {
        player.SetMode(mode);
        CHECK(player.PlayFromList(0));
        CHECK(player.TryScheduleStop(clips[0]) && player.ScheduledPath().empty());
        CHECK(player.TryScheduleStop(clips[2]) && player.ScheduledPath() == clips[2]);
        player.RestoreQueueOrder(clips);
        player.ClearStopReservation();
        CHECK(player.ScheduledPath().empty());
        player.SchedulePath(clips[1]);
        CHECK(player.TryScheduleStop(clips[1]));
        player.ClearStopReservation();
        CHECK(player.ScheduledPath() == clips[1]);
        CHECK(!player.TryScheduleStop(clips[2]) && player.ScheduledPath() == clips[1]);
        CHECK(player.TryScheduleStop(clips[2], true) && player.ScheduledPath() == clips[2]);
        player.SchedulePath(L"");
        player.SchedulePath(clips[2]);
        player.ClearStopReservation();
        CHECK(player.ScheduledPath() == clips[2]);
        player.SchedulePath(L"");
        CHECK(player.TryScheduleStop(clips[2]));
        CHECK(player.PlayFromList(2) && player.ScheduledPath().empty());
        CHECK(player.TryScheduleStop(clips[1]));
        player.HandleSongEnded();
        CHECK(player.CurrentPath() == clips[1] && player.ScheduledPath().empty());
        player.HandleSongEnded(true);
        CHECK(audio.IsPaused() && player.CurrentPath() == clips[1]);
    }
    player.SetMode(PlayMode::Sequential);
    CHECK(player.PlayQueue(7,{clips[0],clips[1]},0));
    CHECK(!player.PlayQueue(8,{L"nonexistent.wav"},0));
    CHECK(audio.IsPlaying() && player.CurrentPath()==clips[0] && player.Origin()==7);
    player.SchedulePath(clips[2]);
    player.Next();
    CHECK(player.CurrentPath()==clips[2]);
    player.Next();
    CHECK(player.CurrentPath()==clips[1]);
    player.Prev();
    CHECK(player.CurrentPath()==clips[0]);
    audio.Pause();
    player.RemovePaths({clips[0]});
    CHECK(player.CurrentPath()==clips[1] && !audio.IsPlaying());
    player.RestoreQueueOrder({clips[0],clips[1]});
    CHECK(player.CurrentIndex()==1);
    player.RemovePaths({clips[1]});
    CHECK(!audio.IsLoaded() && player.CurrentIndex()==-1);
    CHECK(player.PlayQueue(8,clips,0));
    player.RemovePaths({clips[0],clips[1]});
    CHECK(player.CurrentPath()==clips[2] && audio.IsPlaying());
    player.SetMode(PlayMode::Shuffle);
    CHECK(player.PlayQueue(11,clips,1));
    auto last = player.CurrentPath();
    for (int i=0;i<8;i++) {
        player.Next();
        CHECK(player.CurrentPath()!=last);
        last=player.CurrentPath();
    }
    player.SetMode(PlayMode::Sequential);
    CHECK(player.PlayQueue(12,clips,0));
    player.SchedulePath(clips[2]);
    player.RemovePaths({clips.front()});
    CHECK(player.CurrentPath()==clips[2]);
    player.Reset();
}

void TestUserPlaylists() {
    wchar_t dir[MAX_PATH], file[MAX_PATH];
    CHECK(GetTempPathW(MAX_PATH, dir) != 0);
    if (!GetTempFileNameW(dir, L"mpl", 0, file)) { CHECK(false); return; }
    CHECK(DeleteFileW(file));
    UserPlaylistStore store(file);
    CHECK(store.Load());
    CHECK(store.Data().folders.size() == 1);
    CHECK(store.Data().folders.front().playlists.empty());
    PlaylistId folder = 0, list = 0, other = 0;
    SongPaths songs{L"C:\\音乐\\A 01.mp3", L"c:\\音乐\\a 01.MP3", L"\\\\server\\歌曲\\b.flac"};
    CHECK(store.Edit([&](auto& c){
        folder = c.CreateFolder(L"  旅途 | \"夏\"  ");
        list = c.CreateList(folder, L"通勤", songs);
        other = c.CreateList(folder, L"Study");
        return c.Rename(0, L"本地库") && c.Move(folder, 0) && c.Move(other, 0);
    }));
    CHECK(store.Edit([&](auto& c){ c.Folder(folder)->expanded = false; return true; }));
    UserPlaylistStore again(file);
    CHECK(again.Load());
    auto& data = again.Data();
    CHECK_W_EQ(data.libraryName, L"本地库");
    CHECK_W_EQ(data.folders[0].name, L"旅途 | \"夏\"");
    CHECK(!data.folders[0].expanded);
    CHECK(data.folders[0].playlists[0].id == other);
    CHECK(data.List(list) && data.List(list)->paths == SongPaths({songs[0], songs[2]}));
    CHECK(!store.Edit([&](auto& c){ return c.Rename(list,L"study"); }));
    CHECK(!store.Edit([&](auto& c){ return c.Rename(list,L"本地库"); }));
    CHECK(!store.Edit([&](auto& c){ return c.Rename(folder,L"  "); }));
    CHECK(!store.Edit([&](auto& c){ return c.Rename(folder,std::wstring(101,L'A')); }));
    CHECK(!store.Edit([&](auto& c){ return c.CreateList(999,L"无效") != 0; }));
    CHECK(!store.Edit([&](auto& c){ return c.Move(list,5); }));
    CHECK(!store.Edit([&](auto& c){ return c.Erase(0); }));
    CHECK(!store.Edit([&](auto& c){ c.folders[0].id = other; return true; }));
    CHECK(!store.Edit([&](auto& c){ c.List(other)->paths.push_back(L"bad"); return true; }));
    auto original = ReadTextAuto(file);
    HANDLE lock = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE);
    CHECK(!store.Edit([&](auto& c){ return c.Erase(folder); }));
    CloseHandle(lock);
    CHECK(store.Data().List(list) != nullptr);
    CHECK_W_EQ(ReadTextAuto(file),original);
    CHECK(store.Edit([&](auto& c){return c.Erase(folder) && c.Erase(1);}));
    CHECK(again.Load());
    CHECK(data.folders.empty());
    CHECK(again.Edit([&](auto& c){return c.CreateFolder(L"重建") > other;}));
    CHECK(again.Load());
    for (const auto& bad : {std::wstring(), original.substr(0,original.size()-4),
                             std::wstring(L"MP-PLAYLISTS 99\n"), original + L"extra"}) {
        CHECK(WriteTextUtf8(file, bad));
        CHECK(!again.Load());
        CHECK(!again.Edit([](auto& c){ return c.Erase(1); }));
        CHECK_W_EQ(ReadTextAuto(file),bad);
        CHECK(data.folders.size() == 1);
    }
    CHECK(DeleteFileW(file));
}

void TestDurationScanService() {
    PlaylistManager playlist;
    playlist.AddFile(L"C:\\nonexistent_duration_a.mp3");
    playlist.AddFile(L"C:\\nonexistent_duration_b.flac");

    DurationCache cache;
    DurationScanService::ProbeFn probe = [](const std::wstring& path) -> double {
        if (path == L"C:\\nonexistent_duration_a.mp3") return 123.0;
        return 0.0;
    };
    DurationScanService service(playlist, cache, probe);

    struct Listener : DurationScanListener {
        std::vector<int> updated;
        void OnDurationUpdated(int index) override { updated.push_back(index); }
    } listener;
    service.SetListener(&listener);

    CHECK(service.EnqueueMissing());
    CHECK(service.PendingCount() == 2);

    // 队列是后进先出: 先处理 b (探测失败), 再处理 a
    CHECK(service.Step());
    CHECK(service.PendingCount() == 1);
    CHECK(playlist.GetSong(1).duration == 0.0);
    CHECK(listener.updated == std::vector<int>{1});
    CHECK(playlist.GetSong(1).missing);
    listener.updated.clear();

    CHECK(!service.Step());
    CHECK(service.PendingCount() == 0);
    CHECK(playlist.GetSong(0).duration == 123.0);
    CHECK(listener.updated.size() == 1);
    CHECK(listener.updated[0] == 0);
    CHECK(!service.IsRunning());

    // 全量重扫: 已入队后再次启动返回 false
    CHECK(service.StartFullRescan());
    CHECK(service.IsFullScanRunning());
    CHECK(!service.StartFullRescan());
    CHECK(service.PendingCount() == 2);

    // 刷新时即使所有歌曲已有时长，也不能丢失全量扫描或卡住标志。
    playlist.GetSongs()[1].duration = 42.0;
    CHECK(service.EnqueueMissing());
    CHECK(service.PendingCount() == 2);
    CHECK(service.IsFullScanRunning());

    // 处理完全部条目后全量标志自动清除
    while (service.Step()) {}
    CHECK(!service.IsFullScanRunning());
    CHECK(!service.IsRunning());

    CHECK(service.StartFullRescan());
    playlist.Clear();
    CHECK(!service.EnqueueMissing());
    CHECK(!service.IsFullScanRunning());
    playlist.AddFile(L"new.mp3");
    CHECK(service.StartFullRescan());
}

void TestStatusBadges() {
    Theme::Palette p{};
    for (auto bg : {COLORREF(CLR_INVALID), RGB(34,76,174), RGB(252,244,234), RGB(8,8,8)}) {
        auto colors = StatusBadges::Choose(p, bg);
        for (auto styles : {colors.normal, colors.selected}) {
            CHECK(styles[0].ink != styles[1].ink);
            for (int i = 0; i < 2; ++i) {
                double a = Theme::Luminance(styles[i].ink) + .05;
                double b = Theme::Luminance(styles[i].fill) + .05;
                CHECK(std::max(a,b) / std::min(a,b) >= 4.5);
                if (bg == RGB(34,76,174)) CHECK(StatusBadges::Similarity(styles[i].ink, bg) < .75);
            }
        }
    }
    p.highContrast = true;
    auto hc = StatusBadges::Choose(p, RGB(34,76,174));
    CHECK(hc.normal[0].ink == p.text && hc.selected[1].fill == p.rowSelectedBg);
    HDC dc = CreateCompatibleDC(nullptr);
    CHECK(dc != nullptr);
    if (!dc) return;
    auto font = CreateFontW(-16,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,0,0,L"Microsoft YaHei UI");
    auto old = SelectObject(dc, font);
    for (int width : {108, 160, 320}) {
        RECT area{0,0,width,30};
        auto pair = StatusBadges::Measure(dc, area, true, true);
        CHECK(pair.width[0] && pair.width[1] && pair.reserved <= width - 24);
        if (width == 320) CHECK(lstrlenW(pair.label[0]) == 3 && lstrlenW(pair.label[1]) == 4);
        CHECK(!StatusBadges::Measure(dc, area, false, false).reserved);
    }
    SelectObject(dc, old);
    DeleteObject(font);
    DeleteDC(dc);
}

void TestSleepTimer() {
    for (auto bad : {L"", L"0", L"-1", L"1.5", L"60s", L"1441", L"10000000000000"})
        CHECK(SleepTimer::ParseMinutes(bad) == 0);
    CHECK(SleepTimer::ParseMinutes(L"001") == 1);
    CHECK(SleepTimer::ParseMinutes(L"1440") == 1440);
    SleepTimer timer;
    constexpr uint64_t now = 0xfffffff0ULL;
    CHECK(!timer.Consume(now, L"other.m4a"));
    for (unsigned n : {1u, 15u, 30u, 60u, 1440u}) {
        CHECK(timer.Start(n, now));
        CHECK(!timer.Consume(now + 100, L"other.m4a"));
        CHECK(timer.Remaining(now + n * 60000 - 1) == 1);
        CHECK(timer.Consume(now + n * 60000));
        CHECK(!timer.Consume(now + n * 60000, L"other.m4a"));
    }
    timer.Start(15, now);
    CHECK(!timer.Start(0, now) && !timer.Start(1441, now));
    CHECK(timer.Consume(now + 900000, L"other.m4a"));
    timer.Start(15, now);
    timer.StopAfter(L"song.mp3");
    CHECK(timer.Counting() && !timer.Consume(now + 100));
    CHECK(!timer.Consume(now, L"other.m4a"));
    CHECK(timer.Consume(now, L"song.mp3") && !timer.AfterTrack() && !timer.Counting());
    timer.StopAfter(L"one.wav");
    timer.StopAfter(L"two.flac");
    CHECK(!timer.Consume(now, L"one.wav"));
    timer.Start(30, now);
    CHECK(timer.AfterTrack() && timer.Counting());
    CHECK(timer.Consume(now + 1800000) && !timer.AfterTrack());
    timer.Start(30, now);
    timer.StopAfter(L"one.wav");
    timer.ClearTrack();
    CHECK(!timer.AfterTrack() && timer.Counting());
    timer.Cancel();
    CHECK(!timer.Consume(now + 3600000));
    AudioEngine audio;
    PlaybackController playback(audio);
    for (auto mode : {PlayMode::Sequential, PlayMode::RepeatOne, PlayMode::Shuffle}) {
        playback.SetQueue(0, {L"one.wav", L"two.flac"});
        playback.SetMode(mode);
        playback.SchedulePath(L"two.flac");
        playback.HandleSongEnded(true);
        CHECK(playback.CurrentIndex() == -1);
        CHECK(playback.ScheduledPath() == L"two.flac");
    }
}

void TestPlaylistOrder() {
    using PlaylistOrder::Compare;
    CHECK(Compare(L"Song 2", L"song 10") < 0);
    CHECK(Compare(L"あ", L"ア") == 0);
    CHECK(Compare(L"あ", L"カ") < 0);
    CHECK(Compare(L"サ", L"た") < 0);
    CHECK(Compare(L"晴天", L"暗号") > 0);
    CHECK(Compare(L"海阔天空", L"潮流季") > 0);
    CHECK(Compare(L"那天下雨了", L"霍元甲") > 0);
    CHECK(Compare(L"青花瓷", L"青柠") < 0);
    std::vector<SongInfo> songs;
    for (auto name : {L"晴天", L"暗号", L"暧昧", L"最伟大的作品", L"有何不可",
                      L"木偶人", L"未完成的歌", L"本草纲目", L"10", L"2",
                      L"ア", L"か", L"Z", L"a", L"#", L"!"}) {
        SongInfo song{};
        song.title = song.artist = song.album = name;
        songs.push_back(song);
    }
    std::vector<int> order;
    for (int column : {1,2,3}) {
        PlaylistOrder::Build(order, songs, column, true);
        CHECK(order == std::vector<int>({9,8,13,12,10,11,2,1,7,5,0,6,4,3,14,15}));
        PlaylistOrder::Build(order, songs, column, false);
        CHECK(order == std::vector<int>({14,15,3,4,6,0,5,7,1,2,11,10,12,13,8,9}));
    }
    PlaylistOrder::Build(order, songs, 0, true);
    CHECK(order.front() == 0 && order.back() == 15);
}

void TestStopReservation() {
    AudioEngine audio;
    PlaybackController player(audio);
    player.SetQueue(0, {L"a.mp3", L"b.mp3", L"c.mp3"});
    player.SetMode(PlayMode::Shuffle);
    CHECK(player.TryScheduleStop(L"b.mp3") && player.ScheduledPath().empty());
    // An unloaded queue still supports explicit manual reservations.
    player.SchedulePath(L"b.mp3");
    player.ClearStopReservation();
    CHECK(player.ScheduledPath() == L"b.mp3");
}

void TestPlaybackControllerState() {
    AudioEngine audio;
    PlaylistManager playlist;
    playlist.AddFile(L"a.mp3");
    playlist.AddFile(L"b.mp3");
    playlist.AddFile(L"c.mp3");

    PlaybackController playback(audio);
    playback.SetQueue(0,{L"a.mp3",L"b.mp3",L"c.mp3"});
    CHECK(playback.CurrentIndex() == -1);
    CHECK(playback.Mode() == PlayMode::Sequential);

    playback.CycleMode();
    CHECK(playback.Mode() == PlayMode::RepeatOne);
    playback.CycleMode();
    CHECK(playback.Mode() == PlayMode::Shuffle);
    playback.CycleMode();
    CHECK(playback.Mode() == PlayMode::Sequential);

    playback.SetMode(PlayMode::Shuffle);
    CHECK(playback.Mode() == PlayMode::Shuffle);
    playback.SetMode(PlayMode::Sequential);

    playback.SchedulePath(playlist.GetFile(2));
    CHECK(playback.NextScheduled() == 2);

    playlist.RemoveAt(0);
    playback.RemovePaths({L"a.mp3"});
    CHECK(playback.CurrentIndex()==-1);      // 当前下标为 -1, 没有移除"正在播放"的歌
    CHECK(playback.NextScheduled() == 1);   // 预约下标随删除前移

    playlist.InsertAt(0, SongInfo{ L"a.mp3", L"a", L"", L"", 0.0 });
    playback.RestoreQueueOrder({playlist.GetFile(0),playlist.GetFile(1),playlist.GetFile(2)});
    CHECK(playback.NextScheduled() == 2);   // 撤销插入后预约下标恢复

    playback.Reset();
    CHECK(playback.CurrentIndex() == -1);
    CHECK(playback.NextScheduled() == -1);
}

void TestAnnualReport() {
    auto dir = MakeTempDir();
    CHECK(!dir.empty());
    if (dir.empty()) return;
    const auto file = dir + L"\\history.mpdf", counts = dir + L"\\valid_plays.mpdf";
    const auto metadata = dir + L"\\report_coverage.mpdf";
    auto noon = [](int y,int m,int d) {
        std::tm t{};
        t.tm_year=y-1900; t.tm_mon=m-1; t.tm_mday=d; t.tm_hour=12; t.tm_isdst=-1;
        return std::mktime(&t);
    };
    ListeningHistory h;
    PlayHistory p;
    const auto now = noon(2027,1,5);
    auto fresh = AnnualReport::InitCoverage(h,p,metadata,now);
    auto blank = AnnualReport::Build(h,p,fresh,2027,now);
    CHECK(blank.active==0 && blank.plays==0 && blank.top.empty() && blank.peak==-1);
    CHECK(blank.Average()==0 && blank.Percent()==0 && blank.bestMonth==-1);
    auto wide = AnnualReport::Build(h,p,ReportCoverage{"2012-01-01","2012-01-01"},2012,now);
    CHECK(wide.days.size()==366 && wide.days.front().weekday==6 && wide.days.back().weekday==0);
    CHECK((wide.days.front().weekday+wide.days.size()+6)/7==54);
    CHECK(fresh.listeningHistoryReliableSince == "2027-01-05" && !fresh.inferred);
    CHECK(AnnualReport::InitCoverage(h,p,metadata,noon(2028,1,1)).validPlayReliableSince=="2027-01-05");
    DeleteFileW(metadata.c_str());
    CHECK(WriteAtomicFile(file, "2026-08-04=94000\n2026-08-18=610\n2026-12-31=1\n"
        "2027-01-01=60\n2027-01-02=120\n2027-01-04=180\n2027-01-05=240\n2027-01-07=600\n"
        "2027-01-08=86401\n2027-01-09=123abc\n2027-01-10=-1\n2027-01-11=nan\n2027-02-29=10\n"
        "2028-02-28=60\n2028-02-29=120\n2028-03-01=180\n"));
    h.Load(file);
    std::string lines="2026-12-26\t1\tOld\n2027-01-01\t5\tA\n2027-01-02\t1\tA\n";
    for (int i=0;i<24;++i) lines+="2027-01-01\t1\tB"+std::to_string(i)+"\n";
    lines+="2027-02-01\t1\tZ\n";
    CHECK(WriteAtomicFile(counts,lines));
    p.Load(counts,{{L"Old",999}});
    auto c=AnnualReport::InitCoverage(h,p,metadata,now);
    CHECK(c.listeningHistoryReliableSince=="2026-08-18" && c.validPlayReliableSince=="2026-12-26");
    auto old=AnnualReport::Build(h,p,c,2026,now);
    CHECK(!old.fullTime && !old.fullPlays && old.seconds==611 && old.active==2);
    auto a=AnnualReport::Build(h,p,c,2027,now);
    CHECK(a.elapsed==5 && a.active==4 && a.current==2 && a.longest==2);
    CHECK(a.Average()==150 && a.Percent()==80 && a.seconds==600);
    CHECK(a.top.size()==10 && a.distinct==25 && a.plays==30);
    CHECK(!a.top.empty() && a.top[0].count==6 && a.top[0].days==2);
    auto next=AnnualReport::Build(h,p,c,2027,noon(2027,1,6));
    CHECK(next.current==0 && next.longest==2 && next.elapsed==6 && a.current==2);
    auto year=AnnualReport::Build(h,p,c,2027,noon(2028,1,1));
    CHECK(year.excluded==4 && year.seconds==1200 && year.partial);
    CHECK(year.months[1].favorite==L"Z" && year.elapsed==365);
    auto leap=AnnualReport::Build(h,p,c,2028,noon(2028,3,1));
    CHECK(leap.days.size()==366 && leap.elapsed==61 && leap.current==3 && leap.seconds==360);
    CHECK(leap.months[1].seconds==leap.months[2].seconds);
    CHECK(!AnnualReport::ValidDate("2026-02-29"));
    CHECK(AnnualReport::ValidDate("2028-02-29"));
    ListeningHistory bad;
    bad.Load(dir); // directory cannot be read as a regular history file
    auto partial = AnnualReport::Build(bad,p,c,2027,now);
    CHECK(partial.timeError && !partial.playError && partial.plays==30);
    DeleteFileW(file.c_str());
    DeleteFileW(metadata.c_str());
    RemoveTestDir(dir);
}

void TestValidPlays() {
    const auto dir = MakeTempDir();
    CHECK(!dir.empty());
    if (dir.empty()) return;
    StateStore store(dir);
    const std::wstring path = L"C:\\音乐\\a=b.mp3";
    const auto file = dir + L"\\valid_plays.mpdf";
    const PlayHistory::Counts legacy{{path, 9}, {L"old.mp3", 3}};
    store.SavePlayCount(legacy);
    PlayHistory plays;
    plays.Load(file, store.LoadPlayCount());
    std::tm local{};
    local.tm_year = 126;
    local.tm_mday = 1;
    local.tm_hour = 12;
    local.tm_isdst = -1;
    auto first = std::mktime(&local);
    local.tm_mday = 2;
    auto second = std::mktime(&local);
    CHECK(plays.TopSongs("2026-01-01", "2026-01-02", false).empty());
    plays.Begin(path, 100, 0);
    CHECK(!plays.Update(59.999, first));
    plays.Begin(path, 100, 59.999);
    CHECK(!plays.Update(60, first)); // previous load does not carry over
    CHECK(plays.Update(119.999, first));
    CHECK(!plays.Update(220, first));
    plays.Begin(path, 200, 220);
    CHECK(!plays.Update(339.999, first));
    CHECK(plays.Update(340, second));
    plays.Begin(path, 0, 340);
    CHECK(!plays.Update(400, second));

    PlayHistory longTrack;
    longTrack.Begin(path, 2400, 100);
    CHECK(!longTrack.Update(399.999, first));
    CHECK(longTrack.Update(400, first));
    CHECK(!longTrack.Update(1540, first));
    CHECK(plays.Save());
    CHECK(store.LoadPlayCount() == legacy);
    plays.Load(file, store.LoadPlayCount());
    auto day = plays.TopSongs("2026-01-02", "2026-01-02", false);
    CHECK(day.size() == 1 && day[0].first == path && day[0].second == 1);
    auto both = plays.TopSongs("2026-01-01", "2026-01-02", false);
    CHECK(both.size() == 1 && both[0].second == 2);
    bool includesLegacy = false;
    auto all = plays.TopSongs("", "", true, &includesLegacy);
    CHECK(includesLegacy);
    plays.TopSongs("2026-01-01", "2026-01-02", false, &includesLegacy);
    CHECK(!includesLegacy);
    plays.Load(file, {{path, 1}});
    plays.TopSongs("", "", true, &includesLegacy);
    CHECK(includesLegacy);
    plays.Load(file, {{L"zzz.mp3", 1}});
    CHECK(all.size() == 2 && all[0].second == 11 && all[1].second == 3);
    for (int i = 0; i < 25; ++i) {
        plays.Begin(std::to_wstring(i), 1, 400 + i);
        CHECK(plays.Update(401 + i, second));
    }
    CHECK(plays.TopSongs("", "", true, &includesLegacy).size() == 20);
    CHECK(!includesLegacy); // Legacy entry fell outside the visible top 20.
    plays.Load(file, {});
    plays.TopSongs("", "", true, &includesLegacy);
    CHECK(!includesLegacy);
    RemoveTestDir(dir);
}

void TestWeeklySummaries() {
    ListeningHistory history;
    auto add = [&](int year, int month, int day) {
        std::tm noon{};
        noon.tm_year = year - 1900;
        noon.tm_mon = month - 1;
        noon.tm_mday = day;
        noon.tm_hour = 12;
        noon.tm_isdst = -1;
        history.AddSession(60, std::mktime(&noon));
    };
    add(2020, 12, 28);
    add(2021, 1, 3);
    add(2021, 1, 4);
    add(2024, 2, 29);
    add(2025, 12, 29);
    add(2026, 1, 5);
    StatsExportData data;
    data.weeklyRecords = history.GetWeeklySummaries("2020-12-28", "2026-01-05");
    const auto& weeks = data.weeklyRecords;
    CHECK(weeks.size() == 5);
    if (weeks.size() != 5) return;
    CHECK(weeks[0].label == L"第53周");
    CHECK(weeks[0].dateRange == L"12/28-01/03");
    CHECK(weeks[0].seconds == 120);
    CHECK(weeks[1].label == L"第1周");
    CHECK(weeks[2].label == L"第9周");
    CHECK(weeks[3].label == L"第1周");
    CHECK(weeks[4].label == L"第2周");
    CHECK_STR_CONTAINS(data.ToCsv(ExportOptions{}), "第53周");
    CHECK_STR_CONTAINS(data.ToJson(ExportOptions{}), "第53周");
}

void TestStatsExport() {
    StatsExportData data;
    data.dailyRecords.push_back({ L"2026-12-08", L"周一", 125.0 });
    data.weeklyRecords.push_back({ L"第50周", L"12/08-12/14", 125.0 });
    data.topSongs.push_back({ L"Artist - Song", 3 });
    data.totalSeconds = 125.0;

    ExportOptions all;
    all.asCsv = true;

    std::string csv = data.ToCsv(all);
    CHECK_STR_CONTAINS(csv, "每日听歌记录");
    CHECK_STR_CONTAINS(csv, "2026-12-08");
    CHECK_STR_CONTAINS(csv, "125");
    CHECK_STR_CONTAINS(csv, "每周统计");
    CHECK_STR_CONTAINS(csv, "第50周");
    CHECK_STR_CONTAINS(csv, "Artist - Song");

    std::string json = data.ToJson(all);
    CHECK_STR_CONTAINS(json, "\"totalSeconds\"");
    CHECK_STR_CONTAINS(json, "\"date\":\"2026-12-08\"");
    CHECK_STR_CONTAINS(json, "\"name\":\"Artist - Song\"");
    CHECK_STR_CONTAINS(json, "125");

    ExportOptions onlyTotal;
    onlyTotal.includeDaily = false;
    onlyTotal.includeWeekly = false;
    onlyTotal.includeTopSongs = false;
    onlyTotal.includeTotal = true;
    std::string csvTotal = data.ToCsv(onlyTotal);
    CHECK_STR_CONTAINS(csvTotal, "125");
    CHECK(csvTotal.find("每日听歌记录") == std::string::npos);
}

void TestMarquee() {
    // 未超出视口或无效宽度时不滚动
    CHECK(Marquee::OffsetAt(0, 80, 100) == 0);
    CHECK(Marquee::OffsetAt(50000, 100, 100) == 0);
    CHECK(Marquee::OffsetAt(50000, 200, 0) == 0);

    const int text = 300, view = 100, endX = view - text;
    // 初始停顿显示开头
    CHECK(Marquee::OffsetAt(0, text, view) == 0);
    CHECK(Marquee::OffsetAt(Marquee::kDwellMs - 1, text, view) == 0);
    // 自右向左滚动: 偏移单调减小
    int prev = Marquee::OffsetAt(Marquee::kDwellMs, text, view);
    for (unsigned long long t = Marquee::kDwellMs + 400; t < 5000; t += 400) {
        int x = Marquee::OffsetAt(t, text, view);
        CHECK(x < prev);
        CHECK(x >= endX && x <= 0);
        prev = x;
    }
    // 滚动到末尾后停顿在末尾
    const unsigned long long scrollFirst =
        (unsigned long long)std::llround((text - view) / (Marquee::kSpeedPxPerSec / 1000.0));
    const unsigned long long atEnd = Marquee::kDwellMs + scrollFirst;
    CHECK(Marquee::OffsetAt(atEnd, text, view) == endX);
    CHECK(Marquee::OffsetAt(atEnd + Marquee::kDwellMs - 1, text, view) == endX);
    // 停顿结束后从右侧重新开始, 再向左滚动
    const unsigned long long restart = atEnd + Marquee::kDwellMs;
    CHECK(Marquee::OffsetAt(restart, text, view) == view);
    CHECK(Marquee::OffsetAt(restart + 1000, text, view) == view - Marquee::kSpeedPxPerSec);
    // 跳过开头停顿: 悬停即开始滚动
    CHECK(Marquee::OffsetAt(0, text, view, false) == 0);
    CHECK(Marquee::OffsetAt(1000, text, view, false) == -Marquee::kSpeedPxPerSec);
    CHECK(Marquee::OffsetAt(scrollFirst, text, view, false) == endX);
    CHECK(Marquee::OffsetAt(scrollFirst + Marquee::kDwellMs, text, view, false) == view);
    // 完整循环后回到右侧重新进入
    const unsigned long long scrollLoop =
        (unsigned long long)std::llround(text / (Marquee::kSpeedPxPerSec / 1000.0));
    const unsigned long long cycle = scrollLoop + Marquee::kDwellMs;
    CHECK(Marquee::OffsetAt(restart + cycle, text, view) == view);
    CHECK(Marquee::OffsetAt(restart + scrollLoop, text, view) == endX);
    CHECK(Marquee::OffsetAt(restart + scrollLoop + Marquee::kDwellMs - 1, text, view) == endX);
}

bool Near(double a, double b, double eps = 1e-6) {
    return std::fabs(a - b) <= eps;
}

void TestWallpaperCrop() {
    using namespace WallpaperCrop;
    const double W = 4000, H = 3000, A = 1600, B = 900;
    State def;
    Rect r = ComputeCrop(A, B, W, H, def);
    CHECK(Near(r.x, 0) && Near(r.y, 375) && Near(r.width, 4000) && Near(r.height, 2250));

    State z2; z2.zoom = 2.0;
    r = ComputeCrop(A, B, W, H, z2);
    CHECK(Near(r.x, 1000) && Near(r.y, 937.5) && Near(r.width, 2000) && Near(r.height, 1125));

    r = ComputeCrop(1600, 1000, W, H, def);
    CHECK(Near(r.x, 0) && Near(r.y, 250) && Near(r.width, 4000) && Near(r.height, 2500));

    // 拖到最右下角 (源矩形最大偏移), 再从边缘反向拖动应立即生效
    State drag = z2;
    r = PanPreview(drag, A, B, W, H, -100000, -100000, 1600, 900);
    CHECK(Near(r.x, 2000) && Near(r.y, 1875) && Near(r.width, 2000) && Near(r.height, 1125));
    Rect r2 = PanPreview(drag, A, B, W, H, 1, 0, 1600, 900);
    CHECK(r2.x < r.x && Near(r2.y, r.y));
    // 向右溢出的拖动保持在左边界; 反向拖动立即离开边缘
    State left = z2;
    Rect rl = PanPreview(left, A, B, W, H, 100000, 0, 1600, 900);
    CHECK(Near(rl.x, 0));
    Rect rl2 = PanPreview(left, A, B, W, H, -1, 0, 1600, 900);
    CHECK(rl2.x > rl.x);

    // 滚轮/滑块缩放锚点不动
    State anchor; anchor.zoom = 2.0;
    Rect before = ComputeCrop(A, B, W, H, anchor);
    double u = 0.25, v = 0.75;
    double ax = before.x + u * before.width;
    double ay = before.y + v * before.height;
    Rect after = ZoomPreview(anchor, A, B, W, H, 3.0, u, v);
    CHECK(Near(after.x + u * after.width, ax, 1e-4));
    CHECK(Near(after.y + v * after.height, ay, 1e-4));
    CHECK(Near(anchor.zoom, 3.0));
    // 中心缩放锚点
    State center; center.zoom = 1.4;
    Rect cb = ComputeCrop(A, B, W, H, center);
    double ccx = cb.x + cb.width * 0.5, ccy = cb.y + cb.height * 0.5;
    Rect ca = ZoomPreview(center, A, B, W, H, 2.6, 0.5, 0.5);
    CHECK(Near(ca.x + ca.width * 0.5, ccx, 1e-4));
    CHECK(Near(ca.y + ca.height * 0.5, ccy, 1e-4));

    // 缩放上下限
    State lo; lo.zoom = 0.2;
    Rect rlo = ComputeCrop(A, B, W, H, lo);
    CHECK(Near(rlo.height, 2250));
    State hi; hi.zoom = 99.0;
    Rect rhi = ComputeCrop(A, B, W, H, hi);
    CHECK(Near(rhi.width, 800) && Near(rhi.height, 450));

    // 无效/零尺寸与极端图片
    Rect bad = ComputeCrop(0, B, W, H, def);
    CHECK(bad.width == 0 && bad.height == 0);
    bad = ComputeCrop(A, B, 0, H, def);
    CHECK(bad.width == 0 && bad.height == 0);
    Rect one = ComputeCrop(A, B, 1, 1, def);
    CHECK(one.width > 0 && one.height > 0 && std::isfinite(one.x) && std::isfinite(one.y));
    Rect wide = ComputeCrop(A, B, 100000, 1, def);
    CHECK(wide.width > 0 && wide.height == 1 && wide.x >= 0 && wide.x + wide.width <= 100000 + 1e-6);
    Rect tall = ComputeCrop(A, B, 1, 100000, def);
    CHECK(tall.height > 0 && tall.width == 1 && tall.y >= 0 && tall.y + tall.height <= 100000 + 1e-6);
    // 竖图/方图/小图
    Rect portrait = ComputeCrop(A, B, 1000, 8000, def);
    CHECK(Near(portrait.width, 1000) && Near(portrait.height, 562.5) && Near(portrait.y, 3718.75));
    Rect square = ComputeCrop(A, B, 1000, 1000, def);
    CHECK(Near(square.width, 1000) && Near(square.height, 562.5));
    Rect small = ComputeCrop(A, B, 20, 10, def);
    CHECK(small.width <= 20 && small.height <= 10 && small.width > 0 && small.height > 0);

    // 窗口宽->窄->宽 / 底栏开->关->开: 仅临时限位, 状态不被改写
    State keep; keep.cx = 0.72; keep.cy = 0.33; keep.zoom = 2.4;
    State keepCopy = keep;
    Rect rw1 = ComputeCrop(1600, 900, W, H, keep);
    Rect rn = ComputeCrop(800, 900, W, H, keep);
    Rect rw2 = ComputeCrop(1600, 900, W, H, keep);
    CHECK(Near(rw1.x, rw2.x) && Near(rw1.y, rw2.y) &&
          Near(rw1.width, rw2.width) && Near(rw1.height, rw2.height));
    CHECK(rn.width > 0 && rn.height > 0);
    Rect bar1 = ComputeCrop(1600, 900, W, H, keep);
    Rect bar2 = ComputeCrop(1600, 1100, W, H, keep);
    Rect bar3 = ComputeCrop(1600, 900, W, H, keep);
    CHECK(Near(bar1.x, bar3.x) && Near(bar1.y, bar3.y));
    CHECK(bar2.width > 0 && bar2.height > 0);
    CHECK(Near(keep.cx, keepCopy.cx) && Near(keep.cy, keepCopy.cy) && Near(keep.zoom, keepCopy.zoom));

    // 配置整数往返幂等, 无累积漂移
    int zp = 0, xp = 0, yp = 0;
    State s0; s0.cx = 0.6234567; s0.cy = 0.4123456; s0.zoom = 2.34567;
    ToConfigInts(s0, zp, xp, yp);
    State s1; FromConfigInts(zp, xp, yp, s1);
    int zp2 = 0, xp2 = 0, yp2 = 0;
    ToConfigInts(s1, zp2, xp2, yp2);
    CHECK(zp == zp2 && xp == xp2 && yp == yp2);
    CHECK(zp == 2346 && xp == 623457 && yp == 412346);
    State norm = NormalizeState(State{ -1.0, 2.0, 0.0 });
    CHECK(Near(norm.cx, 0.0) && Near(norm.cy, 1.0) && Near(norm.zoom, 1.0));
}

// ============================================
// 音频引擎离线测试 (不依赖真实声卡)
// ============================================

#ifndef MUSICPLAYER_TEST_DATA_DIR
#define MUSICPLAYER_TEST_DATA_DIR "tests/data"
#endif

std::wstring AudioFixturePath(const wchar_t* name) {
    return std::wstring(L"" MUSICPLAYER_TEST_DATA_DIR L"/") + name;
}

bool WriteTestWav(const std::wstring& path, double seconds,
                  uint32_t sampleRate = 44100, int channels = 2,
                  double freq = 440.0, double amp = 0.5) {
    const uint32_t frames = (uint32_t)std::llround(seconds * sampleRate);
    const uint32_t dataBytes = frames * (uint32_t)channels * 2;
    const uint32_t riffSize = 36 + dataBytes;
    std::vector<unsigned char> bytes;
    bytes.reserve(44 + dataBytes);
    auto put16 = [&](uint16_t v) {
        bytes.push_back((unsigned char)(v & 0xFF));
        bytes.push_back((unsigned char)((v >> 8) & 0xFF));
    };
    auto put32 = [&](uint32_t v) {
        bytes.push_back((unsigned char)(v & 0xFF));
        bytes.push_back((unsigned char)((v >> 8) & 0xFF));
        bytes.push_back((unsigned char)((v >> 16) & 0xFF));
        bytes.push_back((unsigned char)((v >> 24) & 0xFF));
    };
    bytes.insert(bytes.end(), { 'R','I','F','F' });
    put32(riffSize);
    bytes.insert(bytes.end(), { 'W','A','V','E','f','m','t',' ' });
    put32(16);
    put16(1);                       // PCM
    put16((uint16_t)channels);
    put32(sampleRate);
    put32(sampleRate * (uint32_t)channels * 2);
    put16((uint16_t)(channels * 2));
    put16(16);
    bytes.insert(bytes.end(), { 'd','a','t','a' });
    put32(dataBytes);
    const double twoPi = 6.28318530717958647692;
    for (uint32_t i = 0; i < frames; ++i) {
        double s = amp * std::sin(twoPi * freq * (double)i / (double)sampleRate);
        int v = (int)std::lround(s * 32767.0);
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        for (int c = 0; c < channels; ++c) put16((uint16_t)(int16_t)v);
    }
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(h, bytes.data(), (DWORD)bytes.size(), &written, nullptr);
    CloseHandle(h);
    return ok && written == bytes.size();
}

struct AudioTestCapture {
    HWND hwnd = nullptr;
    UINT endMsg = WM_USER + 0x321;
    UINT fadeMsg = WM_APP + 0x123;
    int endCount = 0;
    int fadeCount = 0;
    bool lastEndValid = false;
    bool lastFadeValid = false;
    WPARAM lastEndW = 0;
    LPARAM lastEndL = 0;
    WPARAM lastFadeW = 0;
    LPARAM lastFadeL = 0;
    double lastEndPos = 0.0;
    double lastFadePos = 0.0;
    AudioEngine* engine = nullptr;
    bool autoEnd = true;
    bool autoFade = true;

    static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
        auto* c = (AudioTestCapture*)GetWindowLongPtrW(h, GWLP_USERDATA);
        if (c && m == c->endMsg) {
            c->lastEndW = w;
            c->lastEndL = l;
            c->lastEndValid = c->engine && c->engine->MatchesStream(w, l);
            c->lastEndPos = c->engine ? c->engine->GetPosition() : 0.0;
            ++c->endCount;
            if (c->autoEnd && c->lastEndValid) c->engine->NotifyEndOfSong();
            return 0;
        }
        if (c && m == c->fadeMsg) {
            c->lastFadeW = w;
            c->lastFadeL = l;
            c->lastFadeValid = c->engine && c->engine->MatchesStream(w, l);
            c->lastFadePos = c->engine ? c->engine->GetPosition() : 0.0;
            ++c->fadeCount;
            if (c->autoFade && c->lastFadeValid) c->engine->OnFadeComplete();
            return 0;
        }
        return DefWindowProcW(h, m, w, l);
    }

    bool Create(AudioEngine* e) {
        engine = e;
        WNDCLASSW wc{};
        wc.lpfnWndProc = WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"MusicPlayerAudioTestWnd";
        RegisterClassW(&wc);
        hwnd = CreateWindowExW(0, L"MusicPlayerAudioTestWnd", L"", 0, 0, 0, 0, 0,
                               HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
        if (!hwnd) return false;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)this);
        return true;
    }

    void Pump() {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
};

struct AudioRenderStats {
    uint64_t frames = 0;
    uint64_t loudFrames = 0;
    uint64_t firstLoud = 0;
    uint64_t lastLoud = 0;
    uint64_t activeSpan = 0;
    double peak = 0.0;
    double rmsLoud = 0.0;
    double freq = 0.0;
    double maxChannelDiff = 0.0;
    bool finite = true;
};

AudioRenderStats RenderAudio(AudioEngine& eng, AudioTestCapture& cap,
                             double seconds, uint32_t chunk = 480,
                             int sleepMs = 6, bool stopOnEnd = false) {
    AudioRenderStats st;
    std::vector<float> buf((size_t)chunk * 2, 0.0f);
    std::vector<float> left, right;
    const uint64_t target = (uint64_t)std::llround(seconds * 48000.0);
    uint64_t total = 0;
    const int endBefore = cap.endCount;
    left.reserve((size_t)target);
    right.reserve((size_t)target);
    while (total < target) {
        uint32_t got = eng.RenderOfflineForTesting(buf.data(), chunk);
        if (got == 0) break;
        for (uint32_t i = 0; i < got; ++i) {
            float l = buf[i * 2];
            float r = buf[i * 2 + 1];
            if (!std::isfinite(l) || !std::isfinite(r)) st.finite = false;
            left.push_back(l);
            right.push_back(r);
        }
        total += got;
        if (sleepMs > 0) Sleep((DWORD)sleepMs);
        cap.Pump();
        if (stopOnEnd && cap.endCount > endBefore) break;
    }
    st.frames = total;
    double sumSq = 0.0;
    uint64_t loudSamples = 0;
    bool haveFirst = false;
    for (uint64_t i = 0; i < st.frames; ++i) {
        double l = left[(size_t)i];
        double r = right[(size_t)i];
        double a = std::max(std::fabs(l), std::fabs(r));
        if (a > 1e-3) {
            if (!haveFirst) { st.firstLoud = i; haveFirst = true; }
            st.lastLoud = i;
            ++st.loudFrames;
            sumSq += l * l + r * r;
            loudSamples += 2;
            st.maxChannelDiff = std::max(st.maxChannelDiff, std::fabs(l - r));
        }
        if (a > st.peak) st.peak = a;
    }
    if (haveFirst && st.lastLoud >= st.firstLoud) {
        st.activeSpan = st.lastLoud - st.firstLoud + 1;
        long long crossings = 0;
        bool havePrev = false;
        float prev = 0.0f;
        for (uint64_t i = st.firstLoud; i <= st.lastLoud; ++i) {
            float v = left[(size_t)i];
            if (havePrev && ((prev <= 0.0f && v > 0.0f) || (prev >= 0.0f && v < 0.0f))) ++crossings;
            prev = v;
            havePrev = true;
        }
        if (st.lastLoud > st.firstLoud) {
            st.freq = (crossings / 2.0) * 48000.0 / (double)(st.lastLoud - st.firstLoud);
        }
    }
    st.rmsLoud = loudSamples ? std::sqrt(sumSq / (double)loudSamples) : 0.0;
    return st;
}

void PrimeAudioEngine(AudioEngine& eng, int ms = 60) {
    float silence[480 * 2] = {};
    eng.RenderOfflineForTesting(silence, 480);   // 模拟设备回调: 确认新流代次
    Sleep((DWORD)ms);                            // 给后台工作线程预填缓冲的时间
}

void TestAudioFixturesAndDecode() {
    // 时长探测: 固定样本精确时长 + 缺失/损坏文件返回 0
    const wchar_t* fixtures[] = {
        L"tone_44k_stereo.wav", L"tone_44k_mono.wav",
        L"tone_44k_stereo.flac", L"tone_44k_stereo24.flac",
        L"tone_44k_stereo.mp3", L"tone_44k_vbr.mp3",
    };
    for (const wchar_t* name : fixtures) {
        double d = AudioEngine::ProbeDuration(AudioFixturePath(name));
        CHECK(std::fabs(d - 0.25) < 0.002);
    }
    CHECK(AudioEngine::ProbeDuration(
              std::wstring(L"" MUSICPLAYER_TEST_DATA_DIR L"/does_not_exist.mp3")) == 0.0);

    std::wstring tmp = MakeTempDir();
    CHECK(!tmp.empty());
    if (tmp.empty()) return;
    std::wstring corrupt = tmp + L"\\corrupt.mp3";
    {
        HANDLE h = CreateFileW(corrupt.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        const char junk[] = "this is definitely not an audio file";
        DWORD wrote = 0;
        if (h != INVALID_HANDLE_VALUE) {
            WriteFile(h, junk, (DWORD)strlen(junk), &wrote, nullptr);
            CloseHandle(h);
        }
    }
    CHECK(AudioEngine::ProbeDuration(corrupt) == 0.0);

    AudioEngine eng;
    CHECK(eng.InitializeOfflineForTesting());
    float dummy[4] = {};
    CHECK(eng.RenderOfflineForTesting(nullptr, 10) == 0);
    CHECK(eng.RenderOfflineForTesting(dummy, 0) == 0);
    // 未加载时的安全行为
    eng.Play();
    eng.Pause();
    eng.SetPosition(1.0);
    CHECK(!eng.IsLoaded() && !eng.IsPlaying());
    CHECK(std::fabs(eng.GetPosition()) < 1e-12);

    AudioTestCapture cap;
    CHECK(cap.Create(&eng));
    eng.SetNotifyWindow(cap.hwnd, cap.endMsg);
    eng.SetFadeNotify(cap.hwnd, cap.fadeMsg);
    eng.SetVolume(50);

    for (const wchar_t* name : fixtures) {
        std::wstring path = AudioFixturePath(name);
        cap.endCount = 0;
        cap.lastEndValid = false;
        cap.lastEndPos = 0.0;
        eng.SetSpeed(1.0);
        CHECK(eng.Load(path));
        CHECK(eng.IsLoaded());
        CHECK(std::fabs(eng.GetLength() - 0.25) < 0.002);
        CHECK(eng.GetError() == AudioError::Success);
        bool isMono = std::wstring(name).find(L"mono") != std::wstring::npos;
        bool tagged = std::wstring(name).find(L".flac") != std::wstring::npos ||
                      std::wstring(name).find(L".mp3") != std::wstring::npos;
        if (tagged) {
            std::wstring meta = eng.GetFormattedMetadata();
            CHECK(meta.find(L"Test Artist") != std::wstring::npos);
            CHECK(meta.find(L"Test Tone") != std::wstring::npos);
        }
        PrimeAudioEngine(eng);
        eng.Play();
        AudioRenderStats st = RenderAudio(eng, cap, 0.25 + 0.45, 480, 4, true);
        CHECK(st.finite);
        CHECK(cap.endCount == 1);
        CHECK(cap.lastEndValid);
        CHECK(!eng.IsLoaded());
        CHECK(cap.lastEndPos > 0.22 && cap.lastEndPos < 0.28);
        CHECK(st.peak > 0.05);
        CHECK(st.rmsLoud > 0.03);
        CHECK(st.activeSpan > 11700 && st.activeSpan < 12300);
        CHECK(st.freq > 410.0 && st.freq < 470.0);
        if (isMono) CHECK(st.maxChannelDiff < 1e-5);
        else CHECK(st.maxChannelDiff > 0.001);
        CHECK(eng.UnderrunFramesForTesting() == 0);
    }
    // Unicode 路径 (中文 + 空格 + 特殊字符)
    std::wstring uniPath = tmp + L"\\中文 歌曲 #1.flac";
    CHECK(CopyFileW(AudioFixturePath(L"tone_44k_stereo.flac").c_str(), uniPath.c_str(), FALSE));
    CHECK(std::fabs(AudioEngine::ProbeDuration(uniPath) - 0.25) < 0.002);
    cap.endCount = 0;
    cap.lastEndValid = false;
    eng.SetSpeed(1.0);
    CHECK(eng.Load(uniPath));
    CHECK(eng.GetFormattedMetadata().find(L"Test Artist") != std::wstring::npos);
    PrimeAudioEngine(eng);
    eng.Play();
    AudioRenderStats uni = RenderAudio(eng, cap, 0.7, 480, 4, true);
    CHECK(uni.peak > 0.05);
    CHECK(cap.endCount == 1 && cap.lastEndValid);
    DeleteFileW(uniPath.c_str());

    eng.Cleanup();
    DeleteFileW(corrupt.c_str());
    RemoveDirectoryW(tmp.c_str());
}

void TestFolderAppend() {
    auto root = MakeTempDir();
    CHECK(!root.empty());
    if (root.empty()) return;
    auto child = root + L"\\专辑";
    CHECK(CreateDirectoryW(child.c_str(), nullptr));
    auto first = root + L"\\song.MP3";
    auto next = child + L"\\song.M4A";
    auto other = child + L"\\notes.txt";
    for (auto& file : {first, next, other}) TouchFile(file);
    SongPaths library{L"existing.wav", root + L"\\song.mp3"};
    for (int pass = 0; pass < 2; ++pass) {
        SongImport batch(library);
        const auto errors = PlaylistManager::VisitFiles(root, [&](auto& path) { batch.Append(path); });
        CHECK(errors == 0);
        CHECK(batch.unsupported == 1 && batch.added == 1 - pass && batch.duplicates == pass + 1);
        CHECK(!batch.Summary(true, errors).empty());
        CHECK(library.size() == 3 && library.front() == L"existing.wav" && library.back() == next);
    }
    PlaylistManager replacement;
    CHECK(replacement.ScanFolder(root) == 0 && replacement.GetCount() == 2);
    CHECK(replacement.ScanFolder(root + L"\\missing") == 1);
    for (auto& file : {first, next, other}) CHECK(DeleteFileW(file.c_str()));
    CHECK(RemoveDirectoryW(child.c_str()));
    CHECK(RemoveDirectoryW(root.c_str()));
}

void TestArtworkWorker() {
    auto root = MakeTempDir();
    CHECK(!root.empty());
    if (root.empty()) return;
    ArtworkLoader loader;
    auto wait = [&]() -> std::unique_ptr<ArtworkLoader::Result> {
        for (int i = 0; i < 500; ++i) {
            if (auto result = loader.Take()) return result;
            Sleep(10);
        }
        return {};
    };
    auto path = root + L"\\测试.m4a";
    TouchFile(path);
    loader.Request(nullptr, path);
    auto first = wait();
    CHECK(first && !first->bitmap && !first->cached);
    loader.Request(nullptr, path);
    auto second = wait();
    CHECK(second && !second->bitmap && second->cached);
    CHECK(CopyFileW(AudioFixturePath(L"tagged.m4a").c_str(), path.c_str(), FALSE));
    loader.Request(nullptr, path);
    auto changed = wait();
    CHECK(changed && changed->bitmap && !changed->cached);
    for (int i = 0; i < 20; ++i) {
        loader.Request(nullptr, path);
        loader.Request(nullptr, root + L"\\missing.m4a");
    }
    auto last = wait();
    CHECK(last && !last->bitmap);
    loader.Request(nullptr, path);
    loader.Request(nullptr, {});
    loader.Stop();
    CHECK(!loader.Take());
    CHECK(DeleteFileW(path.c_str()));
    CHECK(RemoveDirectoryW(root.c_str()));
}

void TestMp4Metadata() {
    const auto path = AudioFixturePath(L"tagged.m4a");
    PlaylistManager list;
    list.AddFile(path);
    auto& song = list.GetSong(0);
    CHECK(song.title == L"星光 테스트");
    CHECK(song.artist == L"测试歌手");
    CHECK(song.album == L"Beta 1 测试专辑");
    MetadataParser::TrackTags existing;
    existing.artist = "Existing";
    CHECK(MetadataParser::ParseFileTags(path, existing));
    CHECK(existing.artist == "Existing");
    CHECK(MetadataParser::ReadMp4Cover(path).size() == 46401);
    CHECK(MetadataParser::ReadMp4Cover(AudioFixturePath(L"tone_aac.m4a")).empty());
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CHECK(SUCCEEDED(init));
    HBITMAP art = LoadEmbeddedCover(path, 160);
    BITMAP bm{};
    CHECK(art && GetObjectW(art, sizeof(bm), &bm) && bm.bmWidth == 160 && bm.bmHeight == 160);
    if (art) DeleteObject(art);
    if (SUCCEEDED(init)) CoUninitialize();

    const auto dir = MakeTempDir();
    CHECK(!dir.empty());
    if (dir.empty()) return;
    const auto lrc = dir + L"\\测试歌手 - 星光 테스트.lrc";
    CHECK(WriteTextUtf8(lrc, L"[00:00.00]测试"));
    auto result = LyricMatch::Scan({{dir}}, {{path, song.title, song.artist}}, {});
    CHECK(result.matches.count(path) && result.matches.at(path).file == lrc);
    DeleteFileW(lrc.c_str());
    const auto bad = dir + L"\\bad.m4a";
    // The 64-bit moov size is larger than the enclosing file.
    const BYTE bytes[] = {0,0,0,8,'f','t','y','p',0,0,0,1,'m','o','o','v',255,255,255,255,255,255,255,255};
    HANDLE file = CreateFileW(bad.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    DWORD written = 0;
    CHECK(file != INVALID_HANDLE_VALUE && WriteFile(file, bytes, sizeof(bytes), &written, nullptr));
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    MetadataParser::TrackTags tags;
    CHECK(!MetadataParser::ParseFileTags(bad, tags));
    CHECK(MetadataParser::ReadMp4Cover(bad).empty());
    DeleteFileW(bad.c_str());
    RemoveDirectoryW(dir.c_str());
}

void TestMediaFoundation() {
    AudioEngine eng;
    CHECK(eng.InitializeOfflineForTesting());
    AudioTestCapture cap;
    CHECK(cap.Create(&eng));
    eng.SetNotifyWindow(cap.hwnd, cap.endMsg);
    eng.SetVolume(80);
    eng.SetBalanceEnabled(true);
    auto exercise = [&](const std::wstring& path, double expected) {
        const double duration = AudioEngine::ProbeDuration(path);
        CHECK(std::fabs(duration - expected) < 0.02);
        ma_decoder decoder{};
        auto cfg = ma_decoder_config_init(ma_format_f32, 2, 0);
        const auto result = OpenAudioFile(path, cfg, &decoder);
        CHECK(result == MA_SUCCESS);
        if (result != MA_SUCCESS) return;
        ma_uint64 length = 0, total = 0, got = 0;
        CHECK(ma_decoder_get_length_in_pcm_frames(&decoder, &length) == MA_SUCCESS);
        float buf[2048]{}, reference[2048]{};
        ma_result status;
        do {
            status = ma_decoder_read_pcm_frames(&decoder, buf, 1024, &got);
            if (total == 100 * 1024) std::memcpy(reference, buf, sizeof(buf));
            total += got;
        } while (status == MA_SUCCESS && got);
        CHECK(status == MA_AT_END && total == length);
        for (ma_uint64 target : {length * 9 / 10, length / 3, ma_uint64(12345), ma_uint64(0)}) {
            CHECK(ma_decoder_seek_to_pcm_frame(&decoder, target) == MA_SUCCESS);
            CHECK(ma_decoder_read_pcm_frames(&decoder, buf, 1024, &got) == MA_SUCCESS && got == 1024);
        }
        CHECK(ma_decoder_seek_to_pcm_frame(&decoder, 100 * 1024 + 137) == MA_SUCCESS);
        CHECK(ma_decoder_read_pcm_frames(&decoder, buf, 512, &got) == MA_SUCCESS && got == 512);
        double error = 0;
        for (int j = 0; j < 1024; ++j) error += std::fabs(buf[j] - reference[j + 274]);
        std::printf("M4A %.3fs frames=%llu seek MAE=%.7f\n", duration, total, error / 1024);
        CHECK(error / 1024 < 0.002);
        CloseAudioFile(&decoder);
        CHECK(eng.Load(path));
        eng.ApplyBalance();
        eng.SetPosition(2.35);
        PrimeAudioEngine(eng, 150);
        eng.Play();
        auto st = RenderAudio(eng, cap, 0.4, 480, 5, true);
        CHECK(st.finite && st.peak > 0.0001);
        CHECK(eng.GetPosition() > 2.5 && eng.GetPosition() < 3.0);
        eng.Pause();
        const auto before = cap.endCount;
        eng.SetSpeed(1.25);
        eng.SetPosition(duration - 0.5);
        PrimeAudioEngine(eng, 150);
        eng.Play();
        auto tail = RenderAudio(eng, cap, 1.2, 480, 6, true);
        CHECK(tail.finite && cap.endCount == before + 1 && cap.lastEndValid);
        CHECK(std::fabs(cap.lastEndPos - duration) < 0.05);
        eng.SetSpeed(1.0);
    };
    const auto temp = MakeTempDir();
    CHECK(!temp.empty());
    if (!temp.empty()) {
        const auto bad = temp + L"\\损坏.M4A";
        TouchFile(bad);
        CHECK(AudioEngine::ProbeDuration(bad) == 0.0);
        CHECK(!eng.Load(bad));
        CHECK(DeleteFileW(bad.c_str()));
        CHECK(RemoveDirectoryW(temp.c_str()));
    }
    exercise(AudioFixturePath(L"tone_aac.m4a"), 8);
    exercise(AudioFixturePath(L"tone_alac.m4a"), 8);
    exercise(AudioFixturePath(L"tagged.m4a"), 8);
    wchar_t dir[MAX_PATH]{};
    DWORD size = GetEnvironmentVariableW(L"MUSICPLAYER_TEST_MUSIC", dir, MAX_PATH);
    if (size && size < MAX_PATH) {
        PlaylistManager real;
        real.AddFile(std::wstring(dir) + L"\\Gee (Without Main Vocal).m4a");
        real.AddFile(std::wstring(dir) + L"\\平凡之路.m4a");
        CHECK(real.GetSong(0).artist == L"소녀시대" && real.GetSong(0).album == L"Gee");
        CHECK(real.GetSong(0).title == L"Gee (Without Main Vocal)");
        CHECK(real.GetSong(1).artist == L"朴树" && real.GetSong(1).album == L"猎户星座");
        CHECK(real.GetSong(1).title == L"平凡之路");
        exercise(std::wstring(dir) + L"\\Gee (Without Main Vocal).m4a", 201.46);
        exercise(std::wstring(dir) + L"\\平凡之路.m4a", 302.18);
    }
    CHECK(eng.Load(AudioFixturePath(L"tone_44k_stereo.wav")));
    eng.Cleanup();
}

void TestShuffleRounds() {
    const auto dir = MakeTempDir();
    CHECK(!dir.empty());
    if (dir.empty()) return;
    const auto file = dir + L"\\shuffle.mpdf";
    const auto stats = dir + L"\\plays.mpdf";
    const auto now = time(nullptr);
    CHECK(WriteTextUtf8(stats, Utf8ToWide(ListeningHistory::DateOfTime(now)) + L"\t1\trecent\n"));
    PlayHistory history;
    history.Load(stats, {{L"old",1}, {L"popular",100}});
    auto weights = history.ShuffleWeights(now);
    CHECK(weights[L"old"] > weights[L"recent"]);
    CHECK(weights[L"old"] > weights[L"popular"]);
    CHECK(weights[L"popular"] > 0 && weights[L"old"] < 1);

    SongPaths paths{L"甲", L"乙", L"丙", L"丁", L"戊"};
    ShuffleRounds rounds;
    rounds.Load(file, false, &history);
    rounds.Sync(1,paths);
    rounds.Visit(1,L"甲");
    rounds.Visit(1,L"甲");
    rounds.Sync(2,paths);
    rounds.Visit(2,L"乙");
    rounds.Visit(2,L"戊");
    CHECK(rounds.Save());
    ShuffleRounds restored;
    restored.Load(file,false,&history);
    std::reverse(paths.begin(),paths.end());
    restored.Sync(1,paths);
    CHECK(restored.Played(1)==1 && restored.Played(2)==2);
    for (int i=0; i<4; ++i) {
        auto path = restored.Next(1,paths,L"");
        CHECK(path == rounds.Next(1,paths,L"") && path != L"甲");
        rounds.Visit(1,path);
        restored.Visit(1,path);
    }
    restored.SetSmart(true);
    CHECK(restored.Played(2)==2);
    restored.Sync(2,{L"乙",L"丙",L"甲",L"新增"});
    CHECK(restored.Played(2)==1);
    std::set<std::wstring> remaining;
    for (int i=0; i<3; ++i) {
        auto path = restored.Next(2,paths,L"");
        remaining.insert(path);
        restored.Visit(2,path);
    }
    CHECK(remaining == std::set<std::wstring>({L"甲",L"丙",L"新增"}));
    CHECK(restored.Played(1)==5);
    restored.Prune(PlaylistCatalog{},2);
    CHECK(restored.Played(1)==0 && restored.Played(2)==4);

    AudioEngine audio;
    CHECK(audio.InitializeOfflineForTesting());
    PlaybackController player(audio);
    SongPaths clips{AudioFixturePath(L"tone_44k_mono.wav"),AudioFixturePath(L"tone_44k_stereo.wav"),
                    AudioFixturePath(L"tone_44k_stereo.flac")};
    player.SetMode(PlayMode::Shuffle);
    player.Rounds().Load(file,false,&history);
    player.StartQueue(8,clips);
    CHECK(player.ShufflePlayed()==1);
    for (int pass=0; pass<6; ++pass) {
        std::set<std::wstring> seen{player.CurrentPath()};
        player.SetMode(PlayMode::Shuffle);
        player.Rounds().SetSmart(pass%2==0);
        player.Next();
        seen.insert(player.CurrentPath());
        player.HandleSongEnded();
        seen.insert(player.CurrentPath());
        CHECK(seen.size()==3 && player.ShufflePlayed()==3);
        auto last = player.CurrentPath();
        player.Next();
        CHECK(player.CurrentPath()!=last && player.ShufflePlayed()==1);
    }
    CHECK(player.PlayFromList(player.CurrentIndex()));
    CHECK(player.ShufflePlayed()==1);
    player.Next();
    CHECK(player.ShufflePlayed()==2);
    auto current = player.CurrentIndex();
    auto expected = player.Rounds().Next(8,clips,player.CurrentPath());
    CHECK(player.Rounds().Save());
    player.Reset();
    player.Rounds().Load(file,false,&history);
    player.SetQueue(8,clips);
    CHECK(player.Restore(current,0,false));
    CHECK(player.ShufflePlayed()==2);
    player.Next();
    CHECK(player.CurrentPath()==expected);
    player.Reshuffle();
    CHECK(player.ShufflePlayed()==1);
    player.Reset();
    audio.Cleanup();
    DeleteFileW(file.c_str());
    DeleteFileW(stats.c_str());
    RemoveDirectoryW(dir.c_str());
}

void TestExternalMute() {
    AudioEngine eng;
    CHECK(eng.InitializeOfflineForTesting());
    AudioTestCapture cap;
    CHECK(cap.Create(&eng));
    CHECK(eng.Load(AudioFixturePath(L"tone_44k_stereo.wav")));
    PrimeAudioEngine(eng);
    eng.SetExternalMute(true);
    eng.Play();
    eng.SetVolume(62);
    auto silent = RenderAudio(eng, cap, 0.10, 480, 5, false);
    CHECK(silent.peak == 0.0);
    CHECK(eng.GetPosition() > 0 && eng.IsPlaying());
    eng.SetExternalMute(false);
    CHECK(eng.GetVolume() == 62);
    CHECK(RenderAudio(eng, cap, 0.10, 480, 5, false).peak > 0.01);
    eng.Cleanup();
}

void TestAudioSpeedMatrix() {
    AudioEngine eng;
    CHECK(eng.InitializeOfflineForTesting());
    AudioTestCapture cap;
    CHECK(cap.Create(&eng));
    eng.SetNotifyWindow(cap.hwnd, cap.endMsg);
    eng.SetFadeNotify(cap.hwnd, cap.fadeMsg);
    eng.SetVolume(50);
    std::wstring path = AudioFixturePath(L"tone_44k_stereo.wav");
    const double speeds[] = { 0.1, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 5.0, 10.0 };
    for (double speed : speeds) {
        cap.endCount = 0;
        cap.lastEndValid = false;
        cap.lastEndPos = 0.0;
        eng.SetSpeed(speed);
        CHECK(eng.Load(path));
        PrimeAudioEngine(eng);
        eng.Play();
        const double expectedSec = 0.25 / speed;
        const auto renderedAtStart = eng.GetRenderedMediaSeconds();
        AudioRenderStats st = RenderAudio(eng, cap, expectedSec + 0.45, 480, 6, true);
        CHECK(std::fabs(eng.GetRenderedMediaSeconds() - renderedAtStart - 0.25) < 0.001);
        CHECK(st.finite);
        CHECK(cap.endCount == 1);
        CHECK(cap.lastEndValid);
        CHECK(cap.lastEndPos > 0.23 && cap.lastEndPos < 0.27);
        const double expectedFrames = 0.25 * 48000.0 / speed;
        CHECK(st.activeSpan > expectedFrames * 0.96 &&
              st.activeSpan < expectedFrames * 1.04 + 100.0);
        CHECK(st.peak > 0.03);
        if (expectedFrames >= 10000.0) {
            CHECK(st.freq > 400.0 && st.freq < 480.0);
        } else {
            CHECK(st.freq > 380.0 && st.freq < 500.0);
        }
        CHECK(eng.UnderrunFramesForTesting() == 0);
        CHECK(!eng.IsLoaded());
    }
    eng.Cleanup();
}

void TestAudioPauseFadeSeekAndStale() {
    std::wstring tmp = MakeTempDir();
    CHECK(!tmp.empty());
    if (tmp.empty()) return;
    std::wstring longWav = tmp + L"\\long_1_5s.wav";
    std::wstring shortWav = tmp + L"\\short_0_2s.wav";
    CHECK(WriteTestWav(longWav, 1.5));
    CHECK(WriteTestWav(shortWav, 0.2));

    AudioEngine eng;
    CHECK(eng.InitializeOfflineForTesting());
    double speedBefore = eng.GetSpeed();
    eng.SetSpeed(std::numeric_limits<double>::quiet_NaN());
    eng.SetSpeed(std::numeric_limits<double>::infinity());
    CHECK(eng.GetSpeed() == speedBefore);
    eng.SetSpeed(1.0);
    AudioTestCapture cap;
    CHECK(cap.Create(&eng));
    eng.SetNotifyWindow(cap.hwnd, cap.endMsg);
    eng.SetFadeNotify(cap.hwnd, cap.fadeMsg);
    eng.SetVolume(100);

    CHECK(eng.Load(longWav));
    CHECK(std::fabs(eng.GetLength() - 1.5) < 0.01);
    PrimeAudioEngine(eng);
    eng.Play();
    AudioRenderStats before = RenderAudio(eng, cap, 0.3, 480, 6, false);
    CHECK(before.peak > 0.1);
    double posBefore = eng.GetPosition();
    const double heardBeforeSeek = eng.GetRenderedMediaSeconds();
    CHECK(posBefore > 0.15 && posBefore < 0.45);

    // 定位: 首次回调丢弃旧代次缓冲并输出静音, 随后从新位置继续
    eng.SetPosition(0.5);
    CHECK(std::fabs(eng.GetPosition() - 0.5) < 0.001);
    float flushBuf[480 * 2];
    std::memset(flushBuf, 0x7F, sizeof(flushBuf));
    eng.RenderOfflineForTesting(flushBuf, 480);
    double flushPeak = 0.0;
    for (float v : flushBuf) flushPeak = std::max(flushPeak, (double)std::fabs(v));
    CHECK(flushPeak == 0.0);
    CHECK(eng.GetRenderedMediaSeconds() == heardBeforeSeek);
    AudioRenderStats afterSeek = RenderAudio(eng, cap, 0.25, 480, 6, false);
    CHECK(std::fabs(eng.GetRenderedMediaSeconds() - heardBeforeSeek - (eng.GetPosition() - 0.5)) < 0.001);
    CHECK(afterSeek.peak > 0.1);
    CHECK(eng.GetPosition() > 0.62 && eng.GetPosition() < 0.95);

    // 暂停淡出 200ms
    cap.fadeCount = 0;
    cap.lastFadeValid = false;
    double fadeStart = eng.GetPosition();
    eng.PauseFade(200);
    CHECK(eng.IsFading());
    CHECK(eng.IsPlaying());
    AudioRenderStats fade = RenderAudio(eng, cap, 0.45, 480, 6, false);
    CHECK(fade.finite);
    CHECK(cap.fadeCount == 1);
    CHECK(cap.lastFadeValid);
    CHECK(!eng.IsFading());
    CHECK(!eng.IsPlaying() && eng.IsPaused());
    double fadeEnd = eng.GetPosition();
    CHECK(fadeEnd - fadeStart > 0.12 && fadeEnd - fadeStart < 0.35);

    // 暂停期间完全静音且位置不推进
    const double heardAtPause = eng.GetRenderedMediaSeconds();
    AudioRenderStats paused = RenderAudio(eng, cap, 0.15, 480, 6, false);
    CHECK(eng.GetRenderedMediaSeconds() == heardAtPause);
    CHECK(paused.peak == 0.0);
    CHECK(std::fabs(eng.GetPosition() - fadeEnd) < 1e-9);

    // PlayFade 恢复
    eng.PlayFade();
    CHECK(eng.IsPlaying() && !eng.IsPaused());
    AudioRenderStats resumed = RenderAudio(eng, cap, 0.3, 480, 6, false);
    CHECK(resumed.peak > 0.1);
    CHECK(eng.GetPosition() > fadeEnd + 0.15 && eng.GetPosition() < 1.45);

    // 过期淡出事件: 淡出完成后消息尚未处理, 此时重新播放使旧代次失效
    cap.fadeCount = 0;
    cap.lastFadeValid = false;
    cap.autoFade = false;
    eng.PauseFade(100);
    RenderAudio(eng, cap, 0.25, 480, 6, false);
    CHECK(cap.fadeCount == 1 && cap.lastFadeValid);
    WPARAM oldFadeW = cap.lastFadeW;
    LPARAM oldFadeL = cap.lastFadeL;
    eng.Play();
    CHECK(!eng.IsFading() && eng.IsPlaying());
    CHECK(!eng.MatchesStream(oldFadeW, oldFadeL));
    cap.autoFade = true;

    // 过期曲终事件: 定位后旧会话代次失效
    cap.endCount = 0;
    cap.lastEndValid = false;
    cap.autoEnd = false;
    CHECK(eng.Load(shortWav));
    PrimeAudioEngine(eng);
    eng.Play();
    AudioRenderStats ended = RenderAudio(eng, cap, 0.55, 480, 6, true);
    CHECK(ended.peak > 0.1);
    CHECK(cap.endCount == 1);
    CHECK(cap.lastEndValid);
    CHECK(cap.lastEndPos > 0.18 && cap.lastEndPos < 0.22);
    WPARAM oldEndW = cap.lastEndW;
    LPARAM oldEndL = cap.lastEndL;
    eng.SetPosition(0.0);
    CHECK(!eng.MatchesStream(oldEndW, oldEndL));
    CHECK(!eng.MatchesStream(0, 0));
    cap.autoEnd = true;
    // 定位后重新播放应产生新的曲终事件
    cap.endCount = 0;
    cap.lastEndValid = false;
    eng.Play();
    AudioRenderStats replay = RenderAudio(eng, cap, 0.55, 480, 6, true);
    CHECK(replay.peak > 0.1);
    CHECK(cap.endCount == 1 && cap.lastEndValid);
    CHECK(cap.lastEndPos > 0.18 && cap.lastEndPos < 0.22);

    // 尾部定位: 0.2s 曲目定位到 0.15s, 只播放剩余部分并自然结束一次
    CHECK(eng.Load(shortWav));
    PrimeAudioEngine(eng);
    eng.Play();
    RenderAudio(eng, cap, 0.08, 480, 6, false);
    cap.endCount = 0;
    cap.lastEndValid = false;
    eng.SetPosition(0.15);
    CHECK(std::fabs(eng.GetPosition() - 0.15) < 0.001);
    AudioRenderStats tail = RenderAudio(eng, cap, 0.35, 480, 6, true);
    CHECK(tail.peak > 0.1);
    CHECK(cap.endCount == 1 && cap.lastEndValid);
    CHECK(cap.lastEndPos > 0.18 && cap.lastEndPos < 0.22);
    eng.Cleanup();

    // 加载失败保留旧曲与位置
    AudioEngine eng2;
    CHECK(eng2.InitializeOfflineForTesting());
    AudioTestCapture cap2;
    CHECK(cap2.Create(&eng2));
    eng2.SetNotifyWindow(cap2.hwnd, cap2.endMsg);
    eng2.SetFadeNotify(cap2.hwnd, cap2.fadeMsg);
    eng2.SetVolume(100);
    CHECK(eng2.Load(longWav));
    PrimeAudioEngine(eng2);
    eng2.Play();
    RenderAudio(eng2, cap2, 0.1, 480, 4, false);
    double keepPos = eng2.GetPosition();
    CHECK(!eng2.Load(tmp + L"\\missing_file.mp3"));
    CHECK(eng2.GetError() == AudioError::FileNotFound);
    CHECK(eng2.GetErrorMessage().find(L"不存在") != std::wstring::npos);
    CHECK(eng2.IsLoaded() && eng2.IsPlaying() && !eng2.IsPaused());
    CHECK(std::fabs(eng2.GetLength() - 1.5) < 0.01);
    CHECK(std::fabs(eng2.GetPosition() - keepPos) < 1e-9);
    std::wstring corrupt = tmp + L"\\bad.wav";
    {
        HANDLE h = CreateFileW(corrupt.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        const char junk[] = "not a wav file";
        DWORD wrote = 0;
        if (h != INVALID_HANDLE_VALUE) {
            WriteFile(h, junk, (DWORD)strlen(junk), &wrote, nullptr);
            CloseHandle(h);
        }
    }
    CHECK(!eng2.Load(corrupt));
    CHECK(eng2.GetError() != AudioError::Success);
    CHECK(eng2.IsLoaded() && eng2.IsPlaying());
    AudioRenderStats still = RenderAudio(eng2, cap2, 0.2, 480, 4, false);
    CHECK(still.peak > 0.1);
    CHECK(eng2.GetPosition() > keepPos + 0.05);
    eng2.Cleanup();

    DeleteFileW(longWav.c_str());
    DeleteFileW(shortWav.c_str());
    DeleteFileW(corrupt.c_str());
    RemoveDirectoryW(tmp.c_str());
}

void TestAudioBalanceAndReplay() {
    AudioEngine eng;
    CHECK(eng.InitializeOfflineForTesting());
    AudioTestCapture cap;
    CHECK(cap.Create(&eng));
    eng.SetNotifyWindow(cap.hwnd, cap.endMsg);
    eng.SetFadeNotify(cap.hwnd, cap.fadeMsg);
    eng.SetVolume(100);
    std::wstring path = AudioFixturePath(L"tone_44k_stereo.flac");
    eng.SetSpeed(1.0);
    eng.SetBalanceEnabled(false);
    CHECK(eng.Load(path));
    eng.Play();
    AudioRenderStats off = RenderAudio(eng, cap, 0.18, 480, 4, false);
    CHECK(off.peak > 0.2);

    // 重新从头播放并启用响度平衡: 同一首更响的素材应被压低
    cap.endCount = 0;
    cap.autoEnd = false;   // 让下面手工控制状态
    eng.SetPosition(0.0);
    eng.SetBalanceEnabled(true);
    eng.ApplyBalance();
    eng.Play();
    AudioRenderStats on = RenderAudio(eng, cap, 0.18, 480, 4, false);
    CHECK(on.peak > 0.03);
    CHECK(on.rmsLoud < off.rmsLoud * 0.85);
    CHECK(GetFileAttributesW(DataFile(L"loudness").c_str()) != INVALID_FILE_ATTRIBUTES);
    // 关闭平衡恢复原始增益
    eng.SetBalanceEnabled(false);
    eng.SetPosition(0.0);
    eng.Play();
    AudioRenderStats restored = RenderAudio(eng, cap, 0.18, 480, 4, false);
    CHECK(std::fabs(restored.rmsLoud - off.rmsLoud) < off.rmsLoud * 0.05);
    eng.Cleanup();

    // 重复初始化/清理应安全
    AudioEngine again;
    CHECK(again.InitializeOfflineForTesting());
    CHECK(again.InitializeOfflineForTesting());
    again.Cleanup();
    again.Cleanup();
    CHECK(again.InitializeOfflineForTesting());
    CHECK(again.Load(AudioFixturePath(L"tone_44k_stereo.wav")));
    again.Cleanup();
    CHECK(!again.IsLoaded());
}


void TestAudioResamplerHeadroomAndFinite() {
    // 同采样率下超过 ±1 的有限浮点峰值必须原样保留（限幅在最终输出端）
    AudioResampler r;
    r.Configure(48000, 48000, 2);
    std::vector<float> in((size_t)256 * 2);
    for (int i = 0; i < 256; ++i) { in[(size_t)i * 2] = 2.0f; in[(size_t)i * 2 + 1] = -1.5f; }
    r.Push(in.data(), 256);
    std::vector<float> out;
    float buf[128];
    for (;;) {
        uint32_t n = r.Process(buf, 64, true);
        if (n == 0) break;
        for (uint32_t i = 0; i < n * 2; ++i) out.push_back(buf[i]);
    }
    CHECK(out.size() == in.size());
    double maxL = 0.0, minR = 0.0;
    bool finite = true;
    for (size_t i = 0; i + 1 < out.size(); i += 2) {
        if (!std::isfinite(out[i]) || !std::isfinite(out[i + 1])) finite = false;
        maxL = std::max(maxL, (double)out[i]);
        minR = std::min(minR, (double)out[i + 1]);
    }
    CHECK(finite);
    CHECK(maxL > 1.95 && maxL <= 2.0001);
    CHECK(minR < -1.45 && minR >= -1.5001);

    // 44.1k -> 48k 的过冲同样保留，不提前裁剪
    r.Configure(44100, 48000, 2);
    std::vector<float> wide((size_t)512 * 2);
    for (int i = 0; i < 512; ++i) { wide[(size_t)i * 2] = 2.0f; wide[(size_t)i * 2 + 1] = -3.0f; }
    r.Push(wide.data(), 512);
    double maxL48 = 0.0, minR48 = 0.0;
    bool finite48 = true;
    size_t count48 = 0;
    for (;;) {
        uint32_t n = r.Process(buf, 64, true);
        if (n == 0) break;
        for (uint32_t i = 0; i < n; ++i) {
            float l = buf[i * 2], rr = buf[i * 2 + 1];
            if (!std::isfinite(l) || !std::isfinite(rr)) finite48 = false;
            maxL48 = std::max(maxL48, (double)l);
            minR48 = std::min(minR48, (double)rr);
        }
        count48 += n;
    }
    CHECK(finite48);
    CHECK(count48 >= 557);
    CHECK(maxL48 > 1.95 && maxL48 <= 2.0001);
    CHECK(minR48 < -2.9 && minR48 >= -3.0001);

    // 全 NaN/±Inf 输入：重采样输出必须全部有限（清零），不能传出非有限值
    r.Configure(48000, 48000, 2);
    std::vector<float> bad((size_t)128 * 2);
    for (int i = 0; i < 128; ++i) {
        bad[(size_t)i * 2] = (i & 1) ? std::numeric_limits<float>::quiet_NaN()
                                     : std::numeric_limits<float>::infinity();
        bad[(size_t)i * 2 + 1] = (i & 1) ? -std::numeric_limits<float>::infinity()
                                          : std::numeric_limits<float>::quiet_NaN();
    }
    r.Push(bad.data(), 128);
    size_t badOut = 0;
    double badMaxAbs = 0.0;
    bool badFinite = true;
    for (;;) {
        uint32_t n = r.Process(buf, 64, true);
        if (n == 0) break;
        for (uint32_t i = 0; i < n * 2; ++i) {
            if (!std::isfinite(buf[i])) badFinite = false;
            badMaxAbs = std::max(badMaxAbs, (double)std::fabs(buf[i]));
        }
        badOut += n;
    }
    CHECK(badOut == 128);
    CHECK(badFinite);
    CHECK(badMaxAbs == 0.0);

    // 混合有限/非有限输入：所有输出仍有限，且有限邻域仍保留正常电平
    r.Configure(44100, 48000, 2);
    std::vector<float> mixed((size_t)300 * 2);
    for (int i = 0; i < 300; ++i) { mixed[(size_t)i * 2] = 0.5f; mixed[(size_t)i * 2 + 1] = 0.5f; }
    mixed[50 * 2] = std::numeric_limits<float>::quiet_NaN();
    mixed[60 * 2 + 1] = std::numeric_limits<float>::infinity();
    mixed[70 * 2] = -std::numeric_limits<float>::infinity();
    r.Push(mixed.data(), 300);
    bool mixedFinite = true;
    double mixedPeak = 0.0;
    for (;;) {
        uint32_t n = r.Process(buf, 64, true);
        if (n == 0) break;
        for (uint32_t i = 0; i < n * 2; ++i) {
            if (!std::isfinite(buf[i])) mixedFinite = false;
            mixedPeak = std::max(mixedPeak, (double)std::fabs(buf[i]));
        }
    }
    CHECK(mixedFinite);
    CHECK(mixedPeak > 0.4 && mixedPeak < 0.6);

    // 最终输出安全处理：NaN/Inf 归零，超幅有限值裁剪到 ±1
    CHECK(AudioEngine::FinalizeOutputForTesting(std::numeric_limits<float>::quiet_NaN()) == 0.0f);
    CHECK(AudioEngine::FinalizeOutputForTesting(std::numeric_limits<float>::infinity()) == 0.0f);
    CHECK(AudioEngine::FinalizeOutputForTesting(-std::numeric_limits<float>::infinity()) == 0.0f);
    CHECK(AudioEngine::FinalizeOutputForTesting(2.5f) == 1.0f);
    CHECK(AudioEngine::FinalizeOutputForTesting(-2.5f) == -1.0f);
    CHECK(AudioEngine::FinalizeOutputForTesting(0.25f) == 0.25f);
}

void TestAudioFinalClampAfterGain() {
    std::wstring tmp = MakeTempDir();
    CHECK(!tmp.empty());
    if (tmp.empty()) return;
    std::wstring loud = tmp + L"\\loud_0_2s.wav";
    CHECK(WriteTestWav(loud, 0.2, 44100, 2, 440.0, 0.95));
    auto renderPeak = [&](int volume) -> double {
        AudioEngine eng;
        CHECK(eng.InitializeOfflineForTesting());
        AudioTestCapture cap;
        CHECK(cap.Create(&eng));
        eng.SetNotifyWindow(cap.hwnd, cap.endMsg);
        eng.SetFadeNotify(cap.hwnd, cap.fadeMsg);
        eng.SetVolume(volume);
        eng.SetSpeed(2.0);
        CHECK(eng.Load(loud));
        PrimeAudioEngine(eng);
        eng.Play();
        AudioRenderStats st = RenderAudio(eng, cap, 0.8, 480, 4, true);
        CHECK(st.finite);
        CHECK(cap.endCount == 1 && cap.lastEndValid);
        eng.Cleanup();
        return st.peak;
    };
    // 起音过冲约 1.45×0.95≈1.45；音量 50% 后应保留未削波波形峰值≈0.72，
    // 旧实现会先在重采样器削到 1.0 再乘 0.5，峰值只能到 0.5。
    const double p50 = renderPeak(50);
    CHECK(p50 > 0.62 && p50 < 0.90);
    // 音量 80% 时 1.45×0.8>1，应在最终输出端限幅到 1.0（旧实现只能到 0.8）。
    const double p80 = renderPeak(80);
    CHECK(p80 > 0.98 && p80 <= 1.000001);
    const double p100 = renderPeak(100);
    CHECK(p100 > 0.98 && p100 <= 1.000001);
    DeleteFileW(loud.c_str());
    RemoveDirectoryW(tmp.c_str());
}

}  // namespace

static void TestLyricLayout() {
    struct Row { float height; float top = 0; };
    std::vector<Row> rows{{48}, {72}, {96}};
    for (float view : {180.0f, 401.0f, 720.0f}) {
        const float maxScroll = LyricLayout::PositionRows(rows, view, true) - view;
        CHECK(rows[0].top + 24 == view / 2);
        CHECK(rows[1].top == rows[0].top + 48);
        CHECK(rows[2].top == rows[1].top + 72);
        CHECK(rows[2].top + 48 - maxScroll == view / 2);
        std::vector<Row> single{{48}};
        CHECK(LyricLayout::PositionRows(single, view, true) == view);
        CHECK(single[0].top + 24 == view / 2);
    }
    CHECK(LyricLayout::PositionRows(rows, 401, false) == 234);
    CHECK(rows[0].top == 8 && rows[1].top == 56 && rows[2].top == 128);
    CHECK(LyricLayout::EdgePadding(80, 100) == 0);

    using namespace Gdiplus;
    GdiplusStartupInput input;
    ULONG_PTR token{};
    CHECK(GdiplusStartup(&token, &input, nullptr) == Ok);
    if (!token) return;
    {
        Bitmap bitmap(8, 8, PixelFormat32bppPARGB);
        Graphics graphics(&bitmap);
        StringFormat format;
        LyricLayout::Configure(graphics, format);
        FontFamily family(L"Microsoft YaHei UI");
        const FontFamily* face = family.GetLastStatus() == Ok ? &family : FontFamily::GenericSansSerif();
        const std::wstring text = L"Testing a long line with different font weights (example)";
        for (int dpi : {96, 120, 144, 168, 192}) {
            UiDpi px(dpi);
            CHECK(px.logical(px(780)) == 780);
            Font normal(face, (REAL)px(22), FontStyleRegular, UnitPixel);
            Font bold(face, (REAL)px(22), FontStyleBold, UnitPixel);
            bool valid = true;
            for (int width = px(240); width <= px(850); width += 3) {
                float a = LyricLayout::MeasureTextHeight(graphics, text, normal, width, format);
                float b = LyricLayout::MeasureTextHeight(graphics, text, bold, width, format);
                float reserved = LyricLayout::MainHeight(graphics, text, normal, bold, width, format);
                valid &= a > 0 && b > 0 && reserved == std::max(a, b);
            }
            CHECK(valid);
        }
    }
    GdiplusShutdown(token);
}

static void TestLyricOffset() {
    using namespace LyricOffset;
    int v = Adjust(Adjust(0, 1), 1);
    CHECK(v == 500);
    CHECK(Adjust(v, -1) == 250);
    CHECK(Adjust(v, 0) == 0);
    CHECK(Adjust(10000, 1) == 10000 && Adjust(-10000, -1) == -10000);
    CHECK(Label(-250) == L"−0.25 s" && Label(500) == L"+0.50 s");
    CHECK(Label(0) == L"0.00 s" && Label(10000) == L"+10.00 s");
    CHECK(Target(50, 0, 250, 8) == 0);
    CHECK(Target(8000, 0, -250, 8) == 8);
    auto dir = MakeTempDir();
    CHECK(!dir.empty());
    if (dir.empty()) return;
    auto file = dir + L"\\offset", lrc = dir + L"\\test.lrc";
    CHECK(WriteTextUtf8(file, L"a|-250\nb|10000\nc|10001\nd|-10001\ne|abc\nf|99\ng|500junk"));
    Store store;
    store.Load(file);
    CHECK(store.Get(L"A") == -250 && store.Get(L"b") == 10000);
    for (auto k : {L"c",L"d",L"e",L"f",L"g",L"unknown"}) CHECK(store.Get(k) == 0);
    store.Set(L"a", 0);
    store.Set(L"歌曲", 750);
    CHECK(!store.Save(file + L"\\invalid"));
    CHECK(store.Save(file));
    Store restored;
    restored.Load(file);
    CHECK(restored.Get(L"a") == 0 && restored.Get(L"歌曲") == 750 && restored.Get(L"b") == 10000);
    CHECK(ReadLinesAuto(file).size() == 2);
    CHECK(WriteTextUtf8(lrc,L"[offset:150]\n[00:01.10]A\n[00:01.10]译文\n[00:03.00]B"));
    LyricParser parser;
    CHECK(parser.LoadFile(lrc));
    for (int ms = -1000; ms <= 1000; ms += step) {
        auto t = Target(1100, parser.OffsetSeconds(), ms, 60);
        CHECK(std::abs(t - (1.25 - ms / 1000.0)) < 1e-8);
        CHECK(parser.FindIndex(Query(t, ms)) == 1);
        CHECK(parser.FindIndex(Query(t - 0.001, ms)) == -1);
        CHECK(parser.FindIndex(Query(t + 1.9, ms)) == 2);
    }
    DeleteFileW(lrc.c_str());
    DeleteFileW(file.c_str());
    CHECK(RemoveDirectoryW(dir.c_str()));
}

static void TestLyricMatching() {
    using namespace LyricMatch;
    auto dir = MakeTempDir();
    CHECK(!dir.empty());
    if (dir.empty()) return;
    auto root = dir + L"\\Lyrics", sub = root + L"\\More";
    CHECK(CreateDirectoryW(root.c_str(), nullptr));
    CHECK(CreateDirectoryW(sub.c_str(), nullptr));
    std::vector<Path> files;
    auto write = [&](Path path, Path contents) {
        CHECK(WriteTextUtf8(path, contents));
        files.push_back(path);
        return path;
    };
    auto song = dir + L"\\歌手 - 晴天.mp3";
    auto plain = write(sub + L"\\晴天（双语）.LRC", L"无时间戳歌词");
    Options opts{{root, sub}};
    std::vector<Track> tracks{{song, L"晴天", L"歌手"}};
    auto scan = [&] { return Scan(opts, tracks, {}); };
    auto hit = [&](Path path) {
        auto result = scan();
        return result.matches.size() == 1 && result.matches.at(song) == Binding{path, true};
    };
    CHECK(hit(plain));
    opts.roots.pop_back();
    opts.recursive = false;
    CHECK(scan().missing == 1);
    opts.recursive = true;
    opts.simplify = false;
    CHECK(scan().missing == 1);
    opts.simplify = true;
    LyricParser parser;
    CHECK(Valid(plain, parser) && !parser.IsSynced());
    CHECK(!Valid(write(root + L"\\晴天.lrc", L"[ti:晴天]\n[00:01]"), parser));
    CHECK(!Valid(write(root + L"\\晴天.txt", L"普通文本"), parser));
    CHECK(!Valid(write(root + L"\\空.lrc", L""), parser));
    CHECK(hit(plain));
    auto alternate = write(sub + L"\\晴天[FLAC].lrc", L"[00:01]另一版");
    CHECK(scan().pending.size() == 1 && scan().matches.empty());
    auto reverse = write(root + L"\\晴天—歌手.lrc", L"[ar:歌手]\n[00:02]歌词");
    CHECK(hit(reverse));
    auto exact = write(root + L"\\歌手-晴天.lrc", L"[00:01]歌词");
    CHECK(hit(exact));
    tracks[0].artist.clear();
    CHECK(hit(exact));
    tracks[0].path = dir + L"\\歌手 - 晴天 (Live).mp3";
    tracks[0].artist = L"歌手";
    CHECK(scan().matches.empty() && !scan().pending.empty());
    tracks[0].path = song;
    tracks[0].title = L"别的歌";
    CHECK(scan().matches.empty());
    tracks[0] = {song, L"", L""};
    CHECK(hit(exact));
    auto data = write(dir + L"\\map", song + L"|" + plain + L"\n");
    auto old = ReadMap(data);
    CHECK(old.size() == 1 && !old.at(song).automatic);
    CHECK(Scan(opts, tracks, old).manual == 1);
    auto local = write(dir + L"\\歌手 - 晴天.lrc", L"同名");
    CHECK(Resolve(old, song) == plain);
    old[song] = {reverse, true};
    CHECK(Resolve(old, song) == local);
    CHECK(Scan(opts, tracks, old).local == 1);
    old[L"D:\\Music\\X.mp3"] = {alternate, false};
    CHECK(SaveMap(data, old));
    CHECK(ReadMap(data) == old);
    CHECK(ReadMap(data).contains(L"d:\\music\\x.mp3"));
    auto lock = CreateFileW(data.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE);
    CHECK(!SaveMap(data, {}));
    CloseHandle(lock);
    CHECK(ReadMap(data) == old);
    old[song] = {dir + L"\\Gone.lrc", false};
    CHECK(Scan(opts, tracks, old).broken == 1);
    CHECK(Resolve(old, song) == old.at(song).file);
    tracks = {{dir + L"\\Night.mp3", L"Night", L"A"}};
    write(root + L"\\night (Live).lrc", L"现场版");
    write(root + L"\\Night.lrc", L"[ar:B]\n[00:01]其他歌手");
    write(root + L"\\Nightfall.lrc", L"无关");
    auto conflict = scan();
    CHECK(conflict.matches.empty() && conflict.pending.size() == 1 &&
          conflict.pending.front().files.size() == 2);
    std::stop_source cancel;
    cancel.request_stop();
    CHECK(Scan(opts, tracks, {}, cancel.get_token()).pending.empty());
    for (auto& path : files) DeleteFileW(path.c_str());
    CHECK(RemoveDirectoryW(sub.c_str()));
    CHECK(RemoveDirectoryW(root.c_str()));
    CHECK(RemoveDirectoryW(dir.c_str()));
}

int main() {
    TestLyricOffset();
    TestLyricMatching();
    TestLyricLayout();
    TestParseColor();
    TestColorToHex();
    TestHotkeyEncoding();
    TestAppInfo();
    TestPathUtil();
    TestSongImport();
    TestAudioExtension();
    TestStateStore();
    TestMetadataParser();
    TestThemePalette();
    TestWallpaperOutline();
    TestWallpaperEffects();
    TestThemeSettings();
    TestWallpaperCrop();
    TestTrayTip();
    TestTimeFormat();
    TestLoudnessCache();
    TestLoudnessAnalyzer();
    TestBatchActions();
    TestQueueSnapshot();
    TestUserPlaylists();
    TestDurationScanService();
    TestStatusBadges();
    TestSleepTimer();
    TestPlaylistOrder();
    TestStopReservation();
    TestPlaybackControllerState();
    TestAudioFixturesAndDecode();
    TestFolderAppend();
    TestArtworkWorker();
    TestMp4Metadata();
    const auto beforeMF = GetDecoderCounts();
    CHECK(KeepMediaTiming(64, true, 0, 1, 2));
    CHECK(!KeepMediaTiming(65, true, 0, 49.99, -1));
    CHECK(KeepMediaTiming(65, true, 0, 50, -1));
    CHECK(KeepMediaTiming(100, true, 0, 2, 51));
    CHECK(KeepMediaTiming(100, false, 0, 0, -1));
    LogPlaybackEvent(L"test", L"C:\\private\\测试.M4A", 1.25, 8.0);
    TestMediaFoundation();
    const auto afterMF = GetDecoderCounts();
    CHECK(afterMF.opened > beforeMF.opened);
    CHECK(afterMF.opened - beforeMF.opened == afterMF.closed - beforeMF.closed);
    ResourceMonitor monitor;
    monitor.Sample(L"test", 2, true, false, nullptr);
    monitor.enter.Add(ResourceMonitor::Clock::now());
    monitor.Sample(L"test", 2, false, true, nullptr);
#ifdef MUSICPLAYER_DIAGNOSTICS
    if (monitor.Enabled()) CHECK(monitor.enter.count == 0);
#else
    CHECK(!monitor.Enabled());
#endif
    TestShuffleRounds();
    TestExternalMute();
    TestAudioSpeedMatrix();
    TestAudioPauseFadeSeekAndStale();
    TestAudioBalanceAndReplay();
    TestAudioResamplerHeadroomAndFinite();
    TestAudioFinalClampAfterGain();
    TestAnnualReport();
    TestValidPlays();
    TestWeeklySummaries();
    TestStatsExport();
    TestMarquee();

    std::printf("%d checks, %d failure(s)\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
