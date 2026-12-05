# Wave Quench

**English** | [Русский](README.ru.md)

A Windows editor for creating game audio mods from Wwise sound banks (`.bnk`), packages (`.pck`), and standalone `.wem` files. It includes a Qt 6 desktop app and a command-line tool.

- Find events by name or ID, follow their links to sounds, and preview the original and the replacement. Search game folders through `SoundbanksInfo` and bank reports before loading the banks.
- Replace individual sounds or a whole folder of sounds. When encoding a replacement, Wave Quench uses the original codec and audio settings where supported.
- Inspect bank fields and edit properties, RTPC curves, and the contents of Random/Sequence, Switch, and Blend containers.
- Export modified files for the game or save changes as a reusable `.wqmod` project.
- Extract or batch-convert audio to WAV, FLAC, Ogg Vorbis, MP3, or WEM.
- Reconstruct an editable Wwise 2019.2 project with `.wproj`, `.wwu`, and WAV files. Wave Quench generates the project itself. Use Wwise 2019.2 to open it and build sound banks from it.

## Running on Windows

Extract the complete package and launch `WaveQuench.exe`. Run `WaveQuenchCLI.exe` from the same directory for command-line access. The `WaveQuench-Release` package includes the MSVC runtime DLLs. `WaveQuench-Release-NoMSVC` requires the Microsoft Visual C++ Redistributable (x64).

## Building

Use Visual Studio 2026 with the C++ workload, CMake 3.25 or newer, and Ninja. For the desktop app, set `QT6_HOME_64` to your Qt 6.10 or newer MSVC x64 kit. After cloning, initialize the dependencies and choose a package.

```bat
git submodule update --init --recursive
build.cmd
```

| Command | Output |
| --- | --- |
| `build.cmd portable` | `WaveQuench-Release/` with app-local MSVC DLLs |
| `build.cmd system` | `WaveQuench-Release-NoMSVC/` using the system runtime |
| `build.cmd both` | Both release packages from one build |
| `build.cmd debug` | `WaveQuench-Debug/` |
| `build.cmd cli` | `WaveQuench-CLI/` with the CLI only, requires no Qt |

To compile both apps manually, run these commands from an MSVC x64 developer prompt. The executables are built into `build/release/bin/`.

```bat
cmake --preset release -DWAVEQUENCH_BUILD_GUI=ON
cmake --build --preset release
```

## Making a sound mod

1. In **File → Open sound folder…**, select your game's audio directory. If Wave Quench finds linked `.pck` or `.wem` files, open them too so streamed sounds are available.
2. In **Events**, find an event and select its `.wem`. Preview the sound, then choose **Replace .wem…** or drop the replacement file onto the sound.
3. In **Export → Changes**, review the edits and validation messages. Choose **To a mod folder**, select an output folder, and export. The game files keep their relative folder structure.
4. Use **File → Save project** (`Ctrl+S`) to keep your edits and replacement audio in a `.wqmod` file. Reopen it with **File → Open mod project…** to continue editing.

Bundled name databases live in `WaveQuench/names/` next to the executable. Enable the ones you need under **Tools → Name bases…**.

### Known limitations

- Event and container previews apply gain along the main bus route, with volume changes from game parameters and States. Auxiliary sends and bus effects can still make the in-game mix sound different.
- Moving objects between containers, editing variants, and editing Blend tracks have been checked on files. In-game verification is still pending.
- Wwise project export targets 2019.2. The export report lists settings that could not be transferred.

## Command-line examples

Run `WaveQuenchCLI.exe` without arguments to see the full command and option list.

```bat
WaveQuenchCLI.exe info ambient.bnk
WaveQuenchCLI.exe find "game-audio" --event Gun_Shot
WaveQuenchCLI.exe extract "game-audio" --event Gun_Shot --linked --format wav -o extracted
WaveQuenchCLI.exe replace ambient.bnk --id 123456 --wem replacement.wav --linked -o mod --save-project my-mod.wqmod
WaveQuenchCLI.exe apply my-mod.wqmod -o mod
WaveQuenchCLI.exe dump ambient.bnk -o ambient.xml
WaveQuenchCLI.exe project ambient.bnk --wwise 2019.2 -o wwise-project
```

Use a WEM ID from your bank in place of `123456`.

## Documentation

- [Mod projects and the `.wqmod` format](docs/wqmod-format.md)
- [Name databases and the `.wqn` format](docs/wqn-format.md)
- [Wwise project export](docs/project-format.md)
- [Wwise files](docs/wwise-files.md), [WEM encoding](docs/wem-encoding.md), and [music playback](docs/music-playback.md)
- [Contributor guide](AGENTS.md) and [open work](IDEAS.md)

## Origin and license

Wave Quench is released under the [MIT license](LICENSE). It uses [wwiserlib](https://github.com/qirashi/wwiserlib) for bank parsing and editing. The original parser and bank format research are credited to bnnm's [wwiser](https://github.com/bnnm/wwiser).

Wave Quench also uses Qt, vgmstream and FFmpeg, miniaudio, aoTuV, libogg, libopus, LAME, miniz, and Microsoft Codicons. Third-party notices ship in the package's `licenses/` directory.
