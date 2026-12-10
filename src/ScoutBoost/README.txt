SCOUTBOOST  v1.0.6
for DRAGON QUEST MONSTERS: The Withered World (PC / Steam)

Every enemy that can be scouted becomes a guaranteed (100%) scout in battle.
Enemies the game never lets you scout (arena, story/event fights, some bosses) are unchanged.
Also works in the Scout Run (DLC, normal and VIP card), which uses its own per-rank scout values.
Unlimited Scouty Snacks during the Scout Run.
Toggle the scout boost on/off in game with F4.

REQUIREMENTS
- UE4SS experimental build v4.0.0-29 (Dec 3, 2026) or newer
  https://github.com/UE4SS-RE/RE-UE4SS/releases/tag/experimental-latest

INSTALLATION
1. Install UE4SS: extract its zip into
   <Steam>\steamapps\common\DRAGON QUEST MONSTERS 4\DragonQuestMonsters4\Binaries\Win64\
   (dwmapi.dll and the ue4ss folder next to DragonQuestMonsters4-Win64-Shipping.exe)
2. Extract this zip into the game folder <Steam>\steamapps\common\DRAGON QUEST MONSTERS 4\
   so you get ...\Win64\ue4ss\Mods\ScoutBoost\Scripts\main.lua
   and ...\Win64\ue4ss\Mods\ScoutBoost\native\ScoutBoostNative.dll
3. Start the game. About 20-30 seconds after loading your save the boost is active
   (it scans in the background; see ue4ss\ScoutBoost_native.log).

KEYS / SETTINGS
  F4  toggle the boost on/off (original values are restored when off)
      shows "Scout Boost: ON (100%)" / "Scout Boost: OFF" in the top-left corner for 3 seconds
      (set SHOW_TEXT = false at the top of Scripts\main.lua to turn the text off)
  ue4ss\ScoutBoost.ini   enabled=1, value=1000 (scout value applied; normal enemies use 8-50)
  UNLIMITED_SNACKS = true  (top of Scripts\main.lua) set to false to turn unlimited snacks off

HOW IT WORKS
The game keeps a native copy of its enemy table where each enemy's scout factor sits next to
its get-up factor, HP and MP. The Lua script exports those groups from the game's own table;
the small native helper (source included: ScoutBoostNative.c) finds them in memory and raises
the scout factor. It only patches large clusters of matches (the real table) and re-checks
every value before writing, so stray matches elsewhere are never touched.

NOTES
- Single-player only. Leave it off for online play.
- Some antivirus tools flag unknown DLLs that edit a game's memory. The full source is included.
- Pairs well with Enemy HP Display (shows exact enemy HP), but works on its own.

UNLIMITED SNACKS (Scout Run)
While a Scout Run is active, using a snack doesn't lower its count. The helper changes one
instruction in the game's "use item" code when you enter a Scout Run and puts it back when you
leave, so items work normally everywhere else. Inside the Scout Run, any item you use is kept.
If a game update changes that code, the feature switches itself off (noted in the log).

CHANGES
  1.0.6  Unlimited Scouty Snacks during the Scout Run (always on; UNLIMITED_SNACKS in main.lua).
  1.0.5  Scout Run now really 100%: the game reads a per-monster copy of the base chance, which is
         raised to 100% while you're in a Scout Run (the circle turns pink).
  1.0.4  Scout Run (DLC) support: its per-rank scout values (normal and VIP card) are raised too.
  1.0.3  F4 now shows the new state on screen. Fixed a crash when reloading mods with Ctrl+R.

UNINSTALL
Delete ...\Win64\ue4ss\Mods\ScoutBoost and ue4ss\ScoutBoost*.txt / .ini / .log.
