# Формат проектов Wwise

[English](project-format.en.md) | **Русский**

## Общая папка Originals для аддонов

1. Откройте банки и пакеты аддона. Чтобы заранее заполнить хранилище, выберите **Файл → Экспорт → Извлечь WAV в Originals…** и укажите папку существующего проекта Wwise. Wave Quench найдёт `Originals` по его `.wproj` и извлечёт WAV для аудиоисточников открытых банков.
2. Откройте **Файл → Экспорт → Проект Wwise…**, отметьте **Использовать существующую папку Originals** и выберите папку базового проекта или пустую подпапку для аддона внутри него. Wave Quench сам найдёт `Originals` базового проекта. Если выбрана его папка, экспорт предложит создать отдельную подпапку для нового `.wproj` и Work Units.

Оба действия выбирают один путь на основе языка, ID медиа и отпечатка исходного WEM. Wave Quench хранит эти файлы в `SFX/Wave Quench/<ID>/` и `Voices/<язык>/Wave Quench/<ID>/`. Одинаковые WEM с тем же ID и языком используют один WAV, даже если на него ссылаются разные банки. Разные WEM с одним ID получают разные имена. Если WAV по выбранному пути уже есть, Wave Quench сохраняет его и использует в проекте. Если его содержимое отличается от декодированного WEM, путь появится в журнале. Извлечение и экспорт зависят от того, какие банки и пакеты открыты, поэтому для совпадения путей загрузите те же источники WEM.

Каждый аддон получает свой `.wproj` и свои Work Units. В `.wproj` путь к общей папке хранится в `MiscSettings/Originals` и по возможности записывается относительно проекта. При переносе папок сохраните их взаимное расположение или обновите путь в настройках Wwise. Чекбокс **Экспорт без звуков** можно включить одновременно. Тогда экспорт только ссылается на WAV и сообщает, сколько файлов отсутствует в общей папке.

```bat
WaveQuenchCLI.exe project Init.bnk addon.bnk --extract-originals --originals "C:\Wwise\Base\Originals"
WaveQuenchCLI.exe project Init.bnk addon.bnk --originals "C:\Wwise\Base\Originals" --wwise 2023.1 -o addon-project
```

## Wwise 2023.1 (Beta)

Wave Quench записывает `.wproj`, `.wwu` и WAV самостоятельно. Писатель формата 2023.1
использует общую модель проекта и отдельное представление узлов схемы 119.
Установка Wwise нужна только для открытия проекта и сборки банков в самом Wwise.

```bat
WaveQuenchCLI.exe project ambient.bnk --wwise 2023.1 --no-audio -o wwise-project
```

Флаг `--no-audio` работает в обеих версиях экспорта. Wave Quench сохраняет структуру проекта и ссылки на
исходники, пропуская запись WAV. Укажите новую или пустую папку назначения.

Формат проверялся по пустым проектам Wwise 2019.2.14 и 2023.1.4.8496 и по проектам
с шинами, эффектами и музыкой, пересохранённым в Wwise 2023.1.4:

- Заголовки `.wproj` и `.wwu` используют `SchemaVersion="119"` вместо `97`. В 2023.1.4
  в заголовке проекта указаны `WwiseVersion="v2023.1.4"` и `WwiseBuild="8496"`.
- Появилась папка `Metadata`, а в её `.wwu` — секция `Metadatas`. В пустом проекте
  2023.1 не задана старая команда post-generation для копирования потоковых файлов.
- Эффекты находятся в списке `Effects` с элементами `EffectSlot`. Параметр RTPC и его
  кривая записываются в список `RTPC` в `ObjectLists`. Настройки состояний хранятся
  в `CustomStateList` без вспомогательного `StatePropertyList`.
  В банках v150 признаки обхода, ShareSet и рендера записаны в `bitVector` каждого слота.
  Слоты после четвёртого тоже входят в `Effects`. Общий эффект записывается один раз, а слот ссылается на него.
- Обычные плейлисты, музыкальные последовательности, клипы и маркеры хранятся в
  `ObjectLists`. Корни музыкальных плейлистов и переходов — ссылки `PlaylistRoot`
  и `TransitionRoot` с вложенными объектами. Кривые затухания содержат настройки
  obstruction, occlusion, diffraction и transmission с наследованием от проекта.

Порядок XML-секций проверяется по `Authoring/Data/Schemas/ObjectDataSchema.119.xsd`
из установки Wwise. У `Sound`, например, `ObjectLists` идёт перед `ActiveSourceList`.

Экспорт 2023.1 остаётся Beta. Сохранность всех свойств и плагинов зависит от их
поддержки при восстановлении из банков. Для подтверждения новых полей нужны
проекты с известными значениями и сравнение пересобранных банков версии 150.

## Wwise 2019.2

Мелочи формата `.wproj` / `.wwu`, найденные при экспорте банок в проект (`src/project/`). Каждая проверена опытом: экспорт → сборка банки в Wwise 2019.2.9 (`WwiseConsole generate-soundbank`) → сравнение с оригиналом поле за полем. Если пункт меняется — проверять так же.

## Как проверять

- Сборка: `WwiseConsole.exe generate-soundbank <wproj> --platform Windows`. Справка по готовому проекту: `WwiseConsole.exe waapi-server <wproj> --wamp-port 8095` (WAAPI; заголовок Origin сервер отвергает).
- Сверка — по одной банке вместе с Init.bnk или всей игрой за один запуск.
- Раскладку плагина быстрее всего снимает одна проба: проект, где у каждого свойства своё значение (дробное, чтобы float не совпадали); после сборки значения ищутся в блоке CAkFxCustom (ulID = ShortID из проекта, fxID, uSize, блок).
- Ошибка загрузки бывает только «Project contains errors»; какой `.wwu` виноват, видно с `--verbose`, дальше — делением файла пополам.
- Схема: `Authoring/Data/Schemas/ObjectDataSchema.97.xsd`, свойства классов с типами и умолчаниями: `Authoring/Data/WObjects/WObjects.xml`. Эти файлы в репозиторий не копируются, берутся только имена и типы.

## Файлы

- SchemaVersion 97. UTF-8 без BOM, переводы строк LF, отступ табуляцией.
- GUID в проекте случайные, поэтому свои детерминированные GUID подходят.
- В `.wproj` блок SharedValues необязателен (300 КБ умолчаний), а EnvironmentalSettings (кривые обструкции и окклюзии) обязателен, иначе «Project contains errors».
- Заводские `.wwu` не нужны. Пропущенные Default Work Unit Wwise создаёт сам, но с предупреждениями, поэтому пишутся все.
- Пустой самозакрытый `<ItemList/>` в Grouping Switch-контейнера Wwise не загружает, хотя схема его допускает. Пустые Grouping, GroupingList, GroupingBehaviorList и Playlist не пишутся.

## ID

- Атрибут `ShortID` у Sound, контейнеров, Action, Attenuation становится ulID в банке; `<MediaIDList><MediaID ID=…>` у AudioFileSource — номером .wem.
- У событий, шин, групп, игровых параметров и ShareSet-эффектов ID — хеш FNV имени (ShortID у ShareSet Wwise выбрасывает при сохранении). Имя должно быть идентификатором (не начинаться с цифры), иначе Wwise его переименует. Неизвестные имена — `id_<7 символов>_<ID>`, подобранные встречным перебором под тот же хеш (`fnv::HashNameFinder` в wwiserlib).

## Свойства

- Свойства со связью по платформам (SupportLink в WObjects.xml) пишутся как `<ValueList><Value>`, остальные — атрибутом `Value="…"`.
- Номера ActionType в проекте не равны типам действий в банке: 11 — громкость шины, 12 — громкость голоса, 22 SetState, 23 SetSwitch, 34 Break, 36 Seek, 38 SetGameParameter.
- Вес в Random-контейнере в банке умножен на 1000.
- Бит 2 в `AdvSettingsParams.byBitVector` — IsGlobalLimit.
- `ListenerRelativeRouting=false` надо писать, когда позиционирование переопределено, а `bHasListenerRelativeRouting=0` (в банке тогда нет `uBits3d`).

## Источники

- **Голоса.** В каждой языковой банке своя копия звука, часто с другим .wem и другим MakeUpGain. В проекте: AudioFileSource на каждый язык со своими Name и GUID и по ActiveSource на каждый (Wwise сам сопоставляет их языкам). Если один GUID или одно имя на все языки — `MissingSoundActiveSource`. Разница громкости с канонической копией — `VolumeOffset` источника (Real64, со связью).
- **Wwise Silence.** `<SourcePlugin PluginName="Wwise Silence" CompanyID="0" PluginID="101" ShortID=<id CAkFxCustom>>`, свойства Real32 Length / LengthMin / LengthMax, `<Language>SFX</Language>`. sourceID звука в банке указывает на CAkFxCustom.
- **Wwise Audio Input** (PluginID 200): свойство Real32 `AudioInputGain` (по умолчанию −12 дБ) ↔ `fGain` в AkFXSrcAudioInputParams.
- **Другие источники-плагины** — тот же `<SourcePlugin>`, параметры в блоке CAkFxCustom по той же таблице, что у эффектов (`src/core/plugin_layouts.cpp`), сняты сборкой с одним изменённым свойством: Sine (16 байт), Tone Generator (69 байт; WaveGain первым, StopFreq сразу после StartFreq), Synth One (48 байт; bool там 0x00/0xFF, Transpose — int32 со знаком). RTPC на свойствах источника — `<RTPCList>` внутри свойства SourcePlugin, как у эффектов. Проверено на собственном проекте (в игре таких нет): 5 звуков и 5 CAkFxCustom совпали.
- **SoundSeed Air Wind/Woosh** — параметры пока по умолчанию, в отчёте заметка. Проба в 2019.2.14 (автоматизация выключена, дефлекторов нет) дала начало блока:
  - общее: f32 Duration (в проекте Real64), f32 DurationRandom, u16 ChannelMask (у Woosh в проекте int32, в блоке тоже 2 байта), f32 MinDistance, AttenuationRollOff, VelocityDynamicRange, PlaybackRate;
  - Wind (97 байт): с 26-го байта группы по 9 байт — f32 значение, f32 Random, байт (видимо, Automate) — для AverageVelocity, Direction, Variability, Gustiness, FrequencyScale, QFactorScale, GainOffset; затем 2 нулевых байта, f32 MaxDistance, 2 нулевых байта;
  - Woosh (83 байта): u16 (NoiseColor?), f32 SpeedPointTimeRandom, f32 SpeedPointSpeedRandom, байты 01 01 00 (DistanceAttenuation, Oversampling, Anchor — не различены), затем такие же группы по 9 байт для Speed, FrequencyScale, QFactorScale, GainOffset; в конце FF FF и 6 нулевых байт;
  - не снято: кривые автоматизации (при Automate), дефлекторы (QFactor, Frequency, Gain, PanX/Y), точки пути Woosh, целые и флаги.
- **Исключения «все, кроме».** Действие «… All» (ActionType 3, 8, 10 и т. д.) с дочерними `<ChildrenList><EventActionException Name="" ID=GUID>` со ссылкой `<Reference Name="Target">` на объект или шину; ShortID у исключения нет. В банке это ExceptParams/listElementException (ulID, bIsBus), тип действия остаётся «_ALL» (например 0x0104 Stop_ALL), исключения только в списке; типы «_ALL_Except» (младший байт 8/9) Wwise 2019.2 не пишет. Класс в WObjects называется ActionException, элемент в XSD — EventActionException.

## Контейнеры

- **Switch.** `eOnSwitchMode` в банке: 0 — доиграть, 1 — остановить; `OnSwitchChange` в проекте наоборот (0 — остановить, умолчание). Порядок SwitchList в банке — порядок значений группы в проекте, поэтому порядок значений берётся из Switch-контейнеров раньше, чем из графа переключателей Init. Порядок rParams — порядок детей.
- **Random/Sequence.** Порядок плейлиста в банке — порядок ChildrenList. `fTransitionTime` хранится даже при выключенных переходах. `fTransitionTimeModMin/Max` — Randomizer на PlayMechanismSpecialTransitionsValue, `sLoopModMin/Max` — Randomizer на PlayMechanismLoopCount, RANGED-петля — Randomizer на LoopCount.
- Точка графа переключателей «To» — u32 id переключателя, записанный в поле f32.
- **Новый вариант Random/Sequence** (`core/variants`). Ребёнок записан дважды: в `Children` (отсортированы по ID) и в `CAkPlayList/pItems` (ulPlayID и вес, порядок воспроизведения) — правятся оба. Копия соседнего звука встаёт в HIRC перед контейнером (дети раньше родителей), её источник — новый .wem в банке: StreamType 0, sourceID и uInMemoryMediaSize нового файла, бит bPrefetch снят. После удаления варианта `wAvoidRepeatCount` не больше числа оставшихся минус один.
  - Новые ID — FNV от строки «банк/контейнер/файл/sound» (и «/media» для .wem), 30 бит; занятый ID перебирается дальше. У Блица все ID объектов и .wem меньше 2^30 (проверено по всем банкам), события и шины — полные 32 бита FNV имени.
  - Проверено: добавить и удалить тот же вариант — банк побайтно как исходный.
- **Новый звук Switch и Blend.** В Switch-контейнере ребёнок записан в `Children`, в `rParams` (AkSwitchNodeParams: ulNodeID и настройки воспроизведения — копия настроек копируемого звука или первого ребёнка, по возрастанию ID, как дети) и, если выбран переключатель, в `NodeList` его CAkSwitchPackage (`NodeID`, счётчик `ulNumItems`). `NodeList` — не список, а поля подряд: новое поле вставляется после последнего NodeID (или после ulNumItems). Звуки одного переключателя играют вместе. В Blend-контейнере ребёнок только в `Children`: без записи в слоях (`pLayers/assocs`) он играет всегда, без кроссфейда. Если прямых детей-звуков нет (у Switch Блица дети — Random-контейнеры), копируется ближайший звук глубже, а `DirectParentID` копии ставится на контейнер.
- **Хранение нового .wem** — как у копируемого звука: в банке (StreamType 0, `uInMemoryMediaSize` — размер файла), prefetch (StreamType 1 после v89, 2 до: в DATA начало, весь файл в `.pck`) или только потоком (StreamType 2 после v89, 1 до). Начало prefetch — столько же байт, сколько банк держит у копируемого звука, но не меньше заголовка с таблицей перемотки. У потоковых звуков игры `uInMemoryMediaSize` не совпадает ни с размером файла, ни с заголовком (6632 при файле 25455) — движок его для потока не читает, пишем размер файла.
- **Удаление ребёнка** уносит и его потомков в том же банке (их `.wem` — если их больше никто в банке не играет; в `.pck` остаются: их могут играть другие банки). Ссылки на удалённое: элемент плейлиста, `NodeID` переключателя, `rParams`, `assocs` слоя, `ulChildID` убираются; действие с `idExt` на удалённый объект удаляется целиком вместе с записями `ulActionID` в событиях. Игра вызывает события, поэтому важна именно цепочка событие → действие → объект → .wem; `SoundbanksInfo.json` на воспроизведение не влияет и не правится.
- После каждой структурной правки банк разбирается заново; если ошибок разбора стало больше, правка отменяется.
- **Веса вариантов.** Вес элемента плейлиста `weight` — вес Wwise × 1000 (s32, от 1 до 100000; до v56 — `ucWeight`, u8, как есть). Случайный режим играет по весам, только если включён `_bIsUsingWeight` (бит 0 `byBitVector` с v90, до того — отдельный u8). У Блица во всех 187 Random-контейнерах веса по 50000 и флаг выключен: Wwise включает его, только когда веса разные. Правка веса ставит флаг так же.
- **Банк внутри `.pck`.** Запись таблицы банков пакета — побайтно файл `.bnk`; банк, которого нет рядом отдельным файлом, читается прямо из неё и туда же записывается. Имени у записи нет, только ID: имя — из `SoundbanksInfo` (`ShortName`, ID — FNV имени) или баз имён.

## Кривые и RTPC

- Запись кривой: `<Curve Name="">`, свойство Flags (1; +2 для дБ; +0x10000 для LPF/HPF; разброс и фокус — 1), точки XPos / YPos / Flags и SegmentShape. Flags точек: первая 5, последняя 37, средние 0. Форма Linear не пишется; Sine в проекте называется Log2, SineRecip — Exp2, InvSCurve — InvertedSCurve.
- **Децибелы в банке хранятся симметрично:** ниже 0 дБ — 10^(дБ/20) − 1, выше 0 дБ — 1 − 10^(−дБ/20). У затуханий значения почти всегда ниже нуля, поэтому вторая половина видна только на кривых Make-Up Gain.
- **Тишина −200 дБ.** У Make-Up Gain диапазон от −96 дБ, Wwise при загрузке предупреждает `RtpcCurveClamped`, но в банку пишет −1, как в оригинале. Запись −96 даёт −0.99998, то есть −96 дБ вместо тишины. −150 тоже не годится: −0.99999994.
- В `ambient.bnk` Tanks Blitz (v135) у объекта `353688098` все 12 точек кривой Make-Up Gain сохранились после сборки в Wwise 2019.2 и выборочной сборки в 2023.1. Совпали координаты и интерполяция, в том числе три точки с `To = −1`. Обе версии Wwise выдали `RtpcCurveClamped` при загрузке проекта.
- В Wwise 2019.2 и 2023.1 дополнительно пересобраны две синтетические кривые Make-Up Gain, каждая из четырёх точек. В обеих версиях сохранились координаты и интерполяция, включая одиночную точку тишины, плоский отрезок тишины и переходы Exp1 и Log1. `RtpcCurveClamped` появился при загрузке исходных и экспортированных проектов. В отдельном варианте с другими флагами точек координаты тоже сохранились, а интерполяция плоского отрезка между двумя точками `To = −1` сменилась с Linear на Constant.
- **Плоский отрезок** между двумя равными точками Wwise превращает в Constant (сравнивает значения проекта, а не float банки). Если в банке он не Constant, вторая точка пишется чуть в стороне — так, чтобы float в банке был тем же: у тишины −199 дБ (во float всё ещё −1), у остальных — сдвиг в 12-м знаке.
- **Логарифмическая шкала** (eScaling 3, частоты плагинов): в банке точка — log10 значения, в проекте — само значение, Flags кривой +4.
- RTPC: `<Property Name Type [Value]>` (значение необязательно), внутри `<RTPCList><RTPC Name="" ID ShortID=rtpcCurveID>`, ReferenceList с Reference «ControlInput» на GameParameter, модулятор или встроенный MIDI-параметр, затем Curve. Имена параметров RTPC в банке (`rtpc_parameter_id`) совпадают с именами AkPropID; у RTPC на модуляторах своя таблица (AkRTPC_ModulatorParamID: ModulatorLfoDepth → LfoDepth).
- Для `MIDIParameter` ссылка `ObjectRef` содержит встроенный GUID без `WorkUnitID`. В Wwise 2019.2 и 2023.1 ID 1–128 соответствуют CC #0–127, а ID 129–133 — скорости нажатия, aftertouch, pitch bend, частоте и номеру ноты. На двух образцах `MidiRtpc.bnk` с кривыми Volume проверены все четыре пары исходной и целевой версий. После пересборки совпали источники, свойства, ID и порядок кривых, шкала, точки и интерполяция.
- RTPC на панораме 2D (Position_PAN_X_2D / Y) живут на объекте Panner внутри PositioningInfo (PanX / PanY).

- Wave Quench интерполирует значения из банка перед применением шкалы. В v135 и v150 форма Sine рассчитывается одинаково. В v150 коэффициент S-Curve ограничен единицей сверху.
- При пересборке тестового проекта в Wwise 2019.2 чанки `ENVS`, `STMG` и `HIRC` сохранились побайтно.
- В предпрослушивании Wave Quench режим None суммирует вклады кривых одного свойства, Exclusive берёт последний вклад, Multiply перемножает вклады. Совпадение этих режимов с итоговым значением свойства в Wwise подтверждено частично.
- Проигрыватель применяет RTPC от Game Parameter. MIDIParameter, Modulator и входы Switch и State в v150 распознаются при чтении. Эти входы, сглаживание RTPC и динамические ENVS пока недоступны в предпрослушивании.

## Порядок в банке по GUID

- Некоторые списки банки Wwise пишет не в порядке проекта, а по GUID: RTPC объекта (все свойства вместе, и кривые его Panner тоже) и детей дорожки Blend. GUID сравниваются как числа: сначала Data3, затем Data2, затем Data1 (проверено на всех 77 таких списках собранных банок).
- Порядок оригинала поэтому восстанавливается своими GUID: в младшие 12 бит Data3 пишется номер в списке банки (`Guid::ranked`). У детей Blend номер общий для всех дорожек контейнера — порядок, совместимый со всеми дорожками.

## Дорожки Blend

- `<BlendTrackList>` после StateInfo контейнера; у BlendTrack — `ShortID` = ulLayerID, свойство EnableCrossFading (Bool) и ссылка LayerCrossFadeControlInput на игровой параметр, RTPC дорожки — как у объектов (Volume, MakeUpGain, Pitch, Lowpass, Highpass).
- В предпрослушивании v135 и v150 RTPC дорожки Blend действуют на назначенные ей звуки. Pitch влияет и на длительность воспроизведения.
- `<BlendTrackAssocList>`: на каждое размещение ребёнка — BlendTrackAssoc с ItemRef и CrossfadingInfo (LeftEdgePos, LeftFadingMode, LeftFadingSegmentShape, LeftFadingPos, то же для Right). Позиции — значения игрового параметра. Пустой `<BlendTrackAssocList/>` Wwise не загружает.
- Кривая ребёнка в банке строится из участков: 0 на левом краю (форма — форма входа) → 1 в LeftFadingPos (Constant) → 1 в RightFadingPos (форма выхода) → 0 на правом краю (Constant). Без входа (`None`) первая точка — 1 на левом краю с формой Constant; без выхода последняя — 1 на правом краю с формой RightFadingSegmentShape. Режим Manual с позициями даёт точки побайтно, в том числе вход нулевой ширины (130 → 130).
- Ребёнок, поставленный на дорожку несколько раз, — несколько BlendTrackAssoc, в банке одна кривая с точками всех участков. Ребёнок без кривой — BlendTrackAssoc без CrossfadingInfo.
- Значения кривой — от 0 до 1, без eScaling.

## Группы Switch на игровом параметре

- У SwitchGroup свойство UseGameParameter (Bool) и после ChildrenList `<SwitchOnRTPC>`: `<GameParameterRef Name ID WorkUnitID/>`, затем `<Curve>` (Flags 1).
- Y точки — номер переключателя среди детей группы с 1, 0 — «нет переключателя». Формы точек Constant. В банке (Init.bnk, pItems) «To» — id переключателя, записанный в поле f32.

## Свойства по состояниям

- В v52 и более ранних банках состояния находятся в `StateChunk`, ID группы — в параметрах объекта. `Default` сохраняет значение свойства, `Offset` добавляет смещение, `Independent` заменяет базовое значение. Wave Quench преобразует `Independent` в разницу с базовым значением.

- `<StateInfo>` сразу после PositioningInfo (у шин — перед DuckingList), внутри (порядок любой, xs:all):
  - `<StatePropertyList><Property Name=…/>` — какие свойства меняют состояния, имена свойств Wwise;
  - `<StateGroupList><StateGroupInfo><StateGroupRef/>` (атрибут MusicSyncType — только у музыки);
  - `<CustomStateList><CustomState><StateRef/><CustomState Name="" ID ShortID=…><PropertyList>` — значения для состояния; ShortID = id CAkState (ulStateInstanceID), свойства атрибутом `Value`.
- Номера свойств в StateChunk и CAkState — из таблицы параметров RTPC, не AkPropID (MakeUpGain 7, BypassFX1 → BypassEffect1).
- С v146 (Wwise 2023.1) отдельных CAkState нет: значения лежат в самом AkState (`AkPropBundle<float,unsigned short>`), у CustomState тогда нет ShortID. Номера свойств стейтов и RTPC с v146 — AkPropID этой версии (без LFE: 1 Pitch, 2 LPF, 3 HPF, 4 BusVolume, 5 MakeUpGain); wwiser показывает их по старой таблице со сдвигом. Проверено на банках WoT PC v150 по `accumType`/`inDb`. Имена `Positioning_CenterPercent`, `Positioning_TypeBlend` и `Positioning_Pan_X_2D` экспорт сводит к старым.
- Обход эффектов в состояниях v150: `0x30`, `0x130`, `0x230`, `0x330` — `BypassFX` для слотов 0–3. Wwise 2023.1 читает свойство `Bypass` из `StateInfo` самого `EffectSlot` со списком свойств состояния. Wwise 2019.2 читает `BypassEffect0`–`BypassEffect3` из состояний владельца. Сверено пересборкой одного состояния на слот в обеих версиях.
- В `abilities.bnk` WoT (v150) значения HPF, LPF, Make-Up Gain и Voice Volume в состояниях совпали с оригиналом после сборки в Wwise 2019.2 и на 27 состояниях в выборочной сборке Wwise 2023.1. Wwise 2019.2 опустил шесть записей, где все четыре проверяемых значения были нулевыми.
- Список stateProps в банке Wwise сортирует сам по имени свойства Wwise; состояния без значений в банк не пишутся.
- Отдельных пределов у значений стейтов и RTPC в WObjects.xml нет: Wwise держит их в пределах самого свойства (Volume −200..200, LPF 0..100, Pitch −2400..2400).
- Свойство из StatePropertyList, которого нет в CAkState, в банке означает сдвиг 0. Wwise же, не найдя его в CustomState, берёт умолчание свойства (у Stereo Delay −12 дБ) и пишет его в банку, поэтому такие значения пишутся явно нулём.
- У эффектов номера свойств в StateChunk и CAkState — номера свойств плагина (AudioEnginePropertyID), как и ParamID их RTPC.

## Эффекты

- **ShareSet** (CAkFxShareSet) — `<Effect Name ID PluginName CompanyID PluginID PluginType="3">` в `Effects/Default Work Unit.wwu`, без ShortID: ID — хеш имени. На него ссылается `<Reference Name="Effect0..3"><ObjectRef/>`.
- **Свой эффект** (CAkFxCustom) пишется внутри слота: `<Reference Name="EffectN"><Custom><Effect … ShortID=id>`; ShortID Wwise сохраняет.
- Слоты: BypassEffect0..3 — биты 0..3 `bitsFXBypass`, BypassEffect (все) — бит 4, RenderEffectN — `bIsRendered`; все Bool со связью (ValueList). Бит обхода пустого слота Wwise в банку не пишет.
- **Параметры плагина** в банке — блок значений как есть (float32, uint32 или байт) в постоянном порядке, без пересчёта. Порядок, кодировка, умолчания и номера свойств найдены сборкой эффектов с одним изменённым свойством (таблица — `src/core/plugin_layouts.cpp`): Gain, Meter, Parametric EQ, Stereo Delay, RoomVerb, Flanger, Compressor, Peak Limiter, Tremolo. Свойства, равные умолчанию, не пишутся. Порядок в блоке не всегда совпадает с номерами свойств (AudioEnginePropertyID): у Stereo Delay, RoomVerb и Meter он свой.
  - В банках «Мира танков» также подтверждены Delay (18 байт), Expander (22), Matrix Reverb (29 в стандартном режиме), Guitar Distortion (126), Pitch Shifter (38) и Harmonizer (68). В пользовательском режиме Matrix Reverb за 29 байтами основных параметров идут 4, 8, 12 или 16 значений `DelayTime` в формате float32.
  - После пересборки в Wwise 2019.2 шесть тестовых банков `Init.bnk` с Matrix Reverb и RoomVerb совпали побайтно. В банках «Мира танков» совпали блоки параметров 3 эффектов Matrix Reverb, 9 RoomVerb и 6 Convolution Reverb.
  - **Wwise Reflect (2019.2, банк v135)**: 14 обычных параметров в первых 56 байтах, затем таблица восьми кривых с переменной длиной. У каждой кривой заголовок 6 байт (ID, резервное поле и число точек по uint16), затем точки с float32 X/Y и uint32 интерполяцией. Экспорт восстанавливает децибелы и логарифмические частоты и записывает `<PluginData><ReflectData><CurveList Version="4">`. Банк с пятью изменёнными параметрами и сдвинутой точкой кривой дифракции после экспорта и сборки в Wwise 2019.2 совпал побайтно (514 байт). Неизвестный или обрезанный блок кривых пропускается, чтобы не подменить настройки умолчаниями. У установленного Wwise 2023.1 обнаружена другая схема параметров Reflect, но собрать образец v150 невозможно: отсутствует лицензия Reflect.
- **Сторонние плагины** — те же атрибуты с CompanyID компании (McDSP 256, iZotope 259).
  - McDSP FutzBox (139 байт): 40 свойств (bool — байт, остальные — 4 байта) в порядке описания плагина McDSPFutzBox.xml, не по номерам свойств.
- Источники-плагины 0xC90002 и 0xCA0012 в банках «Мира танков» — не из Wwise и не из таблиц wwiser (блок параметров пустой или 4 нулевых байта). Это собственные плагины игры; в проект они не переносятся.
- **Meter**: игровой параметр вывода — `<PluginData><GameParameter Name ID/></PluginData>` после StateInfo; в банке это uint32 в конце блока.
- Список propertyValues эффекта (свойства с RTPC и состояниями) Wwise пишет сам.
- **Convolution Reverb, McDSP ML1, McDSP FutzBox, iZotope Trash Multiband Distortion.** Раскладку подтвердил проект, где у каждого свойства своё значение (Wwise 2019.2.14, 14.11.2026):
  - Convolution (56 байт): PreDelay, FrontRearDelay, StereoWidth, InputCenterLevel, InputLFELevel, InputStereoWidth, FrontLevel, RearLevel, CenterLevel, LFELevel, DryLevel, WetLevel, AlgoTypeSelect (uint32), InputThreshold. Все значения в игре — по умолчанию.
  - ML1 (20 байт) и Trash MBD (152 байта): порядок — по номерам свойств, Type и Mode — uint32.
  - При экспорте импульсный отклик Convolution Reverb восстанавливается из банка, сохраняется как WAV в `Originals/Plugins` и привязывается к эффекту. [Формат медиа, порядок каналов и результаты проверки](convolution-reverb.md).

## Действия

- Кривая затухания действия — `FadeInCurve` или `FadeOutCurve` по типу: у Stop, Pause, Mute и всех Reset (громкость, шина, высота, LPF, HPF, игровой параметр) — `FadeOutCurve`, у остальных — `FadeInCurve`. Не то свойство Wwise пропускает молча (eFadeCurve 4).
- `AbsoluteOrRelative`=1 Wwise учитывает и у Reset-действий: eValueMeaning 2 (Offset). В WObjects это свойство показано только для Set-действий.
- `BypassGameParameterInternalTransition` есть и у Reset Game Parameter (39).
- Bypass FX: bIsBypass 0 — тип 25 (UnBypassFX), 1 — тип 24. uTargetMask: биты 0..3 — `BypassEffect0..3`, бит 4 (0x10) — все эффекты (`BypassEffect`, по умолчанию True). Для отдельных слотов `BypassEffect`=False и нужные `BypassEffectN`=True. У Reset Bypass Effect маска всегда 0xFF.
- Исключения «все кроме» бывают и у Bypass FX (ExceptParams внутри BypassFXActionParams).
- Рандомизатор Delay и FadeTime — Modifier на свойстве (секунды), в банке — RANGED_MODIFIERS DelayTime/TransitionTime в мс, **целые** (int32): отрицательный минимум парсер читает как float NaN. Значение самого свойства остаётся отдельным pValue.
- Рандомизатор Seek — Modifier на `SeekPercent` (fSeekValueMin/Max — доля, ×100) или `SeekTime` (мс, ÷1000).
- ShortID действия больше 2^31 Wwise усекает до 31 бита.

## Приглушение шин

- `<DuckingList>` после StateInfo шины: `<DuckItem><BusRef/><DuckingParam>` с Volume, FadeInTime, FadeOutTime (секунды; в банке миллисекунды с теми же именами), FadeCurve (FadeLog3 … FadeExp3; Sine → FadeLog2, SineRecip → FadeExp2), TargetProp только для BusVolume.
- TargetProp в банке — номер AkPropID: 0 Volume, 5 BusVolume.

## Модуляторы

- `ModulatorLfo` / `ModulatorEnvelope` / `ModulatorTime` в `Modulators/Default Work Unit.wwu` со ShortID (Wwise его сохраняет). Свойства банки (AkModulatorPropID: Lfo_Depth, Time_Duration…) — свойства Wwise (LfoDepth, TimeModDuration…).
- Банка не хранит значения, равные умолчанию движка, а оно не всегда равно умолчанию проекта (WObjects.xml): Scope без значения — 0 (Voice), в проекте умолчание 1; Time_Duration без значения — 10 с (кривые RTPC от таких модуляторов кончаются на 10), в проекте 1 с. Такие значения пишутся в проект явно.
- Randomizer свойства, которого нет в банке, ставится на умолчание Wwise.
- X кривой RTPC от модулятора Time — время от 0 до Duration; кривая длиннее — `RtpcCurveStretched`.

## Пути 3D-позиционирования

- Объект: `3DPosition` (int16: 1 — источник с автоматизацией, 2 — слушатель с автоматизацией, как e3DPositionType банка). В `<PositioningInfo>` после Panner — `<Position Name="" ID>` со свойствами воспроизведения и детьми `<Path2D>`.
- `Position`: бит 0 ePathMode → `PlayMechanismRandomOrSequence`=1; бит 1 (непрерывно) → `PlayMechanismStepOrContinuous`=0 (по умолчанию 1, шаг); бит 2 → `NewPathForEachSound`; bIsLooping=0 → `PlayMechanismLoop`=False (по умолчанию True); TransitionTime мс → `PlayMechanismTransitionTime` в секундах (по умолчанию 1).
- `Path2D`: свойства `Duration` (Uint32, мс, по умолчанию 5000), `LinearTime` (по умолчанию True — Wwise раскладывает точки равномерно, поэтому пишем False), `RandomX/Y/Z` → fX/Y/ZRange. `<PointList><Point><XPos/><YPos/><ZPos/><Flags/><Time/></Point>`: Time — абсолютное время точки в мс, длительность вершины в банке — разница со следующей (у последней 0).
- Оси: X банка = XPos, Y банка (высота) = ZPos, Z банка = YPos.
- Flags: у первой точки 12, у остальных 0 (флаги 4 и 8 — только у первой), иначе предупреждение `_2DPathFirstPointFlags`.
- Масштаб: точки проекта — в пределах ±100 (за ними `_2DPathPointRepositionned`), в банке они умножены на радиус затухания / 100 — во float: f32(f32(p) · f32(радиус/100)); диапазоны RandomX/Y/Z тоже. Радиус — наибольший X кривых аттенюации объекта; у объекта со своим позиционированием аттенюация родителя не действует (в 2019.2 она часть позиционирования). Без аттенюации множитель 1.
- Путь из одной точки Wwise дополняет второй такой же с длительностью Duration; пишем все вершины банка как есть.
- Порядок детей Path2D = порядок плейлиста банка (GUID по номеру, как у дорожек Blend).

## Интерактивная музыка

- Иерархия `Interactive Music Hierarchy`: `MusicPlaylistContainer` (CAkMusicRanSeqCntr), `MusicSwitchContainer`, `MusicSegment`, `MusicTrack`; у всех ShortID = ID банка. Общие свойства (шина, громкость, позиционирование, RTPC, состояния) — как у звуков; NodeBaseParams лежит в `MusicNodeParams` (у контейнеров ещё глубже, в `MusicTransNodeParams`).
- При `bMeterInfoFlag = 1` экспортируются `Tempo`, `TimeSignatureUpper/Lower`, пресеты сетки `GridFrequencyPreset` 50–69 и пользовательское смещение `GridOffsetPreset = 1` с `GridOffsetCustom` в мс. Четвертная длится `60000 / Tempo` мс, доля — `60000 / Tempo × 4 / TimeSignatureLower`. Пресеты 50–53 используют такты и доли, 54–69 — длительности нот. В верхнем уровне флаг стоит всегда, во вложенных объектах ему соответствует `OverrideClockSettings`. Флаги MIDI у верхнего уровня (uFlags 0x06) Wwise ставит сам.
- Сегмент: `EndPosition` = fDuration (по умолчанию 4000). `<CueList>`: `MusicCue` "Entry Cue" (CueType 0), "Exit Cue" (1), свои (2) с `TimeMs`. ID маркера в банке — FNV имени (у сигнала без имени 0). Wwise укорачивает EndPosition до конца самого длинного клипа.
- Трек: `MusicTrackType` = eTrackType (1 — случайный, 2 — последовательный), `LookAheadTime` (по умолчанию 100; у непотокового трека Wwise пишет 0). Источники — `AudioFileSource` в ChildrenList; один .wem может числиться дважды (два источника с одним MediaID). Потоковость — как у звука.
- `<TransitionList>` у трека — только корень (`MusicTransition` "Root", IsFolder) с пустым `<TransitionInfo/>`. Затем `<SequenceList>`: по `MusicTrackSequence` на каждую поддорожку (numSubTrack, бывают пустые) с `<ClipList><MusicClip>`.
  - Трек без клипов (в банке 0 источников и 0 элементов, numSubTrack нет) — всё равно одна пустая `MusicTrackSequence`. Пустой `<SequenceList/>` Wwise не открывает: «The format of the file is invalid» на строке сегмента (в консоли «Project contains errors»). Нашлось в music_interactive «Мира танков».
- `MusicClip`: имя = имя источника, `<AudioSourceRef>` на него.
  - `PlayAt` = fPlayAt.
  - `BeginTrimOffset` = fBeginTrimOffset.
  - `EndTrimOffset` — конец от начала источника, то есть fSrcDuration + fEndTrimOffset. В банке он хранится от конца источника; больше нуля — источник повторяется.
  - Длина WAV после пересэмплирования отличается от fSrcDuration меньше чем на отсчёт (на музыке «Мира танков» — до 0,021 мс), и края клипа сдвигаются к длине WAV. В music_interactive «Мира танков» два `.wem` в пакете длиннее источника по банку на 1,8 с (другой файл, чем знал банк). Клип тогда сохраняет времена банка, иначе кривые не доходят до его конца.
- Фейды клипа (автоматизация FadeIn/FadeOut) пишутся свойствами `FadeInDuration` / `FadeOutDuration` в **мс** и `FadeInShape` / `FadeOutShape`. Для формы используются значения Constant 9 → 5, SCurve 5 → 6, Exp1 6 → 7, SineRecip 7 → 8 и Exp3 8 → 9.
- Громкость и фильтры клипа: `<PropertyCurveList><PropertyCurve PropertyName="Volume|Lowpass|Highpass"><Curve>`.
  - X — в **секундах от начала источника**; в банке — от начала клипа, то есть X банка + начальная обрезка.
  - Flags = 3 у громкости, 1 у фильтров. С флагом фильтра 65536 Wwise округляет значения до целых.
  - Экспорт дописывает недостающие края со значением ближайшей точки, если до края не менее 1 мс. Проверено пересборкой в Wwise 2019.2 и 2023.1.
  - Точки за краями клипа или кривая, не доходящая до конца, дают `MusicClipCurveAdjusted`, и Wwise добавляет точки.
  - Точку ближе 1 мс к предыдущей Wwise сдвигает (`CurvePointMoved`), последнюю — за конец клипа. В оригинале точка перед концом стоит ровно за 1 мс до него; когда конец клипа переезжает к длине WAV, её надо сдвигать вместе с ним. На music_interactive «Мира танков» без этого было 54 сдвига и 34 `MusicClipCurveAdjusted`, у мододела — на музыке WoT 1.16.
- Плейлист: `<Playlist>` с корневым `MusicPlaylistItem` (ShortID = playlistItemID).
  - У групп: `PlayMode` = eRSType (0–3 совпадают), `NormalOrShuffle`=0 для shuffle, `RandomAvoidRepeatingCount` (0 тоже пишется).
  - У сегментов: `PlaylistItemType`=1 и `<SegmentRef>` после ChildrenList.
  - Общие: `LoopCount` (0 — бесконечно), LoopMin/LoopMax → Randomizer на LoopCount, `Weight` = вес / 1000.
- Переходы контейнера: корень "Root" (IsFolder), в его ChildrenList — `MusicTransition` на каждое правило.
  - `ExitSourceAt` = eSyncType (7 = Exit Cue по умолчанию), `PlaySourcePostExit`, `PlayDestinationPreEntry`, `DestinationJumpPositionPreset` = eEntryType, `DestinationPlaylistJumpTo` = eJumpToType.
  - Источник или цель не «любой» (−1): `SourceContextType`/`DestinationContextType`=2 и ссылка `SourceContextObject`/`DestinationContextObject`.
  - Источник «ничего» — ContextType 1 (в банке ID 0).
  - Фейды — `Enable*`=True и `<TransitionInfo><SourceFadeOut|DestinationFadeIn|TransitionFadeIn|TransitionFadeOut><MusicFade>`: FadeTime и FadeOffset в секундах, `FadeCurve` = eFadeCurve как есть, `FadeType` 1 у выходов.
  - Сегмент-вставка: `UseTransitionObject`, `<TransitionObjectRef>`, `PlayTransitionPreEntry/PostExit`.
  - Свои сигналы — по имени: `ExitSourceCustomCueMatchName`, `JumpToCustomCueMatchName`; «как у источника» — `JumpToCustomCueMatchMode`=0.
  - Переход к элементу плейлиста (`DestinationPlaylistJumpTo`=1, `<JumpToPlaylistItemRef>` на MusicPlaylistItem) Wwise принимает, только если цель правила — плейлист внутри Switch-контейнера; в правиле самого плейлиста он сбрасывается с предупреждением.
- Стингеры: `<StingerList>` после TransitionList (у сегмента — перед CueList). `MusicStinger` без имени: `PlaySegmentAt` = SyncPlayAt банка как есть (подписи «Next Bar» и «Next Beat» в WObjects переставлены относительно чисел, но значения совпадают с AkSyncType), `CustomCueMatchName`, `DontPlayAgainTime` в секундах, `NumSegmentAdvance` (по умолчанию 1), `<TriggerRef>` с WorkUnitID и `<SegmentRef>`.
- Триггеры — `Trigger` в Triggers (ID = FNV имени). Действие Trigger — ActionType 35 с Target на триггер.
- Switch-трек (`MusicTrackType`=3): ссылки `SwitchGroupOrStateGroup` и `DefaultSwitchOrState`; у каждой `MusicTrackSequence` после ClipList — свой ReferenceList с `TrackSequenceSwitch` (порядок как arSwitchAssoc). TransParams — единственное правило "Transition" в корне переходов трека: ExitSourceAt, SourceFadeOut, DestinationFadeIn.
- Клип-событие: `MusicEventCue` в ClipList с `PlayAt` и ссылкой `PostEventTarget` на событие; в банке это AkTrackSrcInfo с eventID и sourceID 0.
- Switch-контейнер: `ContinuePlay` = bIsContinuePlayback, `Mode` = uMode (1 — по весам).
  - Дерево решений: `<ArgumentList><ArgumentRef>` — группы по уровням, затем `<EntryList><Entry>` на каждый лист: `<Path>` из `PathElementRef` (значение на каждом уровне; «*» — ссылка на саму группу), свойства `Weight`/`Probability` (MultiSwitchEntry, по умолчанию 50/100) и `<AudioNodeInfo><AudioNodeRef Platform="Linked">`.
  - Путь к «ничему» (audioNodeId 0) — `Entry` с `<Path>` без `<AudioNodeInfo>`.
  - Короткий путь Wwise не дополняет «*», а ставит значения на верхние уровни; нулевой GUID — «Switch/State больше не существует», записи удаляются.
  - Проверено на собственном проекте (в игре этого нет): стингеры, Switch-трек, дерево с «*», фейды, сегмент-вставка, переход к элементу плейлиста, клип-событие, Trigger — все 25 объектов банки совпали.
- Наши WAV из .wem бывают короче оригинала на долю мс: конвертация игры передискретизировала звук. Поэтому fSrcDuration, длина сегмента и точки фейдов отличаются меньше чем на 0,03 мс.
  - Обрезки клипа переводятся в «петли» нашей длины. Конец, который был внутри источника, остаётся внутри. Иначе Wwise ставит треку Loop.
- Замена .wem музыки звуком другой длины (`music_length_edits` в wwiserlib). Клип играет в сегменте от fPlayAt + fBeginTrimOffset до fPlayAt + fSrcDuration + fEndTrimOffset.
  - У каждого клипа с этим sourceID fSrcDuration становится длиной нового звука (сэмплы / частота).
  - Если источник в треке встречается одним клипом, новый звук играет целиком: обрезки обнуляются (старые срезали хвост старой записи, к новой они не относятся). Если клипов несколько (источник нарезан на части), обрезки остаются, пока помещаются.
  - Сегмент, у которого fDuration совпадал (±1 мс) с концом самого позднего клипа его треков, кончается там, где теперь кончается самый поздний клип.
  - Exit Cue: плейлист переходит дальше именно на нём (правила переходов с eSyncType 7, ExitMarker). Если сегмент теперь кончается новым звуком, Exit Cue ставится на конец, и звук доигрывает до конца. Иначе маркер остаётся, но не дальше конца. ID маркеров — FNV от «Entry Cue» и «Exit Cue».
  - Другие маркеры, стоявшие на старом конце, переезжают на новый конец, а маркеры за новым концом подтягиваются к нему. Свои сигналы внутри (например, «trans») не трогаются.
  - Пример, `music_hangar`, сегмент экрана ожидания: fDuration 35000, Entry 1000, Exit 33000; клип 1000 + 34000 − 2000 и хвостовой клип 31000 + 4000. После замены песней 213 с и тишиной на остальных стемах клип стал 1000 + 213037 без обрезок, fDuration и Exit Cue — 214037 (проверено в игре).
  - Трек может быть в нескольких банках; правится каждая копия. Эти правки записываются как изменения полей с ID .wem и откатываются вместе с ним.
- Генеративная музыка: в основной музыке ангара Блица все треки сегментов случайные (eTrackType 1), а пустых подтреков больше, чем клипов. Каждый проход звучит случайный набор стемов, трека «всегда» нет. Одну песню туда заменой звуков не поставить: нужна правка структуры (тип трека, подтреки или цель действия Play).

## Диалоговые события

- `<DialogueEvent Name ID>` в Dynamic Dialogue, без ShortID (ID — FNV имени). Свойства `Probability` (uProbability, по умолчанию 100) и `Mode` (uMode, 1 — по весам), затем `<ArgumentList>` и `<EntryList>` — как дерево решений музыкального Switch, только `AudioNodeRef` указывает на любой объект Actor-Mixer.
- В SoundBank включается как событие (Filter 7); объекты его путей — то, что оно достаёт.
- Проверено на собственном проекте (в игре диалоговых событий нет): три события с «*», весами, вероятностями и режимом совпали.

## Obstruction и Occlusion

- Кривые лежат в `.wproj`: `<EnvironmentalSettings><ObsOccCurves>`. Без них Wwise пишет «Project contains errors». В банке это EnvSettingsChunk (ENVS) в Init.bnk: таблица ObsOccCurve[Obs|Occ][Vol|LPF|HPF], у каждой кривой bCurveEnabled, eCurveScaling и точки.
- `ObsOccCurve CurveXType="Obstruction|Occlusion" CurveYType="Volume|LPF|HPF"`. Внутри `<PlatformCurve Platform="Linked" EnableCurve>` лежит обычный `<Curve>`. Flags кривой: 3 у громкости, 1 у фильтров (без +65536), точки и дБ — как у RTPC.
- У игры свои кривые: Obstruction Volume и LPF включены (от 0 до 5 ровно, к 100 — тишина и LPF 100), все Occlusion выключены. Экспорт Init.bnk и сборка в Wwise 2019.2.9 дают ENVS байт в байт.
- Из STMG v135 и v150 переносятся акустические текстуры Reflect. Wwise вычисляет ID текстуры по имени. Экспорт сохраняет этот хеш и шесть значений поглощения и рассеяния.

## Устройства вывода

- `<AudioDevice Name ID PluginName CompanyID PluginID PluginType="7">` в Audio Devices. В Init.bnk Блица их четыре: No Output (181), два System (174) и Wwise Motion (507, fxID 0x01FB0007, в игре `Default_Motion_Device`). После сборки ID и fxID всех четырёх совпадают.

## Мастер-шина

- У «Master Audio Bus» в каждом проекте один и тот же GUID {1514A4D8-1DA6-412A-A17E-75CA0C2149F3} (на него ссылаются Factory Assets). Если шины с этим именем и GUID нет, Wwise создаёт свою — с тем же ID, что и мастер-шина банки, и в Init.bnk оказываются обе (`NameConflict`).

## Что проверено

Сборка в Wwise 2019.2.9 и сравнение банок поле за полем (86 банок Блица по одной с Init.bnk, голосовые en/ru/arb):

- совпадают все звуки (2152), Switch-контейнеры, кривые RTPC (209 на объектах, 22 на шинах) с порядком, дорожки всех Blend (303), группы Switch на игровых параметрах, состояния, модуляторы, пути 3D (43), события, затухания, вся музыка игры;
- музыка, которой в игре нет (стингеры, Switch-трек, дерево решений с «*», сегмент-вставка, клип-событие, Trigger), источники-плагины и диалоговые события — на своём проекте: банка Wwise → экспорт → сборка, все объекты совпали;
- остальное (несколько шин, эффектов, Blend, Random, Actor-Mixer) отличалось слотами Convolution, McDSP, iZotope; их раскладка и устройство вывода Wwise Motion подтверждены в 2019.2.14 (14.11.2026). Wwise 2019.2.14 открывает проект 2019.2.9 без миграции; вся игра (111 банок, 24 языка) собирается за один запуск, `.wwu` проходят схему XSD.

## Известные отличия банок игры

- «Мир танков» (2019.2, банк версии 135):
  - HDR шины: игровой параметр вывода — AkPropID HDRBusGameParam, id в объединении (парсер, как wwiser, читает его float’ом). В проекте — ссылка `HdrPeakOutputGameParameter`.
  - `IsNonCachable` (Bool со связью) у звуков и треков — бит bNonCachable в uSourceBits.
  - RTPC на MaxNumInstances — свойство `MaxSoundPerInstance`, на PlaybackSpeed (музыка) — `PlaybackSpeed`.
  - В плейлисте Random-контейнера встречается элемент, которого нет среди детей (висячая ссылка). Wwise такой не построит, он теряется.
  - Вырожденные фейды клипа длиной ~0,007 мс в самом конце Wwise не воспроизводит.
  - Кривые 12 клипов одного источника 48 кГц (`901355713` и его копия `529731953` в music_interactive) кончаются на 5 мкс дальше конца клипа. Точку на конце Wwise считает недотянутой и добавляет свою (`MusicClipCurveAdjusted`). Точку как в банке он у этих клипов принимает, но то же правило для всех клипов даёт 451 предупреждение, а округление концов во float — 505. По какому правилу Wwise считает конец клипа, не найдено.

- В банках есть затухания, на которые не ссылается ни один объект банки. Wwise их не упаковывает, даже если включить в SoundBank.
- Часть голосов есть только в одной языковой банке — `NoActiveSource` для остальных языков.
- Действия с целью в другой банке при сборке одной банки теряются; в проекте всей игры цели на месте. Цели, которых нет ни в одной банке, не восстановить.
- Копия банка в пакете. Часть пакетов Блица (`music_maps_*`, `ui_battle`) держит в таблице банков побайтную копию своего `.bnk`; у `music_hangar`, `ambient`, `weapon` её нет. Игра может загрузить любую из двух, поэтому изменённый банк записывается и в пакет (`Workspace::save`), а пакет считается изменённым вместе с банком.
