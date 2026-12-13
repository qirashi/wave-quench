# Convolution Reverb impulse responses

**English** | [Русский](convolution-reverb.md)

Wave Quench recovers the processed impulse response from plugin media and links the WAV under `Originals/Plugins/Wwise Convolution Reverb/Wave Quench`. The filename includes the media ID and a fingerprint of its bytes. Shared Originals reuse a WAV at the same path and report a difference if the existing file has different contents. Missing or invalid media leaves the effect settings in the project and produces an export warning.

## Plugin media

These are little-endian layouts. The channel count is the low byte of `AkChannelConfig`, the configuration type occupies bits 8–11, and the standard speaker mask starts at bit 12.

| Offset | Type | Field |
|---|---|---|
| 0 | uint16 | Samples per convolution partition |
| 2 | uint16 | Spectrum format |
| 4 | uint32 | FFT size, the next power of two at or above twice the partition size minus one |
| 8 | uint32 | Sample rate |
| 12 | uint32 | `AkChannelConfig` |
| 16 | uint32 | Number of generated partitions |
| 20 | float32 | Decay estimate in seconds, extrapolated from the −5 and −35 dB envelope positions |
| 24 | float32 | Signal peak level in dB after authoring transformations |
| 28 | uint32 | Number of stored partitions |
| 32 | uint32 | Total complex coefficients per channel, clamped to at least 2 by the optimizer |
| 36 | uint16 | Maximum complex coefficients per partition, with a generator-dependent minimum |
| 38–47 | bytes | Zero in the inspected writer and Windows samples |

| Type | Coefficients | Partition reconstruction | Evidence |
|---|---|---|---|
| 0 | Float32 | Overlap-save, second half at partition size | Windows runtime analysis and synthetic test |
| 1 | IEEE binary16 | Overlap-add, first partition-sized segment | Authoring code and synthetic test |
| 2 | Upper 16 bits of Float32 | Overlap-add, first partition-sized segment | Windows runtime, real banks, and Wwise 2019.2 regeneration |
| 3 | Float32 | Overlap-save, second segment at partition size | Authoring code and synthetic test |

Types 0, 2 and 3 have a uint16 bin count per stored partition immediately after the 48-byte header. The payload begins at the next 16-byte boundary. Type 1 extends the header to 128 bytes and writes each count twice as uint16 in units of four bytes. Its payload is aligned to 128 bytes. The payload stores channels first, then partitions, then interleaved real and imaginary values. DC is real and the Nyquist bin is omitted. The inverse transform uses the ordinary positive-exponent inverse DFT with scaling by the reciprocal FFT size.

The authoring optimizer rounds nonzero Type 1 and Type 2 counts up to multiples of 32 and 16 bins, respectively. It can remove high bins, whole partitions, or all coefficients. A fully suppressed IR still has a partition table and can have a header total of 2 with zero payload bytes. Type 0 generates a final overlap-save partition containing the previous block and a zero new segment. The decoder drops its zero-padded segment when that final partition is present. The inspected Type 3 generator pads both counts to at least ten, including after optimization of the stored count. Padding and the lack of an original sample count limit duration recovery. The PCM length follows the stored timeline.

The WAV approximates the processed IR. Spectral omissions and quantization are irreversible in general. The two overlapping views in Type 0/3 do not establish an exact unfiltered input when the retained bins differ. Wwise can change the coefficient count and samples slightly on regeneration.

## Channels and authoring properties

Standard configurations store LFE last in the media. Wave Quench restores WAV speaker order and writes the explicit mask. It also writes an explicit zero mask for anonymous channels. Complete Ambisonic orders 0–3 use 1, 4, 9 and 16 ACN/SN3D channels in the media. Export converts to FuMa/MaxN with a WAVE_FORMAT_EXTENSIBLE Ambisonic B-format subtype. Importing that WAV in Wave Quench restores ACN/SN3D. In the exported effect, the low 32 bits of the `int64` property `ChannelConfigOverride` hold `AkChannelConfig`. The high 32 bits are set to 2 for FuMa. Wwise 2019.2 also accepted ACN/SN3D when given a plain WAV and an explicit Ambisonic configuration with high word 1.

Wwise 2019.2 reads `SoundEngineBlockSizeDefault`. The examined 2023.1 XML and authoring code use `SoundEngineBlockSize`. The exporter restores the applicable block size and sets the supported nondefault sample rate through `SoundEngineSampleRateDefault`. It sets the stop time to the WAV duration and disables automatic IR level curves and additional spectral pruning. Start time, channel selection, stretch and additional IR gain use the authoring defaults of zero, As Input, 100%, and 0 dB. The separately serialized runtime parameter `AlgoTypeSelect` is carried with the effect. All-zero recovered responses use PCM16 because Wwise 2019.2 can generate nonfinite coefficients from an entirely silent float WAV.

## Verification

The full cycle was run with Wwise 2019.2.14.7616, BNK v135. Generated cases included short, exact and partial partitions, boundary impulses, a sine wave, decaying noise, silence, spectral pruning, an amplified response, and 32 kHz output. Mono, stereo, 2.1, quad, 5.0, 5.1, 7.1, anonymous layouts, and all four Ambisonic orders were regenerated. A 300-frame partition produced a 1024-point FFT in both banks. A shared Originals folder was reused by a second project and both projects generated banks.

The Mir Tankov game banks `env_Mountain`, `env_Forest`, and `env_Hangar` were exported and regenerated in Wwise 2019.2. Their original and regenerated channel responses had minimum correlations of 0.99958, 0.99916, and 0.99838, respectively. The largest sample error across these three comparisons was 0.00662. Offline convolution with a swept sine, using both halves of each Type 2 partition, gave a relative RMS error of 2.37–2.38% for those banks. The four FuMa orders kept their channel configuration on regeneration, with a minimum channel correlation of 0.99957.

The persistent audio tests use an independent forward DFT for Types 0–3 and cover phase, gain, silence, damaged data, speaker order, WAV read/write, and Ambisonic normalization. Type 0 still needs an original bank sample for a full round trip. Types 1 and 3 need banks and runtime tests from their target platforms. Authoring round trips for Wwise 2023.1 are outside this verification.
