# Name databases (.wqn)

**English** | [Русский](wqn-format.md)

A name database is a manually maintained or generated and checked list of names. It is useful when banks lack names from nearby `SoundbanksInfo` or `wwnames.txt` files. A database can name objects whose IDs are hashes of their names:

- Events, dialogue events, and arguments.
- Switch and State groups and values.
- Game Parameters and Triggers.
- Buses.

Sounds and containers have randomly assigned IDs, so a name database cannot recover their names.

## Format

The file is UTF-8 text with one name per line.

```text
# Comment
@name     WoT Blitz
@title    События
@title:en Events

[Events]
Play_tank_shot

[Switches]
SWITCH_int_eng_accel
  accel_on
  accel_off
```

- The program computes each ID when it loads the database, using the 32-bit FNV-1 hash of the lowercase name. Unused names have no effect.
- A line beginning with `#` is a comment.
- Section headers `[...]` organize the list. Lookup uses the hash directly and does not check the section or object type.
- Leading spaces and tabs are ignored. Indentation can show values within a group.
- `@name` gives the database name in **Name bases** and defaults to the filename. `@title` sets the **Description** column, for example `Events`.
- Append an interface language code after a colon to localize a tag, as in `@name:en` and `@title:ru`. The interface prefers its own language, then the unqualified tag, then the first entry in the file. A single unqualified tag is sufficient. Repeating a tag with the same code replaces the earlier value.
- The loader ignores other `@` tags and logs a warning with the line number of the first one. This keeps databases with new tags readable in older versions.
- Names can contain ASCII letters, digits, `_`, spaces, `-`, `(`, `)`, and `,`. The loader skips lines with unsupported characters and warns with the first affected line number.
- Duplicate names are skipped regardless of case.

wwiser splits lines in `wwnames.txt` into words and hashes them individually. A `.wqn` line holds one complete name, so it can contain a bus name such as `Master Audio Bus`.

## Database locations

- `WaveQuench\names\` beside the program contains the bundled databases. CMake copies these files from `data/names/` to build outputs and release packages.
- `names/` beside the settings file contains personal databases. The current path is `%APPDATA%\WaveQuench\names\`. The path follows the settings location if the program name changes.

Before 0.5, these databases used the `.wwnames` extension. Wave Quench copies personal databases from `%APPDATA%\Wwiser Tools\names\` once as `.wqn` files and preserves their enabled state.

## Using databases

- Databases start disabled. Enable them under **Tools → Name bases…**. Settings store the selection in `names/enabled` using `app/<file>` and `user/<file>` keys. Toggling a database refreshes names for open banks immediately.
- Lookup first uses names from files beside the banks and from `wwnames.txt`, then enabled `.wqn` databases. An existing name takes precedence.
- The **Found** column counts database names whose hashes match fields in the open banks that may contain hashed names.
- In the CLI, use `WaveQuenchCLI <command> ... --wqn <file.wqn>`. Repeat the flag to load multiple databases. For the general wwiser dictionary, use `--wqn WaveQuench/names/wwnames.wqn`.

## Bundled databases

| File | Contents | Source |
|---|---|---|
| `wwnames.wqn` | General Wwise dictionary, 481 names | [`wwnames.db3` from the wwiser release](https://github.com/bnnm/wwiser/releases/tag/v20241210), converted with a hash check for each name |
| `wotb_events.wqn` | WoT Blitz (Wargaming) events grouped by bank | `SoundbanksInfo.json` from the current release and 11.4 |
| `tb_events.wqn` | Tanks Blitz (Lesta) events grouped by bank | `SoundbanksInfo.json` from the current release and versions 9.5–26.6 |
| `blitz_common.wqn` | Shared non-event names including switches and values, states, Game Parameters, buses, effect ShareSets, output devices, and banks | A Tanks Blitz Wwise project with names, reports from both games, mod projects for standard Wwise effects and devices, strings in `tanksblitz.exe` and `wotblitz.exe` for states and parameters, and checked bus guesses from event and nearby bus names |
| `wot_events.wqn` | World of Tanks and Mir Tankov events grouped by bank | WoT 1.26.0 and 2.4.1 mod templates (wot.wwise), game files from WoT 2.4.1 and Mir Tankov 1.44 (`res/packages/*.pkg`) |
| `wot_common.wqn` | Shared non-event names including switches and values, states, Game Parameters, Triggers, the bus tree, effect ShareSets, output devices, Acoustic Textures, voice languages, and banks | The same templates and game files, plus bank filenames. Template factory Wwise effects (`Factory …`) are included only when present in Mir Tankov banks. |
| `languages.wqn` | General voice language names, Wwise names, package and ISO 639 codes, and regional forms such as `Polish_pl_PL` | Standard lists, game package codes, and heuristic variants. Regional names verified against banks are marked separately. |
| `wot_languages.wqn` | WoT blogger and special voice pack languages | Names verified against `dwLanguageID` in WoT 2.4.2.1 banks (v150) |

The event databases cover cases where a game removes `SoundbanksInfo.json` and provide names for older banks. Releases 9.5–12.6 are assigned to Tanks Blitz because they share the build path (`D:\ba\...`) used by 26.6 and their events are closer to TB. The library's `testdata/wotb` banks are also Tanks Blitz. Their events match the current TB release exactly.

Bus names such as `hits_pc_noshqre` are placeholders. A meaningful prefix and an arbitrary suffix were chosen to reach the required ID, and the original name remains unknown. Name searches retain coherent matches that fit neighboring buses, such as `01_harp`, `02_hoir`, `03_piano`, and `04_viola`. Searches across billions of combinations also yield accidental matches that look like unrelated words.

The WoT databases draw from templates and words in game files, including XML, scripts, UI, prefabs, and maps from `res/packages` archives. A word qualifies only when its hash matches a bank field Wwise populates with a name hash, such as an event or bus ID, Switch, State, Game Parameter, language, or Acoustic Texture. This excludes fields such as sound IDs and, for events, short words without `_`. These databases name 2,990 of 3,913 WoT 2.4.1 events, 3,154 of 4,594 Mir Tankov 1.44 events, 246 of 254 WoT buses, and 230 of 247 Mir Tankov buses.

Wwise projects derive event and Game Sync IDs from their names and leave out `ShortID` for those objects. The database copies the project names as written. Check matches in the **Found** column.
