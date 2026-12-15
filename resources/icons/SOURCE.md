# Icons

Ready-made PNGs, one folder per size in pixels: `<px>/<name>.png`. They are
white shapes on transparency; `src/icons/icons.cpp` paints them in the color
of the theme. A size is drawn 1:1, never scaled, when its folder has it.

| Folders | Icons |
|---|---|
| 16, 24, 32, 48, 64 | all the regular ones (1x, 1.5x, 2x, 3x, 4x of 16) |
| 20, 30, 40 | `play` of the player |
| 12, 18, 24 | `close-small` (the close button of a panel), `chevron-*` (trees, combo boxes, menus of buttons), `checked`, `unchecked` |
| 16, 24, 32 | `fold-closed`, `fold-open`: the 12/18/24 chevrons in the middle of a regular icon (the button that opens all sections) |

Our own icons are drawn on a 16 px grid with 1 px lines on pixel centers
(16, 32, 48, 64) and once more on a 24 px grid, also with 1 px lines, for
150% screens. Codicons at 24 are a 1.5x render. A new icon gets a file in
each folder of its row; a size that looks soft is fixed by hand in that file
only.

## Codicons 0.0.45

These are Microsoft's Codicons (the icons of VS Code), npm package
`@vscode/codicons` 0.0.45
(https://registry.npmjs.org/@vscode/codicons/-/codicons-0.0.45.tgz,
SHA-256 `dd7c6b20535753027c399dcaea4d12a0e6aaf73de10a3a8f4abfc51d13a88362`),
files `src/icons/*.svg`, repository https://github.com/microsoft/vscode-codicons.
Changes: rendered to PNG at the sizes above, in white.

License: CC BY 4.0 (`codicons-LICENSE`); credited in the About box and copied
to `licenses/codicons.txt` at install.

| Our name | Codicon |
|---|---|
| `add` | `add` |
| `add-file` | `new-file` |
| `changes` | `edit` |
| `close` | `close` |
| `close-all` | `close-all` |
| `copy` | `copy` |
| `delete` | `trash` |
| `dump` | `file-code` |
| `encode` | `music` |
| `events` | `symbol-event` |
| `exit` | `sign-out` |
| `extract` | `download` |
| `filter` | `filter` |
| `filter-on` | `filter-filled` |
| `fit` | `screen-normal` |
| `folder` | `folder` |
| `info` | `info` |
| `language` | `globe` |
| `library` | `library` |
| `log` | `output` |
| `open` | `folder-opened` |
| `open-folder` | `new-folder` |
| `package` | `package` |
| `redo` | `discard`, mirrored |
| `replace` | `arrow-swap` |
| `save` | `save` |
| `save-as` | `save-as` |
| `search` | `search` |
| `settings` | `settings-gear` |
| `theme` | `color-mode` |
| `undo` | `discard` |
| `up` | `arrow-up` |
| `down` | `arrow-up`, vertically mirrored |

## Our own

The kinds of bank objects, the player and the rest (`logo`, `tree`, `action`,
`random`, `sequence`, `switch`, `blend`, `mixer`, `sound`, `music*`, `bus`,
`aux-bus`, `state`, `object`, `wem`, `volume*`, `play`, `stop`, `pause`, `play-on-select`,
`close-small`) and the small `chevron-*`, `checked`, `unchecked` are the
program's own.
