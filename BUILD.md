# Сборка Wave Quench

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

| Меню | Команда | Папка в корне репозитория |
| --- | --- | --- |
| 0 / Enter | `build.cmd release` | `WaveQuench-Windows-Release/` |
| 1 | `build.cmd debug` | `WaveQuench-Windows-Debug/` |
| 2 | `build.cmd release cli` или `build.cmd cli` | `WaveQuench-Windows-Release-CLI/` |
| 3 | `build.cmd debug cli` | `WaveQuench-Windows-Debug-CLI/` |
| 4 | `build.cmd portable` | `WaveQuench-Windows-Release-Portable/` |
| 5 | `build.cmd portable cli` | `WaveQuench-Windows-Release-Portable-CLI/` |

Локальные режимы обновляют выходную папку на месте и используют установленную в системе среду MSVC. Режим `portable` пересоздаёт папку пакета и кладёт в неё библиотеки MSVC Runtime. Кэш компиляции находится в `build/release/` или `build/debug/`, поэтому удаление выходной папки само по себе приводит только к повторной упаковке.

`test.cmd [release|debug]` использует тот же кэш, собирает CLI и тестовые цели без Qt и запускает CTest. Обычная сборка отключает тестовые цели, не удаляя их объектные файлы. Старые каталоги `build/tests-Release` и `build/tests-Debug` больше не используются.

`test.cmd release gui` добавляет к этому прогону проверку редактирования свойств в GUI. Для неё требуется `QT6_HOME_64`. Qt запускает тест без видимого окна.

Исполняемые файлы в готовой папке называются `WaveQuench.exe` и `WaveQuenchCLI.exe`.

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

Для GUI дополнительно установите Qt Online Installer для **Linux x64** и выберите **Qt for Development → Qt → версия 6.10 или новее → Desktop**. В WSL запускайте Linux-установщик внутри Ubuntu. На Ubuntu установите также `libgl-dev`, `libopengl-dev` и `libxkbcommon-dev`. Для запуска установщика и GUI в X11 или WSLg могут понадобиться системные библиотеки XCB. [Скачать Qt Online Installer](https://www.qt.io/development/download-qt-installer-oss) · [Пакеты для запуска на Ubuntu](docs/linux-runtime.md).

По умолчанию скрипт ищет Qt в `~/Qt/*/gcc_64`. Для другого расположения задайте `QT6_HOME_LINUX`. Если запускаете `build.cmd` из Windows, укажите в этой переменной путь в формате Linux, как его видит WSL.

### Команды и папки Linux

| Меню `build.cmd` | Из Windows через WSL | Из Linux | Папка в корне репозитория |
| --- | --- | --- | --- |
| 6 | `build.cmd linux` | `bash build-linux.sh` | `WaveQuench-Linux-Release-CLI/` |
| 7 | `build.cmd linux debug` | `bash build-linux.sh debug cli` | `WaveQuench-Linux-Debug-CLI/` |
| 8 | `build.cmd linux release gui` | `bash build-linux.sh release gui` | `WaveQuench-Linux-Release/` |
| 9 | `build.cmd linux debug gui` | `bash build-linux.sh debug gui` | `WaveQuench-Linux-Debug/` |

Из корня репозитория в Linux:

```sh
./WaveQuench-Linux-Release-CLI/wave-quench-cli --help
./WaveQuench-Linux-Release/wave-quench
```

Для запуска из Windows добавьте `wsl --` перед той же командой. GUI-пакет также содержит `wave-quench-cli`. Чтобы перенести готовую папку на другую машину, сохраните её структуру и символические ссылки. [Зависимости и настройки Linux](docs/linux-runtime.md).

`build.cmd linux` компилирует внутри WSL. Кросс-сборка Linux-бинарников через Zig на Windows запланирована.

Linux GUI, CLI и тесты используют общий кэш `build/linux-release-cli/` или `build/linux-debug-cli/` (сохранены имена прежних CLI-каталогов). Для тестов используйте `bash build-linux.sh release tests` или `build.cmd linux release tests`; Qt не требуется, установка пакета не выполняется.

## Оптимизация Release

В Release для Windows (включая `portable`) и Linux компоновщик удаляет неиспользуемые секции кода и данных Wave Quench. Linux-скрипт также удаляет лишние символы из устанавливаемых Release-бинарников. Копии с символами остаются в `build/linux-release-*/bin/`.
