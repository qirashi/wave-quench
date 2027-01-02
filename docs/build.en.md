# Building Wave Quench

**English** | [Русский](build.md)

After cloning the repository, run this command from its root:

```sh
git submodule update --init --recursive
```

## Windows x64

### Prerequisites

- **Git for Windows** to fetch the source and submodules. [Download Git](https://git-scm.com/install/win).
- **Visual Studio 2026** or **Build Tools for Visual Studio 2026**. In Visual Studio Installer, select **Desktop development with C++** and check that MSVC for x64/x86, the Windows SDK, and **C++ CMake tools for Windows** are selected. The project requires CMake 3.25 or later and Ninja. [Download Visual Studio or Build Tools](https://visualstudio.microsoft.com/downloads/) · [C++ components](https://learn.microsoft.com/en-us/visualstudio/install/workload-component-id-vs-build-tools?view=vs-2026).
- **For the GUI**, install Qt 6.10 or later. In Qt Online Installer for Windows x64, choose **Qt for Development → Qt → your version → MSVC 2022 64-bit**. Skip this step for a CLI-only build. [Download Qt Online Installer](https://www.qt.io/development/download-qt-installer-oss).

For the GUI, set `QT6_HOME_64` in your current `cmd.exe` session. Use the path to your Qt kit:

```bat
set "QT6_HOME_64=C:\Qt\6.12.1\msvc2022_64"
```

### Windows build commands and output folders

From the repository root, run `build.cmd` and choose a mode. You can also run the corresponding command directly:

Packaged builds are placed under `dist/` using the uniform layout `dist/<os>-<arch>-<variant>-<config>[-portable]/`:

| Menu | Command | Output folder |
| --- | --- | --- |
| 0 / Enter | `build.cmd release` | `dist/windows-x64-gui-release/` |
| 1 | `build.cmd debug` | `dist/windows-x64-gui-debug/` |
| 2 | `build.cmd portable` | `dist/windows-x64-gui-release-portable/` |
| 3 | `build.cmd release cli` or `build.cmd cli` | `dist/windows-x64-cli-release/` |
| 4 | `build.cmd debug cli` | `dist/windows-x64-cli-debug/` |
| 5 | `build.cmd portable cli` | `dist/windows-x64-cli-release-portable/` |

Local builds update the output folder in place and use the installed MSVC runtime. The `portable` mode recreates the package folder and includes the runtime DLLs. Build caches are in `build/release/` and `build/debug/`. Removing the output folder only causes the package to be created again.

`test.cmd [release|debug]` uses the same cache, builds the CLI and test targets without Qt, and runs CTest. A regular build disables the test targets and retains their object files. The old `build/tests-Release` and `build/tests-Debug` directories are obsolete.

`test.cmd release gui` adds a GUI property-editing test. It requires `QT6_HOME_64`. Qt runs the test in offscreen mode.

The output executables are `wave-quench.exe` and `wave-quench-cli.exe`.

### Building manually with CMake

Open **x64 Native Tools Command Prompt for VS 2026**, set `QT6_HOME_64` for the GUI, and run these commands from the repository root:

```bat
chcp 65001
cmake --preset release -DWAVEQUENCH_BUILD_GUI=ON
cmake --build --preset release
```

The executables appear in `build/release/bin/`. Use the `debug` preset for a Debug build or set `-DWAVEQUENCH_BUILD_GUI=OFF` for a CLI-only build. Ninja needs UTF-8 to read the localized MSVC include output. If the cache was created with another code page, add `--fresh` when configuring and `--clean-first` when building once.

## Linux x86-64 and WSL

### Prerequisites

To build from Windows, install Ubuntu 24.04 in WSL 2. Run `wsl --install -d Ubuntu-24.04` in an elevated PowerShell session. `build.cmd linux` uses the default distribution, which is listed by `wsl --list --verbose`. [Installing WSL](https://learn.microsoft.com/windows/wsl/install).

On Ubuntu 24.04, run these commands in Linux or in an Ubuntu shell in WSL:

```sh
sudo apt update
sudo apt install git build-essential cmake ninja-build pkg-config \
  libavformat-dev libavcodec-dev libavutil-dev libswresample-dev libmp3lame-dev
```

On other Linux distributions, install CMake 3.25 or later, Ninja, pkg-config, FFmpeg and LAME development headers, and a compiler and standard library that support C++20 and `std::format`.

For the GUI, install Qt Online Installer for **Linux x64** and choose **Qt for Development → Qt → version 6.10 or later → Desktop**. In WSL, run the Linux installer inside Ubuntu. On Ubuntu, also install `libgl-dev`, `libopengl-dev`, and `libxkbcommon-dev`. The installer and GUI may need XCB system libraries under X11 or WSLg. [Download Qt Online Installer](https://www.qt.io/development/download-qt-installer-oss) · [Ubuntu runtime packages](#running-the-linux-build).

The script looks for Qt in `~/Qt/*/gcc_64` by default. Set `QT6_HOME_LINUX` if your kit is installed somewhere else. When launching `build.cmd` from Windows, use the Linux path as seen from WSL.

### Linux build commands and output folders

| `build.cmd` menu | From Windows via WSL | From Linux | Output folder |
| --- | --- | --- | --- |
| 6 | `build.cmd linux release gui` | `bash build-linux.sh release gui` | `dist/linux-x64-gui-release/` |
| 7 | `build.cmd linux debug gui` | `bash build-linux.sh debug gui` | `dist/linux-x64-gui-debug/` |
| 8 | `build.cmd linux` | `bash build-linux.sh release cli` | `dist/linux-x64-cli-release/` |
| 9 | `build.cmd linux debug` | `bash build-linux.sh debug cli` | `dist/linux-x64-cli-debug/` |

Running `bash build-linux.sh` without arguments opens the Linux build menu (Enter selects Release GUI).

From the repository root on Linux:

```sh
./dist/linux-x64-cli-release/wave-quench-cli --help
./dist/linux-x64-gui-release/wave-quench
```

To launch from Windows, prefix the corresponding command with `wsl --`. The GUI package also includes `wave-quench-cli`.

`build.cmd linux` compiles inside WSL. Cross-compiling Linux binaries with Zig on Windows is planned.

The Linux GUI, CLI, and tests share the caches in `build/linux-release-cli/` or `build/linux-debug-cli/`. To run tests, use `bash build-linux.sh release tests` or `build.cmd linux release tests`. The test build requires no Qt and skips package installation.

### Running the Linux build

The Linux x86-64 package is built on Ubuntu 24.04. Keep its directory structure and symbolic links when unpacking or moving it. The GUI package includes the Qt libraries and platform plugins.

A standard Ubuntu desktop already includes many of the runtime dependencies. On a minimal Ubuntu 24.04 installation, install these packages for the CLI:

```sh
sudo apt install libavcodec60 libavformat60 libavutil58 libswresample4 libmp3lame0
```

For the GUI, also install the graphics, audio, font, X11, and Wayland dependencies:

```sh
sudo apt install libgl1 libglx0 libopengl0 libegl1 libfontconfig1 fonts-dejavu-core \
  libxkbcommon0 libxkbcommon-x11-0 libxcb-cursor0 libxcb-icccm4 \
  libxcb-image0 libxcb-keysyms1 libxcb-render-util0 libxcb-shape0 libxcb-xkb1 \
  libxcb-randr0 libxcb-shm0 libxcb-xfixes0 libxrender1 libxext6 libxi6 libsm6 \
  libdbus-1-3 libwayland-client0 libwayland-cursor0 libwayland-egl1 \
  libpulse0 libasound2t64 xdg-utils
```

From the package folder, run `./wave-quench` or `./wave-quench-cli --help`. If the window fails to open, try `QT_QPA_PLATFORM=xcb ./wave-quench` in X11 or `QT_QPA_PLATFORM=wayland ./wave-quench` in Wayland if the package includes that plugin. If a library is missing, use `ldd` to check the executable or plugin dependencies. [Qt dependencies on other distributions](https://doc.qt.io/qt-6/linux-requirements.html).

Wave Quench uses the system's default audio output via PulseAudio, PipeWire's PulseAudio compatibility server, or ALSA. Select the output device in the desktop audio settings before starting playback.

Settings are stored in `${XDG_CONFIG_HOME:-$HOME/.config}/WaveQuench`, with user name databases in its `names` subfolder. If the game folder for a `.wqmod` project has moved, select its new location and resave the project. Relative paths to game files must match, including letter case.

The package's license notices are in `LICENSE` and `licenses/`.

## Release optimizations

On Windows, including portable builds, and Linux, the Release linker discards unused Wave Quench code and data sections. The Linux script also strips unneeded symbols from the packaged Release binaries. Copies with symbols remain in `build/linux-release-*/bin/`.
