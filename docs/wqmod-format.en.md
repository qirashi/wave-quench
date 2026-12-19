# Mod projects (.wqmod)

**English** | [Русский](wqmod-format.md)

A mod project records the game files and the edits made to them. You can reopen it or apply its edits to files from a later game version and rebuild the mod. Export writes the files needed by the game to the mod folder.

The interface is in `src/core/mod_project.h`. Saving and reading are in `mod_project.cpp`, JSON handling is in `mod_project_json.cpp` with each structure declared once as a list of fields, and applying changes is in `mod_project_apply.cpp`.

## Archive

The project is a ZIP archive handled by miniz. Wave Quench reads one entry at a time, keeping memory use independent of the total archive size.

```text
project.json                     project and edit description (deflate)
wem/<id>-<hash>.wem               replacements and added sounds (uncompressed)
sources/<hash>/<filename>        audio used to make the WEMs (WAV is compressed)
```

The hash is a 16-digit hexadecimal 64-bit FNV-1a hash of the contents. Identical files are stored once. Saving writes to `<file>.part` and renames it when complete, so an interrupted save leaves the existing project intact.

## project.json

```json
{
  "format": 3,
  "game_folder": "game",
  "mod_folder": "C:/Mods/MyMod",
  "whole_folder": true,
  "files": [{"path": "ambient_basic.bnk"}, {"path": "ambient_basic.pck"}],
  "voice_language": "ru",
  "xorpad": [0, 0, ...],
  "changes": [ ... ]
}
```

- `format` is the required format version. Wave Quench reads versions 1–3 and writes version 3, including when resaving older projects. Version 2 added the `xorpad` field. Version 3 supports the `prop_removed` and `unused_media_removed` structural edits. Builds that read up to version 2 reject version 3 projects. Readers skip unknown fields in supported versions.
- `game_folder` and `mod_folder` are the game folder and last export destination. Paths near the project, at most two directories up, are written relative to it. Other paths are absolute. Path separators are always `/`.
- `export_in_place`, `keep_structure`, and `verify_export` control whether to overwrite original files (default `false`, export to the mod folder), preserve the game directory structure (`true`), and reread files after writing (`true`). Newly opened files use these defaults.
- `whole_folder` indicates that the game folder was opened as a whole. Reopening loads that folder and any files added from elsewhere. Otherwise, it loads only `files`.
- `files` lists opened files. `path` is relative for files beneath the game folder and absolute for other files. For a bank found only in a package, `path` identifies the package, `bank` is the bank ID, and `language` is its language.
- `voice_language` stores the selected voice language name, or the bank's decimal language ID as a string when the name is unknown. The CLI accepts either with `--language`. Wave Quench compares `BKHD` IDs with hashes of bank names and folder names up to the opened folder, including successive folder names joined with `_`. It also reads names from packages and enabled dictionaries. `languages.wqn` holds general names and `wot_common.wqn` includes special WoT voice pack names. If there is no match, the language list shows the folder path and numeric ID.
- `xorpad` is an optional array of key bytes from `xorpad.bin`, with values from 0 to 255. The key is shared by the bank headers. When applying an older project without this field, the CLI checks `game_folder` and its immediate parent. `--xorpad <file>` explicitly supplies a key, including for `apply`. [Key lookup and recovery](xorpad.en.md)

Fields set to their defaults are omitted.

## Edits

Edits are recorded and applied in the order they were made. Objects are addressed by ID so an edit can find the same object in another version of a bank. Every edit has a `kind` and `file`.

| `kind` | Fields |
|---|---|
| `media` | `media` is the `.wem` ID, `language` identifies the package copy, `original` is the hash of the replaced copy, `wem` and `source` are archive entries, and `source_path` is the original source audio path. |
| `field` | `path` identifies the field, `block` is the byte offset within a block field for plugin parameters, followed by `original_value` and `value`. |
| `reflect_curve` | `container` is the Reflect v135 effect ID, `index` is the plugin curve ID, and `reflect_points` contains points with `x`, `stored_y` in bank units, and the interpolation code `shape`. |
| `variant_added` | `container`, `like` (template sound), `object` (new sound ID), `media` (its `.wem` ID), `switch`, `storage` (`bank`, `prefetch`, or `streamed`), `package`, `wem`, `source`, `source_path`. |
| `variant_removed` | `container`, `object`, `drop_references`. |
| `unused_media_removed` | `media` is the ID of the selected copy in bank or package `file`. `language` identifies the package copy. |
| `switch_moved` | `container`, `object`, `from_switch`, `switch`. |
| `rule_copied`, `rule_removed` | `container`, `rule` (transition rule number). |
| `path_added`, `path_moved`, `path_removed` | `container`, `keys` and `from_keys` (decision tree paths), and `object` (what the path plays). |
| `prop_added` | `container` (object), `property` (a property absent from the bank, using pre-v145 names such as `Volume` and `CenterPCT`), and `value`. |
| `prop_removed` | `container` (object) and `property` (the name of the property to remove from the `AkPropBundle`). |
| `range_added` | `container`, `property` as in `prop_added`, and `value` and `other_value` for the lower and upper range bounds. |
| `point_added`, `point_removed` | `container` (curve object), `path` (point count field, such as `ulSize` or `ulCurveSize`), `index` (zero-based point number). For a new point, `value` is X and `other_value` is Y, in bank units. |
| `child_moved` | `object` (sound or container), `from_container` (previous container or Actor-Mixer), `container` (destination), `switch` (Switch value that plays it). |
| `track_child_added`, `track_child_removed` | `container` (Blend Container), `index` (zero-based track number), `object` (child). A new track child plays at full level along a two-point curve. |

A field path starts at the HIRC object identified by `object`, or at the bank root when `object` is absent. `steps` lists node names down to the field. For repeated sibling names, a zero-based suffix identifies the occurrence. For example, `AkPlaylistItem#1` is the second node with that name. `part` selects a bit field.

Field values retain their types, for example `{"i": -5}`, `{"u": 7}`, `{"f": 0.5}`, `{"s": "text"}`, or `{"fourcc": "BKHD"}`.

The program recalculates associated fields such as music length and source codec whenever it replaces a `.wem`. These derived changes are omitted from the project.

## Applying a project

1. Wave Quench opens the project's files, then any packaged banks required by its edits.
2. It applies the edits in order. Copies of a single `.wem` that use the same replacement are replaced together.
3. Each edit receives an outcome.
   - **Applied.**
   - **Applied with a warning** if the field has a different original value, or if:
     - The `.wem` copy differs from the original one. Wave Quench re-encodes the source audio to match the new original, or uses the saved `.wem` if source audio is unavailable.
     - The ID of an added sound is taken. Wave Quench assigns a new ID and redirects later edits for that sound to it.
     - The moved object is now in a different container from `from_container`. Wave Quench moves it from its current container.
   - **Skipped** if the file, object, `.wem` copy, or field is missing, or the edit fails.

The log records the outcomes. `WaveQuenchCLI apply` prints them and exports the mod.

Removing a variant keeps its `.wem`. A copy in a bank or a package can be removed separately. Applying a project skips that deletion if an open bank still references the ID after the preceding edits. The checks identify confirmed deletions and references whose targets have yet to be found in the open banks.

## Resaving

Wave Quench first reads the source audio from `source_path`. If it is unavailable, the program looks in the project used to open the files, using the entry for the same `.wem`. If neither source is available, the project saves the `.wem` on its own and logs a warning.

## Limitations

- An indexed node such as `AkPlaylistItem#1` identifies a position. A bank with a different list order can send the edit to a different item. Its original value will usually differ, producing a warning.
- The project omits undo history.
