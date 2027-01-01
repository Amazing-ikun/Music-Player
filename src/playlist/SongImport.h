// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "AudioFormats.h"
#include "UserPlaylistStore.h"
#include <set>

class SongImport {
public:
    explicit SongImport(SongPaths& paths)
        : paths_(paths), seen_(paths.begin(), paths.end()) {}

    void Append(const std::wstring& path) {
        const auto dot = path.find_last_of(L'.');
        if (dot == path.npos || !AudioFormats::Supports(std::wstring_view(path).substr(dot))) {
            if (unsupported == 0) example = path.substr(path.find_last_of(L"\\/") + 1);
            ++unsupported;
        } else if (!seen_.insert(path).second) {
            ++duplicates;
        } else {
            paths_.push_back(path);
            ++added;
        }
    }

    std::wstring Summary(bool folder = false, size_t errors = 0) const {
        if (!folder && !unsupported && !duplicates) return {};
        std::wstring text = L"已添加 " + std::to_wstring(added) + L" 首歌曲。";
        if (duplicates) text += L"\n已跳过 " + std::to_wstring(duplicates) + L" 首重复歌曲。";
        if (unsupported) {
            text += L"\n有 " + std::to_wstring(unsupported) + L" 个文件的扩展名不受支持或缺失。"
                    L"\n例如 " + example + L"\n支持的文件类型为 " + AudioFormats::Patterns();
        }
        if (errors) text += L"\n未能完整扫描 " + std::to_wstring(errors) + L" 个目录。";
        return text;
    }

    size_t added = 0, duplicates = 0, unsupported = 0;
private:
    SongPaths& paths_;
    std::set<std::wstring, PathLess> seen_;
    std::wstring example;
};
