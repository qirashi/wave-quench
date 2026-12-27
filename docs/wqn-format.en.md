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
@version  1
@name     WoT Blitz
@title    События
@title:en Events

[Switches]
SWITCH_int_eng_accel
  accel_on
  accel_off

[States]
STATE_underwater
  STATE_underwater_off
  STATE_underwater_on

[Ungrouped]
# [Events]
Play_tank_shot
STATE_some_orphan_value
```

- The program computes each ID when it loads the database, using the 32-bit FNV-1 hash of the lowercase name. Unused names have no effect.
- A line beginning with `#` is a comment.
- Section headers `[...]`. `@version 1` defines only three sections: `[States]`, `[Switches]`, and `[Ungrouped]`.
  - `[States]` and `[Switches]` accept only strict Wwise identifiers (`[a-zA-Z_][a-zA-Z0-9_]*`, not starting with a digit); leading spaces or tabs bind values to the group line above (during Wwise project export, they restore values absent from compiled banks, and duplicates across different groups are preserved). An indented value without a parent group above is rejected with a warning.
  - `[Ungrouped]` accepts extended names (buses, languages) and ignores indentation. Write visual sub-headings inside it as comments (for example `# [Events]`, `# [Buses]`).
  - Unknown `[...]` headers emit a warning and are read as `[Ungrouped]` for forward compatibility with future format versions.
- `@version` specifies the database format version (currently `1`) for compatibility with future revisions.
- `@name` gives the database name in **Name bases** and defaults to the filename. `@title` sets the **Description** column, for example `Events`.
- Append an interface language code (`ru`, `en`) after a colon to localize a tag, as in `@name:en` and `@title:ru`. The interface prefers its own language, then the unqualified tag, then the first entry in the file. A single unqualified tag is sufficient. Repeating a tag with the same code replaces the earlier value. Bank, event, and object names themselves are not translated — they keep the spelling from source files, Wwise reports, or the name database.
- The loader ignores other `@` tags and logs a warning with the line number of the first one. This keeps databases with new tags readable in older versions.
- Names can contain ASCII letters, digits, `_`, spaces, `-`, `(`, `)`, and `,`. The loader skips lines with unsupported characters and warns with the first affected line number.
- Duplicate names are skipped regardless of case.

wwiser splits lines in `wwnames.txt` into words and hashes them individually. A `.wqn` line holds one complete name, so it can contain a bus name such as `Master Audio Bus`.

## Database locations

- Bundled databases are in `WaveQuench/names/` next to the executable.
- On Windows, put your own databases in `%APPDATA%/WaveQuench/names/`. On Linux, use `names/` under `${XDG_CONFIG_HOME:-$HOME/.config}/WaveQuench`.

On the first launch, if Wave Quench has no settings yet, it imports Wwiser Tools settings and copies user `.wwnames` databases as `.wqn`. Previously enabled databases stay enabled.

## Using databases

Enable the databases you need in **Settings → Name bases**. Wave Quench refreshes names for open banks when you change the selection. Names found alongside the banks, including `wwnames.txt`, take priority over enabled `.wqn` databases.

The **Found** column counts database names that match IDs in the open banks. Enabling another database keeps names already found in a higher-priority source.

In the CLI, use `--wqn <file.wqn>`. Repeat the option to load more databases.

| Bundled file | Contents |
| --- | --- |
| `wwnames.wqn` | General Wwise dictionary from [wwiser](https://github.com/bnnm/wwiser/releases/tag/v20241210) |
| `blitz_events.wqn`, `blitz_common.wqn` | Events and common names for Tanks Blitz and WoT Blitz |
| `wot_events.wqn`, `wot_common.wqn` | Events and common names for World of Tanks and Mir Tankov |
| `languages.wqn` | Voice-over language names |

Some recovered names are candidates. Check that the name fits the object's role before relying on it.
