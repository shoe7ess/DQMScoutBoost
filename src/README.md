# ScoutBoost: source

UE4SS mod for DRAGON QUEST MONSTERS: The Withered World (UE5, PC/Steam) that makes every
scoutable enemy a guaranteed (100%) scout.

- `ScoutBoost/`: the mod as shipped (`Scripts/main.lua`, `native/ScoutBoostNative.dll` + its
  C source, `enabled.txt`, player `README.txt`).

## How it works
- Each enemy's scout chance starts from `scout_factor` in
  `/Game/DataTable/Parameter/Battle/Enemy/DT_BattleEnemy` (row struct `BattleEnemyParameterRawData`).
  Normal values are 8-50; 0 means the enemy can't be scouted.
- The game copies that table into native memory early on and never reads the `UDataTable`
  again, so editing the table object from Lua has no effect.
- In the native copy each row stores `scout_factor, getting_up_factor, hp, mp` as four
  consecutive int32. Setting `scout_factor` to 1000 there gives a 100% scout (verified in game).
- `Scripts/main.lua` exports those four values for every row with `scout_factor > 0` to
  `ue4ss/ScoutBoost_rows.txt`, writes `ue4ss/ScoutBoost.ini` and loads the helper with
  `package.loadlib(path, "*")` (UE4SS's Lua can't write raw memory itself).
- `native/ScoutBoostNative.c` runs a background thread that scans private read/write memory
  for those groups, patches them only where a memory allocation holds a large cluster of matches
  (the real table), re-checks every value before writing, keeps patches applied, and restores
  the originals when disabled (F4 / `enabled=0`).
- All file paths use wide (Unicode) APIs: the default install folder is
  `DRAGON QUEST MONSTERS ４` with a full-width digit.

## Building the DLL
Any x64 Windows C compiler works. The shipped build used Zig's bundled clang:

    zig cc -target x86_64-windows-gnu -shared -O2 -s -o ScoutBoostNative.dll ScoutBoostNative.c
