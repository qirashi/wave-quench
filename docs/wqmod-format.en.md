# Mod projects (.wqmod)

**English** | [Русский](wqmod-format.md)

Choose **File → Save project** (`Ctrl+S`) to keep your edits and replacement audio. To resume editing, choose **File → Open mod project…**.

A project refers to the original game files. If the game folder moved, point Wave Quench to its new location when opening the project and resave the project. To install the mod, export the modified game files to a mod folder.

## Archive

A `.wqmod` is a ZIP archive.

```text
project.json                     project and edit description (deflate)
wem/<id>-<hash>.wem               replacements and added sounds (uncompressed)
sources/<hash>/<filename>        audio used to make the WEMs (WAV is compressed)
```

Identical audio files are stored once. An interrupted save leaves the existing project intact.

## project.json

```json
{
  "format": 4,
  "game_folder": "game",
  "mod_folder": "C:/Mods/MyMod",
  "whole_folder": true,
  "files": [{"path": "ambient_basic.bnk"}, {"path": "ambient_basic.pck"}],
  "voice_language": "ru",
  "changes": []
}
```

- `format` is the required format version. Wave Quench reads versions 1–4 and writes version 4, including when resaving older projects. Version 3 supports the `prop_removed` and `unused_media_removed` structural edits, and version 4 adds `matrix_reverb` and `reflect_curve`. Builds that read up to version 3 reject version 4 projects. Readers skip unknown fields in supported versions.
- `game_folder` and `mod_folder` are the game folder and last export destination. Paths near the project, at most two directories up, are written relative to it. Other paths are absolute. Path separators are always `/`.
- `export_in_place`, `keep_structure`, and `verify_export` control whether to overwrite original files (default `false`, export to the mod folder), preserve the game directory structure (`true`), and reread files after writing (`true`). Newly opened files use these defaults.
- `bank_header` selects how bank headers are written on export: `"keep"`, `"encrypt"`, or `"plain"`. When omitted, export uses `"encrypt"` if a session key (`xorpad`) is loaded, and `"keep"` otherwise.
- `xorpad` and `xorpad_recovered` store the shared bank-header key (array of bytes) and whether it was recovered from banks rather than loaded from a file (default `false`).
- `whole_folder` indicates that the game folder was opened as a whole. Reopening loads that folder and any files added from elsewhere. Otherwise, it loads only `files`.
- `files` lists opened files. `path` is relative for files beneath the game folder and absolute for other files. For a bank found only in a package, `path` identifies the package, `bank` is the bank ID, and `language` is its language.
- `voice_language` stores the selected voice language name, or the bank's decimal language ID as a string when the name is unknown. The CLI accepts either with `--language`. If the language name is unavailable, the list shows its folder path and numeric ID.

Fields set to their defaults are omitted.

## Edits

Edits are recorded and applied in the order they were made. Objects are addressed by ID so an edit can find the same object in another version of a bank. Every edit has a `kind` and `file`.

| `kind` | Fields |
|---|---|
| `media` | `media` is the `.wem` ID, `language` identifies the package copy, `original` is the hash of the replaced copy, `wem` and `source` are archive entries, and `source_path` is the original source audio path. |
| `field` | `path` identifies the field, `block` is the byte offset within a block field for plugin parameters, followed by `original_value` and `value`. |
| `reflect_curve` | `container` is the Reflect (`<= v141`) effect ID, `index` is the plugin curve ID, and `reflect_points` contains points with `x`, `stored_y` in bank units, and the interpolation code `shape`. |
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

The log records the outcomes. `wave-quench-cli apply` prints them and exports the mod.

Removing a variant keeps its `.wem`. A copy in a bank or a package can be removed separately. Applying a project skips that deletion if an open bank still references the ID after the preceding edits. The checks identify confirmed deletions and references whose targets have yet to be found in the open banks.

## Resaving

Wave Quench first reads the source audio from `source_path`. If it is unavailable, the program looks in the project used to open the files, using the entry for the same `.wem`. If neither source is available, the project saves the `.wem` on its own and logs a warning.

## Limitations

- An indexed node such as `AkPlaylistItem#1` identifies a position. A bank with a different list order can send the edit to a different item. Its original value will usually differ, producing a warning.
- The project omits undo history.

### CLI example

```bat
wave-quench-cli.exe apply my-mod.wqmod -o mod
```
