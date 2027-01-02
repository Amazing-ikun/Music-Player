// SPDX-License-Identifier: GPL-3.0-only
#include "ShuffleRounds.h"
#include "ListeningHistory.h"
#include "TextFile.h"
#include <algorithm>
#include <charconv>
#include <set>

void ShuffleRounds::Mix(SongPaths& paths) {
    if (paths.size() < 2) return;
    if (!smart || !history) {
        std::shuffle(paths.begin(), paths.end(), rng);
        return;
    }
    // Exponential clocks give a weighted permutation without replacement.
    auto stats = history->ShuffleWeights(std::time(nullptr));
    std::map<std::wstring, double, PathLess> weights(stats.begin(), stats.end());
    std::vector<std::pair<double, std::wstring>> keys;
    keys.reserve(paths.size());
    for (auto& path : paths) {
        auto it = weights.find(path);
        double weight = it == weights.end() ? 1.0 : it->second;
        keys.emplace_back(std::exponential_distribution<double>(weight)(rng), std::move(path));
    }
    std::sort(keys.rbegin(), keys.rend());
    for (size_t i = 0; i < paths.size(); ++i) paths[i] = std::move(keys[i].second);
}

void ShuffleRounds::SetSmart(bool enabled) {
    if (smart == enabled) return;
    smart = enabled;
    for (auto& [id, round] : rounds) Mix(round.pending);
    dirty = true;
}

void ShuffleRounds::Sync(PlaylistId id, const SongPaths& paths) {
    auto& r = rounds[id];
    std::set<std::wstring, PathLess> missing(paths.begin(), paths.end());
    auto removed = [&](const auto& path) { return missing.erase(path) == 0; };
    if (std::erase_if(r.played, removed)) dirty = true;
    if (std::erase_if(r.pending, removed)) dirty = true;
    if (missing.empty()) return;
    dirty = true;
    SongPaths added(missing.begin(), missing.end());
    Mix(added);
    if (r.pending.empty()) {
        r.pending = std::move(added);
        return;
    }
    // Randomly interleave additions without reordering the existing queue.
    SongPaths merged;
    merged.reserve(added.size() + r.pending.size());
    size_t a = 0, b = 0;
    while (a < added.size() || b < r.pending.size()) {
        size_t left = added.size() - a;
        auto draw = std::uniform_int_distribution<size_t>(0, left + r.pending.size() - b - 1);
        merged.push_back(draw(rng) < left ? std::move(added[a++]) : std::move(r.pending[b++]));
    }
    r.pending = std::move(merged);
}

void ShuffleRounds::Restart(PlaylistId id, const SongPaths& paths, const std::wstring& avoid) {
    auto& r = rounds[id];
    r.played.clear();
    r.pending = paths;
    Mix(r.pending);
    if (paths.size() > 1 && SamePath(r.pending.back(), avoid)) {
        auto index = std::uniform_int_distribution<size_t>(0, paths.size()-2)(rng);
        std::swap(r.pending[index], r.pending.back());
    }
    dirty = true;
}

void ShuffleRounds::Visit(PlaylistId id, const std::wstring& path) {
    auto& r = rounds[id];
    auto it = std::find_if(r.pending.rbegin(), r.pending.rend(),
                           [&](const auto& p) { return SamePath(p, path); });
    if (it == r.pending.rend()) return;
    r.played.push_back(std::move(*it));
    r.pending.erase(std::prev(it.base()));
    dirty = true;
}

std::wstring ShuffleRounds::Next(PlaylistId id, const SongPaths& paths, const std::wstring& avoid) {
    auto& r = rounds[id];
    if (r.pending.empty()) {
        auto previous = avoid.empty() && !r.played.empty() ? r.played.back() : avoid;
        Restart(id, paths, previous);
    }
    return r.pending.empty() ? L"" : r.pending.back();
}

int ShuffleRounds::Played(PlaylistId id) const {
    auto it = rounds.find(id);
    return it == rounds.end() ? 0 : static_cast<int>(it->second.played.size());
}

void ShuffleRounds::Prune(const PlaylistCatalog& catalog, PlaylistId active) {
    if (std::erase_if(rounds, [&](const auto& entry) {
        return entry.first != LibraryId && entry.first != active && !catalog.List(entry.first);
    })) dirty = true;
}

void ShuffleRounds::Load(const std::wstring& path, bool enabled, const PlayHistory* plays) {
    file = path;
    history = plays;
    rounds.clear();
    dirty = false;
    smart = enabled;
    auto lines = ReadLinesAuto(file);
    if (lines.empty() || (lines[0] != L"shuffle1 0" && lines[0] != L"shuffle1 1")) return;
    smart = lines[0].back() == L'1';
    Round* round = nullptr;
    for (size_t i = 1; i < lines.size(); ++i) {
        const auto& line = lines[i];
        if (line.size() < 2) continue;
        if (line[0] == L'#') {
            round = nullptr;
            auto digits = WideToUtf8(line.substr(1));
            PlaylistId id{};
            auto end = digits.data() + digits.size();
            auto parsed = std::from_chars(digits.data(), end, id);
            if (parsed.ec == std::errc{} && parsed.ptr == end) round = &rounds[id];
        } else if (round && (line[0] == L'+' || line[0] == L'-')) {
            (line[0] == L'+' ? round->played : round->pending).push_back(line.substr(1));
        }
    }
    SetSmart(enabled);
}

bool ShuffleRounds::Save() {
    if (!dirty || file.empty()) return true;
    std::string data = smart ? "shuffle1 1\n" : "shuffle1 0\n";
    for (const auto& [id, r] : rounds) {
        data += "#" + std::to_string(id) + "\n";
        for (const auto& path : r.played) data += "+" + WideToUtf8(path) + "\n";
        for (const auto& path : r.pending) data += "-" + WideToUtf8(path) + "\n";
    }
    if (!WriteAtomicFile(file, data)) return false;
    dirty = false;
    return true;
}
