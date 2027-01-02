# Exporting a Wwise project

**English** | [Русский](project-format.md)

Open the banks and packages that make up the project, including `Init.bnk` where available. To preserve event actions that point to another bank, open the bank containing their targets too. Choose **File → Export → Wwise project…**, select Wwise `2019.2`, `2021.1`, `2023.1`, `2024.1`, or `2025.1`, and pick a new or empty destination folder.

Wave Quench creates the project without a Wwise installation. Open it in Wwise to edit it or generate sound banks. The export report lists settings that could not be transferred. Generating banks may require licenses for the plugins used in the project.

```bat
wave-quench-cli.exe project Init.bnk ambient.bnk --wwise 2023.1 -o wwise-project
```

Add `--no-audio` to write the project and source references without creating WAV files.

## Shared Originals folder for add-ons

1. Open the add-on's banks and packages. To populate the shared folder ahead of time, choose **File → Export → Extract WAV to Originals…** and select the existing Wwise project folder. Wave Quench finds `Originals` from its `.wproj` and extracts the WAVs referenced by audio sources in the open banks.
2. Open **File → Export → Wwise project…**, check **Use an existing Originals folder**, and choose the base project folder or an empty add-on subfolder inside it. Wave Quench finds `Originals` from the base project. If you choose the project folder itself, the exporter offers to create a subfolder for the new `.wproj` and Work Units.

Wave Quench can reuse the same WAV across add-ons that use identical WEM media. If a WAV already exists at the content-addressed path, Wave Quench reuses it directly without re-decoding. Open the same source banks and packages for extraction and export.

Each add-on gets its own project. If you relocate the folders, keep their relative layout or update the Originals path in Wwise. You can also enable **Export without audio** to reuse existing WAVs. The report lists any missing files.

```bat
wave-quench-cli.exe project Init.bnk addon.bnk --extract-originals --originals "C:\Wwise\Base\Originals"
wave-quench-cli.exe project Init.bnk addon.bnk --originals "C:\Wwise\Base\Originals" --wwise 2023.1 -o addon-project
```


## Names, sources, and fields

| Field or object | How to read it in the exported project |
| --- | --- |
| `ShortID`, `MediaID` | `ShortID` links a sound, container, or action to its bank ID. `MediaID` identifies the source WEM file. Event, bus, and Game Parameter IDs depend on their names. |
| `ObjectPath`, `ShortName` | The object path and original source filename in Wwise reports. Wave Quench can use them to restore object hierarchy and WAV paths. |
| `AudioFileSource`, `ActiveSource`, `VolumeOffset` | The source and selected WAV for each language. Gain differences between language copies carry over as a source `VolumeOffset`. |
| `OnSwitchChange` | The Switch behavior on a value change. In the project, 0 means Stop and 1 means Play to End. The bank's `eOnSwitchMode` uses the reverse mapping. |
| `ControlInput`, `XPos`, `YPos`, `SegmentShape` | RTPC source, point coordinates, and segment shape. A source may be a Game Parameter, modulator, or built-in MIDI parameter. |
| `PanX`, `PanY` | 2D pan curves appear in the Panner settings. |
| `PlaybackSpeed`, `MaxSoundPerInstance` | RTPC targets for music playback speed and the sound instance limit. |

When **Use WAV paths from the JSON report** is enabled (CLI `--source-paths`), Wave Quench uses a suitable relative `ShortName`. Otherwise the WAV is named after its media ID. See [Wwise reports](wwise-files.en.md#reports-from-wwise).

## Effects

Effect assignments and supported settings carry over to the project. Plugins from newer banks carry over all properties supported by the chosen target schema (`2019.2`–`2025.1`) while omitting newer-only controls and their RTPCs (for example, `2025.1` export keeps multi-band `Parametric EQ`, `ChannelLinkPercentage`, and 24 Attenuation curves with DSF, while dropping `2026.1` `Wwise Meter` `Gain`). Wave Quench recovers the [Convolution Reverb impulse response](convolution-reverb.en.md) when plugin media is available. SoundSeed Air Wind and Woosh sources carry over parameters, automation curves, deflectors, and paths. Check the report for omitted parameters and plugins.

## Encrypting generated banks (xorpad)

When the source banks use an encrypted `BKHD` header (or a `xorpad.bin` key is loaded), project export enables **Encrypt generated bank headers (xorpad.bin)** by default (in CLI, controlled by `--bank-header encrypt|keep|plain`; omitted enables encryption whenever a key is available, and `--bank-header plain` disables it).

When enabled, Wave Quench:

1. Copies the key to `Tools/xorpad.bin` and writes `Tools/encrypt_banks.ps1`.
2. Adds a Wwise Post-Generation Step (`SoundBankPostGenerateCustomCmdLines` for the `Windows` platform) in `.wproj` that runs `powershell.exe` with `Tools/encrypt_banks.ps1` after SoundBank generation.
3. After generation, the script recursively XOR-encrypts `BKHD` headers of all `.bnk` files in the output folder. It is idempotent: it checks the format version in `BKHD` and skips banks that are already encrypted, so regenerating SoundBanks will not double-XOR them.

If the key was recovered rather than loaded from a file, the export report includes a warning: if any bytes were guessed incorrectly, the generated audio may not work in-game.

### Native encryption via `LicenseKey` (World of Tanks)

Wwise ships with a limited set of built-in XOR masks and applies the right one only when the project contains an Audiokinetic-signed `LicenseKey` with the matching `enc` attribute (for example, `enc="3"` for World of Tanks). Games that use header encryption will not load banks without that key. Wave Quench does not bundle third-party commercial license keys, so it uses the Post-Generation Step by default — it works for any game and xorpad key and does not expire.

For World of Tanks, an up-to-date modding license is maintained in the [OpenWG / WoT.WWISE](https://gitlab.com/openwg/wot.wwise) repository (`license_key.txt`). If you install that key in Wwise (**Project → License Manager…**), Wwise encrypts headers natively (and lifts free-tier authoring limits). Double-XOR will not happen: `Tools/encrypt_banks.ps1` detects already-encrypted `BKHD` headers and skips them. You can also disable the Post-Generation Step in Wwise Project Settings or export with the option off (`--bank-header plain`).

### Linux and Wine

Exporting a project with `Tools/xorpad.bin` and `Tools/encrypt_banks.ps1` works identically on Linux and Windows. However, the configured `SoundBankPostGenerateCustomCmdLines` invokes `powershell.exe`, which is built into Windows but is usually missing in a Wine prefix when running Wwise Authoring on Linux. In that setup you can either:

- install the project's `LicenseKey` in Wwise (for games with a public modding license such as WoT);
- disable the Post-Generation Step in Wwise and encrypt the generated `.bnk` files separately — `Tools/encrypt_banks.ps1` uses cross-platform .NET APIs and runs natively on Linux via `pwsh Tools/encrypt_banks.ps1 -SoundBankPath <soundbanks_dir>`, or via **Tools → Apply XOR key…** (`wave-quench-cli xorpad`).

## Reading warnings

- **Action target missing.** Include the bank that contains the target in the export. If none of the open banks contains it, the target cannot be recovered from those files.
- **`NoActiveSource`.** The sound has no source for the selected language. Check that the corresponding language banks are open and look for the sound's WAV in the project.
- **`RtpcCurveClamped`.** Wwise reports that a curve point falls outside the property range. A Make-Up Gain point at −200 dB can trigger this warning even though it represents silence in the bank. Check the curve before changing the value.
- **Plugin license.** You can open the project and inspect its settings. Generating sound banks in Wwise may require a license for the effect.
