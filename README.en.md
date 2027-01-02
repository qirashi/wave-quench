# Wave Quench

**English** | [Русский](README.md)

An editor for creating game audio mods from Wwise sound banks (`.bnk`), packages (`.pck`), and standalone `.wem` files. Available on Windows and Linux.

- Find events by name or ID, follow their links to sounds, and preview the original and the replacement. Search game folders through `SoundbanksInfo` and bank reports before loading the banks.
- Replace individual sounds or a whole folder of sounds. When encoding a replacement, Wave Quench uses the original codec and audio settings where supported.
- Inspect bank fields and edit properties, RTPC curves, and the contents of Random/Sequence, Switch, and Blend containers.
- Export modified files for the game or save changes as a reusable `.wqmod` project.
- Extract or batch-convert audio to WAV, FLAC, Ogg Vorbis, MP3, or WEM.
- Reconstruct an editable Wwise project with `.wproj`, `.wwu`, and WAV files. In **File → Export → Wwise project…**, choose 2019.2, 2021.1, 2023.1, 2024.1, or 2025.1. Wave Quench writes all five formats directly.
- Compare two versions of game audio in **Tools → Compare versions**, including banks, packages, objects, events and audio.
- Preview interactive music with Switch, State and RTPC controls. See [interactive music preview](docs/music-playback.en.md).

## Running

Extract the package, preserving its directory structure and symbolic links.

- **Windows** — `wave-quench.exe` or `wave-quench-cli.exe`.
- **Linux** — `./wave-quench` or `./wave-quench-cli`. [Runtime dependencies](docs/build.en.md#running-the-linux-build).

## Making a sound mod

1. In **File → Open sound folder…**, select your game's audio directory. If Wave Quench finds linked `.pck` or `.wem` files, open them too so streamed sounds are available.
2. Select an event in **Events**. Preview the sound in **Contents**, then choose **Replace sound…** from its context menu or drop the replacement file onto the sound.
3. In **Export → Changes**, review the edits and validation messages. Choose **To a mod folder**, select an output folder, and export. The game files keep their relative folder structure.
4. Use **File → Save project** (`Ctrl+S`) to keep your edits and replacement audio in a `.wqmod` file. Reopen it with **File → Open mod project…** to continue editing.

Bundled `.wqn` name bases live in `WaveQuench/names/` next to the executable. Enable the ones you need under **Settings → Name bases**. See [Name bases and the bundled wwiser dictionary](docs/wqn-format.en.md) for all lookup locations.

### Known limitations

- Games with encrypted `BKHD` headers will not load banks without the matching `xorpad.bin` (or the corresponding project license in Wwise). Wave Quench includes a key library, batch encryption/decryption, and key recovery. [More about `xorpad.bin`](docs/xorpad.en.md).
- Event and container previews apply gain along the main bus route, with volume changes from game parameters and States. Auxiliary sends and bus effects can still make the in-game mix sound different.
- The Wwise export report lists settings that could not be transferred. See [Wwise project export](docs/project-format.en.md) for export options.
- Wwise exports can use one [shared Originals folder](docs/project-format.en.md#shared-originals-folder-for-add-ons) across add-ons.
- Wwise export recovers Convolution Reverb impulse responses, including surround and Ambisonic layouts. See [format coverage and limits](docs/convolution-reverb.en.md).

## Command-line examples

Run the CLI without arguments to see the commands and options. On Linux, use `./wave-quench-cli` in place of `wave-quench-cli.exe`.

```bat
wave-quench-cli.exe info ambient.bnk
wave-quench-cli.exe find "game-audio" --event Gun_Shot
wave-quench-cli.exe fnv Play_Gun_Shot
wave-quench-cli.exe fnv --id 4270212347 --prefix Play_Gun_ --max-length 4
wave-quench-cli.exe extract "game-audio" --event Gun_Shot --linked --format wav -o extracted
wave-quench-cli.exe replace ambient.bnk --id 123456 --wem replacement.wav --linked -o mod --save-project my-mod.wqmod
wave-quench-cli.exe apply my-mod.wqmod -o mod
wave-quench-cli.exe dump ambient.bnk -o ambient.xml
wave-quench-cli.exe project ambient.bnk --wwise 2019.2 -o wwise-project
```

Use a WEM ID from your bank in place of `123456`.

## Documentation

- [Building on Windows and Linux](docs/build.en.md)
- [Mod projects (.wqmod)](docs/wqmod-format.en.md)
- [Name databases and the `.wqn` format](docs/wqn-format.en.md)
- [ID calculator and name search](docs/fnv-names.en.md)
- [Wwise project export](docs/project-format.en.md)
- [Wwise files](docs/wwise-files.en.md)
- [Wwise versions and game support](docs/wwise-versions.en.md)
- [XOR keys (xorpad.bin)](docs/xorpad.en.md)
- [WEM encoding](docs/wem-encoding.en.md)
- [Interactive music preview](docs/music-playback.en.md)
- [LAME source details](external/lame/SOURCE.md)

## Origin and license

Wave Quench is released under the [MIT license](LICENSE). It uses [wwiserlib](https://github.com/qirashi/wwiserlib) for bank parsing and editing. Early research into the bank format was conducted by bnnm, the author of [wwiser](https://github.com/bnnm/wwiser).

Wave Quench also uses Qt, vgmstream and FFmpeg, miniaudio, aoTuV, libogg, libopus, LAME, and miniz. Some icons are adapted from [Microsoft Codicons 0.0.45](https://github.com/microsoft/vscode-codicons) to match the Wave Quench theme. Third-party notices ship in the package's `licenses/` directory. [Codicons CC BY 4.0 license](resources/icons/codicons-LICENSE).
