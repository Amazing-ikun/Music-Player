// SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
#pragma once
#include <string>

// 播放时间格式: m:ss 或 h:mm:ss
std::wstring FormatTime(double seconds);

// 列表时长格式: 未知时长返回 "--:--"
std::wstring FormatDuration(double seconds);
