# Wwise files in a game

**English** | [Русский](wwise-files.md)

## How a game finds a sound

Game code posts an **Event** by ID or by name, which Wwise converts to the same ID. The Event runs **Actions** such as Play, Stop, and SetState. An Action targets an **object**, such as a sound or container. A sound's **source** identifies a `.wem` file by ID.

The chain from Event to Action to object to `.wem` must stay intact. Wwise resolves IDs without filenames. A game can also read Wwise reports, as described below.

- IDs for Events, buses, Switch and State groups and values, Game Parameters, and Triggers are 32-bit FNV-1 hashes of lowercase names. A matching name can be found by testing its hash.
- Sounds, containers, and `.wem` files have randomly assigned IDs. Their names need a source such as a Wwise report.
- Game code knows its own Event IDs. A mod changes Events the game already posts unless the game code also changes.

## Formats

### `.bnk` sound bank

A bank stores sound logic in sections.

| Section | Contents |
|---|---|
| `BKHD` | Bank format version, bank ID, language |
| `HIRC` | Events, Actions, sounds, containers, buses, music, attenuations, and effects |
| `DIDX` + `DATA` | Embedded `.wem` files. The index lists ID, offset, and size. `DATA` holds the bytes. |
| `STID` | Bank names |
| `STMG`, `ENVS`, `INIT` | Global settings, obstruction curves, and the plugin list in `Init.bnk` |

The game loads **`Init.bnk`** first. It contains buses, States, Game Parameters, Switch Groups, and plugins. The other banks depend on it for playback.

The **bank format version** changes with Wwise releases. Examples include v46 for Wwise 2009.3, v135 for 2019.2, v140 for 2021.1, v150 for 2023.1, v172 for 2025.1, and v176 for 2026.1. Field layouts differ by version, and a game uses banks of its own format version. [Wwise versions and game support table](wwise-versions.en.md).

### `.pck` file package

A Wwise archive with an `AKPK` header and tables for:

- Languages (from ID to language name).
- Banks.
- Streamed `.wem` files.
- External Sources with 64-bit IDs, in releases that include this table.

Each entry has an ID, language, offset, and size. An ID can occur once per language. Wwise uses binary search, so the tables are sorted by ID and language. It looks up banks by the hash of the name without its extension.

Wwise checks loaded packages before loose files. A separate `<id>.wem` or `.bnk` cannot override an entry with the same ID in a loaded package.

### `.wem` audio

WEM uses RIFF/WAVE with Wwise codecs. The `fmt ` chunk holds the format code.

| Code | Codec |
|---|---|
| `0xFFFF` | Wwise Vorbis, the most common in the sample games |
| `0x3040` | Opus |
| `0x3041` | WEM Opus |
| `0x0002` | ADPCM |
| `0x8311` | PTADPCM |
| `0x0001`, `0xFFFE` | PCM |

Wwise Vorbis uses compressed headers and external Wwise codebooks. The file contains setup data, a seek table, and decoder memory sizes. Encode the audio as `.wem` for the game to play it. Renaming an `.ogg` leaves its format unchanged.

`smpl` contains loop points, `cue ` and `LIST` hold markers, and `akd ` holds HDR loudness analysis data. [WEM encoding notes](wem-encoding.en.md)

### Reports from Wwise

Wwise generates `SoundbanksInfo.xml/.json` and per-bank `<bank>.xml/.json/.txt` reports at build time. The Wwise runtime does not read them. Game code can use them to find:

- Names and `ObjectPath` values for Events, buses, Switches, States, and Game Parameters.
- Which `.wem` files belong to each bank and how they are stored.
- For each media file, its source WAV name, language, and prefetched size (`PrefetchSize`).
- Event durations, attenuation radii, and aux sends.

`SoundbanksInfo` covers every bank and can reach hundreds of megabytes for a large game. `<bank>.*` is written when per-bank reports are enabled. XML and JSON carry the same information.

Wave Quench uses report names in the bank tree. An unnamed Sound with a single known source WAV can show that file's name next to its ID. A bank with a numeric filename can also show its name when the report has a name with the same ShortID.

Wave Quench automatically reads `ObjectPath` from available reports. When a report exists in both formats, XML fills in paths missing from JSON. Paths are matched by ShortID.

When exporting a standalone Wwise project, **Use WAV paths from the JSON report** keeps `ShortName` filenames and folders under `Originals/SFX` or the corresponding voice language. In the CLI, use `--source-paths`. A WAV with no usable relative path in JSON keeps the usual filename based on its media ID.

Some games omit these reports or leave them unused. Games that read them can build their audio lookup as follows:

- **Finding the bank for an Event.** `IncludedEvents` identifies the bank to load. Events absent from the report do not play. An Event listed in two banks can make loading the whole report fail.
- **Opening a bank package.** The game opens `<bank>.pck` with the bank if its reported Events have `ReferencedStreamedFiles` or `ExcludedMemoryFiles`. With neither, the package can stay closed and streamed audio stays silent.
- **Preparing Events.** The game preloads media for Events with `ExcludedMemoryFiles` via PrepareEvent.
- **Report errors.** If the game cannot parse the report, Wwise audio may fail to start.

Mods that preserve the existing Events and their streams can keep the original reports. Update the report when moving an Event to another bank, adding an Event, or introducing the bank's first streamed sound.

### `Wwise_IDs.h`

A C++ header with constants mapping names to hashed IDs, including Events, buses, groups, and parameters. Sounds are absent.

### `PluginInfo.json/.xml`

Lists the plugins used by the project. Wave Quench looks for the report next to banks and packages and one folder up. When both formats exist, XML fills in data missing from JSON. Plugin details appear in effect labels and project export warnings.

## Three ways to store a WEM

A source in a bank stores a `.wem` ID and its storage method. This determines what a mod needs to replace.

1. **Embedded media.** The whole file is in the bank's `DATA`. This is common for short sounds. Replace the bank.
2. **Streamed media.** The WEM is in a `.pck` or a loose `<id>.wem` beside the banks. This is common for long sounds and music. Replace the package or loose WEM. Legacy Wwise games (`<= v88`, such as Steam *Limbo* `v46`) store loose streamed RIFF/WAVE files as `<id>.ogg` or `<id>.wav`, which linked-file discovery (`--linked`) picks up automatically.
3. **Streamed media with prefetch.** The beginning is in the bank, and the complete WEM is in the package or loose file. Playback uses the beginning while the stream loads.

For prefetch, update both copies. The bytes in the bank must match the beginning of the replacement stream exactly for the length stored in the bank. Replacing only the stream can leave the old intro, produce a click, or silence playback.

## Bank key prompt

If Wave Quench asks for `xorpad.bin` when you open a bank, the `BKHD` header is encrypted with a built-in Wwise XOR mask (enabled by the project's license). Pick a key from the bundled library, load a `xorpad.bin` file, or run recovery — see the [XOR keys reference](xorpad.en.md).

## Unreal event-based packaging

Some games, such as The Callisto Protocol, store each event's bank in an Unreal asset and keep media in separate assets. Open the extracted banks with the `<id>.wem` files next to them. Make sure to open the extracted Init bank as well if available.

## Common cases when modding

- **One WEM in multiple places.** The same ID can exist in several banks or in several languages in a package. Replacing one copy changes only playback that uses that copy.
- **Voices by language.** Localized banks and packages are often in `<language>\` folders. Package entries carry a language. The WEM ID is shared across languages, so select the intended language.
- **A bank copied into a package.** If the game loads the package copy, changing the loose bank has no effect on that playback.
- **A package-only bank.** Edit the bank inside the package when there is no loose file.
- **External Sources.** Game code supplies these files by name at runtime, for instance for radio or dialogue. Replace the files in their existing locations.

  In the Steam version of Atomic Heart, the radio WEMs are in `AtomicHeart/Content/WwiseAudio/Windows/Radio/` inside `pakchunk0-WindowsNoEditor.pak`. Create a replacement with `wave-quench-cli convert <wav> --format wem --like <original.wem> -o <folder>` and retain the original game filename. The replacements were verified by decoding. In-game playback remains unverified.

- **Music length.** A Music Track stores source duration, clip trims, segment length, and cue markers in the bank. A replacement of different length requires updating these values to avoid premature cuts or silence.
- **Loops.** Object `LoopCount` and the WEM's `smpl` points control looping. A new sound with no loop points loops over its entire duration.
- **Replacement format.** Prefer the original codec, sample rate, and channel count. See [conversion and replacement options](wem-encoding.en.md).
- **Plugin media.** `DIDX` can contain plugin-specific data. Convolution Reverb impulse responses are recovered during [project export](convolution-reverb.en.md).
- **Stale reports.** `SoundbanksInfo` and `<bank>.json` describe the original build after an edit. Games can keep using them as long as Event assignments and the banks' streamed media relationships remain valid. Tools reading names or `PrefetchSize` from the reports still see the old data.
- **First streamed sound in a bank.** In games that read a report, the bank's package may stay closed if the report lists no streams for that bank.
