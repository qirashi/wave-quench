# WEM encoding notes

**English** | [Русский](wem-encoding.md)

This reference covers the built-in encoder (`src/audio/wem_encoder.cpp`, `wem_vorbis.cpp`, `wem_setup.cpp`, and `wem_decoder_memory.cpp`; other codecs in `wem_opus.cpp`, `wem_pcm.cpp`, and `adpcm_encoder.cpp`). The results come from 233,000 RIFF files from Tanks Blitz, Mir Tankov, and Atomic Heart, and a conversion matrix run in Wwise 2019.2.9.

## Matching the original

- aoTuV b6.03 encodes the audio. Wwise uses the same libvorbis fork, and the Wwise codebooks come from it.
- Blitz uses four setup packets, from mono and stereo at two sample rate classes. The 22–24 kHz class uses block sizes 512/1024, and 32–48 kHz uses 256/2048. aoTuV quality 0.7 reproduces all four packets byte for byte. The encoder tries qualities 0–10 and retains those with the original's setup. If none matches, it reports an error and does not write a file.
- Below 24 kHz, several qualities share a setup (5–10, or all qualities at 8–11 kHz). The encoder picks the one whose new audio, measured over the first 30 seconds, comes closest to the original's bytes per frame. With the same source, it chose the Wwise quality in all 170 matrix cases, with file sizes within 3% of Wwise. If the original has no complete packet, as in a short prefetch, it uses 0.7 or the nearest matching quality.
- Re-encoding the original audio at the same quality uses 2–20% fewer bytes because some signal was already discarded. This is roughly one quality step. Estimating from the original audio matched 33 of 116 test cases, or 89 with the best correction. The remaining estimates were within one step.
- The Wwise library has 34 duplicate codebooks under different indices. When replacing audio, the encoder verifies the codebook contents and preserves the original indices.
- The replacement inherits the channel count, sample rate, channel layout, setup, block sizes, decoder memory sizes, and the FNV-1 setup hash.
- The encoder recalculates sample count, extra samples in the final block, largest packet, bytes per second, start and end offsets, and the seek table. It retains the original seek interval and writes an entry once at least one interval has elapsed since the previous entry.
- Input can be anything vgmstream and FFmpeg decode. Channel conversion averages stereo to mono and copies mono to both stereo channels. A Kaiser-windowed sinc filter resamples the audio.
- vgmstream does not pass files of 4 KB or less to FFmpeg. For these files, the decoder pads to 4 KB plus one byte and retries. The decoded audio matches byte for byte.
- File opening, format detection, and codec initialization are serialized. Initializing two FFmpeg codecs at once triggered an assertion and terminated the process. Decoding runs in parallel.
- Tests confirmed sample-accurate length without a shift, 25–34 dB SNR, similar size, and a prefetch that exactly matches the start of the new `.wem`. Playback worked in Tanks Blitz on 9 November 2026.

## Loops

All 5,171 looped `.wem` files examined in Tanks Blitz and Mir Tankov followed these rules.

- A 60-byte `smpl` chunk between `fmt ` and `data` holds one forward loop. The end is the last sample of the loop, inclusive. All fields are zero except the loop boundaries and the sample period field, where Wwise writes the sample rate. Without `smpl`, playback loops the whole sound.
- Loop fields in `fmt ` use packet offsets. The start is at `0x1C`, the end at `0x20`, and extra frame counts at `0x24` and `0x26`. Offsets are relative to the setup after the seek table. The audio start at `0x2C` is relative to the start of `data`, including the seek table.
  - The loop start uses the last packet after which the decoder reaches or falls before the loop start. `0x24` counts frames from there to the loop start.
  - The loop end uses the offset after the first packet that reaches the exclusive end (`smpl` end + 1). `0x26` counts excess decoded frames.
  - Without a loop, these offsets identify the first packet and the end of data. `0x24` is 0 and `0x26` is the extra frame count of the final block.
- The encoder reads the loop from the input WAV or `.wem` `smpl` chunk. Resampling keeps the same times rounded to frames.
- WAV extraction and conversion write a sample period in nanoseconds as specified by WAV.

## Markers

These rules were derived from 173 Mir Tankov and 320 Tanks Blitz `.wem` files with cue markers.

- Wwise chunk order is `fmt `, `smpl`, `cue `, `LIST`, `data`. `JUNK` and `akd ` can appear between them. The encoder omits `akd ` HDR and loudness analysis data.
- For a `cue ` point, `fccChunk` is `data`, both chunk and block starts are 0, and the frame is stored in `dwPosition`. Wwise sets `dwSampleOffset` to 0, whereas WAV editors put the frame there. Cue numbering follows the source WAV and can start at 0 or 1.
- Marker names use `labl` entries inside `LIST adtl`. Each holds the cue number and a null-terminated string, with even chunk alignment. The sampled files had no other `adtl` entries.
- Frame numbers use the WEM sample rate. Wwise retains markers after the end of the audio, as seen in 21 Mir Tankov Opus files. The built-in encoder discards them.
- Replacement markers come from the input audio when available and retain their times after resampling. Otherwise the encoder keeps the original markers. Games can use these names, for example training voice markers such as `#story_mode.sm_voiceovers:…` and `#end` in Mir Tankov.

## Other codecs

Mir Tankov uses Vorbis (~62,000 files), Opus `0x3040` (~32,000), and PTADPCM `0x8311` (~3,400). Tanks Blitz and Atomic Heart use Vorbis in the samples. The Callisto Protocol uses PTADPCM (~78,000) and PCM (~39,000, up to 6 channels). A bank source's `ulPluginID` is `(codec << 16) | 1`. Its codec values are PCM 1, ADPCM 2 (both IMA and PTADPCM), Vorbis 4, Opus `0x13`, and WEM Opus `0x14`. The game uses this source field to select a decoder. Replacing a WEM with another codec updates every source that uses it.

**Opus `0x3040`** (Wwise 2019.2, 731 complete files from Mir Tankov, no exceptions):

- `data` holds standard Ogg Opus with serial number 0. OpusHead uses version 1, pre-skip 312, an input rate of 48000, and mapping family 0. OpusTags has the vendor `Wwise` and no comments. Header packets occupy their own pages. Audio uses one page per second, 50 packets of 20 ms, with a granule position at multiples of 48000. The last page's granule position is pre-skip plus frame count.
- Packets are 20 ms CELT fullband, with Hybrid mode for mono speech around 32 kbit/s. Observed bitrates were 32–42 kbit/s mono and 68–74 kbit/s stereo.
- `fmt ` has `0x24` bytes. It stores tag, channel count, 48000 Hz, bytes per second, block size 0, bits 0, `cbSize` `0x10`, zero at `0x12`, channel layout at `0x14`, frame count at `0x18`, last Ogg page offset in `data` at `0x1C`, and frame count plus pre-skip at `0x20`. Bytes per second is `data` size × 48000 / frames, rounded down.
- The built-in encoder uses libopus 1.4, VBR, the original's bytes per second × 8 as bitrate, and complexity 10. Counting the Ogg pages makes files roughly 1% larger. Mono and stereo are supported. Other layouts need mapping families and channel orders for which there are no samples, so those originals receive PCM replacements.

**PTADPCM `0x8311`** (Wwise 2019.1+, Mir Tankov). `fmt ` has `0x18` bytes, a block size of `0x24` × channels, 4 bits, `cbSize` 6, zero at `0x12`, and channel layout at `0x14`. Each block uses `0x24` bytes per channel for 64 audio frames. It holds two integer samples, the step index, and then nibbles. The prediction is 2 × latest − previous sample. Step and next-index tables match vgmstream. The encoder searches initial indices 0–11 and picks the closest nibble for each sample. It copies `fmt ` from the original. PTADPCM stores the sample rate as the `smpl` period, as Vorbis does.

**IMA ADPCM `0x0002`** (older Wwise, with no samples in the test games). A block uses `0x24` bytes per channel for the sample, index, zero, and 63 IMA nibbles, with the final nibble unused. Delta is (2 × code + 1) × step / 8. This format was checked with the built-in code and vgmstream.

**PCM** is the 16-bit fallback for codecs the encoder cannot write. It uses the Wwise `0xFFFE` `fmt ` of `0x18` bytes with the original channel layout, and is about the size of a WAV.

## Encoding without an original

- The three Vorbis sample games use 14 setups. The decoder memory fields (`0x34`, `0x38`) are constant for each setup.
- Wwise quality equals aoTuV quality × 10. A `WwiseConsole convert-external-source` matrix with `QualityFactor` 0–10, rates 16/22.05/24/32/44.1/48 kHz, and mono/stereo produced every game setup. The games use qualities 4, 5, 7, 8, and 9. Atomic Heart (Wwise 2021.1, v140) uses the same setups and `0x42` header.
- Mono Q0 and Q1 with 256/2048 blocks use the residue codebook indices from Wwise 2023.1.4. At 26, 28, 32, 44.1, and 48 kHz, all ten setups matched byte for byte both when encoding a new WEM and when replacing audio with `convert --like`. Decoding preserved the sample rate, frame count, and test tone.
- Decoder memory depends on quality, mono/stereo, and the sample rate class. Blocks are 512/512 through 12 kHz, 512/1024 at 16–24 kHz (1024/1024 at Q0), and 256/2048 from 26 kHz. Wwise does not encode above 48 kHz. Three and four channels use mono setup and mono decoder allocation. The table shows `alloc/alloc64`.

| | Q0 | Q1 | Q2 | Q3 | Q4 | Q5 | Q6 | Q7 | Q8 | Q9 | Q10 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| Mono ≤24 kHz | 16452/16848 | 17692/18116 | ← | ← | ← | 18892/19332 | ← | ← | ← | ← | ← |
| Mono 256/2048 | 17892/18292 | 15492/15892 | 16192/16616 | 16872/17296 | 18180/18636 | 19956/20436 | 20128/20608 | 18436/18916 | 20904/21400 | 21480/21976 | ← |
| Stereo ≤24 kHz | 13268/13680 | 13076/13492 | ← | ← | ← | 15920/16360 | ← | ← | ← | ← | ← |
| Stereo ≥32 kHz | 15116/15532 | 13300/13716 | 14316/14764 | 14540/14988 | 16080/16560 | 16596/17076 | 18240/18736 | ← | 19488/19984 | 19776/20272 | ← |

- Channel layouts at `0x14` include mono `0x4101`, stereo `0x3102`, three channels `0xB103`, and four channels `0x603104`. Custom layouts such as `0xC102` and `0x8101` come from authoring settings.
- The Wwise seek interval defaults to 16,384 frames. WoTB uses 1,024 as a conversion setting.
- Even without resampling, encoded files are 0.5–0.6% smaller than Wwise's output. They use the same setup and format and are readable by vgmstream.
- With the same source, quality, and sample rate, Wave Quench and Wwise yielded the same setup, memory sizes, block sizes, and channel layout in all 252 converter test cases.

## Research tools

The temporary tools consisted of a header scanner for `.bnk`, `.pck`, and `.wem`, and a `WwiseConsole convert-external-source` matrix using `.wsources` files and custom ShareSets in `Conversion Settings/Default Work Unit.wwu`. The Vorbis `<ConversionPlugin PluginName="Vorbis">` specified `QualityFactor`.
