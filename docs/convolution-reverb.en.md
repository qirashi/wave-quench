# Convolution Reverb impulse responses

**English** | [Русский](convolution-reverb.md)

When exporting a Wwise project, Wave Quench attempts to recover processed Convolution Reverb impulse responses as WAV files in `Originals/Plugins/Wwise Convolution Reverb/Wave Quench`. It supports surround and Ambisonic responses.

The recovered WAV represents the processed response in the bank. Regenerating the bank in Wwise may change the response. If the media is missing or damaged, export keeps the effect settings and flags the issue in its report.


## WAV channel layouts

Recovered responses may be mono, stereo, surround, or Ambisonic. A standard multichannel WAV carries its speaker layout in the channel mask. For Ambisonics orders 0–3, Wave Quench writes FuMa/MaxN B-format with 1, 4, 9, or 16 channels. When replacing the WAV, preserve its channel layout and check the impulse settings in Wwise.

## What to check in Wwise

| Property | Meaning |
| --- | --- |
| `ChannelConfigOverride` | Channel layout Wwise uses for the impulse. |
| `SoundEngineBlockSizeDefault` / `SoundEngineBlockSize` | Convolution block size. The property name depends on the Wwise version. |
| `SoundEngineSampleRateDefault` | Sample rate used for convolution. |
| End of the impulse | Export sets it to the duration of the recovered WAV. |

With a [shared Originals folder](project-format.en.md#shared-originals-folder-for-add-ons), export keeps any existing WAV at the selected path. The export report flags differences from the recovered impulse. Check that WAV if the rebuilt bank sounds different.
