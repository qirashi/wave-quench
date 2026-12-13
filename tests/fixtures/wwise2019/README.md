# Wwise 2019.2 test fixtures

`test.cmd` uses this directory by default. Pass another fixture directory as
the second argument to run the same tests with a separate bank collection.

- `game/Init.bnk`, `game/TestBank.bnk`, and `game/MusicBank.bnk` come from an
  original project built in Wwise 2019.2.14.7616 (bank version 135). The project
  uses a generated 440 Hz tone, a hierarchy of 102 buses, an event that plays an
  embedded sound, and music segments with playable tracks.
- `reference/Init.bnk` comes from the same project before the extra buses were
  added. The XML next to it is the Python wwiser v20260808 reference dump
  (`wwiser.py -d xml -dn Init.bnk Init.bnk`), with game parameter names from
  `reference/wwnames.txt`.
- `game/SoundbanksInfo.json` includes metadata for the three banks and generated
  report rows for 101 additional banks with 10 events each. The extra rows cover
  large reports. Only the three fixture banks have corresponding `.bnk` files.
- `pck/TestBank.pck` is a synthetic little-endian AKPK package containing
  `TestBank.bnk` and a RIFF WEM extracted from that bank as a separate entry.
