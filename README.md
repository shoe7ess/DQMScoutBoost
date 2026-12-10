# DRAGON QUEST MONSTERS: The Withered World -  100% Capture Rate

Makes every scoutable enemy a guaranteed (100%) scout, in normal battles and in the **Scout Run** (DLC, normal and VIP card). Enemies the game never lets you scout are unchanged. Toggle it on/off in game; original values are restored when off.

Also gives you **unlimited Scouty Snacks** during the Scout Run. Items work normally everywhere else.

## Requirements
- [UE4SS experimental v4.0.0-29 or newer](https://github.com/UE4SS-RE/RE-UE4SS/releases/tag/experimental-latest)

## Installation
1. Extract UE4SS into `DRAGON QUEST MONSTERS ４\DragonQuestMonsters4\Binaries\Win64\`
2. Extract the mod zip from [Releases](../../releases) into the game folder `DRAGON QUEST MONSTERS ４\`
3. Launch the game. The boost activates about 20–30 seconds after your save loads (see `ue4ss\ScoutBoost_native.log`).

## Keybindings
| Key | Action |
|---|---|
| F4 | Toggle the boost on / off (the new state shows in the top-left corner for 3 seconds) |

Settings: `ue4ss\ScoutBoost.ini` (`enabled=1`, `value=1000`). Unlimited snacks: `UNLIMITED_SNACKS = true` at the top of `Scripts\main.lua` (set to `false` to turn it off).

## Source
`src/` contains the Lua script and the native helper DLL with its C source. `src/README.md` explains how it works and how to build the DLL:
```
zig cc -target x86_64-windows-gnu -shared -O2 -s -o ScoutBoostNative.dll ScoutBoostNative.c
```
Some antivirus tools flag unknown DLLs that edit game memory. The full source is included so you can check or rebuild it.
