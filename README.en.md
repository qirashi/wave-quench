# Wave Quench

**English** | [Русский](README.md)

An editor for creating game audio mods from Wwise sound banks (`.bnk`), packages (`.pck`), and standalone `.wem` files. The Qt 6 desktop app and command-line tool build on Windows and Linux.

- Find events by name or ID, follow their links to sounds, and preview the original and the replacement. Search game folders through `SoundbanksInfo` and bank reports before loading the banks.
- Replace individual sounds or a whole folder of sounds. When encoding a replacement, Wave Quench uses the original codec and audio settings where supported.
- Inspect bank fields and edit properties, RTPC curves, and the contents of Random/Sequence, Switch, and Blend containers.
- Export modified files for the game or save changes as a reusable `.wqmod` project.
- Extract or batch-convert audio to WAV, FLAC, Ogg Vorbis, MP3, or WEM.
- Reconstruct an editable Wwise project with `.wproj`, `.wwu`, and WAV files. In **File → Export → Wwise project…**, choose 2019.2 or 2023.1 (Beta). Wave Quench writes either format directly.
- Compare two versions of game audio in **Tools → Compare versions**, including banks, packages, objects, events and audio.
- Preview interactive music with Switch, State and RTPC controls. See [interactive music preview](docs/music-playback.en.md).

## Running on Windows

Extract `WaveQuench-Windows-Release-Portable` and launch `WaveQuench.exe` or `WaveQuenchCLI.exe`. The standalone `WaveQuench-Windows-Release-Portable-CLI` package contains only the command-line application and its dependencies. Both portable packages include the MSVC runtime.

## Building

See the [build guide](BUILD.md) (in Russian) for tool downloads, Windows and Linux build commands, and output folders.

## Making a sound mod

1. In **File → Open sound folder…**, select your game's audio directory. If Wave Quench finds linked `.pck` or `.wem` files, open them too so streamed sounds are available.
2. In **Events**, find an event and select its `.wem`. Preview the sound, then choose **Replace .wem…** or drop the replacement file onto the sound.
3. In **Export → Changes**, review the edits and validation messages. Choose **To a mod folder**, select an output folder, and export. The game files keep their relative folder structure.
4. Use **File → Save project** (`Ctrl+S`) to keep your edits and replacement audio in a `.wqmod` file. Reopen it with **File → Open mod project…** to continue editing.

Bundled `.wqn` name bases live in `WaveQuench/names/` next to the executable. Enable the ones you need under **Tools → Name bases…**. See [Name bases and the bundled wwiser dictionary](docs/wqn-format.en.md) for all lookup locations.

### Known limitations

Banks with encrypted headers may require `xorpad.bin`. The GUI can load or recover a key and reuse it for the session. Automatic recovery can be inaccurate. [Key lookup, recovery, and verification](docs/xorpad.en.md)

- Event and container previews apply gain along the main bus route, with volume changes from game parameters and States. Auxiliary sends and bus effects can still make the in-game mix sound different.
- Moving objects between containers, editing variants, and editing Blend tracks have been checked on files. In-game verification is still pending.
- The Wwise export report lists settings that could not be transferred. See [Wwise project formats](docs/project-format.en.md) for version-specific details.
- Wwise exports can use one [shared Originals folder](docs/project-format.en.md#shared-originals-folder-for-add-ons) across add-ons.
- Wwise export recovers Convolution Reverb impulse responses, including surround and Ambisonic layouts verified in Wwise 2019.2. See [format coverage and limits](docs/convolution-reverb.en.md).

## Command-line examples

Run `WaveQuenchCLI.exe` without arguments to see the full command and option list.

```bat
WaveQuenchCLI.exe info ambient.bnk
WaveQuenchCLI.exe find "game-audio" --event Gun_Shot
WaveQuenchCLI.exe fnv Play_Gun_Shot
WaveQuenchCLI.exe fnv --id 142204735 --prefix Play_ --max-length 6
WaveQuenchCLI.exe extract "game-audio" --event Gun_Shot --linked --format wav -o extracted
WaveQuenchCLI.exe replace ambient.bnk --id 123456 --wem replacement.wav --linked -o mod --save-project my-mod.wqmod
WaveQuenchCLI.exe apply my-mod.wqmod -o mod
WaveQuenchCLI.exe dump ambient.bnk -o ambient.xml
WaveQuenchCLI.exe project ambient.bnk --wwise 2019.2 -o wwise-project
```

Use a WEM ID from your bank in place of `123456`.

## Documentation

- [Mod projects and the `.wqmod` format](docs/wqmod-format.en.md)
- [Name databases and the `.wqn` format](docs/wqn-format.en.md)
- [Recovering `xorpad.bin`](docs/xorpad.en.md)
- [Wwise project export](docs/project-format.en.md)
- [Wwise files](docs/wwise-files.en.md)
- [WEM encoding](docs/wem-encoding.en.md)
- [Interactive music preview](docs/music-playback.en.md)
- [Interface localization](docs/localization.en.md)
- [Contributor guide](AGENTS.md) and [code guidelines](CLAUDE.md)
- [Icon sources](resources/icons/SOURCE.md) and [LAME source details](external/lame/SOURCE.md)

## Origin and license

Wave Quench is released under the [MIT license](LICENSE). It uses [wwiserlib](https://github.com/qirashi/wwiserlib) for bank parsing and editing. The original parser and bank format research are credited to bnnm's [wwiser](https://github.com/bnnm/wwiser).

Wave Quench also uses Qt, vgmstream and FFmpeg, miniaudio, aoTuV, libogg, libopus, LAME, miniz, and Microsoft Codicons. Third-party notices ship in the package's `licenses/` directory.
