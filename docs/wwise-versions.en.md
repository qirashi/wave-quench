# Wwise versions and game support

**English** | [Русский](wwise-versions.md)

Check a bank version with `wave-quench-cli.exe info <file.bnk>` or the `BKHD` header in the GUI. For encrypted headers, see [xorpad.en.md](xorpad.en.md). Project export natively writes `2019.2` and `2023.1` ([project-format.en.md](project-format.en.md)); newer Wwise releases migrate them upward.

## Verified versions

- **✅ 2019.2 (`v135`)** — full support + `.wproj` export (World of Tanks Blitz / Tanks Blitz).
- **✅ 2023.1 (`v150`)** — full support + `.wproj` export (World of Tanks, requires `xorpad.bin`).
- **🟡 2021.1 (`v140`)** — reading, playback, round-trip writing, and replacement verified (Atomic Heart, The Callisto Protocol); in-game launch and Wwise 2021.1 builds unverified.

## Version table

| Wwise branch | Bank version | Example games | Confidence | Wave Quench support |
| :--- | :--- | :--- | :--- | :--- |
| **2007.3–2012.2** | `26`–`72` | Xbox 360 / PS3 era releases | 🟡 Medium | 🟡 Parser (`<=25` unsupported) |
| **2013.1–2013.2** | `88`, `89` | *Payday 2* (classic banks) | 🟠 Check `.bnk` | 🟡 Parser |
| **2014.1–2015.1** | `112`, `113` | *League of Legends* (`2014.1.6`), *The Witcher 3* (2015), *The Order: 1886* | 🟡/🟠 Mixed | 🟡 Parser |
| **2016.1** | `118` | 2016–2017 releases (UE4 / Unity) | 🟠 Check `.bnk` | 🟡 Parser |
| **2016.2** | `120` | *NieR: Automata* | 🟠 Check `.bnk` | 🟡 Parser |
| **2017.1** | `122`, `125`, `126` | *Monster Hunter: World*, *Total War* | 🟢/🟡 Mixed | 🟡 Parser |
| **2017.2** | `128`, `129` | *Monster Hunter: World*, *Total War* | 🟢/🟡 Mixed | 🟡 Parser |
| **2018.1** | `132` | *Watch Dogs: Legion* (`v132`), *Sekiro* | 🟡 Medium | 🟡 Parser |
| **2019.1** | `134` | *Anno 1800*, *Elden Ring* (`134`/`135`) | 🟡 Medium | 🟡 Parser |
| **✅ 2019.2** | **`135`** *(+ `136`)* | **WoT Blitz / Tanks Blitz** (`v135`), **MSFS 2020**, **Cyberpunk 2077**, **DOOM Eternal**, *Total War*, *Elden Ring* | 🟢 High | **✅ Verified + export** (`v136` unverified) |
| **🟡 2021.1** | **`140`**, `141` | **Atomic Heart** (`v140`), **The Callisto Protocol** (`v140`), **Starfield**, **Monster Hunter Rise**, **RE4 Remake**, **Helldivers 2**, **Satisfactory** (UE4), **PAYDAY 3** (`2021.1.13`) | 🟢/🟡 Mixed | 🟡 Partial (`v140`); some features gated to `v135`/`v150` |
| **2022.1** | `144`, `145` | **Limbo Demo** (`v144`), **MSFS 2024**, **Baldur's Gate 3**, **DOOM Eternal idStudio**, *Satisfactory* | 🟢/🟡 Mixed | 🟡 Parser + partial plugin layouts |
| **✅ 2023.1** | **`150`** | **World of Tanks** (`v150`), **The Witcher 3 REDkit**, **PAYDAY 3** (`2023.1.15`), **Risk of Rain 2** | 🟢 High | **✅ Verified + export** |
| **2024.1** | `152`, `154` | **S.T.A.L.K.E.R. 2**, **Star Citizen** (`v154`), *Space Marine 2* (`2023.1`/`2024.x`) | 🟢/🟡 Mixed | 🟡 Parser (`>v150` edits unverified) |
| **2025.1** | `160`, `168`, `169`, `171`, `172` | 2025–2026 releases | 🟠 Check `.bnk` | 🟡 Parser up to `v172` (new structures unverified) |

**Total War (custom versions):** `0x8000007A`→`122`, `0x8000007E`→`126`, `0x80000081`→`129`, `0x80000087`→`135`, `0x80000088`→`136` — mapped automatically (🟡 parser).

## Notes

- **Confidence:** 🟢 real banks / SDK / `wwiser` · 🟡 community guides (check patch) · 🟠 conflicting reports — verify `.bnk`.
- **Patch-dependent:** *Genshin Impact*, *Honkai: Star Rail*, *Dying Light: The Beast*, *Monster Hunter Wilds* (plus *The Witcher 3* 2015 vs REDkit, *Satisfactory* UE4 vs UE5) — check `Init.bnk` from your build.
- **Bundled XOR keys:** *World of Tanks*, *Helldivers 2*, *Limbo Demo* — see [xorpad.en.md](xorpad.en.md).
- **Loose `.wem` files** (e.g. *Atomic Heart* radio): replace via `wave-quench-cli convert --like <original.wem>` regardless of bank version ([wwise-files.en.md](wwise-files.en.md)).
