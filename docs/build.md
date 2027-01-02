# Сборка Wave Quench

[English](build.en.md) | **Русский**

После клонирования репозитория выполните в его корне:

```sh
git submodule update --init --recursive
```

## Windows x64

### Что установить

- **Git for Windows** для получения исходников и подмодулей. [Скачать Git](https://git-scm.com/install/win).
- **Visual Studio 2026** или **Build Tools for Visual Studio 2026**. В Visual Studio Installer выберите **Разработка классических приложений на C++** (*Desktop development with C++*). Проверьте, что выбраны MSVC для x64/x86, Windows SDK и **C++ CMake tools for Windows**. Проекту нужны CMake 3.25+ и Ninja. [Скачать Visual Studio или Build Tools](https://visualstudio.microsoft.com/downloads/) · [Компоненты C++](https://learn.microsoft.com/en-us/visualstudio/install/workload-component-id-vs-build-tools?view=vs-2026).
- **Для GUI** установите Qt 6.10 или новее. В Qt Online Installer для Windows x64 выберите **Qt for Development → Qt → нужная версия → MSVC 2022 64-bit**. Для сборки только CLI этот шаг можно пропустить. [Скачать Qt Online Installer](https://www.qt.io/development/download-qt-installer-oss).

Для GUI задайте `QT6_HOME_64` в текущем `cmd.exe`. Подставьте путь к своему комплекту Qt:

```bat
set "QT6_HOME_64=C:\Qt\6.12.1\msvc2022_64"
```

### Команды и папки Windows

В корне репозитория запустите `build.cmd` и выберите режим. Можно вызвать тот же режим напрямую:

Готовые сборки складываются в папку `dist/` по единому шаблону `dist/<os>-<arch>-<variant>-<config>[-portable]/`:

| Меню | Команда | Папка |
| --- | --- | --- |
| 0 / Enter | `build.cmd release` | `dist/windows-x64-gui-release/` |
| 1 | `build.cmd debug` | `dist/windows-x64-gui-debug/` |
| 2 | `build.cmd portable` | `dist/windows-x64-gui-release-portable/` |
| 3 | `build.cmd release cli` или `build.cmd cli` | `dist/windows-x64-cli-release/` |
| 4 | `build.cmd debug cli` | `dist/windows-x64-cli-debug/` |
| 5 | `build.cmd portable cli` | `dist/windows-x64-cli-release-portable/` |

Локальные режимы обновляют выходную папку на месте и используют установленную в системе среду MSVC. Режим `portable` пересоздаёт папку пакета и кладёт в неё библиотеки MSVC Runtime. Кэш компиляции находится в `build/release/` или `build/debug/`, поэтому удаление выходной папки само по себе приводит только к повторной упаковке.

`test.cmd [release|debug]` использует тот же кэш, собирает CLI и тестовые цели без Qt и запускает CTest. Обычная сборка отключает тестовые цели, не удаляя их объектные файлы. Старые каталоги `build/tests-Release` и `build/tests-Debug` больше не используются.

`test.cmd release gui` добавляет к этому прогону проверку редактирования свойств в GUI. Для неё требуется `QT6_HOME_64`. Qt запускает тест без видимого окна.

Исполняемые файлы в готовой папке называются `wave-quench.exe` и `wave-quench-cli.exe`.

### Ручная сборка с CMake

Откройте **x64 Native Tools Command Prompt for VS 2026**, задайте `QT6_HOME_64` для GUI и выполните в корне репозитория:

```bat
chcp 65001
cmake --preset release -DWAVEQUENCH_BUILD_GUI=ON
cmake --build --preset release
```

Исполняемые файлы появятся в `build/release/bin/`. Для отладочной сборки используйте пресет `debug`. Для CLI задайте `-DWAVEQUENCH_BUILD_GUI=OFF`. Кодовая страница UTF-8 нужна Ninja для чтения локализованного списка заголовков MSVC. Если кэш создан с другой кодовой страницей, при ручной сборке один раз добавьте `--fresh` к настройке и `--clean-first` к сборке.

## Linux x86-64 и WSL

### Что установить

Для сборки из Windows установите Ubuntu 24.04 в WSL 2. В PowerShell от имени администратора выполните `wsl --install -d Ubuntu-24.04`. `build.cmd linux` использует дистрибутив по умолчанию, его показывает `wsl --list --verbose`. [Установка WSL](https://learn.microsoft.com/windows/wsl/install).

На Ubuntu 24.04 выполните в Linux или в оболочке Ubuntu внутри WSL:

```sh
sudo apt update
sudo apt install git build-essential cmake ninja-build pkg-config \
  libavformat-dev libavcodec-dev libavutil-dev libswresample-dev libmp3lame-dev
```

Для другой версии Linux нужны CMake 3.25+, Ninja, pkg-config, FFmpeg и LAME с заголовками, а также компилятор и стандартная библиотека с поддержкой C++20 и `std::format`.

Для GUI дополнительно установите Qt Online Installer для **Linux x64** и выберите **Qt for Development → Qt → версия 6.10 или новее → Desktop**. В WSL запускайте Linux-установщик внутри Ubuntu. На Ubuntu установите также `libgl-dev`, `libopengl-dev` и `libxkbcommon-dev`. Для запуска установщика и GUI в X11 или WSLg могут понадобиться системные библиотеки XCB. [Скачать Qt Online Installer](https://www.qt.io/development/download-qt-installer-oss) · [Пакеты для запуска на Ubuntu](#запуск-готовой-сборки-linux).

По умолчанию скрипт ищет Qt в `~/Qt/*/gcc_64`. Для другого расположения задайте `QT6_HOME_LINUX`. Если запускаете `build.cmd` из Windows, укажите в этой переменной путь в формате Linux, как его видит WSL.

### Команды и папки Linux

| Меню `build.cmd` | Из Windows через WSL | Из Linux | Папка |
| --- | --- | --- | --- |
| 6 | `build.cmd linux release gui` | `bash build-linux.sh release gui` | `dist/linux-x64-gui-release/` |
| 7 | `build.cmd linux debug gui` | `bash build-linux.sh debug gui` | `dist/linux-x64-gui-debug/` |
| 8 | `build.cmd linux` | `bash build-linux.sh release cli` | `dist/linux-x64-cli-release/` |
| 9 | `build.cmd linux debug` | `bash build-linux.sh debug cli` | `dist/linux-x64-cli-debug/` |

Запуск `bash build-linux.sh` без аргументов открывает меню сборки Linux (Enter выбирает Release GUI).

Из корня репозитория в Linux:

```sh
./dist/linux-x64-cli-release/wave-quench-cli --help
./dist/linux-x64-gui-release/wave-quench
```

Для запуска из Windows добавьте `wsl --` перед той же командой. GUI-пакет также содержит `wave-quench-cli`.

`build.cmd linux` компилирует внутри WSL. Кросс-сборка Linux-бинарников через Zig на Windows запланирована.

Linux GUI, CLI и тесты используют общий кэш `build/linux-release-cli/` или `build/linux-debug-cli/` (сохранены имена прежних CLI-каталогов). Для тестов используйте `bash build-linux.sh release tests` или `build.cmd linux release tests`; Qt не требуется, установка пакета не выполняется.

### Запуск готовой сборки Linux

Комплект Linux x86-64 собирается на Ubuntu 24.04. При распаковке и переносе сохраните структуру папок и символические ссылки. В комплекте GUI уже есть библиотеки Qt и плагины платформы.

На обычном рабочем столе Ubuntu многие зависимости уже установлены. На минимальной Ubuntu 24.04 для CLI установите:

```sh
sudo apt install libavcodec60 libavformat60 libavutil58 libswresample4 libmp3lame0
```

Для GUI дополнительно нужны библиотеки графики, звука, шрифты и зависимости плагинов X11 и Wayland:

```sh
sudo apt install libgl1 libglx0 libopengl0 libegl1 libfontconfig1 fonts-dejavu-core \
  libxkbcommon0 libxkbcommon-x11-0 libxcb-cursor0 libxcb-icccm4 \
  libxcb-image0 libxcb-keysyms1 libxcb-render-util0 libxcb-shape0 libxcb-xkb1 \
  libxcb-randr0 libxcb-shm0 libxcb-xfixes0 libxrender1 libxext6 libxi6 libsm6 \
  libdbus-1-3 libwayland-client0 libwayland-cursor0 libwayland-egl1 \
  libpulse0 libasound2t64 xdg-utils
```

Из папки комплекта запустите `./wave-quench` или `./wave-quench-cli --help`. Если окно не открывается, в сеансе X11 попробуйте `QT_QPA_PLATFORM=xcb ./wave-quench`, а в Wayland — `QT_QPA_PLATFORM=wayland ./wave-quench`, если в комплекте есть соответствующий плагин. Если программа сообщает об отсутствующей библиотеке, проверьте зависимости исполняемого файла или плагина командой `ldd`. [Зависимости Qt на других дистрибутивах](https://doc.qt.io/qt-6/linux-requirements.html).

Wave Quench использует системное устройство вывода по умолчанию через PulseAudio, совместимый с ним сервер PipeWire или ALSA. Выберите нужное устройство в настройках звука рабочего стола до начала воспроизведения.

Настройки хранятся в `${XDG_CONFIG_HOME:-$HOME/.config}/WaveQuench`, пользовательские базы имён — в подпапке `names`. Если папка игры из проекта `.wqmod` переехала, укажите её новое расположение и пересохраните проект. Относительные пути к игровым файлам должны совпадать, включая регистр букв.

Лицензии готового комплекта находятся в файле `LICENSE` и папке `licenses/`.

## Оптимизация Release

В Release для Windows (включая `portable`) и Linux компоновщик удаляет неиспользуемые секции кода и данных Wave Quench. Linux-скрипт также удаляет лишние символы из устанавливаемых Release-бинарников. Копии с символами остаются в `build/linux-release-*/bin/`.
