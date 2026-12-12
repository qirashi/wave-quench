# Interactive music preview

**English** | [Русский](music-playback.md)

This reference covers music scheduling in event previews (`core/event_pick_music.cpp`, `event_pick_playlist.cpp`, `event_pick_transition.cpp`, and `core/music_sync.h`), how events respond to Switches and States during playback (`event_pick.cpp` and `event_pick_containers.cpp`), and the assumptions that still need comparison with Wwise.

## Scheduling

- **Segment.** Tracks start together at the segment's time zero. Entry and exit cues are identified by their FNV IDs (`Entry Cue`, `Exit Cue`). When there is no exit cue, the segment ends at its duration. Tempo and grid come from the segment or the nearest music ancestor with `bMeterInfoFlag`.
- Grid, bar, and beat positions are measured from the entry cue. In v135 and v150, a beat lasts `60000 / tempo × 4 / time signature denominator` milliseconds. A bar contains the number of beats given by the numerator. The grid uses `fGridPeriod` and `fGridOffset`.
- **Clip.** The Volume automation curve multiplies gain using points relative to the clip start, adjusted for pitch. The clip end determines its duration. Wwise sets the track's Loop property when a clip repeats the source.
- **Playlist.**
  - An item plays its Loop count plus a random adjustment between LoopMin and LoopMax.
  - Continuous Sequence plays all children in order.
  - Continuous Random makes as many picks as there are children. Shuffle picks each child once.
  - Step modes play one child per pass.
- For an infinite item (Loop 0), the second scheduled pass is repeated until Stop, and a third pass supplies its pre-entry. Nothing plays after the infinite item. More passes are queued if there is another Switch or State change after it.
- Playlist transitions occur at the preceding segment's Exit Cue. The container rule supplies post-exit, pre-entry, fades, the transition segment, and the destination cue.
- **Switch Container.** The decision tree uses group values, with key 0 as the wildcard. Best Match tries the actual value at each level, then the wildcard, with backtracking. Weighted mode chooses among matching leaves by weight and then by probability. Banks without tree arguments, such as the Blitz banks, play the first child.

## Changes during playback

- The GUI records initial values, Switch and State changes with their mix positions, and Trigger presses. Rebuilding the plan reuses the same random choices. Live mixing (`audio/live_mix.h`) lets active voices continue at the same position with the new gain and pitch. Voices that are no longer needed fade out over 10 ms. The recorded position includes the duration of the previous audio update while new `.wem` files are decoded, so the transition or stinger plays in full with that delay. Changes within 0.25 seconds, such as slider movement, are coalesced at the first change. State changes interpolate pitch as well as gain over the transition time.
- On a change, a music Switch Container searches for a source-to-destination rule. It reads the list from bottom to top and uses the first match. ID −1 matches any object. The source matches the playing segment and its ancestors up to the container. The default Wwise rule uses Exit Cue, post-exit, and pre-entry.
- Synchronization is searched from the change position in the playing segment and the segments queued after it:
  - **Immediate:** at once.
  - Grid, bar, or beat: the next point at or before Exit Cue.
  - **Next Cue:** any marker.
  - **Next Custom Cue:** a custom marker filtered by name.
  - **Entry Cue** or **Exit Cue**.
  - **Exit Never:** the transition does not occur.
  - **Last Exit Position:** treated as Exit Cue.
- Fades can start before the sync point. The search starts at the time of the change plus that lead time.
- The source stops at the sync point. Post-exit plays when the point is its Exit Cue. Segments queued after the point are removed.
- The selected destination cue aligns with the sync point:
  - **Entry Cue.**
  - **Same Time:** the same time after entry as the source.
  - **Random Cue:** entry or a custom marker.
  - **Random Custom Cue:** a custom marker filtered by name.
  - A transition segment aligns its entry cue with the sync point. The destination aligns with that segment's Exit Cue.
- A Trigger finds a stinger on the playing segment or its closest music ancestor. The stinger segment aligns its entry cue with its own sync point and plays over the mix, with pre-entry and post-exit.
- For a music Switch Container with `bIsContinuePlayback` off, a change to one of its groups that still resolves to the same object restarts that object using a self-transition. With the flag on, the object continues. Changes in unrelated groups have no effect.
- A Switch Track uses `TransParams`. It searches the track segment for a sync point after the change using `eSyncType` and `uCueFilterHash`. The old sub-track fades out with `srcFadeParams`, and the new one starts at the same point with `destFadeParams`. Its clips play from their scheduled positions within the segment. A change after the segment's Exit Cue has no effect on the track.
- A regular Switch Container updates the playing child when `bIsContinuousValidation` is set. Otherwise it reads the Switch value at startup. Child settings come from `AkSwitchNodeParams`:
  - `bContinuePlayback` (`bContinueAcrossSwitch` after v154) keeps the child playing if it belongs to the new value too.
  - Otherwise, `eOnSwitchMode` controls it. Stop fades it over `FadeOutTime`, and PlayToEnd allows it to finish.
  - Children of the new value enter with `FadeInTime`. A child with `bIsFirstOnly` plays only for the startup value.
- State gain changes use the group's transition time from `Init.bnk`, either `DefaultTransitionTime` or the time for the pair of States. For music objects, `eStateSyncType` postpones the change to a sync point in the segment that is playing. State pitch uses the most recent value for the whole sound.
- A Switch driven by a Game Parameter (`SwitchGroups` in `Init.bnk`) takes the value of the last curve point whose X does not exceed the Game Parameter, until the game explicitly sets the group. The parameter appears as a slider, whose changes are recorded like Switch changes.

## Filters

- The main output uses LPF and HPF from the bus and its ancestors, including values from States and Game Parameter RTPCs. Music clips also apply their own LPF and HPF curves, with clip position, trims, and pitch taken into account.
- The preview reads all three Parametric EQ bands and output gain from bus plugin parameters. It honors disabled bands, slot bypass, and chain bypass. Plugin RTPCs and States are still pending.
- Filters run per voice along its route in the stereo mix. LPF uses a Wwise table approximation, and HPF uses a logarithmic scale. The result depends on the frequency mapping. [Audiokinetic LPF table](https://www.audiokinetic.com/files/?get=2015.1.9_5624%2FWwise_UserGuide_ja.pdf#page=197) · [Biquad formulas](https://www.w3.org/TR/audio-eq-cookbook/)

## Editing in Properties

- Copying a transition rule appends a copy through `insert_item` using the original bytes. The last rule wins, so the copy applies until edited. Any rule can be deleted as long as one remains.
- The decision tree (`AkDecisionTree`) is rewritten as a flat node array. Siblings are contiguous and sorted by unsigned 32-bit key, with wildcard 0 first. Their child lists follow depth first in sibling order to match the parser. `children.uIdx` is the index of the first child, and `uTreeDataSize` is the new size. New leaves receive weight 50 and probability 100. Moved leaves retain their values.
- Choices for a key come from the open banks, including Switch Containers in the group, other trees, Switch Tracks, and object State settings.
- A report's `SwitchContainers` section holds the event's tree by GUID, with `.wem` leaves (`Media/File Id`). `DefaultSwitchValue` is the default for its level. The value name and ID come from the report's `StateGroups` or `SwitchGroups`. Wave Quench reads the bank's own report first, then a neighboring or parent `SoundbanksInfo`. This section appears in Atomic Heart reports (Wwise 2019+) and is absent from the Blitz report.

## Assumptions pending verification

- **Signs of fade offsets.** Fade-out starts one offset before the sync point. Fade-in starts at the point plus its offset, so a negative offset plays the destination before the entry cue. The Audiokinetic documentation was unavailable during the check. The convention was inferred from Mir Tankov's `music_interactive` rules, including 5000/5000 and 5000/−5000, and 1000/500 and 1000/−500. With these signs, the pairs give symmetric crossfades ending at or centered on the sync point.
- **Playlist transitions always use Exit Cue** regardless of the rule's synchronization. All 440 playlist rules examined in Mir Tankov and Blitz already specify Exit Cue.
- Fade shapes use the curves from Play fades (`curve_ratio`). If a voice ends before its fade can finish, the fade is shortened.
- **Children lacking `AkSwitchNodeParams`, including all children after v150**, stop on a value change because the bank has no `eOnSwitchMode`. Regular Switch fades are linear.
- **States with no transition time** change gain over 5 ms to prevent clicks. State Next Custom Cue uses any custom marker because the group has no name filter.
