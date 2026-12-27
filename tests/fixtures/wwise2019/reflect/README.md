`ReflectTest.bnk` was generated with Wwise 2019.2.14.7616 (bank version 135)
from a temporary project containing the bundled Factory Reflect ShareSet on
the Master Audio Bus. The first Diffraction Attenuation curve's intermediate
X position was changed from 20 to 25. Distinct non-default scalar properties
are SpeedOfSound 400, MaxReflections 6, Wet -3, ParamFilterCutoff 0.25, and
OutputChannelConfig 12546 (stereo). This bank has no audio media.

Regenerate a 2019.2 project with `wave-quench-cli project ReflectTest.bnk -o
<directory> --wwise 2019.2 --no-audio`. Its `Effects/Default Work Unit.wwu`
must include the 14-property Reflect layout and all eight plugin curves.
Rebuilding in the installed Wwise 2019 authoring tool reproduced all 514
bytes of `ReflectTest.bnk` exactly (after adding the test bus to the new
SoundBank's inclusion list, which is outside the Reflect effect).
