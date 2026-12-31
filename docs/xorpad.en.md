# XOR keys (xorpad.bin)

**English** | [Русский](xorpad.md)

Some Wwise games encrypt the first 24 bytes of the `BKHD` bank header with a 24-byte XOR mask (`xorpad.bin`). XOR is applied field by field in Wwise's `BKHD` read/init code; full-file encryption (such as AES) is unrelated to Wwise and is not handled by `xorpad.bin`.

These XOR masks are built into distributed Wwise Authoring and Wwise SDK builds, and there is a limited set of them. Which mask Wwise applies when generating banks is controlled by the project's license (`LicenseKey`, `enc` attribute — for example, `enc="3"` for World of Tanks).

**Games using header encryption will not load banks without that key.** Building banks in Wwise without the matching project license writes plain headers that the game ignores. For a sound mod to work in-game, you either need that project's license in Wwise (so Wwise encrypts headers natively) or you must XOR-encrypt the generated banks with the matching `xorpad.bin` — Wave Quench supports both automatic and batch application.

## Where keys come from and how they are loaded

- **XOR key bases.** Bundled keys live in `WaveQuench/xorpads/<game>/xorpad.bin` next to the executable. Under **Settings → XOR key bases** you can check for updates from GitHub and add your own `xorpad.bin` files.
- **Auto-lookup.** When you open a sound folder, Wave Quench looks for `xorpad.bin` in the selected folder and one level up.
- **Key picker, `.wqmod`, and export.** When encrypted banks need a key, the GUI lets you choose from the library, open a file, or run recovery. The key is stored in the session and in `.wqmod` (see [`.wqmod` format](wqmod-format.en.md)), and can be saved to disk via **File → Export xorpad.bin…**.
- **CLI.** Pass a known key with `--xorpad <file>`, pick a bundled key by name with `--xorpad-name <name>`, try bundled keys automatically with `--bundled-xorpad`, or request recovery with `--recover-xorpad`. If multiple bank versions pass validation, restrict the search with `--bank-version <number>` (the GUI shows a version picker).

```bat
wave-quench-cli.exe dump "game-audio" --xorpad xorpad.bin -o banks.xml
wave-quench-cli.exe dump "game-audio" --bundled-xorpad -o banks.xml
wave-quench-cli.exe dump "game-audio" --xorpad-name "World of Tanks" -o banks.xml
wave-quench-cli.exe dump "game-audio" --recover-xorpad -o banks.xml
wave-quench-cli.exe xorpad --list
wave-quench-cli.exe xorpad "game-audio" --recover -o xorpad.bin
```

## Applying a key to banks

### On mod export

Wave Quench applies the selected mode to both loose `.bnk` files and copies inside `.pck` packages:

- **`encrypt`** — encrypts headers with the session key (default when a key is loaded). Plain banks are encrypted, banks using another key are re-encrypted, and unedited banks with the same key are left untouched.
- **`keep`** — each bank keeps its original header key (default when no key is loaded).
- **`plain`** — writes headers without XOR (useful for debugging and external tools).

Banks whose header state differs from the selected mode are included in the output even without other edits. Choosing `encrypt` without a loaded key fails with an error. If the key was recovered, Wave Quench displays a warning.

- In the GUI, choose the mode under **Export settings → Bank headers**.
- In the CLI, pass `--bank-header keep|encrypt|plain` (overrides the value stored in `.wqmod`):

```bat
wave-quench-cli.exe property my.bnk --id 10002 --set Volume=0 --xorpad xorpad.bin --bank-header encrypt -o mod
wave-quench-cli.exe apply my-mod.wqmod --bank-header plain -o debug-out
```

### Batch XOR utility

To encrypt or decrypt `.bnk` files or an entire folder (for example, banks built in Wwise without the game's license) without opening a project:

- In the GUI, open **Tools → Apply XOR key…**. Pick the session key, a library key, or a custom file, and either overwrite originals (with `.bak`) or save to another folder.
- In the CLI, use `xorpad` (without `-o`, files are modified in place; `--backup` writes a `.bak` copy once before in-place edits):

```bat
wave-quench-cli.exe xorpad "banks" --xorpad xorpad.bin --encrypt -o out
wave-quench-cli.exe xorpad "banks" --xorpad xorpad.bin --decrypt --backup
wave-quench-cli.exe xorpad a.bnk b.bnk --xorpad xorpad.bin --top-only -o out
```

Processing is idempotent: banks already in the target state are skipped automatically, so double-XOR will not happen.

### Script in exported Wwise projects

When exporting a Wwise project (**File → Export → Wwise project…** or CLI `project`), **Encrypt generated bank headers (xorpad.bin)** (`--bank-header` in CLI) is enabled by default whenever a key is available. Wave Quench copies the key to `Tools/xorpad.bin`, writes an idempotent `Tools/encrypt_banks.ps1` script, and wires it into `.wproj` as a Post-Generation Step. Generated banks are encrypted automatically after each build, and already-encrypted banks (for example, when a project license is installed) are skipped. See [Wwise project export](project-format.en.md#encrypting-generated-banks-xorpad) for details.

## Key layout and recovery

For each byte, `key byte = file byte XOR original byte`. XOR applies only to the first 24 bytes of `BKHD`:

- `0–7` — `BKHD` signature and header size (plaintext, always zeros in the key).
- `8–11` — bank format version (reliably checked by parsing the bank structure).
- `12–15` — `dwSoundBankID` (from `SoundbanksInfo`/package or FNV-1 of the filename).
- `16–19` — `dwLanguageID` (from metadata, package, language folder names, or `SFX` for `Init.bnk`).
- `20–23` — flags and alignment (typically `0` before v135 and `16` from v135 for `uAlignment`/`bDeviceAllocated`).

Example from Limbo Demo (v144):

```text
424B4844 34000000 2144985C DCF3835F 02CBF4DE B724A036  encrypted header
00000000 00000000 B144985C 7065B909 3C9684C9 A724A036  xorpad.bin key
424B4844 34000000 90000000 AC963A56 3E5D7017 10000000  after XOR (BKHD, size, v144, ID, SFX, 16)
```

For reading banks alone, only the version mask (bytes `8–11`, with zeros in `12–23`) is required, whereas encrypting banks for the game requires all 24 exact bytes (or more if a game encrypts additional `BKHD` fields beyond byte 24). An exact key can also be extracted from the `BKHD` read/init code in the game binary.

During recovery, Wave Quench uses `Init.bnk`, metadata (`SoundbanksInfo`, `.pck` tables), and banks from different language folders, tries supported versions, and checks that one key consistently parses independent banks with their expected IDs. [Recovery code](../src/core/loader.cpp)

### Recovery odds and limits

- **Full game sound folder** (with `Init.bnk`, multiple language folders, and `SoundbanksInfo` or `.pck`): very high chance — in practice nearly 100% (24/24 bytes) when banks use standard flags (`0` before v135 or `16` from v135).
- **Single bank or single folder without metadata**: `dwLanguageID` bytes are often wrong (~20/24 bytes), and non-standard flags/alignment change bytes `20–23`.
- **Risk**: Wave Quench can still open a bank with a partially wrong key, but **if any bytes were recovered incorrectly, audio encrypted with that key may not work in-game**. Always prefer the original `xorpad.bin` or a key from the library.
