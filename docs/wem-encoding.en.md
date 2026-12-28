# Audio conversion and replacement

**English** | [Русский](wem-encoding.md)

Wave Quench extracts and converts audio to WAV, FLAC, Ogg Vorbis, MP3, or WEM. When replacing a WEM, it keeps the original codec, sample rate, and channel layout where supported.

```bat
wave-quench-cli.exe convert replacement.wav --format wem --like original.wem -o converted
```

- WEM Opus (`0x3041`) is replaced with PCM at the original sample rate and channel layout. The output file may be larger.
- Loop points in the replacement audio carry over. Without loop points, looped playback repeats the whole sound.
- The replacement uses its own markers when present. Otherwise, original markers within the new duration are retained.
- When replacing a WEM that contains an `akd ` chunk, Wave Quench recalculates loudness normalization and the HDR envelope for the new audio. New WEMs encoded without `--like` do not include `akd `.


## Conversion options

| Option | How it affects the output |
| --- | --- |
| `--like <original.wem>` | Uses the original as the codec, sample rate, and channel reference. Replacing audio through a bank also takes the media's storage mode into account. |
| `--quality` | Use an integer from 0 to 10 for WEM Vorbis. Ogg Vorbis accepts values from −1 to 10. The two formats use different containers. |
| `--rate`, `--channels` | Set the sample rate and channel count for regular conversion. Without these options, the converter uses the source settings where supported. |
| `--bits` | Select the bit depth for WAV (16, 24, or 32 bits) or FLAC (16 or 24 bits). |
| `--bitrate`, `--vbr` | For MP3, select a constant bitrate in kbps or variable quality from 0 (best) to 9. |

Without a reference, new WEMs use Wwise Vorbis in mono or stereo, from 8 to 48 kHz. A Vorbis replacement uses settings compatible with the original setup. If aoTuV does not reproduce the original setup directly, Wave Quench generates a compatible Wwise Vorbis setup with computed decoder memory sizes. Opus (`0x3040`) replacements retain the codec for mono and stereo. PCM is used when the original codec or channel layout cannot be encoded.

## Loops and markers

In WAV and WEM, the `smpl` chunk holds the loop start and end. The end includes the last sample. Resampling keeps the points at the same times, rounded to the nearest frame.

The `cue ` chunk holds marker positions, and `LIST adtl` holds their labels. You can inspect them in an audio editor after exporting WAV. Encoding drops markers beyond the end of the new file. Check marker names and positions before exporting dialogue or music.

For MP3 files without padding metadata, Wave Quench keeps the duration returned by the decoder. Trailing silence can be part of the recording. Use WAV when the replacement needs an exact duration.
