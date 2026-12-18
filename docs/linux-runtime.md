# Running the Linux build

The Release package built on Ubuntu 24.04 x86-64 includes `wave-quench`, `wave-quench-cli`, the Qt runtime and its plugins. Keep the directory structure and symbolic links when moving the package. X11 uses `libqxcb.so`. Wayland uses `libqwayland.so` when the Qt kit supplies it. Both plugins are deployed from the Linux Qt kit.

A standard Ubuntu desktop already has many of the runtime packages. On a minimal Ubuntu 24.04 installation, install the following for the CLI:

```sh
sudo apt install libavcodec60 libavformat60 libavutil58 libswresample4 libmp3lame0
```

For the GUI, add the runtime libraries for graphics, fonts and the display plugins:

```sh
sudo apt install libgl1 libglx0 libopengl0 libegl1 libfontconfig1 fonts-dejavu-core \
  libxkbcommon0 libxkbcommon-x11-0 libxcb-cursor0 libxcb-icccm4 \
  libxcb-image0 libxcb-keysyms1 libxcb-render-util0 libxcb-shape0 libxcb-xkb1 \
  libxcb-randr0 libxcb-shm0 libxcb-xfixes0 libxrender1 libxext6 libxi6 libsm6 \
  libdbus-1-3 libwayland-client0 libwayland-cursor0 libwayland-egl1 \
  libpulse0 libasound2t64 xdg-utils
```

Run `./wave-quench` from the package or `./wave-quench-cli --help` for CLI usage. To troubleshoot display startup, run with `QT_QPA_PLATFORM=xcb` in an X11 session or `QT_QPA_PLATFORM=wayland` in a Wayland session. Use `ldd` on the executable and the corresponding plugin to locate missing libraries. The application uses the system's default audio output via PulseAudio, PipeWire's PulseAudio compatibility server, or ALSA. Select a different default output in the desktop audio settings before starting playback.

The GUI saves settings and user name bases under `${XDG_CONFIG_HOME:-$HOME/.config}/WaveQuench`. The user name bases are in its `names` subdirectory. To add XOR keys to the picker, put each `xorpad.bin` under `${XDG_DATA_HOME:-$HOME/.local/share}/WaveQuench/WaveQuench/xorpads/<name>/`. The picker also reads the bundled keys from `WaveQuench/xorpads` under the package root. If the original game folder recorded by a `.wqmod` is missing, choose the new location and save the project to keep it. The relative paths inside the game folder, including letter case, must match the installed files.

The package license notices are in `LICENSE` and `licenses/`. See the [Qt Linux runtime requirements](https://doc.qt.io/qt-6/linux-requirements.html) for the XCB plugin's dependencies on other distributions.
