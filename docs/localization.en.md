# Localization

**English** | [Русский](localization.md)

Program text lives in `src/i18n`. The GUI refers to those strings by key.

## Files and responsibilities

| File | Contents |
|---|---|
| `src/i18n/language.h` | Languages (`enum class Language`), settings codes (`ru`, `en`), and each language's name in that language. |
| `src/i18n/texts.h` | Keys in `enum class Text`, grouped by purpose, including common strings, the main window, Properties, and project export notes. |
| `src/i18n/texts_ru.cpp` | Russian strings, one per key. |
| `src/i18n/texts_en.cpp` | English strings. |
| `src/i18n/text_table.h` | Table construction and validation. |
| `apps/gui/gui_text.h` | `tx(Text::…)` returns a `QString` in the interface language. |

`wavequench_i18n` is Qt-free and also serves the Wwise project exporter in `src/project`. Export notes, stages, and errors use `ProjectExportOptions::language`. The GUI sets it to the interface language, and `WaveQuenchCLI` sets it to English.

Placeholders use `%1`, `%2`, and so on. GUI code substitutes them with `QString::arg`, as in `tx(Text::MediaCouldntWrite).arg(path)`. Outside Qt, use `i18n::format(language, Text::ExportCouldntWrite, path)`.

Strings made up entirely of punctuation and placeholders, such as `%1 · %2`, `%1: %2`, and `—`, stay in code as `QStringLiteral`.

## Build-time checks

- Referencing a key absent from `texts.h` fails compilation.
- A duplicate key in a table or an empty string fails at compile time in `make_table`.
- A missing key in a language table fails `static_assert(complete(...))`.

Every key needs a string in every language for the program to compile.

## Adding a string

1. Add a key to the appropriate section of `texts.h`. Name it in English using the section and purpose, as in `MainOpenFiles` and `PropsReplaceInOrder`. Put strings shared by several windows in `Common`.
2. Add the string under that key to each language table (`texts_ru.cpp`, `texts_en.cpp`).
3. Use `tx(Text::YourKey)` in GUI code.

Plugin parameter labels, groups, and values in `core/plugin_layouts.cpp` retain the English names used by Wwise, making them searchable in its documentation. Object and modulator property choices are translated through the `label` key of `Choice`.

## Adding a language

1. Add a value to `Language`, its code and name in `language.cpp`, and an entry in `kLanguages`.
2. Add `texts_<code>.cpp` using `texts_en.cpp` as a model. Declare the table function in `text_table.h` and select it in `texts.cpp`.
3. Add the table file to `wavequench_i18n` in `CMakeLists.txt`.

The language appears automatically under **Settings → Language**.

## Changing the interface language

`ui_language()` reads the setting at startup, and windows set their text when created. After a language selection, the program offers to restart and displays that prompt in the selected language. It reopens the same files after restarting and prompts about unsaved changes before closing.

The system default uses Russian on Russian, Belarusian, and Kazakh Windows installations, and English elsewhere.

Standard Qt text, including dialog buttons and text field menus, defaults to English. The Russian interface loads the bundled Qt translation `qtbase_ru.qm`.

## Text outside the translation tables

- `.wqn` tags such as `@title` and `@kind` are name database content. Wave Quench displays the text supplied by the database.
- `WaveQuenchCLI` and core messages in `src/core` and `src/audio` are in English.
