// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "UserPlaylistStore.h"
#include "Logger.h"
#include "TextFile.h"
#include <algorithm>
#include <string_view>
#include <set>

#include <utility>
#include <windows.h>

namespace {
constexpr DWORD MaxBytes = 32 * 1024 * 1024;

using Less = PathLess;
std::wstring Trim(const std::wstring& s) {
    auto first = s.find_first_not_of(L" \r\n\t　");
    if (first == s.npos) return {};
    return s.substr(first, s.find_last_not_of(L" \r\n\t　") - first + 1);
}
bool Valid(const PlaylistCatalog& c) {
    std::set<PlaylistId> ids;
    std::set<std::wstring, Less> groups, lists;
    auto name = [](auto& seen, const auto& n) {
        return !n.empty() && n.size() <= 100 && n == Trim(n) &&
            n.find_first_of(L"\r\n\0", 0, 3) == n.npos && seen.insert(n).second;
    };
    auto id = [&](PlaylistId n) { return n && n < c.nextId && ids.insert(n).second; };
    if (!c.nextId || !name(lists, c.libraryName)) return false;
    for (const auto& f : c.folders) {
        if (!id(f.id) || !name(groups, f.name)) return false;
        for (const auto& p : f.playlists) {
            if (!id(p.id) || !name(lists, p.name)) return false;
            std::set<std::wstring, Less> paths;
            for (const auto& path : p.paths) {
                bool absolute = path.starts_with(L"\\\\") ||
                    (path.size() > 3 && iswalpha(path[0]) && path[1] == L':' && path[2] == L'\\');
                if (!absolute || path.find_first_of(L"\r\n\0", 0, 3) != path.npos ||
                    !paths.insert(path).second) return false;
            }
        }
    }
    return true;
}
template<class T>
bool Reorder(std::vector<T>& items, PlaylistId id, size_t to) {
    auto it = std::find_if(items.begin(), items.end(), [id](auto& x){ return x.id == id; });
    if (it == items.end() || to >= items.size()) return false;
    auto target = items.begin() + to;
    if (it < target) std::rotate(it, it + 1, target + 1);
    if (it > target) std::rotate(target, it, it + 1);
    return true;
}

// V1: UTF-8，按树的前序写入。
// 末尾完整性校验用于检测截断、意外修改，不作认证用途。
std::uint32_t Checksum(const std::string& bytes) {
    std::uint32_t h = 2166136261u;
    for (unsigned char ch : bytes) h = (h ^ ch) * 16777619u;
    return h;
}
// 使用引号包围字段，逐字符转义双引号和反斜线。
void Quote(std::wstring& out, const std::wstring& value) {
    out += L'"';
    for (auto ch : value) {
        if (ch == L'"' || ch == L'\\') out += L'\\';
        out += ch;
    }
    out += L"\"\n";
}
std::wstring Encode(const PlaylistCatalog& c) {
    std::wstring out = L"MP-PLAYLISTS 1\nL " + std::to_wstring(c.nextId) + L" ";
    Quote(out,c.libraryName);
    for (const auto& f : c.folders) {
        out += L"F " + std::to_wstring(f.id) + (f.expanded ? L" 1 " : L" 0 ");
        Quote(out,f.name);
        for (const auto& p : f.playlists) {
            out += L"P " + std::to_wstring(p.id) + L" " + std::to_wstring(f.id) + L" ";
            Quote(out,p.name);
            for (const auto& path : p.paths) {
                out += L"S ";
                Quote(out,path);
            }
        }
    }
    const auto hash = Checksum(WideToUtf8(out));
    out += L"END " + std::to_wstring(hash) + L"\n";
    return out;
}

struct Reader {
    std::wstring_view text;
    bool Take(std::wstring_view s) {
        if (!text.starts_with(s)) return false;
        text.remove_prefix(s.size());
        return true;
    }
    bool Id(PlaylistId& id) {
        if (text.empty() || text.front() < L'1' || text.front() > L'9') return false;
        id = 0;
        while (!text.empty() && text.front() >= L'0' && text.front() <= L'9') {
            unsigned d = text.front() - L'0';
            if (id > (UINT64_MAX - d) / 10) return false;
            id = id * 10 + d;
            text.remove_prefix(1);
        }
        return Take(L" ");
    }
    bool Field(std::wstring& result) {
        if (!Take(L"\"")) return false;
        result.clear();
        while (!text.empty()) {
            if (Take(L"\"")) return Take(L"\n");
            if (Take(L"\\") && (text.empty() || (text.front()!=L'"' && text.front()!=L'\\'))) return false;
            result += text.front();
            text.remove_prefix(1);
        }
        return false;
    }
};
bool Decode(const std::wstring& text, PlaylistCatalog& c) {
    Reader in{text};
    if (!in.Take(L"MP-PLAYLISTS 1\nL ") || !in.Id(c.nextId) || !in.Field(c.libraryName)) return false;
    c.folders.clear();
    while (in.Take(L"F ")) {
        auto& f=c.folders.emplace_back();
        if (!in.Id(f.id)) return false;
        f.expanded=in.Take(L"1 ");
        if ((!f.expanded && !in.Take(L"0 ")) || !in.Field(f.name)) return false;
        while (in.Take(L"P ")) {
            auto& p=f.playlists.emplace_back();
            PlaylistId parent;
            if (!in.Id(p.id) || !in.Id(parent) || parent!=f.id || !in.Field(p.name)) return false;
            while (in.Take(L"S ")) if (!in.Field(p.paths.emplace_back())) return false;
        }
    }
    auto hash = Checksum(WideToUtf8(text.substr(0,text.size()-in.text.size())));
    return in.text == L"END " + std::to_wstring(hash) + L"\n" && Valid(c);
}

} // namespace

bool PathLess::operator()(const std::wstring& a, const std::wstring& b) const {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
}
bool SamePath(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}
size_t UserPlaylist::Append(const SongPaths& songs) {
    std::set<std::wstring, Less> seen(paths.begin(), paths.end());
    size_t old = paths.size();
    for (const auto& path : songs)
        if (seen.insert(path).second) paths.push_back(path);
    return paths.size() - old;
}
PlaylistFolder* PlaylistCatalog::Folder(PlaylistId id) {
    for (auto& f : folders) if (f.id == id) return &f;
    return nullptr;
}
const UserPlaylist* PlaylistCatalog::List(PlaylistId id) const {
    for (const auto& f : folders)
        for (const auto& p : f.playlists) if (p.id == id) return &p;
    return nullptr;
}
UserPlaylist* PlaylistCatalog::List(PlaylistId id) {
    return const_cast<UserPlaylist*>(std::as_const(*this).List(id));
}
PlaylistId PlaylistCatalog::CreateFolder(const std::wstring& name) {
    folders.push_back({nextId++, Trim(name)});
    return folders.back().id;
}
PlaylistId PlaylistCatalog::CreateList(PlaylistId parent, const std::wstring& name, const SongPaths& songs) {
    auto f = Folder(parent);
    if (!f) return 0;
    f->expanded = true;
    f->playlists.push_back({nextId++, Trim(name)});
    auto& p = f->playlists.back();
    p.Append(songs);
    return p.id;
}
bool PlaylistCatalog::Rename(PlaylistId id, const std::wstring& name) {
    if (id == LibraryId) libraryName = Trim(name);
    else if (auto f = Folder(id)) f->name = Trim(name);
    else if (auto p = List(id)) p->name = Trim(name);
    else return false;
    return true;
}
bool PlaylistCatalog::Erase(PlaylistId id) {
    auto matches = [id](const auto& x){ return x.id == id; };
    if (std::erase_if(folders, matches)) return true;
    for (auto& f : folders) if (std::erase_if(f.playlists, matches)) return true;
    return false;
}
bool PlaylistCatalog::Move(PlaylistId id, size_t index) {
    if (Reorder(folders, id, index)) return true;
    for (auto& f : folders) if (Reorder(f.playlists, id, index)) return true;
    return false;
}

UserPlaylistStore::UserPlaylistStore(std::wstring file) : m_file(std::move(file)) {}
bool UserPlaylistStore::Fail(const wchar_t* message) {
    m_error = message;
    WriteLog(L"%ls: %ls", message, m_file.c_str());
    return false;
}
bool UserPlaylistStore::Load() {
    m_ready = false;
    m_error.clear();
    PlaylistCatalog next;
    HANDLE h = CreateFileW(m_file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND) return Fail(L"无法读取个人歌单，已禁止写入");
    } else {
        LARGE_INTEGER size{};
        bool ok = GetFileSizeEx(h, &size) && size.QuadPart > 0 && size.QuadPart <= MaxBytes;
        std::string bytes(ok ? size.LowPart : 0, '\0');
        DWORD n = 0;
        ok = ok && ReadFile(h, bytes.data(), size.LowPart, &n, nullptr) && n == size.LowPart;
        CloseHandle(h);
        auto text = Utf8ToWide(bytes);
        if (!ok || WideToUtf8(text) != bytes || !Decode(text, next))
            return Fail(L"个人歌单文件损坏或版本不支持，已保留原文件并禁止写入");
    }
    m_data = std::move(next);
    m_ready = true;
    return true;
}
bool UserPlaylistStore::Edit(const std::function<bool(PlaylistCatalog&)>& change) {
    if (!m_ready) return false;
    auto next = m_data;
    if (!change(next) || !Valid(next)) {
        m_error = L"请检查名称是否为空、重复、超过 100 个字符，或目标是否有效。";
        return false;
    }
    auto text = Encode(next);
    auto bytes = WideToUtf8(text);
    if (bytes.size() > MaxBytes || Utf8ToWide(bytes) != text || !WriteAtomicFile(m_file, bytes))
        return Fail(L"无法保存个人歌单，已保留原数据。请检查磁盘空间和写入权限。");
    m_data = std::move(next);
    m_error.clear();
    return true;
}
