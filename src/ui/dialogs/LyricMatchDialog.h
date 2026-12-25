// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "LyricMatch.h"

namespace LyricMatch {
// IDOK saves, IDYES also requests a scan. Other results discard the draft.
int Configure(HWND owner, Options& draft);
int Choose(HWND owner, const Path& title, const std::vector<Path>& items, bool preview);
}
