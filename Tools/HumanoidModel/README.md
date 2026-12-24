# The figure of the samples

`Tools/Write-HumanoidModel.py` writes `Editor/Assets/Samples/Humanoid.glb` with the scripts in this folder.

| Part | Where it comes from |
|---|---|
| Body, bones, sword, `Idle`, `Walk`, `Cast` | our own, made from numbers by these scripts |
| `SwordSwing` | the movement of `Sword_Regular_A` and `Sword_Regular_A_Rec` from the library below |
| `SwordCombo` | the movement of `Sword_Regular_Combo` from the library below |

## The library of movements

- **Universal Animation Library 2** by Quaternius, the free standard version: https://quaternius.com/packs/universalanimationlibrary2.html
- Licence: [CC0 1.0 Universal](https://creativecommons.org/publicdomain/zero/1.0/), a dedication to the public domain. It allows changing the movements and passing them on. Thank you for it!
- Downloaded on 2026-12-24. The file that is used is `Unreal-Godot/UAL2_Standard_RM.glb`; `transfer.py` has its SHA-256 and refuses another one.

The library is not in this repository. Its `License.txt` says:

```
License:
CC0 1.0 Universal (CC0 1.0)
Public Domain Dedication
https://creativecommons.org/publicdomain/zero/1.0/

Models by @Quaternius
Consider supporting me on Patreon!
https://www.patreon.com/quaternius
```

## Writing the file again

Download the standard version, unpack it, and give the script the folder to write to and the library's file:

```
blender --background --factory-startup --python-exit-code 3 --python Tools/Write-HumanoidModel.py -- Editor/Assets/Samples <...>/UAL2_Standard_RM.glb
```
