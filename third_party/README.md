# Third-party audio libraries

All files in this directory are vendored so that the project builds offline
from a clean source tree without external SDKs. The libraries below are
compiled into `MusicPlayer.exe` (static library / header-only); no audio DLLs
are shipped.

## miniaudio 0.11.26

- Upstream: https://github.com/mackron/miniaudio
- Tag / commit: `0.11.26` (`877ea4a7c2601c7b0f2a44e83dfac42e6470fea6`)
- Files: `miniaudio/miniaudio.h`, `miniaudio/miniaudio.c`, `miniaudio/LICENSE.txt`
- SHA-256 (`miniaudio.h`): `5b325f7d1a6fd72f94294963a441e2442887bc43f63df796a12c4a75f38b22c6`
- License: Public Domain (Unlicense) or MIT No Attribution (MIT-0), at your choice;
  this project uses it under MIT-0. See `miniaudio/LICENSE.txt`.
- Local changes: none to the library sources. `miniaudio.c` is only:
  `#define MINIAUDIO_IMPLEMENTATION` followed by `#include "miniaudio.h"`, so the
  implementation is compiled exactly once. Decoders used at runtime: `dr_wav`,
  `dr_flac`, `dr_mp3`; playback backend: WASAPI (shared mode, default device).

## Signalsmith Stretch 1.4.0

- Upstream: https://github.com/Signalsmith-Audio/signalsmith-stretch
- Tag / commit: `1.4.0` (`a670068d9aeb64913331d5cc29337b19a457a7df`)
- Files: `signalsmith-stretch/signalsmith-stretch.h`, `LICENSE.txt`, `SUPPORT.txt`
- SHA-256 (`signalsmith-stretch.h`): `45a0b93b1e00257014d48e7ae494ec4e604f56b4ee15189a355cd9794653a37d`
- License: MIT, Copyright (c) 2022 Geraint Luff / Signalsmith Audio Ltd.
  See `signalsmith-stretch/LICENSE.txt`.
- Local changes: none. Used from `src/audio/AudioEngine.cpp` only when speed != 1.

## Signalsmith Linear 0.6.6

- Upstream: https://github.com/Signalsmith-Audio/linear
- Tag / commit: `0.6.6` (`7bb1c8f36794d6980080ce817c91f8da8fe56a66`)
- Files: `signalsmith-linear/{approx.h,fft.h,linear.h,stft.h}`, `LICENSE.txt`
- SHA-256: `stft.h` `c186bb805ba931c16b8da98eb1ccf66afa28117c18d3a31223948013ad88d0c8`,
  `fft.h` `af0df3ff84c6f69ec00f09e0e53634b7ccacd3198a4acb2b482cb7d93854d207`,
  `linear.h` `88b95d8cc319acbbde75efcda65c981cae187e5ff09eb75f2eee2b379d899056`,
  `approx.h` `bc3e6dfb911ac50fb5841784b5633751fc14ae9b0f881a88b427c60c7a628cf1`
- License: MIT, Copyright (c) 2025 Signalsmith Audio. See `signalsmith-linear/LICENSE.txt`.
- Local changes: none. Header-only FFT/STFT implementation included through
  `signalsmith-stretch.h` (`#include "signalsmith-linear/stft.h"`).
