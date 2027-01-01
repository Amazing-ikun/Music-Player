# Audio test fixtures

Except for the embedded project icon in tagged.m4a, these small audio files are deterministic test signals generated specifically
for MusicPlayer's automated tests. They contain no third-party music,
recordings, artwork or personal data and are released under CC0 1.0
(public domain dedication).

## Signal

- 44.1 kHz, 440 Hz sine wave, amplitude 0.5, 0.25 seconds (11,025 source frames).
- Stereo variants: left channel amplitude 0.5, right channel amplitude 0.25 (same 440 Hz phase).
  Mono variant: single channel amplitude 0.5 (decoders duplicate to both output channels).
- WAV: 16-bit PCM (RIFF/WAVE).
- FLAC: 16-bit and 24-bit lossless (`tone_44k_stereo.flac`, `tone_44k_stereo24.flac`).
- MP3: CBR 128 kbps (`tone_44k_stereo.mp3`) and VBR (`tone_44k_vbr.mp3`),
  encoded with LAME. The LAME/Xing header is kept so decoders report gapless
  duration.

## Tags

FLAC and MP3 fixtures carry `artist=Test Artist`, `title=Test Tone`,
`album=Test Album` for metadata-read checks.

## Regeneration

```python
import numpy as np, soundfile as sf
sr = 44100
n = int(round(sr * 0.25))
t = np.arange(n) / sr
x = (0.5 * np.sin(2 * np.pi * 440.0 * t)).astype(np.float32)
sf.write("tone_44k_stereo.wav", np.stack([x, x * 0.5], axis=1), sr, subtype="PCM_16")
sf.write("tone_44k_mono.wav", x, sr, subtype="PCM_16")
```

FLAC/MP3 files were encoded from `tone_44k_stereo.wav` with ffmpeg/LAME and
the tags listed above (`-c:a flac`, `-c:a libmp3lame -b:a 128k`,
`-c:a libmp3lame -q:a 4`).

MP3 is a lossy codec, so its decoded sample values are approximate; tests
allow small amplitude/padding tolerances for MP3 and check exact frame counts
for WAV/FLAC.

The M4A fixtures are 8-second 44.1 kHz stereo test tones generated with FFmpeg (lavfi sine at 440 Hz, stereo PCM, then encoded with aac or alac). They exercise the Windows Media Foundation backend.

tagged.m4a uses the tone_aac audio with Unicode iTunes metadata and the unmodified 256px PNG entry of src/app/icon.ico under the project license.
