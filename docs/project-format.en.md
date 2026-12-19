# Wwise project formats

**English** | [Русский](project-format.md)

## Shared Originals folder for add-ons

1. Open the add-on's banks and packages. To populate the shared folder ahead of time, choose **File → Export → Extract WAV to Originals…** and select the existing Wwise project folder. Wave Quench finds `Originals` from its `.wproj` and extracts the WAVs referenced by audio sources in the open banks.
2. Open **File → Export → Wwise project…**, check **Use an existing Originals folder**, and choose the base project folder or an empty add-on subfolder inside it. Wave Quench finds `Originals` from the base project. If you choose the project folder itself, the exporter offers to create a subfolder for the new `.wproj` and Work Units.

Both actions choose the same path based on the language, media ID, and original WEM fingerprint. Wave Quench stores these files under `SFX/Wave Quench/<ID>/` and `Voices/<language>/Wave Quench/<ID>/`. Identical WEMs with the same media ID and language share a WAV across banks. Different WEMs with the same ID get separate filenames. When a WAV already exists at the selected path, Wave Quench keeps it and references it from the exported project. If it differs from the decoded WEM, the log reports its path. Open the same source banks and packages during extraction and export to resolve the same WEMs.

Each add-on gets its own `.wproj` and Work Units. The project stores the shared folder under `MiscSettings/Originals`, using a relative path where possible. When moving the folders, keep their relative layout or update the path in Wwise Project Settings. You can also check **Export without audio** to reference WAVs without writing any files. The export reports how many WAVs are missing from the shared folder.

```bat
WaveQuenchCLI.exe project Init.bnk addon.bnk --extract-originals --originals "C:\Wwise\Base\Originals"
WaveQuenchCLI.exe project Init.bnk addon.bnk --originals "C:\Wwise\Base\Originals" --wwise 2023.1 -o addon-project
```

## Wwise 2023.1 (Beta)

Wave Quench writes `.wproj`, `.wwu`, and WAV files directly. The 2023.1 writer uses the shared project model with a separate representation of schema 119 nodes. Wwise is needed to open the result and generate banks.

```bat
WaveQuenchCLI.exe project ambient.bnk --wwise 2023.1 --no-audio -o wwise-project
```

`--no-audio` works with both export versions. Wave Quench keeps the project structure and source references and skips writing WAV files. Use a new or empty destination folder.

The format was checked against empty Wwise 2019.2.14 and 2023.1.4.8496 projects and projects containing buses, effects, and music resaved in Wwise 2023.1.4:

- The `.wproj` and `.wwu` headers use `SchemaVersion="119"` in place of `97`. The 2023.1.4 project header uses `WwiseVersion="v2023.1.4"` and `WwiseBuild="8496"`.
- The new `Metadata` folder has a `Metadatas` section in its `.wwu`. An empty 2023.1 project leaves the old post-generation command for copying streamed files unset.
- Effects live in an `Effects` list of `EffectSlot` elements. The RTPC parameter and curve are written to the `RTPC` list in `ObjectLists`. State settings use `CustomStateList` without `StatePropertyList`. In v150 banks, each slot's `bitVector` holds the bypass, ShareSet, and render flags. Slots beyond the fourth are included in `Effects`. A shared effect is written once and referenced from slots.
- Regular playlists, music sequences, clips, and markers are stored in `ObjectLists`. Music playlist and transition roots use `PlaylistRoot` and `TransitionRoot` references containing embedded objects. Attenuation curves include obstruction, occlusion, diffraction, and transmission settings with project inheritance.

XML order is checked against `Authoring/Data/Schemas/ObjectDataSchema.119.xsd` from the Wwise installation. For example, a `Sound` places `ObjectLists` before `ActiveSourceList`.

The 2023.1 exporter remains in Beta. Preservation of properties and plugins depends on support for reconstructing them from banks. New fields require projects with known values and comparison against regenerated v150 banks.

## Wwise 2019.2

These are details of the `.wproj` and `.wwu` formats found while implementing bank-to-project export in `src/project/`. Each was tested by exporting, generating a bank in Wwise 2019.2.9 with `WwiseConsole generate-soundbank`, and comparing fields with the original. Use the same procedure when changing them.

## Verification

- Generate a bank with `WwiseConsole.exe generate-soundbank <wproj> --platform Windows`. Inspect the project via WAAPI with `WwiseConsole.exe waapi-server <wproj> --wamp-port 8095`. The server rejects the Origin header.
- Compare individual banks with their `Init.bnk`, or generate the entire game's banks in one run.
- A fast way to derive a plugin layout is to give each property a distinct value, using fractions to keep float values distinct. After building, locate those values in the CAkFxCustom block (`ulID` is the project ShortID, followed by `fxID`, `uSize`, and the block).
- A load error may give only “Project contains errors”. Use `--verbose` to identify the `.wwu`, then narrow the failing section by halving the file.
- Find the schema in `Authoring/Data/Schemas/ObjectDataSchema.97.xsd`. `Authoring/Data/WObjects/WObjects.xml` gives class properties, types, and defaults. The repository uses names and types from these files and does not copy the files.

## Files

- Use SchemaVersion 97, UTF-8 without BOM, LF line endings, and tab indentation.
- Project GUIDs are random, so generated deterministic GUIDs can be used.
- `SharedValues` in the `.wproj` is optional and contains about 300 KB of defaults. `EnvironmentalSettings` is required for the obstruction and occlusion curves, or Wwise reports “Project contains errors”.
- Factory `.wwu` files are optional. Wwise creates missing Default Work Units with warnings. The exporter writes all of them.
- Wwise fails to load an empty self-closing `<ItemList/>` in a Switch Container Grouping even though the schema allows it. The exporter omits empty Grouping, GroupingList, GroupingBehaviorList, and Playlist elements.

## IDs

- A `ShortID` on a Sound, container, Action, or Attenuation becomes the bank's `ulID`. An AudioFileSource's `<MediaIDList><MediaID ID=…>` gives the `.wem` number.
- Events, buses, groups, Game Parameters, and effect ShareSets use the FNV hash of the name as ID. Wwise discards a ShareSet `ShortID` when saving. Use a valid identifier starting with a non-digit or Wwise renames it. For unknown names, `fnv::HashNameFinder` in wwiserlib uses a meet-in-the-middle search to find `id_<7 characters>_<ID>` names with the same hash.

## Properties

- Platform-linkable properties (SupportLink in WObjects.xml) use `<ValueList><Value>`. Others use a `Value="…"` attribute.
- Project ActionType numbers differ from bank Action types. 11 is bus volume, 12 voice volume, 22 SetState, 23 SetSwitch, 34 Break, 36 Seek, and 38 SetGameParameter.
- Bank weights in Random Containers are multiplied by 1000.
- Bit 2 of `AdvSettingsParams.byBitVector` is IsGlobalLimit.
- Write `ListenerRelativeRouting=false` when positioning is overridden and `bHasListenerRelativeRouting=0`. The bank omits `uBits3d` in this case.

## Sources

- **Voices.** Each localized bank contains its own sound copy and can use a different WEM and MakeUpGain. In the project, write one AudioFileSource per language with its own Name and GUID, and one ActiveSource for each. Wwise matches them by language. Reusing the same GUID or name across languages gives `MissingSoundActiveSource`. The gain difference from the canonical sound is the source's `VolumeOffset` (linkable Real64).
- **Wwise Silence.** Use `<SourcePlugin PluginName="Wwise Silence" CompanyID="0" PluginID="101" ShortID=<id CAkFxCustom>>`, Real32 properties Length, LengthMin, LengthMax, and `<Language>SFX</Language>`. The bank sound's sourceID points to CAkFxCustom.
- **Wwise Audio Input.** PluginID 200 uses the Real32 `AudioInputGain` (default −12 dB), corresponding to `fGain` in AkFXSrcAudioInputParams.
- **Other source plugins.** Use the same `<SourcePlugin>` element. A CAkFxCustom block uses the effects layout table in `src/core/plugin_layouts.cpp`. One-property-at-a-time builds gave the layouts for Sine (16 bytes), Tone Generator (69 bytes, WaveGain first and StopFreq right after StartFreq), and Synth One (48 bytes, booleans use 0x00/0xFF and Transpose is signed int32). An RTPC on a source property goes into that SourcePlugin property's `<RTPCList>`, as for effects. All 5 sounds and 5 CAkFxCustom objects matched in a custom test project because the game banks lacked these sources.
- **SoundSeed Air Wind/Woosh.** The exporter uses defaults and records a note. Tests in 2019.2.14 with automation off and no deflectors identified the start of the parameter blocks:
  - Common prefix: f32 Duration (Real64 in the project), f32 DurationRandom, u16 ChannelMask (int32 for Woosh in the project but still two bytes in the block), and f32 values for MinDistance, AttenuationRollOff, VelocityDynamicRange, and PlaybackRate.
  - Wind (97 bytes): from byte 26, groups of 9 bytes hold an f32 value, f32 Random, and a byte likely for Automate. Groups are present for AverageVelocity, Direction, Variability, Gustiness, FrequencyScale, QFactorScale, and GainOffset. Two zero bytes, f32 MaxDistance, and two more zero bytes follow.
  - Woosh (83 bytes): u16 possibly for NoiseColor, f32 SpeedPointTimeRandom, f32 SpeedPointSpeedRandom, and bytes 01 01 00 for DistanceAttenuation, Oversampling, and Anchor in an unconfirmed order. The same 9-byte groups follow for Speed, FrequencyScale, QFactorScale, and GainOffset. The tail has FF FF and six zero bytes.
  - Automation curves, deflectors (QFactor, Frequency, Gain, PanX/Y), Woosh path points, and the integer and flag fields remain to be mapped.
- **All-except Actions.** An All Action (ActionType 3, 8, 10, and so on) holds children under `<ChildrenList><EventActionException Name="" ID=GUID>`, each with a `<Reference Name="Target">` to an object or bus. The exception has no ShortID. In the bank, `ExceptParams/listElementException` holds `ulID` and `bIsBus`, and the Action keeps an `_ALL` type such as 0x0104 Stop_ALL. Wwise 2019.2 writes exceptions in the list and omits the `_ALL_Except` types (low byte 8/9). The class is ActionException in WObjects, and the XSD element is EventActionException.

## Containers

- **Switch.** Bank `eOnSwitchMode` uses 0 for Play to End and 1 for Stop. Project `OnSwitchChange` reverses them and defaults to 0 (Stop). SwitchList ordering follows the group's value order in the project. The exporter therefore reads that order from Switch Containers before using the Init Switch graph. `rParams` follows child order.
- **Random/Sequence.** Playlist order in the bank follows ChildrenList. Wwise stores `fTransitionTime` even with transitions off. `fTransitionTimeModMin/Max` is a Randomizer on PlayMechanismSpecialTransitionsValue, `sLoopModMin/Max` randomizes PlayMechanismLoopCount, and a RANGED loop randomizes LoopCount.
- The Switch graph's To point stores a u32 Switch ID in an f32 field.
- **Adding a Random/Sequence variant** (`core/variants`) updates both `Children`, sorted by ID, and `CAkPlayList/pItems`, with ulPlayID and weight in playback order. The copied neighboring sound is inserted into HIRC before its parent. Its source is a new embedded WEM with StreamType 0, the new sourceID and uInMemoryMediaSize, and bPrefetch cleared. Removing a variant caps `wAvoidRepeatCount` at the remaining count minus one.
  - Generated IDs are 30-bit FNV hashes of `bank/container/file/sound` or the corresponding `/media` string for the WEM. An occupied ID advances the search. All Blitz object and WEM IDs were below 2^30 in the checked banks. Events and buses use full 32-bit name hashes.
  - Adding and then removing a variant yielded a bank identical to the original byte for byte.
- **Adding a Switch or Blend child.** A Switch Container stores the child in `Children` and in `rParams`, which holds AkSwitchNodeParams with ulNodeID and playback settings copied from the template sound or first child. Both use ascending ID order. If a Switch value is selected, insert `NodeID` into that value's CAkSwitchPackage `NodeList` and update `ulNumItems`. This structure is a sequence of fields. Insert after the last NodeID or after the count when empty. Sounds assigned to one Switch value play together. In a Blend Container the child goes in `Children`. Without placement in a layer (`pLayers/assocs`), it plays at all parameter values without a crossfade. If there are no direct sound children, as with Blitz Switch Containers containing Random Containers, copy the nearest sound deeper in the tree and set its `DirectParentID` to the destination container.
- **New WEM storage** follows the template sound: embedded (StreamType 0, `uInMemoryMediaSize` is the file size), prefetch (StreamType 1 after v89, 2 before, with the beginning in DATA and complete file in `.pck`), or streamed (StreamType 2 after v89, 1 before). Match the template's prefetch length with at least enough bytes for the header and seek table. Observed streamed sources can store `uInMemoryMediaSize` unrelated to file size or header length (for example 6632 for a 25455-byte WEM). The runtime ignores it for these stream sources, so the exporter writes file size.
- **Removing a child** also removes descendants in that bank and their WEMs if no other object in the bank uses them. Package entries stay available for other banks. Cleanup removes playlist items, Switch `NodeID`, `rParams`, layer `assocs`, and `ulChildID` references. Actions whose `idExt` points to the object are removed along with their Event `ulActionID` entries. The Event-to-WEM chain controls playback for these edits, so `SoundbanksInfo.json` stays as supplied.
- After structural editing, Wave Quench reparses the bank and rolls back an edit that increases the parse error count.
- **Variant weights.** Playlist `weight` is Wwise weight × 1000 (s32 between 1 and 100000). Before v56, `ucWeight` is an unscaled u8. Random mode uses weights when `_bIsUsingWeight` is set (bit 0 of `byBitVector` from v90, a separate u8 before). All 187 Blitz Random Containers have weights of 50000 and the flag off. Wwise sets the flag when weights differ, and weight editing follows that behavior.
- **Banks inside `.pck`.** The entry is a byte-for-byte `.bnk` file. A bank with no loose copy is read directly from the package and written back there. The table stores an ID. The name comes from `SoundbanksInfo` (`ShortName`, with the ID as the name's FNV hash) or a name database.

## Curves and RTPCs

- Write `<Curve Name="">`, a Flags property (1, plus 2 for dB, or plus 0x10000 for LPF/HPF; spread and focus use 1), and XPos, YPos, Flags, and SegmentShape for each point. Point flags are 5 for the first point, 37 for the last, and 0 in between. Omit the Linear shape. Wwise project names are Log2 for Sine, Exp2 for SineRecip, and InvertedSCurve for InvSCurve.
- **Symmetric decibel mapping.** The bank stores 10^(dB/20) − 1 below 0 dB and 1 − 10^(−dB/20) above 0 dB. Attenuations usually stay below zero, so Make-Up Gain curves show the positive half.
- **Silence at −200 dB.** The Make-Up Gain range starts at −96 dB. Wwise reports `RtpcCurveClamped` when loading a project with −200 dB but writes −1 as in the original bank. Writing −96 yields −0.99998 and preserves −96 dB instead of silence. Writing −150 yields −0.99999994.
- In Tanks Blitz v135 `ambient.bnk`, all 12 points of object `353688098`'s Make-Up Gain curve survived regeneration in Wwise 2019.2 and a selective Wwise 2023.1 build. Coordinates and interpolation matched, including three points with `To = −1`. Both Wwise versions reported `RtpcCurveClamped` during project loading.
- Wwise turns a flat segment between two equal points into Constant based on project values. To keep the bank's existing curve shape, write the second point with a small difference that rounds to the same float in the bank. Use −199 dB for silence (still −1 as float) or a change at the twelfth decimal place for other values.
- **Logarithmic scaling.** For eScaling 3, used for plugin frequencies, the bank uses log10 of the value. The project stores the actual value and adds 4 to curve Flags.
- An RTPC uses `<Property Name Type [Value]>` with optional Value. Inside are `<RTPCList><RTPC Name="" ID ShortID=rtpcCurveID>`, a ReferenceList with the `ControlInput` Reference to a GameParameter, modulator, or built-in MIDI parameter, and the Curve. Bank RTPC parameter names (`rtpc_parameter_id`) match AkPropID names. Modulator RTPCs have their own AkRTPC_ModulatorParamID table, for example ModulatorLfoDepth → LfoDepth.
- For `MIDIParameter`, the `ObjectRef` uses a built-in GUID without a `WorkUnitID`. In Wwise 2019.2 and 2023.1, IDs 1–128 map to CC #0–127 and IDs 129–133 map to note velocity, aftertouch, pitch bend, note frequency, and note number. The two `MidiRtpc.bnk` Volume fixtures were exported and rebuilt in all four source and target version combinations. Source IDs, properties, curve IDs and order, scaling, points, and interpolation matched.
- 2D pan RTPCs (Position_PAN_X_2D and Y) use PanX and PanY on the Panner inside PositioningInfo.

- Wave Quench interpolates stored values before applying curve scaling. Sine uses the same calculation in v135 and v150. In v150, the S-Curve interpolation ratio is capped at one.
- Regenerating a test project in Wwise 2019.2 preserved its `ENVS`, `STMG`, and `HIRC` chunks byte for byte.
- In the Wave Quench preview, None sums curve contributions to the same property, Exclusive uses the last contribution, and Multiply multiplies them. Equivalence with the final property value in Wwise is partially verified.
- The preview applies Game Parameter RTPCs. Bank parsing recognizes MIDIParameter and Modulator inputs, plus Switch and State in v150. These inputs, RTPC smoothing, and dynamic ENVS are pending in the preview.

## GUID-based bank order

- Wwise orders certain bank lists by GUID, including all object RTPCs together with Panner curves, and Blend Track children. Numeric comparison starts with Data3, then Data2, then Data1. All 77 rebuilt lists checked followed this order.
- To preserve the original order, `Guid::ranked` writes the bank list index into the low 12 bits of Data3. Blend children receive one ordering compatible with every track in the container.

## Blend Tracks

- Write `<BlendTrackList>` after the container's StateInfo. BlendTrack uses `ShortID` equal to ulLayerID, Bool EnableCrossFading, and a LayerCrossFadeControlInput reference to a Game Parameter. Track RTPCs use the object format (Volume, MakeUpGain, Pitch, Lowpass, Highpass).
- In v135 and v150 previews, Blend Track RTPCs apply to assigned sounds. Pitch also affects playback duration.
- `<BlendTrackAssocList>` holds one BlendTrackAssoc per child placement, with ItemRef and CrossfadingInfo. This stores LeftEdgePos, LeftFadingMode, LeftFadingSegmentShape, and LeftFadingPos, with equivalent Right fields. Positions are Game Parameter values. Wwise rejects an empty `<BlendTrackAssocList/>`.
- The bank curve goes from 0 at the left edge with the fade-in shape, to 1 at LeftFadingPos (Constant), 1 at RightFadingPos with the fade-out shape, and 0 at the right edge (Constant). With no fade-in (`None`), the first point is 1 at the left edge with Constant shape. With no fade-out, the final point is 1 at the right edge with RightFadingSegmentShape. Manual mode reproduces the bank points byte for byte, including zero-width fades from 130 to 130.
- Multiple placements of one child use multiple BlendTrackAssoc elements and form one curve in the bank. A child without a curve uses a BlendTrackAssoc without CrossfadingInfo.
- Curve values run from 0 to 1 with no eScaling.

## Game Parameter-driven Switch Groups

- Set the SwitchGroup Bool UseGameParameter and write `<SwitchOnRTPC>` after ChildrenList. It holds `<GameParameterRef Name ID WorkUnitID/>` followed by a `<Curve>` with Flags 1.
- The Y value is the one-based index of the Switch among the group's children. 0 means no Switch. Use Constant point shapes. The bank (`Init.bnk`, pItems) stores the Switch ID in the f32 To field.

## State properties

- In v52 and earlier, states are stored in `StateChunk` and the group ID is stored in the object parameters. `Default` keeps the property value, `Offset` adds a delta, and `Independent` replaces the base value. Wave Quench converts `Independent` to a delta from the base value.

- `<StateInfo>` follows PositioningInfo (or precedes DuckingList for a bus). These children can appear in any order (`xs:all`):
  - `<StatePropertyList><Property Name=…/>` lists the Wwise names of properties modified by States.
  - `<StateGroupList><StateGroupInfo><StateGroupRef/>`. The MusicSyncType attribute is music-only.
  - `<CustomStateList><CustomState><StateRef/><CustomState Name="" ID ShortID=…><PropertyList>` stores State values. ShortID is the CAkState ID (`ulStateInstanceID`), and properties use the `Value` attribute.
- In older banks, StateChunk and CAkState property numbers come from the RTPC parameter table, for example MakeUpGain 7 and BypassFX1 → BypassEffect1.
- From v146 (Wwise 2023.1), values live in AkState as `AkPropBundle<float,unsigned short>`, and CustomState has no ShortID. State and RTPC numbers use the version's AkPropID table, without LFE (1 Pitch, 2 LPF, 3 HPF, 4 BusVolume, 5 MakeUpGain). wwiser shows them using the old table with shifted positions. The mapping was checked on WoT PC v150 using `accumType` and `inDb`. The exporter maps `Positioning_CenterPercent`, `Positioning_TypeBlend`, and `Positioning_Pan_X_2D` to legacy names.
- Effect bypass in v150 states uses `0x30`, `0x130`, `0x230`, and `0x330` for `BypassFX` in slots 0–3. Wwise 2023.1 reads `Bypass` from the state info and property list of the `EffectSlot`. Wwise 2019.2 reads `BypassEffect0` through `BypassEffect3` from the owner's states. Regeneration in both versions confirmed the mapping with one state per slot.
- LPF, HPF, Make-Up Gain, and Voice Volume State values in WoT v150 `abilities.bnk` matched the original after a 2019.2 build and on 27 States in a selective 2023.1 build. Wwise 2019.2 omitted six entries whose four checked values were all zero.
- Wwise sorts bank stateProps by the Wwise property name and skips States without values.
- WObjects.xml defines limits on the property itself for States and RTPCs, for example Volume −200..200, LPF 0..100, and Pitch −2400..2400.
- A StatePropertyList property absent from CAkState has a zero offset. If CustomState omits it, Wwise falls back to the property default (−12 dB for Stereo Delay) and writes that into the bank. The exporter writes zero explicitly in those cases.
- Effect properties in StateChunk and CAkState use the plugin's AudioEnginePropertyID, as do the effect RTPC ParamIDs.

## Effects

- **ShareSet** (CAkFxShareSet) is an `<Effect Name ID PluginName CompanyID PluginID PluginType="3">` in `Effects/Default Work Unit.wwu`. It has no ShortID because its ID is the name hash. An `<ObjectRef/>` in `<Reference Name="Effect0..3">` points to it.
- **Custom effect** (CAkFxCustom) is embedded in the slot as `<Reference Name="EffectN"><Custom><Effect … ShortID=id>`. Wwise preserves that ShortID.
- Slot BypassEffect0..3 uses bits 0..3 of `bitsFXBypass`, global BypassEffect uses bit 4, and RenderEffectN uses `bIsRendered`. All are linkable Bool values in ValueList. Wwise omits bypass bits for empty slots.
- A **plugin parameter block** stores float32, uint32, and byte values in a fixed order without conversion. Builds changing one property at a time established the layouts, encodings, defaults, and property numbers in `src/core/plugin_layouts.cpp` for Gain, Meter, Parametric EQ, Stereo Delay, RoomVerb, Flanger, Compressor, Peak Limiter, and Tremolo. Properties at default values are omitted. Block field order can differ from AudioEnginePropertyID order, as in Stereo Delay, RoomVerb, and Meter.
  - Mir Tankov banks also confirmed the layouts for Delay (18 bytes), Expander (22), Matrix Reverb (29 in default mode), Guitar Distortion (126), Pitch Shifter (38), and Harmonizer (68). Custom Matrix Reverb blocks add 4, 8, 12, or 16 float32 `DelayTime` values after the 29-byte prefix.
  - Six test `Init.bnk` banks with Matrix Reverb and RoomVerb rebuilt byte for byte in Wwise 2019.2. The Mir Tankov round trip preserved the parameter blocks of 3 Matrix Reverb, 9 RoomVerb, and 6 Convolution Reverb effects.
  - **Wwise Reflect (2019.2, bank v135)** has a 56-byte fixed prefix of 14 scalar properties followed by a variable-length table of eight attenuation/filter curves. Each curve has a 6-byte header (16-bit ID, reserved field, point count), followed by float32 X/Y and uint32 interpolation per point. The bank transforms dB curves and logarithmic frequency curves; export reverses those transformations and writes `<PluginData><ReflectData><CurveList Version="4">`. An authoring-generated bank with five changed scalar properties and an edited diffraction-attenuation point regenerated byte for byte (514 bytes). Unrecognized or truncated curve layouts are excluded from export instead of silently reverting to defaults. Wwise 2023.1 Reflect was located and its property schema inspected, but a 2023.1 bank could not be generated because the installed authoring tool reports a missing Reflect license.
- **Third-party plugins** use the same attributes with their own CompanyID, including 256 for McDSP and 259 for iZotope.
  - McDSP FutzBox (139 bytes) holds 40 properties, with one byte per Bool and four bytes per other value. The order follows McDSPFutzBox.xml instead of property IDs.
- Source plugins 0xC90002 and 0xCA0012 in Mir Tankov banks are custom game plugins, with an empty parameter block or four zero bytes. Wwise and wwiser provide no layouts for them, so the exporter omits them.
- **Meter** writes the output Game Parameter as `<PluginData><GameParameter Name ID/></PluginData>` after StateInfo. The bank stores it as a uint32 at the end of the parameter block.
- Wwise writes the effect's propertyValues list for properties controlled by RTPCs and States.
- Layouts for **Convolution Reverb, McDSP ML1, McDSP FutzBox, and iZotope Trash Multiband Distortion** were confirmed using distinct values for each property in Wwise 2019.2.14 on 14 November 2026:
  - Convolution (56 bytes): PreDelay, FrontRearDelay, StereoWidth, InputCenterLevel, InputLFELevel, InputStereoWidth, FrontLevel, RearLevel, CenterLevel, LFELevel, DryLevel, WetLevel, AlgoTypeSelect (uint32), InputThreshold. The game used defaults for every value.
  - ML1 (20 bytes) and Trash MBD (152 bytes) follow property-number order. Type and Mode are uint32.
  - Project export recovers the Convolution Reverb impulse response from the bank and links its WAV in `Originals/Plugins` to the effect. See [media layout, channel mapping, and verification](convolution-reverb.en.md).

## Actions

- Set `FadeOutCurve` for Stop, Pause, Mute, and all Reset actions (volume, bus, pitch, LPF, HPF, and Game Parameter). Other actions use `FadeInCurve`. Wwise ignores an unrecognized curve property and uses eFadeCurve 4.
- Wwise honors `AbsoluteOrRelative` = 1 on Reset actions too, yielding eValueMeaning 2 (Offset), although WObjects shows the property only for Set actions.
- Reset Game Parameter (39) also uses `BypassGameParameterInternalTransition`.
- Bypass FX with bIsBypass 0 uses type 25 (UnBypassFX), and 1 uses 24. Bits 0..3 of uTargetMask select `BypassEffect0..3`. Bit 4 (0x10) selects all effects via `BypassEffect`, which defaults to True. Target individual slots with `BypassEffect` False and the required `BypassEffectN` True. Reset Bypass Effect uses mask 0xFF.
- Bypass FX also supports all-except Actions through ExceptParams inside BypassFXActionParams.
- Delay and FadeTime randomization uses a Modifier on the property in seconds. The bank stores RANGED_MODIFIERS DelayTime/TransitionTime in integer milliseconds (int32). The parser reads negative minima as float NaN. The base property remains in a separate pValue.
- Seek randomization uses a Modifier on `SeekPercent` (fSeekValueMin/Max are fractions, multiplied by 100) or on `SeekTime` (milliseconds, divided by 1000).
- Wwise truncates Action ShortIDs greater than 2^31 to 31 bits.

## Bus ducking

- `<DuckingList>` follows a bus's StateInfo. `<DuckItem><BusRef/><DuckingParam>` holds Volume, FadeInTime, and FadeOutTime in seconds, with matching fields in milliseconds in the bank. FadeCurve runs from FadeLog3 to FadeExp3, with Sine mapped to FadeLog2 and SineRecip to FadeExp2. Set TargetProp only for BusVolume.
- The bank's TargetProp is an AkPropID, with 0 for Volume and 5 for BusVolume.

## Modulators

- `ModulatorLfo`, `ModulatorEnvelope`, and `ModulatorTime` belong in `Modulators/Default Work Unit.wwu` with ShortID, which Wwise preserves. Bank names from AkModulatorPropID such as Lfo_Depth and Time_Duration map to LfoDepth and TimeModDuration.
- A bank omits engine default values, which can differ from project defaults in WObjects.xml. An absent Scope means 0 (Voice) in the bank, while the project defaults to 1. An absent Time_Duration means 10 seconds, as confirmed by RTPC curves ending at 10, while the project defaults to 1 second. Write these engine defaults explicitly.
- When a randomized property is absent from the bank, apply its Randomizer to the Wwise default.
- For a Time Modulator, RTPC X ranges from 0 to Duration. Longer curves trigger `RtpcCurveStretched`.

## 3D positioning paths

- The object's `3DPosition` (int16) follows bank e3DPositionType: 1 for source with automation, 2 for listener with automation. Under `<PositioningInfo>` after Panner, write `<Position Name="" ID>` with playback properties and `<Path2D>` children.
- In Position, ePathMode bit 0 maps to `PlayMechanismRandomOrSequence` = 1. Bit 1 (continuous) maps to `PlayMechanismStepOrContinuous` = 0, with 1 the default step mode. Bit 2 maps to `NewPathForEachSound`. bIsLooping 0 maps to `PlayMechanismLoop` False, with True the default. TransitionTime in milliseconds maps to `PlayMechanismTransitionTime` in seconds, with default 1.
- Path2D stores `Duration` (Uint32 milliseconds, default 5000), `LinearTime` (defaults to True, which spreads points evenly, so the exporter writes False), and `RandomX/Y/Z` for fX/Y/ZRange. In `<PointList><Point><XPos/><YPos/><ZPos/><Flags/><Time/></Point>`, Time is the absolute point time in milliseconds. Bank vertex duration is the interval to the next point and 0 for the final point.
- Bank X maps to XPos, bank Y (height) to ZPos, and bank Z to YPos.
- Flags are 12 on the first point and 0 on the rest. Bits 4 and 8 appear only on the first point, or Wwise warns with `_2DPathFirstPointFlags`.
- Project points stay within ±100 to avoid `_2DPathPointRepositionned`. Wwise scales the coordinates and RandomX/Y/Z ranges in the bank by attenuation radius / 100, as `f32(f32(p) · f32(radius/100))`. The radius is the greatest X in the object's attenuation curves. An object with its own positioning does not inherit the parent's attenuation, which is part of positioning in 2019.2. The scale is 1 without attenuation.
- Wwise appends a duplicate point to a one-point path, with Duration as its length. The exporter writes all bank vertices as stored.
- Path2D child order follows the bank playlist, using ranked GUIDs as with Blend Tracks.

## Interactive music

- The Interactive Music Hierarchy holds `MusicPlaylistContainer` (CAkMusicRanSeqCntr), `MusicSwitchContainer`, `MusicSegment`, and `MusicTrack`. Their ShortID is the bank ID. Common properties such as bus, volume, positioning, RTPCs, and States follow the sound format. NodeBaseParams is inside MusicNodeParams, nested further inside MusicTransNodeParams in containers.
- Export `Tempo`, `TimeSignatureUpper/Lower`, grid presets 50–69, and `GridOffsetPreset = 1` with `GridOffsetCustom` in milliseconds when `bMeterInfoFlag = 1`. A quarter note lasts `60000 / Tempo` ms and a beat lasts `60000 / Tempo × 4 / TimeSignatureLower`. Presets 50–53 use bars and beats. Presets 54–69 use note durations. The flag is always set at the top level and becomes `OverrideClockSettings` on nested objects. Wwise sets the top-level MIDI bits in uFlags (0x06).
- **Segment.** `EndPosition` equals fDuration (default 4000). `<CueList>` contains MusicCue objects named Entry Cue (CueType 0), Exit Cue (1), or custom names (2), each with `TimeMs`. The bank marker ID is the name hash or 0 for an unnamed marker. Wwise shortens EndPosition to the end of the longest clip.
- **Track.** `MusicTrackType` equals eTrackType (1 for Random, 2 for Sequence). `LookAheadTime` defaults to 100. Wwise writes 0 for a nonstreamed track. ChildrenList holds AudioFileSource objects. Two sources can reference the same WEM MediaID. Streaming follows the sound format.
- A track's `<TransitionList>` holds just the root MusicTransition named Root with IsFolder and empty `<TransitionInfo/>`. `<SequenceList>` follows, with one MusicTrackSequence per sub-track (`numSubTrack`) and a `<ClipList><MusicClip>` for populated sequences.
  - A track with zero sources and items and no `numSubTrack` still receives an empty MusicTrackSequence. An empty `<SequenceList/>` fails to load with “The format of the file is invalid” at the segment line (“Project contains errors” in the console). This occurred in Mir Tankov's `music_interactive`.
- **MusicClip.** Name matches the source, referenced by `<AudioSourceRef>`.
  - `PlayAt` equals fPlayAt, and `BeginTrimOffset` equals fBeginTrimOffset.
  - `EndTrimOffset` is measured from the source start, so it equals fSrcDuration + fEndTrimOffset. The bank stores the offset from the source end, with positive offsets repeating the source.
  - When the extracted WAV length differs by less than one sample after resampling (up to 0.021 ms in Mir Tankov), the export aligns clip edges with the WAV. In Mir Tankov's `music_interactive`, two package WEMs were 1.8 seconds longer than the source duration recorded in the bank. The clip keeps the bank times in this case so the curves still reach its end.
- Clip fade automation becomes `FadeInDuration` and `FadeOutDuration` in **milliseconds**, and `FadeInShape` and `FadeOutShape`. Shape values map as Constant 9 → 5, SCurve 5 → 6, Exp1 6 → 7, SineRecip 7 → 8, and Exp3 8 → 9.
- Clip Volume and filters use `<PropertyCurveList><PropertyCurve PropertyName="Volume|Lowpass|Highpass"><Curve>`.
  - X is in **seconds from the source start**. The bank stores positions from the clip start, so add the initial trim to the bank X.
  - Flags is 3 for volume and 1 for filters. Filter flag 65536 causes Wwise to round values to integers.
  - Export fills missing endpoints with the nearest point's value when the gap is at least 1 ms. Verified by regenerating a bank in Wwise 2019.2 and 2023.1.
  - Points outside the clip or curves ending before the clip end yield `MusicClipCurveAdjusted`, and Wwise adds points.
  - Wwise moves a point closer than 1 ms to its predecessor (`CurvePointMoved`), even moving the final point past the clip end. An original point exactly 1 ms before the end must move with the edge when trim is adjusted to WAV length. Without this adjustment, Mir Tankov's `music_interactive` produced 54 moved points and 34 `MusicClipCurveAdjusted` warnings. A modder reported it for WoT 1.16 music.
- A playlist uses `<Playlist>` with a root MusicPlaylistItem whose ShortID is playlistItemID.
  - Groups use `PlayMode` = eRSType (0–3 match), `NormalOrShuffle` = 0 for shuffle, and `RandomAvoidRepeatingCount` including zero.
  - Segments use `PlaylistItemType` = 1 and `<SegmentRef>` after ChildrenList.
  - `LoopCount` 0 means forever. LoopMin/LoopMax become a LoopCount Randomizer, and `Weight` is bank weight / 1000.
- Container transitions use a Root with IsFolder and a MusicTransition for each rule in its ChildrenList.
  - `ExitSourceAt` equals eSyncType (7 = default Exit Cue). Other mappings include `PlaySourcePostExit`, `PlayDestinationPreEntry`, `DestinationJumpPositionPreset` = eEntryType, and `DestinationPlaylistJumpTo` = eJumpToType.
  - An explicit source or destination (other than any, −1) uses `SourceContextType` or `DestinationContextType` = 2 and a corresponding `SourceContextObject` or `DestinationContextObject` reference. ContextType 1 means no source (bank ID 0).
  - For fades, set the relevant `Enable*` to True and write `<TransitionInfo><SourceFadeOut|DestinationFadeIn|TransitionFadeIn|TransitionFadeOut><MusicFade>`. FadeTime and FadeOffset are seconds, `FadeCurve` is eFadeCurve, and `FadeType` is 1 for fade-outs.
  - A transition segment uses `UseTransitionObject`, `<TransitionObjectRef>`, and `PlayTransitionPreEntry/PostExit`.
  - Custom cue names use `ExitSourceCustomCueMatchName` and `JumpToCustomCueMatchName`. `JumpToCustomCueMatchMode` = 0 matches the source cue.
  - Wwise accepts a playlist item jump (`DestinationPlaylistJumpTo` = 1, `<JumpToPlaylistItemRef>` to a MusicPlaylistItem) when the rule's destination is a playlist inside a Switch Container. It resets the jump with a warning in the playlist's own rule.
- `<StingerList>` follows TransitionList, or precedes CueList on a segment. MusicStinger has no name. `PlaySegmentAt` equals SyncPlayAt. WObjects swaps the Next Bar and Next Beat labels relative to the numbers, which agree with AkSyncType. Other fields are `CustomCueMatchName`, `DontPlayAgainTime` in seconds, `NumSegmentAdvance` defaulting to 1, `<TriggerRef>` with WorkUnitID, and `<SegmentRef>`.
- Triggers use `Trigger` in Triggers with the FNV name ID. A Trigger Action has ActionType 35 and targets the Trigger.
- A Switch Track (`MusicTrackType` = 3) references `SwitchGroupOrStateGroup` and `DefaultSwitchOrState`. Each MusicTrackSequence has its own ReferenceList after ClipList with `TrackSequenceSwitch` entries in arSwitchAssoc order. TransParams is the single Transition rule at the track transition root, with ExitSourceAt, SourceFadeOut, and DestinationFadeIn.
- An Event clip is a `MusicEventCue` within ClipList with `PlayAt` and a `PostEventTarget` reference. The bank uses AkTrackSrcInfo with eventID and sourceID 0.
- A music Switch Container uses `ContinuePlay` = bIsContinuePlayback and `Mode` = uMode (1 for weighted).
  - Decision trees use `<ArgumentList><ArgumentRef>` for groups by level, then `<EntryList><Entry>` for each leaf. Each `<Path>` lists `PathElementRef` values, with the group reference for wildcard `*`. MultiSwitchEntry has `Weight` and `Probability` (defaults 50 and 100), and `<AudioNodeInfo><AudioNodeRef Platform="Linked">` supplies the target.
  - A path to nothing (audioNodeId 0) uses an Entry with Path and no AudioNodeInfo.
  - Wwise places shortened paths at upper levels with no wildcard padding. A zero GUID means the referenced Switch or State is gone and the entry is removed.
  - All 25 bank objects matched in a custom project covering stingers, Switch Tracks, wildcard trees, fades, transition segments, playlist item jumps, Event clips, and Triggers absent from the game banks.
- Extracted WAVs can be a fraction of a millisecond shorter than originals because the game conversion resampled them. fSrcDuration, segment duration, and fade points differ by less than 0.03 ms.
  - Clip trims are expressed in loops of the new duration. Keep an end inside the new source if it was inside the old source, or Wwise sets the track's Loop property.
- Replacing a music WEM with audio of a different length uses wwiserlib's `music_length_edits`. In the segment, the clip plays from fPlayAt + fBeginTrimOffset to fPlayAt + fSrcDuration + fEndTrimOffset.
  - Every clip with that sourceID receives the new fSrcDuration, which is samples / sample rate.
  - One clip using a source within a track receives the complete replacement with its trims reset. If a track uses several clips from that source, preserve trims that still fit.
  - If fDuration was within ±1 ms of the latest clip end in the segment, the segment now ends at the new latest clip end.
  - Exit Cue controls playlist transitions with eSyncType 7 (ExitMarker). When the segment now ends with the replacement, move Exit Cue to that end to play the audio in full. Otherwise, keep the marker at its old position, capped at the segment end. Entry Cue and Exit Cue IDs are the FNV hashes of their names.
  - Other markers at the old end move to the new end. Markers beyond the new end move back to it. Keep custom cues such as `trans` within the segment.
  - Example from the waiting screen in `music_hangar`: fDuration 35000, Entry 1000, Exit 33000, a clip of 1000 + 34000 − 2000, and a tail clip of 31000 + 4000. After replacing the music with a 213-second song and silencing the other stems, the clip became 1000 + 213037 without trims, with fDuration and Exit Cue both 214037. Verified in-game.
  - A track can appear in several banks. Every copy is edited, with field changes recorded against the WEM ID and undone with the replacement.
- **Generative music.** The main Blitz hangar segments use Random tracks (eTrackType 1), with more empty sub-tracks than clips. Each pass plays a random set of stems. Replacing it with a single song requires changing track type, sub-tracks, or the Play Action target.

## Dialogue Events

- Write `<DialogueEvent Name ID>` in Dynamic Dialogue, with the FNV name hash as ID and no ShortID. Properties are `Probability` (uProbability, default 100) and `Mode` (uMode, 1 for weighted). `<ArgumentList>` and `<EntryList>` follow the music Switch decision tree format. `AudioNodeRef` can point to any Actor-Mixer hierarchy object.
- Include the Dialogue Event in the SoundBank as an Event (Filter 7). The objects reached along its paths are its dependencies.
- A custom project verified three Dialogue Events with wildcard values, weights, probabilities, and mode. The game used for comparison had no Dialogue Events.

## Obstruction and occlusion

- The curves are in `<EnvironmentalSettings><ObsOccCurves>` in the `.wproj`. Without them Wwise reports “Project contains errors”. In the bank, `Init.bnk` has EnvSettingsChunk (ENVS) with ObsOccCurve[Obs|Occ][Vol|LPF|HPF]. Each curve holds bCurveEnabled, eCurveScaling, and points.
- Use `ObsOccCurve CurveXType="Obstruction|Occlusion" CurveYType="Volume|LPF|HPF"`, with a regular `<Curve>` inside `<PlatformCurve Platform="Linked" EnableCurve>`. Curve Flags is 3 for volume and 1 for filters, without +65536. Points and dB conversion follow RTPC curves.
- The game uses custom Obstruction Volume and LPF curves, flat from 0 to 5, reaching silence and LPF 100 at X = 100. All Occlusion curves are disabled. Rebuilding the exported `Init.bnk` in Wwise 2019.2.9 reproduced ENVS byte for byte.
- The exporter carries Reflect acoustic textures from v135 and v150 STMG. Wwise hashes the texture name to obtain its ID. Export preserves that hash and the six absorption and scattering values.

## Output devices

- Use `<AudioDevice Name ID PluginName CompanyID PluginID PluginType="7">` in Audio Devices. Blitz `Init.bnk` has four devices: No Output (181), two System devices (174), and Wwise Motion (507, fxID 0x01FB0007, named `Default_Motion_Device` in the game). Rebuilding reproduced the ID and fxID for all four.

## Master bus

- Master Audio Bus uses GUID `{1514A4D8-1DA6-412A-A17E-75CA0C2149F3}` in every project because Factory Assets reference it. Without a bus with that name and GUID, Wwise creates its own with the same ID as the bank's master bus. Both then appear in `Init.bnk` and trigger `NameConflict`.

## Verified results

The Wwise 2019.2.9 checks rebuilt 86 Blitz banks individually with `Init.bnk`, including English, Russian, and Arabic voice banks. They were compared field by field.

- Exact matches included all 2,152 sounds, Switch Containers, ordered RTPC curves (209 on objects and 22 on buses), all 303 Blend tracks, Game Parameter-driven Switch Groups, States, modulators, all 43 3D paths, Events, attenuations, and all in-game music.
- A custom project tested music features absent from the game (stingers, Switch Tracks, wildcard decision trees, transition segments, Event clips, and Triggers), source plugins, and Dialogue Events. Exporting and rebuilding the Wwise bank reproduced every object.
- Some buses, effects, Blend Containers, Random Containers, and Actor-Mixers differed in Convolution, McDSP, and iZotope slots. Their layouts and the Wwise Motion output device were confirmed in 2019.2.14 on 14 November 2026. Wwise 2019.2.14 opens a 2019.2.9 project without migration. The entire game (111 banks, 24 languages) built in one run and all `.wwu` files passed XSD validation.

## Known differences in game banks

- **Mir Tankov** (Wwise 2019.2, bank version 135):
  - An HDR bus output Game Parameter is AkPropID HDRBusGameParam. Its ID is stored in a union that the parser, like wwiser, reads as a float. The project uses a `HdrPeakOutputGameParameter` reference.
  - `IsNonCachable` (linkable Bool) for sounds and tracks maps to bNonCachable in uSourceBits.
  - MaxNumInstances RTPCs use the `MaxSoundPerInstance` property. Music PlaybackSpeed RTPCs use `PlaybackSpeed`.
  - A Random Container playlist can have an item absent from its Children list. Wwise omits such dangling references when rebuilding.
  - Wwise skips degenerate clip fades about 0.007 ms long at the very end.
  - Curves for 12 clips sharing a 48 kHz source (`901355713` and its copy `529731953` in `music_interactive`) end 5 μs beyond the clip. Wwise treats a point at the clip end as too early and inserts its own point (`MusicClipCurveAdjusted`). It accepts the original bank point for those clips, but applying that rule to all clips gives 451 warnings, and rounding ends to float gives 505. The Wwise clip-end calculation remains unknown.
- Banks can contain attenuations with no referencing object. Wwise skips them even when they are included in a SoundBank.
- Some voice sounds appear in a single localized bank. Other languages then report `NoActiveSource`.
- Actions targeting another bank lose the target when the current bank is built alone. A full-game project preserves targets that exist in another bank. Targets absent from every bank cannot be recovered.
- Some Blitz packages (`music_maps_*`, `ui_battle`) hold a byte-for-byte copy of the loose `.bnk` in their bank table. `music_hangar`, `ambient`, and `weapon` do not. The game may load either copy, so `Workspace::save` also writes the edited bank to the package and marks the package modified.
