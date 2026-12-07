# CLAUDE.md

**English** | [Русский](CLAUDE.md)

Wave Quench (`WaveQuench.exe`, `WaveQuenchCLI.exe`) creates Wwise audio mods. It uses C++20, CMake, and Qt 6. Build modes and output folders are in [Building](README.md#building) and [Сборка](README.ru.md#сборка).

## Code guidelines

- Write small, single-purpose functions with clear names and local state.
- Use `.h` and `.cpp` files. Public library headers are included as `<wwiser/*.h>`.
- Format only the changed lines with `git clang-format` and `.clang-format`.
- Use RAII for ownership, avoid raw `new` and `delete`, use `const` where possible, and use `std::span` or `std::string_view` for views.
- Handle errors explicitly with a contextual exception or an `expected` result. Avoid empty `catch` blocks.
- The Qt-free bank library is the separate `wwiserlib` repository, tracked as `external/wwiserlib`. Follow its own CLAUDE.md. World of Tanks-specific logic lives in Wave Quench.
- Change the library in its own repository. Once committed, run `git -C external/wwiserlib pull` and commit the updated pointer in Wave Quench. The URL in `.gitmodules` is relative (`../wwiserlib.git`).
- Preserve wwiser's bank version branches even if the current work targets one version.
- Put UI and export report strings in `src/i18n`. Add the key to `texts.h` and the string to every language table. Call `tx(Text::…)` from the GUI. [Localization guide](docs/localization.en.md)

## Documentation

- [IDEAS.md](IDEAS.md) is the author's Russian-language task list. Group and order open work by topic. Summarize completed work in one line in the completed section or remove it. Git history holds change details.
- Keep the README focused on capabilities. Put format details, format research, and verification results in `docs/`. Keep each topic in one place.
- When updating documentation that has a language switch, update both linked versions. In `docs/`, English pages use the `.en.md` suffix.

## Reflection

Describe a structure once as a list of typed, named fields. Derive reading, writing, and dumping from that definition.
