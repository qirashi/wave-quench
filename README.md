# Wave Quench

[English](README.en.md) | **Русский**

Редактор для создания звуковых модов из банков Wwise (`.bnk`), пакетов (`.pck`) и отдельных файлов `.wem`. Доступен для Windows и Linux.

- Находит события по имени или ID, показывает связанные звуки и позволяет сравнить оригинал с заменой. Ищет события в папке игры по `SoundbanksInfo` и отчётам банков до загрузки самих банков.
- Заменяет звуки по одному или использует целую папку со звуками для пакетной замены. Если кодек поддерживается, кодирует замену с параметрами оригинала.
- Показывает поля банка и позволяет редактировать свойства, кривые RTPC и содержимое контейнеров Random/Sequence, Switch и Blend.
- Экспортирует изменённые файлы для игры или сохраняет правки в проект `.wqmod`.
- Извлекает и пакетно конвертирует звуки в WAV, FLAC, Ogg Vorbis, MP3 или WEM.
- Восстанавливает редактируемый проект Wwise с файлами `.wproj`, `.wwu` и WAV. В меню **Файл → Экспорт → Проект Wwise…** можно выбрать 2019.2, 2021.1, 2023.1, 2024.1 или 2025.1. Все пять форматов Wave Quench записывает самостоятельно.
- Сравнивает две версии игровых звуковых данных через **Утилиты → Сравнение версий**: банки, пакеты, объекты, события и звуки.
- Воспроизводит интерактивную музыку с управлением Switch, State и RTPC. [Подробнее о прослушивании](docs/music-playback.md).

## Запуск

Распакуйте комплект, сохранив структуру папок и символические ссылки.

- **Windows** — `wave-quench.exe` или `wave-quench-cli.exe`.
- **Linux** — `./wave-quench` или `./wave-quench-cli`. [Зависимости](docs/build.md#запуск-готовой-сборки-linux).

## Как сделать звуковой мод

1. В меню **Файл → Открыть папку со звуком…** выберите папку со звуками игры. Если программа найдёт связанные `.pck` или `.wem`, откройте их, чтобы загрузить потоковые звуки.
2. На вкладке **События** выберите событие. В панели **Содержимое** прослушайте нужный звук, затем выберите **Заменить звук…** в его контекстном меню или перетащите файл замены на строку звука.
3. В панели **Экспорт** на вкладке **Изменения** проверьте список правок и сообщения проверки. Выберите **В папку мода**, укажите папку и запустите экспорт. Структура папок игры сохранится.
4. Нажмите **Файл → Сохранить проект** (`Ctrl+S`), чтобы сохранить правки и звуки замены в файле `.wqmod`. Продолжить работу можно через **Файл → Открыть проект мода…**.

Готовые базы имён `.wqn` лежат в `WaveQuench/names/` рядом с программой. Включите нужные базы в меню **Настройки → Базы имён**. Все пути поиска описаны в [справке по базам имён и словарю wwiser](docs/wqn-format.md).

### Известные ограничения

- Игры с зашифрованным заголовком `BKHD` не читают банки без подходящего `xorpad.bin` (или лицензии соответствующего проекта в Wwise). В Wave Quench есть встроенная база ключей, пакетное применение и подбор. [Подробнее о `xorpad.bin`](docs/xorpad.md).
- При прослушивании событий и контейнеров учитывается громкость основной цепочки шин, включая изменения от игровых параметров и State. Вспомогательные посылы и эффекты шин могут изменить звучание в игре.
- В отчёте экспорта Wwise перечислены настройки, которые не удалось перенести. Параметры описаны в [справке по экспорту Wwise](docs/project-format.md).
- Для нескольких аддонов при экспорте Wwise можно использовать [общую папку Originals](docs/project-format.md#общая-папка-originals-для-аддонов).
- При экспорте Wwise восстанавливаются импульсы Convolution Reverb, включая многоканальные отклики и Ambisonics. [Поддерживаемые форматы и ограничения](docs/convolution-reverb.md).

## Примеры для командной строки

Запустите CLI без аргументов, чтобы увидеть список команд и параметров. На Linux используйте `./wave-quench-cli` вместо `wave-quench-cli.exe`.

```bat
wave-quench-cli.exe info ambient.bnk
wave-quench-cli.exe find "game-audio" --event Gun_Shot
wave-quench-cli.exe fnv Play_Gun_Shot
wave-quench-cli.exe fnv --id 4270212347 --prefix Play_Gun_ --max-length 4
wave-quench-cli.exe extract "game-audio" --event Gun_Shot --linked --format wav -o extracted
wave-quench-cli.exe replace ambient.bnk --id 123456 --wem replacement.wav --linked -o mod --save-project my-mod.wqmod
wave-quench-cli.exe apply my-mod.wqmod -o mod
wave-quench-cli.exe dump ambient.bnk -o ambient.xml
wave-quench-cli.exe project ambient.bnk --wwise 2019.2 -o wwise-project
```

Подставьте ID звука из своего банка вместо `123456`.

## Документация

- [Сборка под Windows и Linux](docs/build.md)
- [Проекты модов (.wqmod)](docs/wqmod-format.md)
- [Базы имён и формат `.wqn`](docs/wqn-format.md)
- [Калькулятор ID и поиск имён](docs/fnv-names.md)
- [Экспорт проекта Wwise](docs/project-format.md)
- [Файлы Wwise](docs/wwise-files.md)
- [Версии Wwise и поддержка игр](docs/wwise-versions.md)
- [XOR-ключи (xorpad.bin)](docs/xorpad.md)
- [Кодирование WEM](docs/wem-encoding.md)
- [Прослушивание интерактивной музыки](docs/music-playback.md)
- [Происхождение LAME](external/lame/SOURCE.md)

## Происхождение и лицензия

Wave Quench распространяется по [лицензии MIT](LICENSE). Для разбора и редактирования банков используется [wwiserlib](https://github.com/qirashi/wwiserlib). Ранние исследования формата банков провёл bnnm, автор [wwiser](https://github.com/bnnm/wwiser).

Также используются Qt, vgmstream и FFmpeg, miniaudio, aoTuV, libogg, libopus, LAME и miniz. Часть иконок взята из [Microsoft Codicons 0.0.45](https://github.com/microsoft/vscode-codicons) и адаптирована для темы Wave Quench. Уведомления о сторонних лицензиях включены в папку `licenses/` готовой сборки. [Лицензия Codicons CC BY 4.0](resources/icons/codicons-LICENSE).
