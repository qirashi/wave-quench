# Wwise versions and game support

**English** | [Русский](wwise-versions.md)

Check a bank version with `wave-quench-cli.exe info <file.bnk>` or the `BKHD` header in the GUI. For encrypted headers, see [xorpad.en.md](xorpad.en.md). Project export natively writes `2019.2`, `2021.1`, `2023.1`, `2024.1`, and `2025.1` ([project-format.en.md](project-format.en.md)); newer Wwise releases migrate them upward.

## Verified versions

- **✅ 2019.2 (`v135`), 2021.1 (`v140`), 2023.1 (`v150`), 2024.1 (`v154`), 2025.1 (`v172`)** — full support + native `.wproj` export (schemas `97` / `103` / `119` / `123` / `133`). Real games: World of Tanks Blitz / Tanks Blitz (`v135`), World of Tanks (`v150`, requires `xorpad.bin`), Atomic Heart and The Callisto Protocol (`v140`, in-game launch unverified).
- **✅ 2022.1 (`v145`), 2026.1 (`v176`)** — verified on Wwise-generated banks (parsing, `check`, `.wem` replacement, export, and bank regeneration in Wwise; native `.wproj` export is not yet added — use `2021.1` / `2025.1` and migrate upward).
- **🟡 2009.3 (`v46`)** — verified on the full Steam release of **Limbo** (3 unencrypted banks, 19,468 objects, 1,503 events, 1,793 embedded and 16 loose streamed `.ogg`/`.wav` RIFF/WAVE files; exported `2019.2`/`2023.1` projects load without errors; distinct from encrypted *Limbo Demo* `v144`).

## Version table

| Wwise branch | Bank version | Example games | Confidence | Wave Quench support |
| :--- | :--- | :--- | :--- | :--- |
| **2007.3–2012.2** | `26`–`72` | **Limbo** (Steam, `v46`, unencrypted), Xbox 360 / PS3 era releases | 🟢 `v46` / 🟡 rest | 🟡 `v46` verified (read, extract, replace, export); rest — parser (`<=25` unsupported) |
| **2013.1–2013.2** | `88`, `89` | *Payday 2* (classic banks) | 🟠 Check `.bnk` | 🟡 Parser |
| **2014.1–2015.1** | `112`, `113` | *League of Legends* (`2014.1.6`), *The Witcher 3* (2015), *The Order: 1886* | 🟡/🟠 Mixed | 🟡 Parser |
| **2016.1** | `118` | 2016–2017 releases (UE4 / Unity) | 🟠 Check `.bnk` | 🟡 Parser |
| **2016.2** | `120` | *NieR: Automata* | 🟠 Check `.bnk` | 🟡 Parser |
| **2017.1** | `122`, `125`, `126` | *Monster Hunter: World*, *Total War* | 🟢/🟡 Mixed | 🟡 Parser |
| **2017.2** | `128`, `129` | *Monster Hunter: World*, *Total War* | 🟢/🟡 Mixed | 🟡 Parser |
| **2018.1** | `132` | *Watch Dogs: Legion* (`v132`), *Sekiro* | 🟡 Medium | 🟡 Parser |
| **2019.1** | `134` | *Anno 1800*, *Elden Ring* (`134`/`135`) | 🟡 Medium | 🟡 Parser |
| **✅ 2019.2** | **`135`** *(+ `136`)* | **WoT Blitz / Tanks Blitz** (`v135`), **MSFS 2020**, **Cyberpunk 2077**, **DOOM Eternal**, *Total War*, *Elden Ring* | 🟢 High | **✅ Verified + export** (`v136` unverified) |
| **✅ 2021.1** | **`140`**, `141` | **Atomic Heart** (`v140`), **The Callisto Protocol** (`v140`), **Starfield**, **Monster Hunter Rise**, **RE4 Remake**, **Helldivers 2**, **Satisfactory** (UE4), **PAYDAY 3** (`2021.1.13`) | 🟢 High | **✅ Verified + export** (`v140`: real and generated banks, native `.wproj` `103`; `v141` — `uFilterBehavior`/`Reflect` boundary) |
| **✅ 2022.1** | `144`, **`145`** | **Limbo Demo** (`v144`, with `xorpad.bin`), **MSFS 2024**, **Baldur's Gate 3**, **DOOM Eternal idStudio**, *Satisfactory* | 🟢 High | **✅ Verified** (`v145`: parsing, replacement, export to `2021.1` + migrate, `FutzBox` split `<=145`/`>=146`) |
| **✅ 2023.1** | **`150`** | **World of Tanks** (`v150`), **The Witcher 3 REDkit**, **PAYDAY 3** (`2023.1.15`), **Risk of Rain 2** | 🟢 High | **✅ Verified + export** (`.wproj` `119`) |
| **✅ 2024.1** | `152`, **`154`** | **S.T.A.L.K.E.R. 2**, **Star Citizen** (`v154`), *Space Marine 2* (`2023.1`/`2024.x`) | 🟢 High | **✅ Verified + export** (`v154`: parsing, `.wem` replacement, native `.wproj` `123`) |
| **✅ 2025.1** | `160`, `168`, `169`, `171`, **`172`** | 2025+ releases | 🟢 format / 🟠 games | **✅ Verified + export** (`v172`: `EQ`/`Meter`/`Compressor`/`Expander`, 24 Attenuation curves with DSF, `ContinueAcrossSwitch`, native `.wproj` `133`) |
| **✅ 2026.1** | **`176`** | 2026+ releases | 🟢 format / 🟠 games | **✅ Verified** (`v176`: 16-byte `DIDX`, `CAkMusicTrack` without `iLookAheadTime`, 40-byte `Meter` with `Gain` stripped on export) |

**Total War (custom versions):** `0x8000007A`→`122`, `0x8000007E`→`126`, `0x80000081`→`129`, `0x80000087`→`135`, `0x80000088`→`136` — mapped automatically (🟡 parser).

## Notes

- **Confidence:** 🟢 real banks / SDK / `wwiser` · 🟡 community guides (check patch) · 🟠 conflicting reports — verify `.bnk`.
- **Patch-dependent:** *Genshin Impact*, *Honkai: Star Rail*, *Dying Light: The Beast*, *Monster Hunter Wilds* (plus *The Witcher 3* 2015 vs REDkit, *Satisfactory* UE4 vs UE5) — check `Init.bnk` from your build.
- **Bundled XOR keys:** *World of Tanks*, *Helldivers 2*, *Limbo Demo* — see [xorpad.en.md](xorpad.en.md).
- **Loose `.wem` files** (e.g. *Atomic Heart* radio): replace via `wave-quench-cli convert --like <original.wem>` regardless of bank version ([wwise-files.en.md](wwise-files.en.md)).
