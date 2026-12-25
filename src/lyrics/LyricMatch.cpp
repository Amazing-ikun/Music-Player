// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "LyricMatch.h"
#include "LyricParser.h"
#include "PathUtil.h"
#include "TextFile.h"
#include <algorithm>
#include <filesystem>
#include <set>
#include <unordered_map>

namespace LyricMatch {
namespace fs = std::filesystem;

bool Valid(const Path& file, LyricParser& parser) {
    if (!PathUtil::HasExtension(file, L".lrc") || !parser.LoadFile(file)) return false;
    for (auto& line : parser.Lines())
        if (!line.text.empty()) return true;
    return false;
}

Path Resolve(const Map& map, const Path& song) {
    auto it = map.find(song);
    if (it != map.end() && !it->second.automatic) return it->second.file;
    auto local = FindLrcFile(song);
    if (!local.empty() || it == map.end()) return local;
    return it->second.file;
}

Map ReadMap(const Path& file) {
    Map result;
    for (const auto& line : ReadLinesAuto(file)) {
        auto pos = line.find(L'|');
        if (pos == Path::npos || !pos) continue;
        Path value = line.substr(pos + 1);
        bool automatic = value.ends_with(L"|auto");
        if (automatic) value.resize(value.size() - 5);
        if (!value.empty() && value.find(L'|') == Path::npos)
            result[line.substr(0, pos)] = {value, automatic};
    }
    return result;
}

bool SaveMap(const Path& file, const Map& map) {
    Path data;
    for (const auto& [song, binding] : map)
        data += song + L"|" + binding.file + (binding.automatic ? L"|auto\n" : L"\n");
    auto bytes = WideToUtf8(data);
    return (data.empty() || !bytes.empty()) && WriteAtomicFile(file, bytes);
}

namespace {
Path Key(Path s, bool simplify) {
    CharLowerBuffW(s.data(), static_cast<DWORD>(s.size()));
    std::erase_if(s, [](wchar_t c) { return iswspace(c) || c == L'　'; });
    for (auto& c : s) {
        if (c == L'（' || c == L'【' || c == L'[') c = L'(';
        if (c == L'）' || c == L'】' || c == L']') c = L')';
        if (c == L'–' || c == L'—' || c == L'－') c = L'-';
    }
    if (simplify) {
        for (auto tag : {L"(flac)", L"(320k)", L"(320kbps)", L"(双语)", L"(中英双语)",
                         L"(日中对照)", L"(中日双语)", L"(中日对照)"}) {
            for (auto pos = s.find(tag); pos != Path::npos; pos = s.find(tag))
                s.erase(pos, wcslen(tag));
        }
    }
    return s;
}

// Only use the stripped version for candidate discovery, never for acceptance.
Path Family(Path s) {
    for (auto tag : {L"live", L"remix", L"cover", L"instrumental", L"acoustic",
                     L"radioedit", L"伴奏", L"翻唱", L"现场版"}) {
        Path suffix = L"(" + Path(tag) + L")";
        if (s.ends_with(suffix)) return s.substr(0, s.size() - suffix.size());
        if (s.ends_with(tag)) return s.substr(0, s.size() - wcslen(tag));
    }
    return s;
}

struct Name {
    Path raw, title, artist;
    Name(const Track& t, bool simplify) {
        raw = Key(PathUtil::BaseNameNoExt(t.path), simplify);
        title = Key(t.title, simplify);
        artist = Key(t.artist, simplify);
        if (artist.empty() && !title.empty() && raw.size() > title.size() + 1) {
            if (raw.ends_with(L"-" + title)) artist = raw.substr(0, raw.size() - title.size() - 1);
            else if (raw.starts_with(title + L"-")) artist = raw.substr(title.size() + 1);
        }
        if (title.empty() || title == raw) {
            title = raw;
            auto dash = raw.find(L'-');
            if (dash && dash != Path::npos && dash + 1 < raw.size()) {
                auto left = raw.substr(0, dash), right = raw.substr(dash + 1);
                if (artist.empty()) artist = left;
                if (artist == left) title = right;
                else if (artist == right) title = left;
            }
        }
    }
    // Higher scores retain exact filenames over less specific title matches.
    int Score(const Path& file, const LyricParser& p, bool simplify) const {
        auto ti = Key(p.Title(), simplify), ar = Key(p.Artist(), simplify);
        if ((!ar.empty() && !artist.empty() && ar != artist) ||
            (!ti.empty() && ti != title && ti != raw)) return 0;
        if (file == raw && (title == raw || raw == artist + L"-" + title ||
                            raw == title + L"-" + artist)) return 4;
        // An embedded title may omit the Live/Remix suffix in the audio filename.
        if (Family(raw) != raw && Family(title) == title) return 0;
        if (!artist.empty() && (file == artist + L"-" + title ||
                                file == title + L"-" + artist)) return 3;
        if (file == title) return !ar.empty() && ar == artist ? 2 : 1;
        return 0;
    }
};

struct Index {
    std::unordered_map<Path, std::vector<size_t>> keys;
    std::vector<Path> files;
    // Index only keys requested by this batch. Other files cost no retained paths.
    void Request(const Name& name) {
        for (auto& part : {name.raw, name.title}) {
            auto key = Family(part);
            keys.try_emplace(key.empty() ? part : key);
        }
    }
    void Add(const fs::path& path, bool simplify) {
        auto name = Key(path.stem().wstring(), simplify);
        auto id = files.size();

        auto add = [&](const Path& part) {
            auto key = Family(part);
            if (key.empty()) key = part;
            if (key.empty()) return;
            auto it = keys.find(key);
            if (it == keys.end()) return;
            if (id == files.size()) files.push_back(path.wstring());
            auto& ids = it->second;
            if (ids.empty() || ids.back() != id) ids.push_back(id);
        };
        add(name);
        auto dash = name.find(L'-');
        if (dash != Path::npos) {
            add(name.substr(0, dash));
            add(name.substr(dash + 1));
        }
    }
    void Build(const Options& opts, int& errors, std::stop_token stop) {
        std::vector<Path> dirs = opts.roots;
        std::set<Path, Less> visited;
        while (!dirs.empty() && !stop.stop_requested()) {
            fs::path dir = fs::path(dirs.back()).lexically_normal();
            dirs.pop_back();
            if (!visited.insert(dir.wstring()).second) continue;
            std::error_code ec;
            for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
                if (stop.stop_requested()) return;
                auto path = it->path();
                auto attr = GetFileAttributesW(path.c_str());
                if (attr == INVALID_FILE_ATTRIBUTES) { ++errors; continue; }
                if (attr & FILE_ATTRIBUTE_REPARSE_POINT) continue;
                if (attr & FILE_ATTRIBUTE_DIRECTORY) {
                    if (opts.recursive) dirs.push_back(path.wstring());
                } else if (PathUtil::HasExtension(path.wstring(), L".lrc"))
                    Add(path, opts.simplify);
            }
            if (ec) ++errors;
        }
    }
};
} // namespace

Report Scan(const Options& opts, const std::vector<Track>& tracks, const Map& map, std::stop_token stop) {
    Report out;
    Index index;
    for (const auto& t : tracks) {
        if (stop.stop_requested()) return out;
        index.Request(Name(t, opts.simplify));
    }
    index.Build(opts, out.errors, stop);
    for (const auto& t : tracks) {
        if (stop.stop_requested()) break;
        LyricParser parser;
        auto old = map.find(t.path);
        if (old != map.end() && !old->second.automatic) {
            if (Valid(old->second.file, parser)) ++out.manual;
            else ++out.broken;
            continue;
        }
        auto local = FindLrcFile(t.path);
        if (!local.empty()) {
            if (Valid(local, parser)) ++out.local;
            else ++out.broken;
            continue;
        }
        Name name(t, opts.simplify);
        std::set<size_t> ids;
        for (auto& key : {name.raw, name.title}) {
            auto family = Family(key);
            auto it = index.keys.find(family.empty() ? key : family);
            if (it != index.keys.end()) ids.insert(it->second.begin(), it->second.end());
        }
        Review review{t.path, {}};
        int best = 0, winners = 0;
        Path winner;
        for (auto id : ids) {
            if (stop.stop_requested()) return out;
            auto& file = index.files[id];
            if (!Valid(file, parser)) { ++out.errors; continue; }
            auto stem = Key(PathUtil::BaseNameNoExt(file), opts.simplify);
            int score = name.Score(stem, parser, opts.simplify);
            review.files.push_back(file);
            if (score > best) { best = score; winner = file; winners = 1; }
            else if (score == best) ++winners;
        }
        if (best && winners == 1) out.matches[t.path] = {winner, true};
        else if (!review.files.empty()) out.pending.push_back(std::move(review));
        else if (old != map.end() && Valid(old->second.file, parser))
            out.matches[t.path] = old->second;
        else ++out.missing;
    }
    return out;
}
}
