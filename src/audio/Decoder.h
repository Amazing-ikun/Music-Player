// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <string>
#include "miniaudio.h"

struct DecoderCounts {
    unsigned opened, closed, failed;
};
DecoderCounts GetDecoderCounts();
// 初始化与 CloseAudioFile 必须在同一线程执行。
void CloseAudioFile(ma_decoder* decoder);
ma_result OpenAudioFile(const std::wstring& path, ma_decoder_config config, ma_decoder* decoder);
