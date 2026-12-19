# Wwise 2023.1 test fixture

`Init.bnk` is the initialization bank (v150) from the generated volume probe.
It contains a master bus and two nested buses, with no audio media.
The CLI tests add, reset, and remove `Volume` on `ChildBus` (ID 2845122869).
