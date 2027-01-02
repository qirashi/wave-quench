# Repository Guidelines

## Project Structure

Wave Quench edits Wwise sound banks and packages. The C++20 project builds a Qt 6 desktop app (`apps/gui/`) and a CLI (`apps/cli/`). Keep shared workspace, audio, and export logic Qt-free in `src/core/`, `src/audio/`, and `src/project/`. Find assets in `resources/` and bundled name databases in `data/names/`.

## Build and Run

Initialize dependencies with `git submodule update --init --recursive`. Use Visual Studio 2026 with C++ support. For GUI builds, set `QT6_HOME_64` to the Qt 6 MSVC x64 kit.

- `build.cmd` opens the build menu. Enter selects local Release. Use `release` or `debug` for local builds with the system MSVC runtime, and `portable` for a Release package with app-local MSVC DLLs.
- Add `cli` to any mode to build only the command-line tool without Qt. Packaged outputs are placed under `dist/<os>-<arch>-<variant>-<config>[-portable]/` (for example, `dist/windows-x64-cli-release/`).
- Local modes update their output folders in place. Portable modes recreate only the package folder. Compilation caches are shared by configuration under `build/release/` and `build/debug/`. See [Build guide](docs/build.en.md) for the full menu and output paths.

## Coding Style

- Use small, single-purpose functions, clear names, and local state. Use `.h` and `.cpp`, RAII for ownership, `const` where possible, and `std::span` or `std::string_view` for views. Handle errors explicitly with contextual exceptions or an `expected` result.
- Format changed lines with `git clang-format` using `.clang-format` (four spaces, 120 columns).
- Define each reflected structure once with named, typed fields. Derive reading, writing, and dumping from that definition. Preserve wwiser's bank-version branches.
- Add UI and export-report text as keys in `src/i18n/texts.h` and entries in both language tables. Use `tx(Text::…)` in GUI code.

## Bank Library

Keep World of Tanks-specific code in Wave Quench. Make parser changes in the standalone `wwiserlib` repository and follow its `CLAUDE.md`. After committing there, run `git -C external/wwiserlib pull` and commit the updated submodule pointer here.

## Testing

The root project has no configured automated test suite. For edit changes, replace a sound in a local bank, save the mod and its `.wqmod` project, then reopen and verify the replacement. Compare parser changes against wwiser XML dumps.

## Documentation

Keep the README focused on capabilities. Track open work in `IDEAS.md` and summarize completed items in one line or remove them. Put technical references in `docs/` and change details in Git history. Keep each topic in one place.

## Commits and Pull Requests

Use short, descriptive commit subjects, usually in Russian, starting with a first-person past-tense verb such as «Добавил», «Исправил» or «Обновил». In pull requests, describe the change and verification, link related issues, and include screenshots for visible UI changes.
