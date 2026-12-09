// ScoutBoostNative.dll - helper for the ScoutBoost UE4SS mod
// DRAGON QUEST MONSTERS: The Withered World (PC)
//
// The game copies its enemy table (DT_BattleEnemy) into native memory, where each scoutable enemy
// is stored as four consecutive int32: scout_factor, getting_up_factor, hp, mp.
// The Lua half of the mod writes those groups to ue4ss\ScoutBoost_rows.txt; this DLL finds them in
// memory and sets scout_factor to the configured value (default 1000 = guaranteed scout).
//
// Safety:
//  - all reads/writes go through ReadProcessMemory/WriteProcessMemory (no faults on freed pages)
//  - only private read/write memory is scanned
//  - a match is only patched if its memory allocation holds many matches (the real table),
//    so isolated coincidental matches are never touched
//  - every write re-checks the other three values first; originals are restored when disabled
//
// Files (all in the ue4ss folder):
//   ScoutBoost.ini          enabled=1 / value=1000   (written by the Lua mod, re-read every 2 s)
//   ScoutBoost_rows.txt     "scout getup hp mp" per line
//   ScoutBoost_native.log   what this DLL did

#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define MIN_CLUSTER 8          // matches needed in one allocation before we trust it
#define CHUNK (1u << 20)
#define HASH_BITS 13
#define HASH_SIZE (1u << HASH_BITS)
#define ENC(x) ((int32_t)((uint32_t)(x) ^ 0xA5C35A3Cu))   // our own copies are stored encoded so the scanner never matches them

typedef struct { int32_t v[4]; int used; } Sig;
typedef struct { uintptr_t addr; int32_t orig; int32_t v1, v2, v3; } Patch;

static wchar_t g_dir[MAX_PATH];        // ue4ss folder, with trailing backslash (wide: the game folder name has a full-width character)
static Sig g_hash[HASH_SIZE];
static int g_nsigs;
static int32_t g_maxScout;
static Patch *g_patches; static int g_npatch, g_cappatch;
static FILETIME g_rowsTime;

static void sblog(const char *fmt, ...) {
    wchar_t path[MAX_PATH]; _snwprintf(path, MAX_PATH, L"%lsScoutBoost_native.log", g_dir);
    FILE *f = _wfopen(path, L"a"); if (!f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(f, "[%02d:%02d:%02d] ", t.wHour, t.wMinute, t.wSecond);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f); fclose(f);
}

static uint32_t hash4(const int32_t *v) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < 4; i++) { h ^= (uint32_t)v[i]; h *= 16777619u; }
    return h & (HASH_SIZE - 1);
}

static void sig_add(const int32_t *v) {
    uint32_t h = hash4(v);
    while (g_hash[h].used) {
        if (!memcmp(g_hash[h].v, v, 16)) return;   // duplicate
        h = (h + 1) & (HASH_SIZE - 1);
    }
    memcpy(g_hash[h].v, v, 16); g_hash[h].used = 1; g_nsigs++;
    if (v[0] > g_maxScout) g_maxScout = v[0];
}

static int sig_has(const int32_t *v) {
    uint32_t h = hash4(v);
    while (g_hash[h].used) {
        if (!memcmp(g_hash[h].v, v, 16)) return 1;
        h = (h + 1) & (HASH_SIZE - 1);
    }
    return 0;
}

// (re)load rows file if it changed; returns number of signatures
static int load_rows(void) {
    wchar_t path[MAX_PATH]; _snwprintf(path, MAX_PATH, L"%lsScoutBoost_rows.txt", g_dir);
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a)) return 0;
    if (g_nsigs && !memcmp(&a.ftLastWriteTime, &g_rowsTime, sizeof g_rowsTime)) return g_nsigs;
    FILE *f = _wfopen(path, L"r"); if (!f) return 0;
    memset(g_hash, 0, sizeof g_hash); g_nsigs = 0; g_maxScout = 0;
    int32_t v[4];
    while (fscanf(f, "%d %d %d %d", &v[0], &v[1], &v[2], &v[3]) == 4)
        if (v[0] > 0) sig_add(v);
    fclose(f);
    g_rowsTime = a.ftLastWriteTime;
    sblog("loaded %d enemy signatures", g_nsigs);
    return g_nsigs;
}

static void read_ini(int *enabled, int32_t *value) {
    wchar_t path[MAX_PATH]; _snwprintf(path, MAX_PATH, L"%lsScoutBoost.ini", g_dir);
    *enabled = 1; *value = 1000;
    FILE *f = _wfopen(path, L"r"); if (!f) return;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        int x;
        if (sscanf(line, "enabled=%d", &x) == 1) *enabled = x;
        else if (sscanf(line, "value=%d", &x) == 1 && x > 0) *value = x;
    }
    fclose(f);
}

static int rd(uintptr_t a, void *buf, SIZE_T n) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), (LPCVOID)a, buf, n, &got) && got == n;
}
static int wr32(uintptr_t a, int32_t v) {
    SIZE_T put = 0;
    return WriteProcessMemory(GetCurrentProcess(), (LPVOID)a, &v, 4, &put) && put == 4;
}

static int patch_known(uintptr_t a) {
    for (int i = 0; i < g_npatch; i++) if (g_patches[i].addr == a) return 1;
    return 0;
}

static void add_patch(uintptr_t a, const int32_t *v) {   // v = real values
    if (g_npatch == g_cappatch) {
        g_cappatch = g_cappatch ? g_cappatch * 2 : 1024;
        g_patches = (Patch *)realloc(g_patches, sizeof(Patch) * g_cappatch);
    }
    Patch *p = &g_patches[g_npatch++];
    p->addr = a; p->orig = ENC(v[0]); p->v1 = ENC(v[1]); p->v2 = ENC(v[2]); p->v3 = ENC(v[3]);
}

typedef struct { uintptr_t addr; uintptr_t base; int32_t v[4]; } Hit;

// full memory scan; patches clusters of matches. returns number of new patches.
static int full_scan(int32_t value) {
    Hit *hits = NULL; int nh = 0, ch = 0;
    // scan buffer in its own VirtualAlloc region, which the scan skips
    unsigned char *buf = (unsigned char *)VirtualAlloc(NULL, CHUNK + 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!buf) return 0;
    MEMORY_BASIC_INFORMATION mbi;
    uintptr_t a = 0x10000;
    DWORD t0 = GetTickCount();
    while (a < (uintptr_t)0x7FFFFFFF0000ull && VirtualQuery((LPCVOID)a, &mbi, sizeof mbi)) {
        uintptr_t start = (uintptr_t)mbi.BaseAddress, end = start + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && mbi.AllocationBase != (PVOID)buf &&
            (mbi.Protect & PAGE_READWRITE) && !(mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
            for (uintptr_t p = start; p < end; p += CHUNK) {
                SIZE_T n = (end - p) > CHUNK + 12 ? CHUNK + 12 : (SIZE_T)(end - p);
                if (n < 16 || !rd(p, buf, n)) continue;
                SIZE_T lim = n - 16 < CHUNK ? n - 16 : CHUNK - 4;
                for (SIZE_T i = 0; i <= lim; i += 4) {
                    int32_t *v = (int32_t *)(buf + i);
                    if (v[0] <= 0 || v[0] > g_maxScout) continue;
                    if (!sig_has(v)) continue;
                    if (nh == ch) { ch = ch ? ch * 2 : 2048; hits = (Hit *)realloc(hits, sizeof(Hit) * ch); }
                    hits[nh].addr = p + i; hits[nh].base = (uintptr_t)mbi.AllocationBase;
                    for (int k = 0; k < 4; k++) hits[nh].v[k] = ENC(v[k]);
                    nh++;
                }
            }
        }
        a = end;
    }
    VirtualFree(buf, 0, MEM_RELEASE);
    // cluster by allocation base
    int added = 0, clusters = 0;
    for (int i = 0; i < nh; i++) {
        if (!hits[i].base) continue;
        uintptr_t b = hits[i].base; int cnt = 0;
        for (int j = i; j < nh; j++) if (hits[j].base == b) cnt++;
        if (cnt >= MIN_CLUSTER) {
            clusters++;
            for (int j = i; j < nh; j++) if (hits[j].base == b) {
                if (!patch_known(hits[j].addr)) {
                    int32_t chk[4], real[4];
                    for (int k = 0; k < 4; k++) real[k] = ENC(hits[j].v[k]);
                    if (rd(hits[j].addr, chk, 16) && !memcmp(chk, real, 16) && wr32(hits[j].addr, value)) {
                        add_patch(hits[j].addr, real); added++;
                    }
                }
                hits[j].base = 0;
            }
        } else {
            for (int j = i; j < nh; j++) if (hits[j].base == b) hits[j].base = 0;
        }
    }
    sblog("scan: %d matches, %d table cluster(s), %d new rows patched to %d (%lu ms)",
         nh, clusters, added, value, (unsigned long)(GetTickCount() - t0));
    free(hits);
    return added;
}

// keep patched rows at the target value; drop rows whose memory was reused
static int maintain(int enabled, int32_t value) {   // returns rows dropped
    int w = 0, fixed = 0, dropped = 0;
    for (int i = 0; i < g_npatch; i++) {
        Patch *p = &g_patches[i];
        int32_t v[4];
        int32_t orig = ENC(p->orig);
        if (!rd(p->addr, v, 16) || v[1] != ENC(p->v1) || v[2] != ENC(p->v2) || v[3] != ENC(p->v3) ||
            (v[0] != orig && v[0] != value)) { dropped++; continue; }
        int32_t want = enabled ? value : orig;
        if (v[0] != want) { if (wr32(p->addr, want)) fixed++; }
        if (enabled) g_patches[w++] = *p;   // when disabling, forget the row after restoring
    }
    if (!enabled) { if (g_npatch) sblog("disabled: restored %d rows", fixed); g_npatch = 0; return dropped; }
    g_npatch = w;
    if (fixed || dropped) sblog("maintain: re-applied %d, dropped %d (memory reused)", fixed, dropped);
    return dropped;
}

static DWORD WINAPI worker(LPVOID unused) {
    (void)unused;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    sblog("ScoutBoostNative started (v1.0.3)");
    DWORD lastScan = 0; int prevEnabled = -1; int32_t prevValue = 0;
    for (;;) {
        int enabled; int32_t value;
        read_ini(&enabled, &value);
        if (enabled != prevEnabled || value != prevValue) {
            sblog("settings: enabled=%d value=%d", enabled, (int)value);
            if (enabled && prevEnabled == 1 && value != prevValue) {
                // value changed: restore originals, then re-apply with the new value
                maintain(0, prevValue); lastScan = 0;
            }
            prevEnabled = enabled; prevValue = value;
        }
        if (maintain(enabled, value) > 0) lastScan = 0;   // table moved (e.g. save reloaded): rescan now
        if (enabled && load_rows() > 0) {
            DWORD now = GetTickCount();
            DWORD interval = g_npatch ? 600000 : 5000;   // 5 s until found, then a slow 10-min safety rescan
            if (!lastScan || now - lastScan >= interval) { full_scan(value); lastScan = GetTickCount(); }
        } else if (!enabled) {
            lastScan = 0;
        }
        Sleep(2000);
    }
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        // v1.0.3: pin this DLL so it can never be unloaded. UE4SS closes the Lua state on a mod reload
        // (Ctrl+R) and Lua then FreeLibrary()s everything package.loadlib opened, which pulled the code
        // out from under the running worker thread and crashed the game.
        HMODULE self;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCWSTR)(void *)&DllMain, &self);
        // dll lives in ue4ss\Mods\ScoutBoost\native\ -> files go in ue4ss\ (three levels up)
        wchar_t path[MAX_PATH]; GetModuleFileNameW(inst, path, MAX_PATH);
        for (wchar_t *c = path; *c; c++) if (*c == L'/') *c = L'\\';   // Lua may load us with forward slashes
        for (int up = 0; up < 4; up++) { wchar_t *s = wcsrchr(path, L'\\'); if (s) *s = 0; }
        _snwprintf(g_dir, MAX_PATH, L"%ls\\", path);
        HANDLE t = CreateThread(NULL, 0, worker, NULL, 0, NULL);
        if (t) CloseHandle(t);
    }
    return TRUE;
}
