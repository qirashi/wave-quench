# Recovering xorpad.bin

**English** | [Русский](xorpad.md)

Some Wwise banks require `xorpad.bin` to read their encrypted `BKHD` headers. Wave Quench recovers 24 bytes for a scheme that encrypts four 32-bit header fields. [Scheme described by wwiser](https://github.com/bnnm/wwiser/blob/master/doc/WWISER.md#encrypted-bnk-headers)

## When a key is needed

- When you open a sound folder, Wave Quench looks for `xorpad.bin` in the selected folder and then in its immediate parent.
- A mod project can store the key in its `.wqmod` file. If a bank requires a key when you open or add files, the GUI offers to select a bundled key, load a file, or recover the key. Wave Quench retries loading with that key and keeps it for the session.
- In the CLI, supply a known key with `--xorpad <file>` or request recovery with `--recover-xorpad`. If multiple bank versions pass validation, specify `--bank-version <number>`. The GUI offers a version selection dialog.

```bat
wave-quench-cli.exe dump "game-audio" --recover-xorpad -o banks.xml
wave-quench-cli.exe dump "game-audio" --xorpad xorpad.bin -o banks.xml
```

See the [`.wqmod` format reference](wqmod-format.en.md) for how projects store the key.

## How the key is derived

For each encrypted byte, `key byte = file byte XOR original byte`. A known original value determines the corresponding key bytes exactly. The library uses the byte order of the bank as inferred from the `BKHD` size. This scheme applies XOR only to header fields.

| Byte offsets | Field | Original value used for recovery |
|---|---|---|
| `0–3` | `BKHD` signature | Plaintext, so these four key bytes are zero. |
| `4–7` | `BKHD` size | Plaintext, so these four key bytes are zero. |
| `8–11` | Bank format version | The library tries supported versions above v26. An explicit version limits the search. A candidate must yield a bank with multiple sections and zero parse errors. |
| `12–15` | `dwSoundBankID` | The ID comes from a Wwise report or the package table. Otherwise, recovery uses a numeric filename or the 32-bit FNV-1 hash of the lowercase filename stem. Renamed files can give a wrong guess. |
| `16–19` | `dwLanguageID` | Through v122, recovery uses the numeric package language ID or assumes `0` for a loose bank. From v123, it hashes the language name from a report or package with FNV-1. Without metadata, it tries folder names and falls back to the hash of `SFX`. |
| `20–23` | Feedback flag or `uAltValues` | Recovery assumes a full word of `0` before v135 and `16` from v135. From v135, the lower 16 bits hold `uAlignment` and the upper 16 bits hold `bDeviceAllocated`. A nonstandard value changes these key bytes even when the version, bank ID, and language are correct. |

## Recovery order

1. Wave Quench first tries `Init.bnk` among the banks that requested a key. The conventional values for recent formats are the `Init` bank ID and the `SFX` language.
2. It then tries loose banks with an ID and a language from metadata, followed by packaged banks with a known language. It matches entries in a shared `SoundbanksInfo` report by path to distinguish banks with the same name in different languages.
3. For the remaining eligible loose banks, Wave Quench reads the first 24 bytes. For v123 and later, it hashes folder names from the bank's parent up through the opened folder, as well as compound names joined with `_`. Banks in the same folder reuse the hashes.
4. Recovery groups guesses by byte order, the encrypted version and flags words, and the implied key bytes for the bank and language IDs. It tries groups with more distinct expected languages first. The same key must parse banks from different folders and yield their expected IDs. It skips damaged banks and tries the next group if the current candidates fail validation.
5. If there is too little evidence or multiple equally supported guesses pass, recovery tries the fallback values. For loose banks without language metadata, this means the hash of `SFX` for recent versions or `0` for older versions. Packaged banks without a known language name are tried last.

`.wqn` dictionaries label languages after reading the banks. Folder-based key recovery also works with the dictionaries disabled. [Recovery code in Wave Quench](../src/core/loader.cpp)

## Accuracy

The first eight bytes are known under this scheme. Bank structure provides a strong check on the version, and independent metadata can confirm the exact bank ID and language ID. The last four bytes require the full original flags word, including alignment where present. A bank can open successfully with an incorrect ID or flags.

| WoT 2.4.2.1 test, v150 | Match against the original key |
|---|---|
| 494 banks without `Init.bnk` | 24/24 bytes (100%) |
| Two `BP21` voice folders | 24/24 bytes (100%) |
| One tested `BP21` folder or its `voiceover.bnk` alone | 20/24 bytes (83.3%). All four `dwLanguageID` bytes differed. |

In a separate WoT 2023 test, both keys opened 493 banks, but the recovered key gave `Init.bnk` a `dwLanguageID` of `1751805340` instead of `393239870` (`SFX`). Recomputing those bytes from the known language ID restored the exact key.

The percentages measure matching bytes in those tests. To guarantee a byte-for-byte result, use the original `xorpad.bin`, a known plaintext header for a bank encrypted with the same key, or independent confirmation of all four original fields. More banks improve confidence when independent evidence implies the same key bytes.

## Encrypting bank headers on export

When exporting, you can choose how bank headers are written — both for loose `.bnk` files and for copies inside `.pck` packages:

- **`keep`** — each bank keeps its original header key (plain stays plain, encrypted stays encrypted).
- **`encrypt`** — headers are encrypted with the session key (precedence: `--xorpad`/`--recover-xorpad`, then the key stored in `.wqmod`, then `xorpad.bin`). Plain banks are encrypted, banks using another key are re-encrypted, and unedited banks that already match the key are left untouched.
- **`plain`** — headers are written without XOR (useful for debugging and external tools). Decryption uses each bank's own key, so no session key is needed.

The default is `encrypt` when a key is loaded, and `keep` otherwise.

- Banks whose header state differs from the selected mode are included in the list of files to write even without other edits.
- Choosing `encrypt` without a loaded key stops export with an error instead of writing plain banks.
- If the key was recovered rather than loaded from a file, Wave Quench shows a warning because guessed `dwLanguageID` or `uAltValues` bytes will be written into game files.
- In the GUI, choose the mode under **Export settings → Bank headers**. The dropdown appears when a key is loaded, an encrypted bank is open, or a mode is explicitly stored in the project.
- In the CLI, pass `--bank-header keep|encrypt|plain`; this overrides the value stored in `.wqmod`:

```bat
wave-quench-cli.exe property my.bnk --id 10002 --set Volume=0 --xorpad xorpad.bin --bank-header encrypt -o mod
wave-quench-cli.exe apply my-mod.wqmod --bank-header plain -o debug-out
```

The `--bank-header` flag also applies to Wwise project export (`project`); see [Wwise project export](project-format.en.md#encrypting-generated-banks-xorpad).

## Batch-applying xorpad.bin to banks

To encrypt or decrypt `BKHD` headers of selected `.bnk` files or an entire folder without opening a project:

- In the GUI, open **Tools → Apply XOR key…**.
- In the CLI, use the `xorpad` command (without `-o`, files are modified in place; `--backup` writes a `.bak` copy once before in-place edits):

```bat
wave-quench-cli.exe xorpad "banks" --xorpad xorpad.bin --encrypt -o out
wave-quench-cli.exe xorpad "banks" --xorpad xorpad.bin --decrypt --backup
wave-quench-cli.exe xorpad a.bnk b.bnk --xorpad xorpad.bin --top-only -o out
```

Banks already in the target state are skipped automatically.
