// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#include "PathUtil.h"

#include <cwctype>

namespace {

std::wstring ToLower(std::wstring s) {
    for (auto& c : s) c = towlower(c);
    return s;
}

}  // namespace

namespace PathUtil {

std::wstring DisplayName(const std::wstring& path) {
    size_t pos = path.rfind(L'\\');
    if (pos == std::wstring::npos) pos = path.rfind(L'/');
    std::wstring file = (pos == std::wstring::npos) ? path : path.substr(pos + 1);
    size_t dot = file.rfind(L'.');
    if (dot != std::wstring::npos) {
        std::wstring ext = ToLower(file.substr(dot));
        if (ext == L".mp3" || ext == L".flac" || ext == L".wav")
            file = file.substr(0, dot);
    }
    return file;
}

std::wstring BaseNameNoExt(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    std::wstring file = (slash == std::wstring::npos) ? path : path.substr(slash + 1);
    size_t dot = file.rfind(L'.');
    if (dot != std::wstring::npos) file = file.substr(0, dot);
    return file;
}

bool HasExtension(const std::wstring& path, const wchar_t* ext) {
    size_t dot = path.rfind(L'.');
    if (dot == std::wstring::npos) return false;
    return ToLower(path.substr(dot)) == ToLower(ext ? ext : L"");
}

}  // namespace PathUtil
