# Wave Quench

**English** | [Русский](README.ru.md)

A Windows editor for creating game audio mods from Wwise sound banks (`.bnk`), packages (`.pck`), and standalone `.wem` files. It includes a Qt 6 desktop app and a command-line tool.

- Find events by name or ID, follow their links to sounds, and preview the original and the replacement. Search game folders through `SoundbanksInfo` and bank reports before loading the banks.
- Replace individual sounds or a whole folder of sounds. When encoding a replacement, Wave Quench uses the original codec and audio settings where supported.
- Inspect bank fields and edit properties, RTPC curves, and the contents of Random/Sequence, Switch, and Blend containers.
- Export modified files for the game or save changes as a reusable `.wqmod` project.
- Extract or batch-convert audio to WAV, FLAC, Ogg Vorbis, MP3, or WEM.
- Reconstruct an editable Wwise project with `.wproj`, `.wwu`, and WAV files. In **File → Export → Wwise project…**, choose 2019.2 or 2023.1 (Beta). Wave Quench writes either format directly.
- Compare two versions of game audio in **Tools → Compare versions**, including banks, packages, objects, events and audio.
- Preview interactive music with Switch, State and RTPC controls. See [interactive music preview](docs/music-playback.en.md).

## Running on Windows

Extract `WaveQuench-Release-Portable` and launch `WaveQuench.exe` or `WaveQuenchCLI.exe`. The standalone `WaveQuench-Release-Portable-CLI` package contains only the command-line application and its dependencies. Both portable packages include the MSVC runtime.

## Building

Use Visual Studio 2026 with the C++ workload, CMake 3.25 or newer, and Ninja. For the desktop app, set `QT6_HOME_64` to your Qt 6.10 or newer MSVC x64 kit. After cloning, initialize the dependencies and open the build menu.

```bat
git submodule update --init --recursive
build.cmd
```

| Menu | Command | Output |
| --- | --- | --- |
| 0 / Enter | `build.cmd release` | `WaveQuench-Release/` |
| 1 | `build.cmd debug` | `WaveQuench-Debug/` |
| 2 | `build.cmd release cli` or `build.cmd cli` | `WaveQuench-Release-CLI/` |
| 3 | `build.cmd debug cli` | `WaveQuench-Debug-CLI/` |
| 4 | `build.cmd portable` | `WaveQuench-Release-Portable/` |
| 5 | `build.cmd portable cli` | `WaveQuench-Release-Portable-CLI/` |

Local modes update their output folders in place and use the MSVC runtime installed on the development machine. Portable modes recreate their package folder and include the Release runtime. Adding `cli` builds only the command-line tool and requires no Qt.

The Release variants share the compilation cache in `build/release/`. Debug uses `build/debug/`. Removing an output folder only causes it to be repackaged on the next run. Compilation reuses up-to-date objects from its cache.

### CMake presets

To compile both apps manually, run these commands from an MSVC x64 developer prompt. The executables are built into `build/release/bin/`. Use the `debug` preset for Debug or set `-DWAVEQUENCH_BUILD_GUI=OFF` for CLI-only builds.

```bat
chcp 65001
cmake --preset release -DWAVEQUENCH_BUILD_GUI=ON
cmake --build --preset release
```

Use the UTF-8 code page for both configure and build so Ninja can read MSVC's localized header dependencies.
On the first run, `build.cmd` refreshes an older CMake cache and cleans its build outputs once. For a manual build
with an older cache, add `--fresh` to configure and `--clean-first` to build once.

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
- [Contributor guide](AGENTS.md) and [code guidelines](CLAUDE.en.md)
- [Icon sources](resources/icons/SOURCE.md) and [LAME source details](external/lame/SOURCE.md)

## Origin and license

Wave Quench is released under the [MIT license](LICENSE). It uses [wwiserlib](https://github.com/qirashi/wwiserlib) for bank parsing and editing. The original parser and bank format research are credited to bnnm's [wwiser](https://github.com/bnnm/wwiser).

Wave Quench also uses Qt, vgmstream and FFmpeg, miniaudio, aoTuV, libogg, libopus, LAME, miniz, and Microsoft Codicons. Third-party notices ship in the package's `licenses/` directory.
