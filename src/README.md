# ScoutBoost

UE4SS mod for DRAGON QUEST MONSTERS: The Withered World (UE5, PC/Steam) that makes every
scoutable enemy a guaranteed (100%) scout.

- "ScoutBoost": the mod as shipped, with (`Scripts/main.lua`, `native/ScoutBoostNative.dll` + its
  C source, `enabled.txt`, player `README.txt`).

## How it works
- Each enemy's scout chance starts from "scout_factor" in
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
- Scout Run (DLC "Safari Park", v1.0.4): it doesn't use `scout_factor`. Its scout values come from
  `/Game/DataTable/Parameter/DLC/DT_DLCMonsterRankScout` (row struct
  `DLCMonsterRankScoutParameterRawData`): per monster rank, `safari_park_normal_scout_value` and
  `safari_park_vip_scout_value` (5-20). The script exports each rank's four ints
  (`mog_dungeon_getting_up_value, mog_dungeon_scout_value, normal, vip`) to
  `ue4ss/ScoutBoost_ranks.txt`; the DLL finds them in memory in any order (the native layout may
  differ), requires most ranks in one allocation with the same layout, and raises the two Scout
  Run values to the configured value.
- v1.0.5: the Scout Run doesn't read that table directly. Each spawned monster gets its own copy of
  its rank's row (same four consecutive ints, exact table order), and the gauge's base chance is
  `normal` (or `vip`) as a percentage. The Lua half writes `ue4ss/ScoutBoost_scoutrun.txt` = 1 while a
  `FieldProcess_Safari` (or `SafariRankedEffect`) instance exists; only then does the DLL search
  small private memory blocks for those exact rows and set both values to 100. Blocks that held
  rows are re-read every second, with a full sweep about every 6 s, so new spawns are caught quickly.
- v1.0.6, unlimited Scout Run snacks: the game's "remove items" routine
  (`exe+587E4A0` in the current build) finds the bag entry (`[node+1C]` = item id, `[node+20]` = count)
  and does `mov r8d,[r10+20] / xor eax,eax / sub r8d,edi / cmp r9,1D2`. The DLL finds that by the
  byte pattern `45 8B 42 20 33 C0 44 2B C7 49 81 F9` in the exe's code sections (exactly one match
  required) and, only while `ScoutBoost_scoutrun.txt` = 1 and `ScoutBoost_itemfreeze.txt` = 1
  (written from `UNLIMITED_SNACKS`), replaces the 3-byte `sub r8d,edi` with a 3-byte NOP
  (`0F 1F 00`). The original bytes are restored when the Scout Run ends.
- The DLL pins itself (`GetModuleHandleEx` with `GET_MODULE_HANDLE_EX_FLAG_PIN`): UE4SS closes the
  Lua state on Ctrl+R and Lua would otherwise unload the DLL under its running thread (crash).
- All file paths use wide (Unicode) APIs: the default install folder is
  `DRAGON QUEST MONSTERS ４` with a full-width digit.

## Building the DLL
Any x64 Windows C compiler works. The shipped build used Zig's bundled clang:

    zig cc -target x86_64-windows-gnu -shared -O2 -s -o ScoutBoostNative.dll ScoutBoostNative.c
