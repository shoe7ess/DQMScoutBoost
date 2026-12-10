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
//   ScoutBoost_ranks.txt    Scout Run (DLC "Safari Park") rank table: "getup scout normal vip" per rank
//
// v1.0.4: Scout Run support. The Scout Run DLC doesn't use the enemies' scout_factor; it uses a
// per-rank table (DT_DLCMonsterRankScout: safari_park_normal_scout_value / _vip_scout_value, 5-20).
// Its native copy is found the same way: each rank's four numbers next to each other (any order),
// many ranks in one memory block with the same layout. The two Scout Run values are raised.
//
// v1.0.5: the Scout Run actually reads a per-monster copy of its rank's row (getup, scout, normal,
// vip as four consecutive int32, found with Cheat Engine). While the Lua half reports that a Scout Run
// is active (ue4ss\ScoutBoost_scoutrun.txt = 1), those lone rows are found and both Scout Run values
// set to 100 (they are percentages: 100 = guaranteed). Outside the Scout Run they are never touched.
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

// ---- Scout Run rank table ----
typedef struct { int32_t v[4]; int32_t sorted[4]; } Rank;          // v = getup, scout, normal, vip
typedef struct { uintptr_t addr; int32_t orig[4]; int mask; } RankPatch;   // orig encoded; mask = positions raised
static Rank g_ranks[32]; static int g_nranks;
static FILETIME g_ranksTime;
static RankPatch g_rp[64]; static int g_nrp;

// ---- v1.0.5: per-monster rank rows during a Scout Run ----
#define SR_VALUE 100
#define SR_MAX_REGION (8u << 20)
typedef struct { uintptr_t addr; int32_t orig[4]; } LonePatch;   // orig encoded
static LonePatch g_lp[512]; static int g_nlp;
static uintptr_t g_srhot[64]; static int g_nsrhot;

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


static void sort4(const int32_t *in, int32_t *out) {
    memcpy(out, in, 16);
    for (int i = 0; i < 4; i++) for (int j = i + 1; j < 4; j++) if (out[j] < out[i]) { int32_t t = out[i]; out[i] = out[j]; out[j] = t; }
}

static int load_ranks(void) {
    wchar_t path[MAX_PATH]; _snwprintf(path, MAX_PATH, L"%lsScoutBoost_ranks.txt", g_dir);
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a)) return 0;
    if (g_nranks && !memcmp(&a.ftLastWriteTime, &g_ranksTime, sizeof g_ranksTime)) return g_nranks;
    FILE *f = _wfopen(path, L"r"); if (!f) return 0;
    g_nranks = 0;
    int32_t v[4];
    while (g_nranks < 32 && fscanf(f, "%d %d %d %d", &v[0], &v[1], &v[2], &v[3]) == 4) {
        // the raised values must be tellable apart from the other two
        if (v[2] == v[0] || v[2] == v[1] || v[3] == v[0] || v[3] == v[1] || v[2] <= 0 || v[3] <= 0) continue;
        memcpy(g_ranks[g_nranks].v, v, 16); sort4(v, g_ranks[g_nranks].sorted); g_nranks++;
    }
    fclose(f);
    g_ranksTime = a.ftLastWriteTime;
    sblog("loaded %d Scout Run rank rows", g_nranks);
    return g_nranks;
}

// which rank (if any) these 4 ints are, in any order; *mask = positions holding the Scout Run values
static int rank_match(const int32_t *w, int *mask) {
    int32_t s4[4]; sort4(w, s4);
    for (int r = 0; r < g_nranks; r++) {
        if (memcmp(s4, g_ranks[r].sorted, 16)) continue;
        int m = 0;
        for (int j = 0; j < 4; j++) if (w[j] == g_ranks[r].v[2] || w[j] == g_ranks[r].v[3]) m |= 1 << j;
        int bits = (m & 1) + ((m >> 1) & 1) + ((m >> 2) & 1) + ((m >> 3) & 1);
        int want = g_ranks[r].v[2] == g_ranks[r].v[3] ? 2 : 2;
        if (bits != want) continue;
        *mask = m; return r;
    }
    return -1;
}

static int rp_known(uintptr_t a) {
    for (int i = 0; i < g_nrp; i++) if (g_rp[i].addr == a) return 1;
    return 0;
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
typedef struct { uintptr_t addr; uintptr_t base; int32_t v[4]; int rank, mask; } RHit;

// full memory scan; patches clusters of matches. returns number of new patches.
static int full_scan(int32_t value) {
    Hit *hits = NULL; int nh = 0, ch = 0;
    RHit *rhits = NULL; int nrh = 0, crh = 0;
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
                    if (g_nranks && (uint32_t)(v[0] - 1) < 200 && (uint32_t)(v[1] - 1) < 200 && (uint32_t)(v[2] - 1) < 200 && (uint32_t)(v[3] - 1) < 200) {
                        int mask, r = rank_match(v, &mask);
                        if (r >= 0) {
                            if (nrh == crh) { crh = crh ? crh * 2 : 256; rhits = (RHit *)realloc(rhits, sizeof(RHit) * crh); }
                            rhits[nrh].addr = p + i; rhits[nrh].base = (uintptr_t)mbi.AllocationBase; rhits[nrh].rank = r; rhits[nrh].mask = mask;
                            for (int k = 0; k < 4; k++) rhits[nrh].v[k] = ENC(v[k]);
                            nrh++;
                        }
                    }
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
    // Scout Run rank table: a block with most ranks present, all in the same layout (mask)
    int radded = 0, rclusters = 0;
    for (int i = 0; i < nrh; i++) {
        if (!rhits[i].base) continue;
        uintptr_t b = rhits[i].base; int mask = rhits[i].mask;
        int seen = 0, cnt = 0;
        for (int j = i; j < nrh; j++) if (rhits[j].base == b && rhits[j].mask == mask) { seen |= 1 << rhits[j].rank; cnt++; }
        int distinct = 0; for (int r = 0; r < g_nranks; r++) if (seen & (1 << r)) distinct++;
        if (distinct >= (g_nranks > 6 ? g_nranks - 2 : g_nranks) && cnt <= g_nranks * 4) {
            rclusters++;
            for (int j = i; j < nrh; j++) if (rhits[j].base == b && rhits[j].mask == mask) {
                if (rp_known(rhits[j].addr) || g_nrp >= 64) continue;
                int32_t real[4], chk[4];
                for (int k = 0; k < 4; k++) real[k] = ENC(rhits[j].v[k]);
                if (!rd(rhits[j].addr, chk, 16) || memcmp(chk, real, 16)) continue;
                int ok = 1;
                for (int k = 0; k < 4; k++) if ((mask >> k) & 1) ok &= wr32(rhits[j].addr + 4 * k, value);
                if (!ok) continue;
                RankPatch *rp = &g_rp[g_nrp++];
                rp->addr = rhits[j].addr; rp->mask = mask;
                for (int k = 0; k < 4; k++) rp->orig[k] = ENC(real[k]);
                radded++;
            }
        }
        for (int j = i; j < nrh; j++) if (rhits[j].base == b && rhits[j].mask == mask) rhits[j].base = 0;
    }
    sblog("scan: %d matches, %d table cluster(s), %d new rows patched to %d; Scout Run: %d rank matches, %d table(s), %d ranks patched (%lu ms)",
         nh, clusters, added, value, nrh, rclusters, radded, (unsigned long)(GetTickCount() - t0));
    free(hits); free(rhits);
    added += radded;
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


// keep Scout Run ranks raised (or restore them); returns ranks whose memory was reused
static int maintain_ranks(int enabled, int32_t value) {
    int w = 0, fixed = 0, dropped = 0;
    for (int i = 0; i < g_nrp; i++) {
        RankPatch *p = &g_rp[i];
        int32_t cur[4], orig[4];
        for (int k = 0; k < 4; k++) orig[k] = ENC(p->orig[k]);
        int ok = rd(p->addr, cur, 16);
        for (int k = 0; ok && k < 4; k++) {
            if ((p->mask >> k) & 1) { if (cur[k] != orig[k] && cur[k] != value) ok = 0; }
            else if (cur[k] != orig[k]) ok = 0;
        }
        if (!ok) { dropped++; continue; }
        for (int k = 0; k < 4; k++) if ((p->mask >> k) & 1) {
            int32_t want = enabled ? value : orig[k];
            if (cur[k] != want && wr32(p->addr + 4 * k, want)) fixed++;
        }
        if (enabled) g_rp[w++] = *p;
    }
    if (!enabled) { if (g_nrp) sblog("disabled: restored %d Scout Run ranks", g_nrp); g_nrp = 0; return dropped; }
    g_nrp = w;
    if (dropped) sblog("Scout Run: dropped %d ranks (memory reused)", dropped);
    return dropped;
}


static int in_scout_run(void) {
    wchar_t path[MAX_PATH]; _snwprintf(path, MAX_PATH, L"%lsScoutBoost_scoutrun.txt", g_dir);
    FILE *f = _wfopen(path, L"r"); if (!f) return 0;
    int c = fgetc(f); fclose(f);
    return c == '1';
}

static int lp_known(uintptr_t a) {
    for (int i = 0; i < g_nlp; i++) if (g_lp[i].addr == a) return 1;
    return 0;
}
static void srhot_add(uintptr_t b) {
    for (int i = 0; i < g_nsrhot; i++) if (g_srhot[i] == b) return;
    if (g_nsrhot < 64) g_srhot[g_nsrhot++] = b;
}

// rows in exact table order: getup, scout, normal, vip
static int exact_rank(const int32_t *v) {
    for (int r = 0; r < g_nranks; r++) if (!memcmp(v, g_ranks[r].v, 16)) return r;
    return -1;
}

static void lone_region(unsigned char *buf, uintptr_t st, uintptr_t en, uintptr_t base, int enabled, int *added) {
    for (uintptr_t p = st; p < en; p += CHUNK) {
        SIZE_T n = (en - p) > CHUNK + 12 ? CHUNK + 12 : (SIZE_T)(en - p);
        if (n < 16 || !rd(p, buf, n)) continue;
        SIZE_T lim = n - 16 < CHUNK ? n - 16 : CHUNK - 4;
        for (SIZE_T i = 0; i <= lim; i += 4) {
            int32_t *v = (int32_t *)(buf + i);
            if ((uint32_t)(v[2] - 1) >= 200 || (uint32_t)(v[3] - 1) >= 200) continue;
            if (exact_rank(v) < 0) continue;
            uintptr_t a = p + i;
            srhot_add(base);
            if (lp_known(a) || g_nlp >= 512) continue;
            int32_t real[4]; memcpy(real, v, 16);
            if (enabled && !(wr32(a + 8, SR_VALUE) && wr32(a + 12, SR_VALUE))) continue;
            LonePatch *lp = &g_lp[g_nlp++];
            lp->addr = a; for (int k = 0; k < 4; k++) lp->orig[k] = ENC(real[k]);
            (*added)++;
        }
    }
}

static int lone_usable(const MEMORY_BASIC_INFORMATION *m, unsigned char *buf) {
    return m->State == MEM_COMMIT && m->Type == MEM_PRIVATE && m->AllocationBase != (PVOID)buf && m->RegionSize <= SR_MAX_REGION &&
           (m->Protect & PAGE_READWRITE) && !(m->Protect & (PAGE_GUARD | PAGE_NOACCESS));
}

// full = all (small) private memory, else only blocks that held rows before
static void lone_scan(int full, int enabled) {
    unsigned char *buf = (unsigned char *)VirtualAlloc(NULL, CHUNK + 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!buf) return;
    int added = 0; DWORD t0 = GetTickCount();
    MEMORY_BASIC_INFORMATION m;
    if (full) {
        uintptr_t a = 0x10000;
        while (a < 0x7FFFFFFF0000ull && VirtualQuery((LPCVOID)a, &m, sizeof m)) {
            uintptr_t st = (uintptr_t)m.BaseAddress, en = st + m.RegionSize;
            if (lone_usable(&m, buf)) lone_region(buf, st, en, (uintptr_t)m.AllocationBase, enabled, &added);
            a = en;
        }
    } else {
        for (int h = 0; h < g_nsrhot; h++) {
            uintptr_t a = g_srhot[h];
            while (VirtualQuery((LPCVOID)a, &m, sizeof m) && (uintptr_t)m.AllocationBase == g_srhot[h]) {
                uintptr_t st = (uintptr_t)m.BaseAddress, en = st + m.RegionSize;
                if (lone_usable(&m, buf)) lone_region(buf, st, en, g_srhot[h], enabled, &added);
                a = en;
            }
        }
    }
    VirtualFree(buf, 0, MEM_RELEASE);
    if (added || full) sblog("Scout Run: %s scan, %d monster rank rows raised to %d%% (%d tracked, %lu ms)",
                             full ? "full" : "quick", added, SR_VALUE, g_nlp, (unsigned long)(GetTickCount() - t0));
}

// keep tracked rows raised (or restore them); forget rows whose memory was reused
static void lone_maintain(int enabled) {
    int w = 0, dropped = 0;
    for (int i = 0; i < g_nlp; i++) {
        LonePatch *p = &g_lp[i];
        int32_t cur[4], orig[4];
        for (int k = 0; k < 4; k++) orig[k] = ENC(p->orig[k]);
        if (!rd(p->addr, cur, 16) || cur[0] != orig[0] || cur[1] != orig[1] ||
            (cur[2] != orig[2] && cur[2] != SR_VALUE) || (cur[3] != orig[3] && cur[3] != SR_VALUE)) { dropped++; continue; }
        int32_t want2 = enabled ? SR_VALUE : orig[2], want3 = enabled ? SR_VALUE : orig[3];
        if (cur[2] != want2) wr32(p->addr + 8, want2);
        if (cur[3] != want3) wr32(p->addr + 12, want3);
        if (enabled) g_lp[w++] = *p;
    }
    if (!enabled) { if (g_nlp) sblog("Scout Run: restored %d monster rank rows", g_nlp); g_nlp = 0; return; }
    g_nlp = w;
    if (dropped) sblog("Scout Run: %d monster rank rows gone (monster despawned)", dropped);
}

// ---- v1.0.6: item freeze -------------------------------------------------------------------------
// The game's "remove items from the bag" routine loads the stack count, subtracts the amount used
// and stores it back:  mov r8d,[r10+20] / xor eax,eax / sub r8d,edi / cmp r9,1D2 ...
// Unlimited Scout Run snacks: while a Scout Run is active AND ue4ss\ScoutBoost_itemfreeze.txt says 1,
// the 3-byte "sub r8d,edi" is replaced with a NOP, so using a snack writes back the same count.
// The original bytes are put back as soon as the Scout Run ends or the option is turned off,
// so items outside the Scout Run are never affected.
// Located by byte pattern; if it is not found exactly once (game update), nothing is patched.
static const unsigned char IF_AOB[12] = {0x45,0x8B,0x42,0x20,0x33,0xC0,0x44,0x2B,0xC7,0x49,0x81,0xF9};
static const unsigned char IF_ORIG[3] = {0x44,0x2B,0xC7};
static const unsigned char IF_NOP[3]  = {0x0F,0x1F,0x00};
static unsigned char *g_ifAddr = NULL; static int g_ifState = 0, g_ifSearched = 0;

static int item_freeze_wanted(void) {
    wchar_t path[MAX_PATH]; _snwprintf(path, MAX_PATH, L"%lsScoutBoost_itemfreeze.txt", g_dir);
    FILE *f = _wfopen(path, L"r"); if (!f) return 0;
    int c = fgetc(f); fclose(f);
    return c == '1';
}
static void item_freeze_find(void) {
    g_ifSearched = 1;
    unsigned char *base = (unsigned char *)GetModuleHandleW(NULL);
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    int hits = 0; unsigned char *hit = NULL;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, s++) {
        if (!(s->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        unsigned char *p = base + s->VirtualAddress;
        size_t n = s->Misc.VirtualSize;
        if (n < sizeof IF_AOB) continue;
        for (size_t k = 0; k <= n - sizeof IF_AOB; k++)
            if (p[k] == 0x45 && !memcmp(p + k, IF_AOB, sizeof IF_AOB)) { hits++; hit = p + k; }
    }
    if (hits == 1) { g_ifAddr = hit + 6; sblog("item freeze: found item-use code at exe+%llX", (unsigned long long)(g_ifAddr - base)); }
    else sblog("item freeze: code pattern found %d times (need exactly 1) - item freeze unavailable", hits);
}
static void item_freeze_set(int on) {
    if (!g_ifAddr) return;
    const unsigned char *want = on ? IF_NOP : IF_ORIG, *have = on ? IF_ORIG : IF_NOP;
    if (!memcmp(g_ifAddr, want, 3)) { g_ifState = on; return; }
    if (memcmp(g_ifAddr, have, 3)) { sblog("item freeze: unexpected bytes at patch site, leaving it alone"); g_ifAddr = NULL; return; }
    DWORD old;
    if (!VirtualProtect(g_ifAddr, 3, PAGE_EXECUTE_READWRITE, &old)) { sblog("item freeze: VirtualProtect failed (%lu)", GetLastError()); return; }
    memcpy(g_ifAddr, want, 3);
    VirtualProtect(g_ifAddr, 3, old, &old);
    FlushInstructionCache(GetCurrentProcess(), g_ifAddr, 3);
    g_ifState = on;
    sblog("unlimited snacks %s", on ? "ACTIVE (Scout Run: items are not used up)" : "inactive (original code restored)");
}

static DWORD WINAPI worker(LPVOID unused) {
    (void)unused;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    sblog("ScoutBoostNative started (v1.0.6)");
    DWORD lastScan = 0; int prevEnabled = -1; int32_t prevValue = 0;
    int prevSR = 0; unsigned srTick = 0;
    for (;;) {
        int enabled; int32_t value;
        read_ini(&enabled, &value);
        if (enabled != prevEnabled || value != prevValue) {
            sblog("settings: enabled=%d value=%d", enabled, (int)value);
            if (enabled && prevEnabled == 1 && value != prevValue) {
                // value changed: restore originals, then re-apply with the new value
                maintain(0, prevValue); maintain_ranks(0, prevValue); lastScan = 0;
            }
            prevEnabled = enabled; prevValue = value;
        }
        if (maintain(enabled, value) > 0) lastScan = 0;   // table moved (e.g. save reloaded): rescan now
        if (maintain_ranks(enabled, value) > 0) lastScan = 0;
        if (enabled) load_ranks();
        if (enabled && load_rows() > 0) {
            DWORD now = GetTickCount();
            // 5 s until found, then a slow 10-min safety rescan; 60 s while the Scout Run table is still missing
            DWORD interval = !g_npatch ? 5000 : (g_nranks && !g_nrp ? 60000 : 600000);
            if (!lastScan || now - lastScan >= interval) { full_scan(value); lastScan = GetTickCount(); }
        } else if (!enabled) {
            lastScan = 0;
        }
        // Scout Run: per-monster rank rows
        int sr = in_scout_run();
        if (sr != prevSR) { sblog("Scout Run %s", sr ? "entered" : "left"); prevSR = sr; srTick = 0; if (!sr) { lone_maintain(0); g_nsrhot = 0; } }
        if (sr && g_nranks) {
            lone_maintain(enabled);
            if (enabled) { lone_scan(srTick % 6 == 0, 1); srTick++; }
        }
        // v1.0.6: unlimited snacks, only inside the Scout Run (own toggle, independent of the scout boost)
        int ifw = sr && item_freeze_wanted();
        if (ifw && !g_ifSearched) item_freeze_find();
        if (ifw != g_ifState) item_freeze_set(ifw);
        Sleep(sr ? 1000 : 500);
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
