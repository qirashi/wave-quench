# Interactive music preview

**English** | [Русский](music-playback.md)

Open the banks, packages, and linked media, including `Init.bnk` if available. Select a music event in **Events** and start the preview.

While it plays, change the available Switch, State, and RTPC controls to hear variations and transitions. Triggers can play stingers, short musical phrases that play over the current segment. A change tied to the music grid or a cue takes effect at its synchronization point.

The preview applies filters and gain along the main output route. Auxiliary sends, some effects, and values supplied by the game can change the in-game mix.


## Segments, clips, and transitions

| Field or setting | What it changes in the preview |
| --- | --- |
| `Entry Cue`, `Exit Cue` | Where playback enters and leaves a segment. With no exit cue, the segment end is used. Grid, bars, and beats are measured from the entry cue. |
| Clip trims and end | Which part of the source plays and for how long. The track's `Loop` setting does not extend the clip on its own. |
| Playlist item `Loop`, `LoopMin`, `LoopMax` | The number of repeats and its random variation. `Loop = 0` repeats indefinitely. |
| Cue names and filters | A custom cue can set the transition position. A filter limits which cues qualify. |
| Pre-entry, post-exit, and fades | How much plays before entry and after exit and how the segments overlap. The fade-out offset is measured backward from the transition and the fade-in offset forward. |

A continuous playlist plays a sequence of items per pass. A step playlist selects one item per start. Transitions between playlist items use the previous segment's `Exit Cue`.

## Switch, State, and RTPC

- A **Music Switch** selects a segment or container from group values. If the new value selects the same object, **Continue Playback** determines whether it continues or goes through the transition again.
- A **Switch Track** changes sub-tracks at its synchronization point. The new sub-track plays clips at their positions in the current segment.
- A **regular Switch Container** responds to changes during playback when continuous validation is enabled. For outgoing sounds, **Stop** fades them out and **Play to End** lets them finish.
- A **State** changes gain over the group's transition time from `Init.bnk`. A music object's State synchronization can defer the change to a cue.
- A **Game Parameter RTPC** applies its curve to the target property. Supported MIDI and modulator inputs carry over during project export, while RTPC preview currently leaves those inputs inactive.

## Editing and filters

A copied transition rule goes at the end of the list and is checked before the original. Adjust the copy's conditions before previewing it. You can delete a rule when another rule remains. Decision trees offer Switch and State values known to the open banks.

The preview applies LPF and HPF on the main output route and music clips. Bus Parametric EQ takes gain, enabled bands, and bypass into account. The preview does not apply the plugin's own RTPC and State automation.
