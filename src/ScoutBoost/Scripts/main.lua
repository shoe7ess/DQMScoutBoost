-- ScoutBoost v1.0.0 for DRAGON QUEST MONSTERS: The Withered World (PC / Steam)
-- Makes every scoutable enemy a guaranteed (100%) scout in battle.
--
-- How it works: the game copies its enemy table (DT_BattleEnemy) into native memory, where each
-- enemy's scout_factor sits right before its get-up factor, HP and MP. This script exports those
-- (scout, get-up, HP, MP) groups from the game's own table to ue4ss\ScoutBoost_rows.txt and loads
-- native\ScoutBoostNative.dll, which finds the groups in memory and raises scout_factor.
-- Enemies that can't be scouted (scout_factor 0: arena, story/event fights, some bosses) are left alone.
--
-- Key: F4 toggles the boost on/off (original values are restored when off).
-- Settings: ue4ss\ScoutBoost.ini  (enabled=1, value=1000). Log: ue4ss\ScoutBoost_native.log

local CONFIG = {
    VALUE = 1000,          -- scout_factor to apply. Normal values are 8-50; 1000 gave a 100% scout in testing.
    TOGGLE_KEY = Key.F4,
}

local DT_PATH   = "/Game/DataTable/Parameter/Battle/Enemy/DT_BattleEnemy.DT_BattleEnemy"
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

-- export once the engine is ready (retry until the table can be read)
local function tryExport()
    local ok, res = pcall(exportRows)
    if ok and res then return end
    ExecuteInGameThreadWithDelay(5000, tryExport)
end
ExecuteInGameThreadWithDelay(3000, tryExport)

RegisterKeyBind(CONFIG.TOGGLE_KEY, function()
    enabled = not enabled
    writeIni(enabled, value)
    log("scout boost " .. (enabled and "ON" or "OFF") .. " (takes effect within ~2 s)")
end)

log(string.format("loaded. Scout boost is %s (value %d). F4 toggles.", enabled and "ON" or "OFF", value))
