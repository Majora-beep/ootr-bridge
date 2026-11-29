// OoTBridge Equip - an HSML code mod for Longshot (the OoT remake's PC recompilation): equips a sword or shield in OoT
// by name when the OoT Bridge asks, with the game's own equip-by-name (what its equipment screen does).
//
// Why (user, 2026-11-29): Skyrim's two-handers should put the Biggoron Sword in OoT Link's hands. The bridge's reader
// can write PlayerStatus.EquipWeapon, but OoT only swaps the live sword from its equipment screen; no record, pause or
// menu open applies it (tested live). Hyrule Armory (PixelSage) showed the route: its Longshot edition is an HSML mod
// that calls the game's equip-by-name. This file is written from scratch from those interface facts (Hyrule Armory's
// Longshot code is GPL-3.0; this project is MIT): the HSML loader API, the guest register context, the routine
// offsets and the name object layout - no code taken from it.
//
// Request slot: shared memory "Local\OoTBridge_Equip_v1" (created here, opened by tools/ootbridge_reader.py). The
// reader writes name and then seq + 1; the game thread, once per frame (in a hooked per-frame game function), sees
// seq != ack, equips (only an item Link owns: the game's own owned count first), writes result and ack = seq.
//
// Fails closed: refuses to start on another build (memory base / main base), when the routines aren't in this build,
// or with HOS_OOTBRIDGE_EQUIP=0 in the environment. Every guest call saves and restores the whole register context.
#include <windows.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define MOD_NAME "OoTBridge Equip"

// ---- the HSML loader's API (field order per its SDK header) ----
typedef struct HsmlApi {
    uint32_t version;
    uint32_t size;
    uint64_t memBase;   // host = guest + memBase
    uint64_t mainBase;  // guest address of the game's main module
    const char* gameDir;
    void* (*HostOf)(uint64_t guest);                              // host address of f_<guest>, 0 if none
    void* (*Hook)(const char* mod, uint64_t guest, void* detour);  // returns the pointer to continue with
    void (*Log)(const char* mod, const char* text);
    void* (*HostSym)(const char* name);
    void* (*HookHost)(const char* mod, void* host, void* detour);
} HsmlApi;

// ---- the guest register context (AArch64), offsets as the port asserts them ----
typedef struct Ctx {
    uint64_t x[32];  // x0..x30, x[31] = sp (lr +0xF0, sp +0xF8)
    uint64_t pc;     // +0x100
    uint8_t n, z, c, v;
    int32_t halted;  // +0x10C
    uint64_t vreg[32][2];  // +0x110
    // (more state follows; not touched here)
} Ctx;
#define CTX_SAVE_BYTES (0x110 + 32 * 16)
typedef uint64_t (*GuestFn)(Ctx*);

// ---- this build (Longshot v3.2.0's main module) ----
#define EXPECT_MEM_BASE 0x100000000000ULL
#define EXPECT_MAIN_BASE 0x80020000ULL
#define OFF_EQUIP_BY_NAME 0xA7ACD0u   // (pouch, name, 3): the equipment screen's equip
#define OFF_EQUIP_EVENT 0x33AC230u    // (pouch, name, 1): after it
#define OFF_OWNED_COUNT 0x5963E0u     // (pouch, name, 1) -> how many Link owns
#define OFF_POUCH_CELL 0x4C7E0D0u     // -> -> the pouch
#define OFF_FRAME_HOOK 0x4E5420u      // a per-frame HUD function (Hyrule Armory's HUD runs in it too)

static const HsmlApi* g_api;
static GuestFn g_equip, g_event, g_owned, g_frameOrig;

typedef struct Slot {
    uint32_t magic;    // 'OBEQ'
    uint32_t version;  // 1
    volatile LONG seq;
    volatile LONG ack;
    volatile LONG result;  // 1 equipped, 0 not owned / refused, -1 failed
    uint32_t frames;       // polls so far (the reader sees the game thread running)
    char name[64];
} Slot;
static Slot* g_slot;

static void mod_log(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (g_api && g_api->Log) g_api->Log(MOD_NAME, buf);
}

static uint8_t* host_of(uint64_t guest) { return (uint8_t*)(uintptr_t)(g_api->memBase + guest); }
static uint64_t guest_u64(uint64_t guest) { uint64_t v; memcpy(&v, host_of(guest), 8); return v; }

static int valid_name(const char* s) {
    size_t n = strnlen(s, 64);
    if (n == 0 || n >= 63) return 0;
    if (strncmp(s, "Weapon_Sword_", 13) != 0 && strncmp(s, "Weapon_Shield_", 14) != 0) return 0;
    for (size_t i = 0; i < n; ++i) {
        char ch = s[i];
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_')) return 0;
    }
    return 1;
}

static uint64_t call3(Ctx* c, GuestFn f, uint64_t a0, uint64_t a1, uint64_t a2) {
    c->x[0] = a0;
    c->x[1] = a1;
    c->x[2] = a2;
    c->x[3] = 0;
    c->x[4] = 0;
    f(c);
    return c->x[0];
}

// One request, on the game thread, inside the hooked function's entry (its context saved and put back whole).
static void serve(Ctx* c) {
    char name[64];
    memcpy(name, g_slot->name, sizeof name);
    name[63] = 0;
    LONG result = -1;
    if (!valid_name(name)) {
        mod_log("refused a request with a bad name");
        result = 0;
    } else {
        const uint64_t cell = guest_u64(g_api->mainBase + OFF_POUCH_CELL);
        const uint64_t pouch = cell ? guest_u64(cell) : 0;
        if (!pouch || pouch < 0x1000) {
            mod_log("%s: no pouch yet (cell %llx)", name, (unsigned long long)cell);
        } else {
            static uint8_t saved[CTX_SAVE_BYTES];
            memcpy(saved, c, CTX_SAVE_BYTES);
            // the name object on the guest stack, below sp: { char* chars; u32 capacity 0x40; chars[0x40] }
            const uint64_t sp0 = c->x[31];
            const uint64_t obj = (sp0 - 0x100) & ~0xFull;
            c->x[31] = obj - 0x40;  // callees push below this
            uint8_t* h = host_of(obj);
            memset(h, 0, 0x50);
            const uint64_t chars = obj + 0xC;
            memcpy(h + 0, &chars, 8);
            const uint32_t cap = 0x40;
            memcpy(h + 8, &cap, 4);
            memcpy(h + 0xC, name, strlen(name) + 1);
            const int32_t owned = (int32_t)(uint32_t)call3(c, g_owned, pouch, obj, 1);
            if (owned >= 1) {
                call3(c, g_equip, pouch, obj, 3);
                call3(c, g_event, pouch, obj, 1);
                result = 1;
                mod_log("%s equipped (pouch %llx)", name, (unsigned long long)pouch);
            } else {
                result = 0;
                mod_log("%s not equipped: Link doesn't own it (count %d)", name, owned);
            }
            memcpy(c, saved, CTX_SAVE_BYTES);
        }
    }
    InterlockedExchange(&g_slot->result, result);
    InterlockedExchange(&g_slot->ack, g_slot->seq);
}

static uint64_t frame_detour(Ctx* c) {
    if (g_slot) {
        g_slot->frames++;
        if (g_slot->seq != g_slot->ack) serve(c);
    }
    return g_frameOrig(c);
}

__declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* modDir) {
    (void)modDir;
    g_api = api;
    char env[8] = {0};
    if (GetEnvironmentVariableA("HOS_OOTBRIDGE_EQUIP", env, sizeof env) && env[0] == '0') {
        mod_log("off (HOS_OOTBRIDGE_EQUIP=0)");
        return 0;
    }
    if (!api || api->size < sizeof(HsmlApi) || !api->HostOf || !api->Hook) {
        mod_log("HSML too old for this mod");
        return 0;
    }
    if (api->memBase != EXPECT_MEM_BASE || api->mainBase != EXPECT_MAIN_BASE) {
        mod_log("another build of the game (memory base %llx, main %llx): not started", (unsigned long long)api->memBase,
             (unsigned long long)api->mainBase);
        return 0;
    }
    g_equip = (GuestFn)api->HostOf(api->mainBase + OFF_EQUIP_BY_NAME);
    g_event = (GuestFn)api->HostOf(api->mainBase + OFF_EQUIP_EVENT);
    g_owned = (GuestFn)api->HostOf(api->mainBase + OFF_OWNED_COUNT);
    if (!g_equip || !g_event || !g_owned) {
        mod_log("the equip routines aren't in this build: not started");
        return 0;
    }
    HANDLE m = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(Slot), "Local\\OoTBridge_Equip_v1");
    if (!m) {
        mod_log("no request slot (error %lu): not started", GetLastError());
        return 0;
    }
    g_slot = (Slot*)MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Slot));
    if (!g_slot) {
        mod_log("request slot not mapped: not started");
        return 0;
    }
    memset(g_slot, 0, sizeof(Slot));
    g_slot->magic = 'OBEQ';
    g_slot->version = 1;
    g_frameOrig = (GuestFn)api->Hook(MOD_NAME, api->mainBase + OFF_FRAME_HOOK, (void*)frame_detour);
    if (!g_frameOrig) {
        mod_log("per-frame hook refused: not started");
        UnmapViewOfFile(g_slot);
        g_slot = NULL;
        return 0;
    }
    mod_log("running: requests on Local\\OoTBridge_Equip_v1, served once a frame (f_%llx)",
         (unsigned long long)(api->mainBase + OFF_FRAME_HOOK));
    return 1;
}
