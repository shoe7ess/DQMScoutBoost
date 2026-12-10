-- ScoutBoost v1.0.6 for DRAGON QUEST MONSTERS: The Withered World (PC / Steam)
-- Makes every scoutable enemy a guaranteed (100%) scout in battle.
--
-- How it works: the game copies its enemy table (DT_BattleEnemy) into native memory, where each
-- enemy's scout_factor sits right before its get-up factor, HP and MP. This script exports those
-- (scout, get-up, HP, MP) groups from the game's own table to ue4ss\ScoutBoost_rows.txt and loads
-- native\ScoutBoostNative.dll, which finds the groups in memory and raises scout_factor.
-- Enemies that can't be scouted (scout_factor 0: arena, story/event fights, some bosses) are left alone.
-- v1.0.4: also the Scout Run (DLC). It uses its own per-rank scout values (DT_DLCMonsterRankScout,
-- normal and VIP card), which are exported to ue4ss\ScoutBoost_ranks.txt and raised the same way.
-- v1.0.5: the Scout Run reads a per-monster copy of those values. While a Scout Run is active (the
-- game's Safari field mode exists), ue4ss\ScoutBoost_scoutrun.txt says 1 and the helper raises those
-- copies to 100%.
-- v1.0.6: unlimited Scouty Snacks in the Scout Run (UNLIMITED_SNACKS below). Items are only kept
--         while a Scout Run is active; everywhere else items work normally.
--
-- Key: F4 toggles the boost on/off (original values are restored when off).
--      The new state is shown in the top-left corner for 3 seconds (SHOW_TEXT below).
-- Settings: ue4ss\ScoutBoost.ini  (enabled=1, value=1000). Log: ue4ss\ScoutBoost_native.log

local CONFIG = {
    VALUE = 1000,          -- scout_factor to apply. Normal values are 8-50; 1000 gave a 100% scout in testing.
    TOGGLE_KEY = Key.F4,
    UNLIMITED_SNACKS = true,    -- Scout Run only: using a snack does not lower the count
    SHOW_TEXT = true,      -- show "Scout Boost: ON/OFF" in the top-left corner when toggled
}

local DT_PATH   = "/Game/DataTable/Parameter/Battle/Enemy/DT_BattleEnemy.DT_BattleEnemy"
local DT_RANKS  = "/Game/DataTable/Parameter/DLC/DT_DLCMonsterRankScout.DT_DLCMonsterRankScout"
local RANKS_FILE = "ue4ss/ScoutBoost_ranks.txt"
local SCOUTRUN_FILE = "ue4ss/ScoutBoost_scoutrun.txt"
local FREEZE_FILE = "ue4ss/ScoutBoost_itemfreeze.txt"
-- Files live in the ue4ss folder, NOT in this mod folder (writing inside a mod folder can trigger
-- UE4SS auto-reload mid-run, which crashes this game).
local ROWS_FILE = "ue4ss/ScoutBoost_rows.txt"
local INI_FILE  = "ue4ss/ScoutBoost.ini"
local DLL_FILE  = "ue4ss/Mods/ScoutBoost/native/ScoutBoostNative.dll"

local function log(s) print("[ScoutBoost] " .. s .. "\n") end

local function readIni()
    local enabled, value = true, CONFIG.VALUE
    local f = io.open(INI_FILE, "r")
    if f then
        for line in f:lines() do
            local e = line:match("^enabled=(%d+)"); if e then enabled = (e ~= "0") end
            local v = line:match("^value=(%d+)"); if v then value = tonumber(v) end
        end
        f:close()
    end
    return enabled, value
end

local function writeIni(enabled, value)
    local f = io.open(INI_FILE, "w")
    if f then f:write(string.format("enabled=%d\nvalue=%d\n", enabled and 1 or 0, value)); f:close() end
end

local enabled, value = readIni()
writeIni(enabled, value)   -- create the file with defaults on first run

-- Load the native helper once per game session (LoadLibrary keeps it loaded across UE4SS reloads).
local okLoad, errLoad = pcall(function()
    local r, err = package.loadlib(DLL_FILE, "*")
    if not r then error(tostring(err)) end
end)
if okLoad then log("native helper loaded") else log("could not load native helper: " .. tostring(errLoad)) end

local function exportRows()
    local dt = StaticFindObject(DT_PATH)
    if not (dt and dt:IsValid()) then pcall(function() dt = LoadAsset(DT_PATH) end) end
    if not (dt and dt:IsValid()) then return false end
    local seen, lines, suspicious = {}, {}, 0
    dt:ForEachRow(function(rn, row)
        local s = tonumber(row.scout_factor) or 0
        if s > 0 then
            if s > 255 then suspicious = suspicious + 1 end
            local key = string.format("%d %d %d %d", s, tonumber(row.getting_up_factor) or 0, tonumber(row.hp) or 0, tonumber(row.mp) or 0)
            if not seen[key] then seen[key] = true; lines[#lines + 1] = key end
        end
    end)
    if suspicious > 0 then
        log("enemy table already looks modified (" .. suspicious .. " rows); restart the game so original values can be read")
        return true
    end
    local text = table.concat(lines, "\n") .. "\n"
    local old = ""
    local f = io.open(ROWS_FILE, "r"); if f then old = f:read("*a") or ""; f:close() end
    if old ~= text then
        f = io.open(ROWS_FILE, "w"); if f then f:write(text); f:close() end
        log(string.format("exported %d enemy signatures", #lines))
    end
    return true
end

-- Scout Run rank table: "getup scout normal vip" per rank
local function exportRanks()
    local dt = StaticFindObject(DT_RANKS)
    if not (dt and dt:IsValid()) then pcall(function() dt = LoadAsset(DT_RANKS) end) end
    if not (dt and dt:IsValid()) then return false end
    local lines, suspicious = {}, false
    dt:ForEachRow(function(rn, row)
        local n, v = tonumber(row.safari_park_normal_scout_value) or 0, tonumber(row.safari_park_vip_scout_value) or 0
        if n > 200 or v > 200 then suspicious = true end
        lines[#lines + 1] = string.format("%d %d %d %d", tonumber(row.mog_dungeon_getting_up_value) or 0,
            tonumber(row.mog_dungeon_scout_value) or 0, n, v)
    end)
    if suspicious then log("Scout Run table already looks modified; restart the game so original values can be read"); return true end
    if #lines == 0 then return false end
    local text = table.concat(lines, "\n") .. "\n"
    local old = ""
    local f = io.open(RANKS_FILE, "r"); if f then old = f:read("*a") or ""; f:close() end
    if old ~= text then
        f = io.open(RANKS_FILE, "w"); if f then f:write(text); f:close() end
        log(string.format("exported %d Scout Run ranks", #lines))
    end
    return true
end

-- export once the engine is ready (retry until the table can be read)
local ranksDone = false
local function tryExport()
    if not ranksDone then local okR, resR = pcall(exportRanks); ranksDone = okR and resR end
    local ok, res = pcall(exportRows)
    if ok and res and ranksDone then return end
    if ok and res and not ranksDone then
        -- enemy table done; keep trying for the rank table a little longer (DLC data may load later)
        ExecuteInGameThreadWithDelay(15000, function() if not ranksDone then local o, r = pcall(exportRanks); ranksDone = o and r end end)
        return
    end
    ExecuteInGameThreadWithDelay(5000, tryExport)
end
ExecuteInGameThreadWithDelay(3000, tryExport)


-- Scout Run detection (v1.0.5): the game's Safari field mode object only exists inside a Scout Run
local scoutRun = nil
local function isRealInstance(o)
    if not o then return false end
    local ok, res = pcall(function() return o:IsValid() and not o:GetFName():ToString():find("^Default__") end)
    return ok and res
end
local function checkScoutRun()
    local inRun = false
    pcall(function() inRun = isRealInstance(FindFirstOf("FieldProcess_Safari")) end)
    if not inRun then
        pcall(function()
            for _, e in ipairs(FindAllOf("SafariRankedEffect") or {}) do if isRealInstance(e) then inRun = true; break end end
        end)
    end
    if inRun ~= scoutRun then
        scoutRun = inRun
        local f = io.open(SCOUTRUN_FILE, "w"); if f then f:write(inRun and "1\n" or "0\n"); f:close() end
        log("Scout Run " .. (inRun and "detected" or "not active"))
    end
end
if LoopInGameThreadWithDelay then
    LoopInGameThreadWithDelay(2000, function() pcall(checkScoutRun); return false end)   -- cancelled on mod reload
end

-- ---------------------------------------------------------------- on-screen text
-- A tiny UserWidget (canvas + one TextBlock) added to the viewport. It borrows the font of one of
-- the game's own text blocks so it renders in the same font. Shown for 3 s, then fades out.
local OSD_NAME, OSD_HOLD_MS, OSD_FADE_MS, OSD_STEP_MS = "ScoutBoostOSD", 3000, 600, 50
local osd = { widget = nil, text = nil, gen = 0 }
local VIS_HIDDEN, VIS_HIT_TEST_INVISIBLE = 2, 3

local function valid(o) return o ~= nil and pcall(function() return o:IsValid() end) and o:IsValid() end

local function borrowFont(tb)
    local src
    for _, t in ipairs(FindAllOf("TextBlock") or {}) do
        local ok, good = pcall(function()
            return t:GetFName():ToString() ~= "OSDText" and t.Font.FontObject ~= nil and t.Font.FontObject:IsValid()
        end)
        if ok and good then src = t; break end
    end
    if src then
        pcall(function() tb:SetFont(src.Font) end)
        pcall(function() tb.Font.FontObject = src.Font.FontObject end)
        pcall(function() tb.Font.TypefaceFontName = src.Font.TypefaceFontName end)
    end
    pcall(function() tb.Font.Size = 26 end)
end

local osdCount = 0
local function removeOldOsd()   -- overlays left over from before a mod reload
    for _, old in ipairs(FindAllOf("UserWidget") or {}) do
        pcall(function()
            if old:GetFName():ToString():find(OSD_NAME, 1, true) == 1 then old:RemoveFromParent() end
        end)
    end
end
ExecuteInGameThread(function() pcall(removeOldOsd) end)

local function createOsd()
    removeOldOsd()
    local gi = FindFirstOf("GameInstance")
    if not valid(gi) then return false end
    osdCount = osdCount + 1
    local unique = string.format("%s_%d_%d", OSD_NAME, os.time(), osdCount)   -- never reuse a name
    local w = StaticConstructObject(StaticFindObject("/Script/UMG.UserWidget"), gi, FName(unique))
    if not valid(w) then return false end
    local tree = StaticConstructObject(StaticFindObject("/Script/UMG.WidgetTree"), w, FName("WidgetTree"))
    w.WidgetTree = tree
    local canvas = StaticConstructObject(StaticFindObject("/Script/UMG.CanvasPanel"), tree, FName("OSDCanvas"))
    tree.RootWidget = canvas
    local tb = StaticConstructObject(StaticFindObject("/Script/UMG.TextBlock"), tree, FName("OSDText"))
    borrowFont(tb)
    pcall(function() tb:SetColorAndOpacity({ SpecifiedColor = { R = 1, G = 1, B = 1, A = 1 }, ColorUseRule = 0 }) end)
    pcall(function() tb:SetShadowOffset({ X = 2, Y = 2 }) end)
    pcall(function() tb:SetShadowColorAndOpacity({ R = 0, G = 0, B = 0, A = 0.85 }) end)
    local slot = canvas:AddChildToCanvas(tb)
    pcall(function() slot:SetAutoSize(true) end)
    pcall(function() slot:SetPosition({ X = 40, Y = 70 }) end)   -- just below DQMWWExpBooster's text
    pcall(function() w:SetVisibility(VIS_HIDDEN) end)
    osd.widget, osd.text = w, tb
    return true
end

local function showOsd(message)
    if not CONFIG.SHOW_TEXT then return end
    ExecuteInGameThread(function()
        local ok, err = pcall(function()
            if not (valid(osd.widget) and valid(osd.text)) then
                if not createOsd() then return end
            end
            local w = osd.widget
            if not w:IsInViewport() then w:AddToViewport(10000) end   -- re-add after map changes
            osd.text:SetText(FText(message))
            w:SetRenderOpacity(1.0)
            w:SetVisibility(VIS_HIT_TEST_INVISIBLE)   -- visible, never takes mouse/keyboard input
            osd.gen = osd.gen + 1
            local gen, elapsed = osd.gen, 0
            -- LoopInGameThreadWithDelay is cancelled automatically when the mod reloads
            LoopInGameThreadWithDelay(OSD_STEP_MS, function()
                if gen ~= osd.gen or not valid(w) then return true end   -- a newer message took over
                elapsed = elapsed + OSD_STEP_MS
                if elapsed <= OSD_HOLD_MS then return false end
                local a = 1 - (elapsed - OSD_HOLD_MS) / OSD_FADE_MS
                if a <= 0 then w:SetVisibility(VIS_HIDDEN); return true end
                w:SetRenderOpacity(a)
                return false
            end)
        end)
        if not ok then log("on-screen text failed: " .. tostring(err)) end
    end)
end

RegisterKeyBind(CONFIG.TOGGLE_KEY, function()
    enabled = not enabled
    writeIni(enabled, value)
    log("scout boost " .. (enabled and "ON" or "OFF") .. " (takes effect within ~2 s)")
    showOsd(enabled and "Scout Boost: ON (100%)" or "Scout Boost: OFF")
end)

-- v1.0.6: tell the helper whether unlimited Scout Run snacks are wanted
do
    local f = io.open(FREEZE_FILE, "w")
    if f then f:write(CONFIG.UNLIMITED_SNACKS and "1" or "0"); f:close() else log("could not write " .. FREEZE_FILE) end
end

log(string.format("loaded. Scout boost is %s (value %d). F4 toggles. Unlimited Scout Run snacks %s.",
    enabled and "ON" or "OFF", value, CONFIG.UNLIMITED_SNACKS and "ON" or "OFF"))
