# Формат проекта Wwise 2019.2: заметки

Мелочи формата `.wproj` / `.wwu`, найденные при экспорте банок в проект (`src/project/`). Каждая проверена опытом: экспорт → сборка банки в Wwise 2019.2.9 (`WwiseConsole generate-soundbank`) → сравнение с оригиналом поле за полем. Если пункт меняется — проверять так же.

## Как проверять

- Сборка: `WwiseConsole.exe generate-soundbank <wproj> --platform Windows`. Справка по готовому проекту: `WwiseConsole.exe waapi-server <wproj> --wamp-port 8095` (WAAPI; заголовок Origin сервер отвергает).
- Пробный Wwise собирает не больше 200 медиа за раз, считая все языки (`--language` не помогает). Поэтому сверка идёт по одной банке вместе с Init.bnk, у голосовых банок — с урезанным списком включений.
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
- У событий, шин, групп и игровых параметров ID — хеш FNV имени. Имя должно быть идентификатором (не начинаться с цифры), иначе Wwise его переименует. Неизвестные имена — `id_<7 символов>_<ID>`, подобранные встречным перебором под тот же хеш (`src/project/hash_name.cpp`).

## Свойства

- Свойства со связью по платформам (SupportLink в WObjects.xml) пишутся как `<ValueList><Value>`, остальные — атрибутом `Value="…"`.
- Номера ActionType в проекте не равны типам действий в банке: 11 — громкость шины, 12 — громкость голоса, 22 SetState, 23 SetSwitch, 34 Break, 36 Seek, 38 SetGameParameter.
- Вес в Random-контейнере в банке умножен на 1000.
- Бит 2 в `AdvSettingsParams.byBitVector` — IsGlobalLimit.
- `ListenerRelativeRouting=false` надо писать, когда позиционирование переопределено, а `bHasListenerRelativeRouting=0` (в банке тогда нет `uBits3d`).

## Источники

- **Голоса.** В каждой языковой банке своя копия звука, часто с другим .wem и другим MakeUpGain. В проекте: AudioFileSource на каждый язык со своими Name и GUID и по ActiveSource на каждый (Wwise сам сопоставляет их языкам). Если один GUID или одно имя на все языки — `MissingSoundActiveSource`. Разница громкости с канонической копией — `VolumeOffset` источника (Real64, со связью).
- **Wwise Silence.** `<SourcePlugin PluginName="Wwise Silence" CompanyID="0" PluginID="101" ShortID=<id CAkFxCustom>>`, свойства Real32 Length / LengthMin / LengthMax, `<Language>SFX</Language>`. sourceID звука в банке указывает на CAkFxCustom.

## Контейнеры

- **Switch.** `eOnSwitchMode` в банке: 0 — доиграть, 1 — остановить; `OnSwitchChange` в проекте наоборот (0 — остановить, умолчание). Порядок SwitchList в банке — порядок значений группы в проекте, поэтому порядок значений берётся из Switch-контейнеров раньше, чем из графа переключателей Init. Порядок rParams — порядок детей.
- **Random/Sequence.** Порядок плейлиста в банке — порядок ChildrenList. `fTransitionTime` хранится даже при выключенных переходах. `fTransitionTimeModMin/Max` — Randomizer на PlayMechanismSpecialTransitionsValue, `sLoopModMin/Max` — Randomizer на PlayMechanismLoopCount, RANGED-петля — Randomizer на LoopCount.
- Точка графа переключателей «To» — u32 id переключателя, записанный в поле f32.

## Кривые и RTPC

- Запись кривой: `<Curve Name="">`, свойство Flags (1; +2 для дБ; +0x10000 для LPF/HPF; разброс и фокус — 1), точки XPos / YPos / Flags и SegmentShape. Flags точек: первая 5, последняя 37, средние 0. Форма Linear не пишется; Sine в проекте называется Log2, SineRecip — Exp2, InvSCurve — InvertedSCurve.
- **Децибелы в банке хранятся симметрично:** ниже 0 дБ — 10^(дБ/20) − 1, выше 0 дБ — 1 − 10^(−дБ/20). У затуханий значения почти всегда ниже нуля, поэтому вторая половина видна только на кривых Make-Up Gain.
- **Тишина −200 дБ.** У Make-Up Gain диапазон от −96 дБ, Wwise при загрузке предупреждает `RtpcCurveClamped`, но в банку пишет −1, как в оригинале. Запись −96 даёт −0.99998, то есть −96 дБ вместо тишины. −150 тоже не годится: −0.99999994.
- **Плоский отрезок** между двумя равными точками Wwise превращает в Constant. Если в банке он не Constant (бывает у тишины), вторая точка пишется как −199 дБ: во float это всё ещё −1, а форма отрезка сохраняется.
- RTPC: `<Property Name Type [Value]>` (значение необязательно), внутри `<RTPCList><RTPC Name="" ID ShortID=rtpcCurveID>`, ReferenceList с Reference «ControlInput» на GameParameter, затем Curve. Имена параметров RTPC в банке (`rtpc_parameter_id`) совпадают с именами AkPropID.

## Порядок в банке по GUID

- Некоторые списки банки Wwise пишет не в порядке проекта, а по GUID: RTPC объекта (все свойства вместе) и детей дорожки Blend. GUID сравниваются как числа: сначала Data3, затем Data2, затем Data1 (проверено на всех 77 таких списках собранных банок).
- Порядок оригинала поэтому восстанавливается своими GUID: в младшие 12 бит Data3 пишется номер в списке банки (`Guid::ranked`). У детей Blend номер общий для всех дорожек контейнера — порядок, совместимый со всеми дорожками.

## Дорожки Blend

- `<BlendTrackList>` после StateInfo контейнера; у BlendTrack — `ShortID` = ulLayerID, свойство EnableCrossFading (Bool) и ссылка LayerCrossFadeControlInput на игровой параметр, RTPC дорожки — как у объектов (Volume, MakeUpGain, Pitch, Lowpass, Highpass).
- `<BlendTrackAssocList>`: на каждое размещение ребёнка — BlendTrackAssoc с ItemRef и CrossfadingInfo (LeftEdgePos, LeftFadingMode, LeftFadingSegmentShape, LeftFadingPos, то же для Right). Позиции — значения игрового параметра. Пустой `<BlendTrackAssocList/>` Wwise не загружает.
- Кривая ребёнка в банке строится из участков: 0 на левом краю (форма — форма входа) → 1 в LeftFadingPos (Constant) → 1 в RightFadingPos (форма выхода) → 0 на правом краю (Constant). Без входа (`None`) первая точка — 1 на левом краю с формой Constant; без выхода последняя — 1 на правом краю с формой RightFadingSegmentShape. Режим Manual с позициями даёт точки побайтно, в том числе вход нулевой ширины (130 → 130).
- Ребёнок, поставленный на дорожку несколько раз, — несколько BlendTrackAssoc, в банке одна кривая с точками всех участков. Ребёнок без кривой — BlendTrackAssoc без CrossfadingInfo.
- Значения кривой — от 0 до 1, без eScaling.

## Группы Switch на игровом параметре

- У SwitchGroup свойство UseGameParameter (Bool) и после ChildrenList `<SwitchOnRTPC>`: `<GameParameterRef Name ID WorkUnitID/>`, затем `<Curve>` (Flags 1).
- Y точки — номер переключателя среди детей группы с 1, 0 — «нет переключателя». Формы точек Constant. В банке (Init.bnk, pItems) «To» — id переключателя, записанный в поле f32.

## Свойства по состояниям

- `<StateInfo>` сразу после PositioningInfo (у шин — перед DuckingList), внутри (порядок любой, xs:all):
  - `<StatePropertyList><Property Name=…/>` — какие свойства меняют состояния, имена свойств Wwise;
  - `<StateGroupList><StateGroupInfo><StateGroupRef/>` (атрибут MusicSyncType — только у музыки);
  - `<CustomStateList><CustomState><StateRef/><CustomState Name="" ID ShortID=…><PropertyList>` — значения для состояния; ShortID = id CAkState (ulStateInstanceID), свойства атрибутом `Value`.
- Номера свойств в StateChunk и CAkState — из таблицы параметров RTPC, не AkPropID (MakeUpGain 7, BypassFX1 → BypassEffect1).
- Список stateProps в банке Wwise сортирует сам по имени свойства Wwise; состояния без значений в банк не пишутся.
- CAkState эффектов (CAkFxCustom) лежат в Init.bnk; пока эффекты не переносятся, их 13 нет в пересобранном Init.

## Известные отличия банок игры

- В банках есть затухания, на которые не ссылается ни один объект банки. Wwise их не упаковывает, даже если включить в SoundBank.
- Часть голосов есть только в одной языковой банке — `NoActiveSource` для остальных языков.
