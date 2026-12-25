// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <map>
#include <stop_token>
#include <string>
#include <vector>
#include <windows.h>

class LyricParser;
namespace LyricMatch {
using Path = std::wstring;
struct Less {
    bool operator()(const Path& a, const Path& b) const {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};
struct Options {
    std::vector<Path> roots;
    bool recursive = true, enabled = true, simplify = true;
};
struct Track { Path path, title, artist; };
struct Binding {
    Path file;
    bool automatic = false;
    bool operator==(const Binding&) const = default;
};
using Map = std::map<Path, Binding, Less>;
struct Review { Path song; std::vector<Path> files; };
struct Report {
    Map matches;
    std::vector<Review> pending;
    int manual = 0, broken = 0, local = 0, missing = 0, errors = 0;
};
bool Valid(const Path& file, LyricParser& parser);
Path Resolve(const Map& map, const Path& song);
Map ReadMap(const Path& file);
bool SaveMap(const Path& file, const Map& map);
Report Scan(const Options&, const std::vector<Track>&, const Map&, std::stop_token stop = {});
}
