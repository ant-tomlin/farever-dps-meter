// Farever meter: your own damage, healing and shielding. Read only, no network.
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <windowsx.h>
#include <objbase.h>
#include <share.h>
#include <cstdarg>
#include <cstdio>
#include <cmath>
#include "tracker.h"
#include "spells.h"
#include "logs.h"
#include "MinHook.h"

// ---------------------------------------------------------------- files
static HINSTANCE g_dll;
static std::wstring g_dir;                 // <game>\farever-meter
static FILE* g_log; static FILE* g_csv;
static CRITICAL_SECTION g_cs;              // guards g_tr
static Tracker g_tr;
static volatile LONG g_armed, g_dropped;

static void logf(const char* f, ...) {
    if (!g_log) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_log, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, f); vfprintf(g_log, f, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
}
static std::string utf8(const wchar_t* s, int n) {
    if (!s || n <= 0) return "";
    int k = WideCharToMultiByte(CP_UTF8, 0, s, n, 0, 0, 0, 0);
    std::string r(k, 0); WideCharToMultiByte(CP_UTF8, 0, s, n, &r[0], k, 0, 0); return r;
}
static std::wstring wide(const std::string& s) {
    int k = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), 0, 0);
    std::wstring r(k, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &r[0], k); return r;
}

// ---------------------------------------------------------------- game runtime (libhl)
struct HlType;
struct HlObjT { int nfields, nproto, nbindings; const wchar_t* name; HlType* super; };
struct HlType { int kind; HlObjT* obj; };
struct HlObj { HlType* t; };
struct HlArray { HlType* t; HlType* at; int size, pad; };   // elements follow
struct HlString { HlType* t; const wchar_t* bytes; int length; };

typedef HlObj* (*AllocObj)(HlType*);
static AllocObj o_alloc;
static int (*hash_utf8)(const char*);
static int (*dyn_geti)(void*, int, void*);
static int64_t (*dyn_geti64)(void*, int);
static double (*dyn_getd)(void*, int);
static void* (*dyn_getp)(void*, int, void*);
static void (*reg_thread)(void*);
static void (*blocking)(bool);
static void (*add_root)(void*);
static void *t_i32, *t_dyn;

static struct { int source, target, amount, critical, attack, affinityIndex, blocker, log, skill, uid, name, player, isMe,
    isInCombat, removed, kind, owner, weakInstigator, shieldAmount, runningCtx, summonOwner,
    loadout, equipment, inventory, content, array, length, item, level, upgradeLevel, rarity, infusion, infusionBonusStat, flags, value, slots; } H;

static int64_t i64(void* o, int h) { return dyn_geti64(o, h); }
static double dbl(void* o, int h) { return dyn_getd(o, h); }
static int num(void* o, int h) { return dyn_geti(o, h, t_i32); }
static void* ptr(void* o, int h) { return dyn_getp(o, h, t_dyn); }
static std::string str(void* o, int h) {
    HlString* s = (HlString*)ptr(o, h);
    return s && s->bytes && s->length > 0 && s->length < 512 ? utf8(s->bytes, s->length) : "";
}

// Objects wait here, rooted so the game's GC keeps them, until the worker reads them.
template <int N> struct Ring {
    void* volatile obj[N]; volatile uint64_t at[N]; volatile LONG head;
    void push(void* o) {
        unsigned i = (unsigned)InterlockedIncrement(&head) % N;
        if (obj[i]) { InterlockedIncrement(&g_dropped); return; }
        at[i] = GetTickCount64();
        InterlockedExchangePointer(&obj[i], o);
    }
    void root() { for (int i = 0; i < N; i++) add_root((void*)&obj[i]); }
};
static Ring<2048> r_dmg; static Ring<1024> r_status; static Ring<1024> r_ctx; static Ring<128> r_hero; static Ring<2048> r_foe;

enum { C_DMG, C_HERO, C_STATUS, C_ISTATUS, C_CTX, C_FOE, C_N };
static const wchar_t* const CLS[C_N] = { L"st.skill.DamageInfo", L"ent.Hero", L"st.skill.Status", L"st.skill.ItemStatus", L"st.skill.SkillContext", L"ent.Foe" };
static HlType* volatile g_type[C_N];

static HlObj* hk_alloc(HlType* t) {
    HlObj* o = o_alloc(t);
    int c = -1;
    for (int i = 0; i < C_N; i++) if (g_type[i] == t) { c = i; break; }
    if (c < 0) {
        if (!t || t->kind != 11 || !t->obj || !t->obj->name) return o;
        const wchar_t* n = t->obj->name;
        if (!((n[0] == 's' && n[1] == 't' && n[2] == '.') || (n[0] == 'e' && n[1] == 'n' && n[2] == 't'))) return o;
        for (int i = 0; i < C_N; i++) if (!g_type[i] && !wcscmp(n, CLS[i])) { g_type[i] = t; c = i; break; }
        if (c < 0 && n[0] == 'e') {                      // bosses have their own classes built on ent.Foe
            int k = 0; for (HlType* s = t->obj->super; s && s->kind == 11 && s->obj && k < 4; s = s->obj->super, k++)
                if (s == g_type[C_FOE] || (s->obj->name && !wcscmp(s->obj->name, CLS[C_FOE]))) { c = C_FOE; break; }
        }
        if (c < 0) return o;
    }
    if (!g_armed) return o;
    switch (c) {
        case C_DMG: r_dmg.push(o); break;
        case C_HERO: r_hero.push(o); break;
        case C_STATUS: case C_ISTATUS: r_status.push(o); break;
        case C_CTX: r_ctx.push(o); break;
        case C_FOE: r_foe.push(o); break;
    }
    return o;
}

// ---------------------------------------------------------------- worker
static const int NST = 512, NHE = 64, NFO = 1024;
static void* volatile s_obj[NST]; static int s_aura[NST]; static ShieldMeter s_meter[NST]; static uint64_t s_at[NST]; static int s_state[NST]; // 0 new, 1 mine
static void* volatile h_obj[NHE]; static uint64_t h_at[NHE];
static void* volatile f_obj[NFO]; static uint64_t f_at[NFO];
static void* volatile g_myHero;
static bool g_raw;                         // keep the csv of every event, off unless asked for
static std::string g_rows;                 // csv text, written outside the GC-sensitive section
static uint64_t g_t0;

static SpellGuess g_guess;                 // worker thread only
static std::string clean(std::string s) { for (char& c : s) if (c == ',' || c == '\n' || c == '\r' || c == '"') c = ' '; return s; }
static void csv(uint64_t at, const char* f, ...) {
    if (!g_raw) return;
    char b[1500]; va_list a; va_start(a, f); int n = vsnprintf(b, sizeof b, f, a); va_end(a);
    if (n < 0) return;
    g_rows += std::to_string((long long)(at - g_t0)) + "," + b + "\n";
}

// Gear is only known while the game runs, so it is written to the log whenever it changes.
static std::string itemText(void* it) {
    std::string k = str(it, H.kind); if (k.empty()) return "";
    char b[400]; void* fl = ptr(it, H.flags); std::string sl;
    if (void* pr = ptr(it, H.slots)) if (void* dyn = ptr(pr, H.array)) if (void* ab = ptr(dyn, H.array)) {
        HlObj* o = (HlObj*)ab;
        if (o->t->kind == 11 && !wcscmp(o->t->obj->name, L"hl.types.ArrayObj")) sl = " slots=" + std::to_string(num(ab, H.length));
    }
    snprintf(b, sizeof b, "%s level=%d upgrade=%d flags=%d rarity=%s infusion=%s bonus=%s%s", k.c_str(), num(it, H.level), num(it, H.upgradeLevel), fl ? num(fl, H.value) : 0,
        str(it, H.rarity).c_str(), str(it, H.infusion).c_str(), str(it, H.infusionBonusStat).c_str(), sl.c_str());
    return b;
}
static std::string inventoryText(void* inv, bool gearOnly) {
    void* c = inv ? ptr(inv, H.content) : nullptr; if (!c) return "";
    HlArray* a = (HlArray*)ptr(c, H.array); int n = num(c, H.length); std::string r;
    if (!a || n <= 0 || n > a->size || n > 2000) return "";
    for (int i = 0; i < n; i++) {
        void* e = ((void**)(a + 1))[i]; void* it = e ? ptr(e, H.item) : nullptr; if (!it) continue;
        if (gearOnly && num(it, H.level) <= 0) continue;
        std::string t = itemText(it); if (!t.empty()) r += "\n      [" + std::to_string(i) + "] " + t;
    }
    return r;
}

static void readHeroes(uint64_t now) {
    for (int i = 0; i < 128; i++) if (void* o = r_hero.obj[i]) {
        int k = -1; for (int j = 0; j < NHE; j++) if (!h_obj[j]) { k = j; break; }
        if (k < 0) break;
        h_obj[k] = o; h_at[k] = now; r_hero.obj[i] = nullptr;
    }
    for (int j = 0; j < NHE; j++) if (void* o = h_obj[j]) {
        int64_t uid = i64(o, H.uid);
        std::string name = str(o, H.name);
        void* pl = ptr(o, H.player);
        bool me = pl && num(pl, H.isMe);
        g_tr.hero(uid, name, me);
        if (me && uid && !name.empty()) {
            if (g_myHero != o) g_guess.newZone();
            if (g_myHero != o) csv(now, "me,%lld,%s", (long long)uid, clean(name).c_str());
            g_myHero = o; h_obj[j] = nullptr;
        } else if (num(o, H.removed) || (pl && uid && !name.empty() && now - h_at[j] > 5000) || now - h_at[j] > 60000) {
            if (uid) csv(now, "hero,%lld,%s", (long long)uid, clean(name).c_str());
            h_obj[j] = nullptr;
        }
    }
}
// Creatures are only watched long enough to learn whether one of them is a player's pet.
static void readFoes(uint64_t now) {
    int j = 0;
    for (int i = 0; i < 2048; i++) if (void* o = r_foe.obj[i]) {
        while (j < NFO && f_obj[j]) j++;
        if (j == NFO) break;
        f_obj[j] = o; f_at[j] = r_foe.at[i]; r_foe.obj[i] = nullptr;
    }
    for (int k = 0; k < NFO; k++) if (void* o = f_obj[k]) {
        if (now < f_at[k] + 15) continue;
        int64_t uid = i64(o, H.uid); void* ow = ptr(o, H.summonOwner); int64_t by = ow ? i64(ow, H.uid) : 0;
        bool pet = g_tr.foe(uid, by);
        if (pet && g_tr.isMine(g_tr.root(uid))) csv(now, "pet,%lld,%lld", (long long)uid, (long long)by);
        if (pet || num(o, H.removed) || now > f_at[k] + (by ? 10000 : 2000)) f_obj[k] = nullptr;
    }
}
static int64_t petOf(int64_t uid) { return g_tr.isPet(uid) ? uid : 0; }
static bool byMe(int64_t uid) { return g_tr.isMine(g_tr.root(uid)); }
static void readDamage(uint64_t now) {
    // Oldest first, so a fight is opened by its first hit.
    unsigned h = (unsigned)r_dmg.head;
    for (int n = 1; n <= 2048; n++) {
        unsigned i = (h + n) % 2048; void* o = r_dmg.obj[i];
        if (!o) continue;
        uint64_t at = r_dmg.at[i];
        if (now < at + 15) continue;
        int64_t dst = i64(o, H.target);                    // the game fills this in last
        if (!dst && now - at < 2000) continue;
        int64_t src = i64(o, H.source); double amt = dbl(o, H.amount); bool crit = num(o, H.critical) != 0;
        Kind k = dst ? g_tr.event(at, src, dst, amt, crit) : Kind::Ignored;
        if (k != Kind::Ignored) {
            g_guess.hit({at, dst, amt, crit, num(o, H.attack) != 0, k == Kind::Heal, num(o, H.affinityIndex), g_tr.currentFight(), petOf(src)});
            csv(at, "%s,%lld,%lld,%.2f,%d,%d,%d,%s,%s,%s", k == Kind::Heal ? "heal" : "dmg", (long long)src, (long long)dst, amt, (int)crit,
                num(o, H.attack), num(o, H.affinityIndex), clean(str(o, H.blocker)).c_str(), clean(str(o, H.skill)).c_str(), clean(str(o, H.log)).c_str());
        }
        r_dmg.obj[i] = nullptr;
    }
}
static void readStatuses(uint64_t now) {
    for (int i = 0; i < 1024; i++) if (void* o = r_status.obj[i]) {
        if (now < r_status.at[i] + 15) continue;
        int k = -1; for (int j = 0; j < NST; j++) if (!s_obj[j]) { k = j; break; }
        if (k < 0) break;
        s_obj[k] = o; s_at[k] = r_status.at[i]; s_meter[k] = ShieldMeter(); s_state[k] = 0; r_status.obj[i] = nullptr;
    }
    for (int j = 0; j < NST; j++) if (void* o = s_obj[j]) {
        if (s_state[j] == 0) {
            int64_t who = i64(o, H.weakInstigator);
            if (!who || !ptr(o, H.owner)) { if (now - s_at[j] > 3000) s_obj[j] = nullptr; continue; }
            if (!byMe(who)) { s_obj[j] = nullptr; continue; }
            s_state[j] = 1; std::string kind = str(o, H.kind); int64_t on = i64(ptr(o, H.owner), H.uid);
            s_aura[j] = g_guess.status(s_at[j], kind, on, g_tr.isMine(on), petOf(who));
            csv(s_at[j], "status,%lld,%lld,%s", (long long)who, (long long)on, clean(kind).c_str());
        }
        double before = s_meter[j].last, amt = dbl(o, H.shieldAmount), d = s_meter[j].update(amt);
        bool gone = num(o, H.removed) != 0;
        void* ow = ptr(o, H.owner); int64_t dst = ow ? i64(ow, H.uid) : 0;
        if (d > 0 && !gone) {
            std::string kind = str(o, H.kind); const char* label = spellLabel(kind);
            g_tr.shield(now, dst, d); g_tr.spell(g_tr.currentFight(), SP_SHIELD, label ? label : kind, d, false);
        }
        if (fabs(amt - before) > 0.5) csv(now, "shield,%lld,%lld,%.2f,%.2f,%s", (long long)g_tr.me, (long long)dst, amt, d, clean(str(o, H.kind)).c_str());
        if (gone) { g_guess.statusEnd(s_aura[j], now); csv(now, "statusend,%lld,%s", (long long)dst, clean(str(o, H.kind)).c_str()); s_obj[j] = nullptr; }
    }
}
static void readCasts(uint64_t now) {
    for (int i = 0; i < 1024; i++) if (void* o = r_ctx.obj[i]) {
        if (now < r_ctx.at[i] + 15) continue;
        void* sk = ptr(o, H.skill); void* ow = sk ? ptr(sk, H.owner) : nullptr;
        if (int64_t who = ow ? i64(ow, H.uid) : 0; byMe(who)) {
            std::string kind = str(sk, H.kind); bool running = ptr(sk, H.runningCtx) == o;
            g_guess.cast(r_ctx.at[i], kind, running, petOf(who));
            csv(r_ctx.at[i], "cast,%s,%d,%lld", clean(kind).c_str(), (int)running, (long long)petOf(who));
        }
        r_ctx.obj[i] = nullptr;
    }
}

static std::vector<std::pair<std::string, Spell>> ranked(const std::map<std::string, Spell>& m) {
    std::vector<std::pair<std::string, Spell>> v(m.begin(), m.end());
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second.amount > b.second.amount; }); return v;
}
static std::string summary(const View& v) {
    char b[300]; double s = v.seconds > 0 ? v.seconds : 1;
    snprintf(b, sizeof b, "%.1f s  dmg=%.0f (%.0f/s, %d hits, %d crits)  heal=%.0f (%.0f/s)  shield=%.0f (%.0f/s)", v.seconds, v.t.dmg, v.t.dmg / s, v.t.hits, v.t.crits, v.t.heal, v.t.heal / s, v.t.shield, v.t.shield / s);
    std::string r = b;
    for (auto& a : v.rows) { snprintf(b, sizeof b, "\n      %-20s heal=%-9.0f shield=%.0f", a.name.c_str(), a.heal, a.shield); r += b; }
    static const char* const N[SP_N] = {"damage by spell (estimate)", "healing by spell (estimate)", "shields by spell"};
    for (int k = 0; k < SP_N; k++) {
        double tot = 0; for (auto& x : v.t.spells[k]) tot += x.second.amount;
        if (tot > 0) { r += "\n      -- "; r += N[k]; }
        for (auto& x : ranked(v.t.spells[k])) { snprintf(b, sizeof b, "\n      %-28s %8.0f  %5.1f%%  %3d hits  %3d crits", x.first.c_str(), x.second.amount, 100 * x.second.amount / tot, x.second.hits, x.second.crits); r += b; }
    }
    return r;
}

static bool resolve(HMODULE m) {
#define G(v, n) *(void**)&v = (void*)GetProcAddress(m, n); if (!v) { logf("missing in libhl: %s", n); return false; }
    G(hash_utf8, "hl_hash_utf8") G(dyn_geti, "hl_dyn_geti") G(dyn_geti64, "hl_dyn_geti64") G(dyn_getd, "hl_dyn_getd") G(dyn_getp, "hl_dyn_getp")
    G(reg_thread, "hl_register_thread") G(blocking, "hl_blocking") G(add_root, "hl_add_root") G(t_i32, "hlt_i32") G(t_dyn, "hlt_dyn")
#undef G
    return true;
}

static DWORD WINAPI worker(void*) {
    HMODULE m = nullptr;
    for (int i = 0; i < 600 && !(m = GetModuleHandleW(L"libhl.dll")); i++) Sleep(50);
    if (!m) { logf("libhl.dll not found, meter disabled"); return 0; }
    if (!resolve(m)) return 0;
    void* target = (void*)GetProcAddress(m, "hl_alloc_obj");
    if (!target || MH_Initialize() != MH_OK || MH_CreateHook(target, (void*)hk_alloc, (void**)&o_alloc) != MH_OK || MH_EnableHook(target) != MH_OK) { logf("hook failed, meter disabled"); return 0; }
    logf("hook installed");
    // The runtime is certainly up once one of the watched classes has been created.
    for (;;) { bool any = false; for (auto t : g_type) any |= t != nullptr; if (any) break; Sleep(50); }
    int top = 0;
    reg_thread(&top);
#define K(f) H.f = hash_utf8(#f);
    K(source) K(target) K(amount) K(critical) K(attack) K(affinityIndex) K(blocker) K(log) K(skill) K(name) K(player) K(isMe)
    K(isInCombat) K(removed) K(kind) K(owner) K(weakInstigator) K(shieldAmount) K(runningCtx) K(summonOwner)
    K(loadout) K(equipment) K(inventory) K(content) K(array) K(length) K(item) K(level) K(upgradeLevel) K(rarity) K(infusion) K(infusionBonusStat) K(flags) K(value) K(slots)
#undef K
    H.uid = hash_utf8("__uid");
    r_dmg.root(); r_status.root(); r_ctx.root(); r_hero.root(); r_foe.root();
    for (auto& p : s_obj) add_root((void*)&p);
    for (auto& p : h_obj) add_root((void*)&p);
    for (auto& p : f_obj) add_root((void*)&p);
    add_root((void*)&g_myHero);
    InterlockedExchange(&g_armed, 1);
    logf("ready");
    bool seen[C_N] = {}; LONG lastDrop = 0; uint64_t nextHero = 0, nextGear = 0; int64_t lastMe = 0;
    std::string gear, bag; std::vector<Labelled> named;
    for (;;) {
        blocking(true); Sleep(50); blocking(false);
        uint64_t now = GetTickCount64(); bool ended; View done; int no = 0; bool newMe = false; std::string myName;
        EnterCriticalSection(&g_cs);
        if (now >= nextHero) { readHeroes(now); nextHero = now + 200; }
        readFoes(now); readDamage(now); readStatuses(now); readCasts(now);
        bool combat = false, gearNew = false, bagNew = false;
        if (void* h = g_myHero) { if (num(h, H.removed)) g_myHero = nullptr; else combat = num(h, H.isInCombat) != 0; }
        ended = g_tr.tick(now, combat);
        if (g_myHero && now >= nextGear && !combat) {
            nextGear = now + 5000;
            if (void* lo = ptr(g_myHero, H.loadout)) {
                std::string a = inventoryText(ptr(lo, H.equipment), false), b = inventoryText(ptr(lo, H.inventory), true);
                if (!a.empty() && a != gear) { gear = a; gearNew = true; }
                if (!b.empty() && b != bag) { bag = b; bagNew = true; }
            }
        }
        if (ended) { done = g_tr.view(now, false); no = g_tr.fightNo; }
        if (g_tr.me != lastMe) { lastMe = g_tr.me; newMe = true; myName = g_tr.nameOf(lastMe); }
        LeaveCriticalSection(&g_cs);
        blocking(true);                              // slow work and file writes must never hold up the game's GC
        named.clear(); g_guess.flush(now, named);
        if (!named.empty()) {
            EnterCriticalSection(&g_cs);
            for (auto& n : named) g_tr.spell(n.h.fight, n.h.heal ? SP_HEAL : SP_DMG, n.label, n.h.amount, n.h.crit);
            LeaveCriticalSection(&g_cs);
            for (auto& n : named) csv(n.h.t, "spell,%lld,%.2f,%s", (long long)n.h.dst, n.h.amount, clean(n.label).c_str());
        }
        if (gearNew) logf("equipped gear:%s", gear.c_str());
        if (bagNew) logf("gear in bags:%s", bag.c_str());
        for (int i = 0; i < C_N; i++) if (g_type[i] && !seen[i]) { seen[i] = true; logf("found %s", utf8(CLS[i], (int)wcslen(CLS[i])).c_str()); }
        if (newMe) logf("you are %s (uid %lld)", myName.c_str(), (long long)lastMe);
        if (ended && !done.t.empty()) logf("fight %d: %s", no, summary(done).c_str());
        if (g_dropped != lastDrop) { logf("warning: %ld events dropped so far", (long)g_dropped); lastDrop = g_dropped; }
        if (!g_rows.empty() && g_csv) { fwrite(g_rows.data(), 1, g_rows.size(), g_csv); fflush(g_csv); }
        g_rows.clear();
        blocking(false);
    }
}

// ---------------------------------------------------------------- overlay
static int c_x = 60, c_y = 220, c_scale = 100, c_opacity = 88;
static bool g_session, g_unlocked, g_hidden; static int g_tab;   // 0 meter, 1 spells
static std::wstring ini() { return g_dir + L"\\meter.ini"; }
static void iniSet(const wchar_t* k, int v) { WritePrivateProfileStringW(L"meter", k, std::to_wstring(v).c_str(), ini().c_str()); }
static int S(int v) { return MulDiv(v, c_scale, 100); }

static std::wstring num3(double v) {
    std::wstring s = std::to_wstring((long long)(v + 0.5));
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert(i, L",");
    return s;
}
static HFONT font(int px, int w) { return CreateFontW(-S(px), 0, 0, 0, w, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI"); }
static void text(HDC d, const std::wstring& s, int x, int y, int w, COLORREF c, UINT f) {
    RECT r{S(x), S(y), S(x + w), S(y + 24)}; SetTextColor(d, c);
    DrawTextW(d, s.c_str(), (int)s.size(), &r, f | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
}
static void box(HDC d, int x, int y, int w, int h, COLORREF c) { RECT r{S(x), S(y), S(x + w), S(y + h)}; HBRUSH b = CreateSolidBrush(c); FillRect(d, &r, b); DeleteObject(b); }

static const int W = 320, TABS = 26;
static const COLORREF COL[SP_N] = {RGB(240, 138, 93), RGB(110, 205, 130), RGB(105, 175, 245)}, BAR[SP_N] = {RGB(84, 48, 34), RGB(32, 62, 42), RGB(30, 52, 80)};
static const size_t MOST[SP_N] = {14, 6, 4};
static int meterHeight(const View& v) { return 118 + (v.rows.empty() ? 0 : 30 + 24 * (int)std::min<size_t>(v.rows.size(), 8)); }
static int spellsHeight(const View& v) {
    int h = 34; for (int k = 0; k < SP_N; k++) if (!v.t.spells[k].empty()) h += 30 + 22 * (int)std::min(v.t.spells[k].size(), MOST[k]);
    return h == 34 ? 62 : h;
}
static int height(const View& v) { return TABS + (g_tab ? spellsHeight(v) : meterHeight(v)); }
static void paintSpells(HDC d, const View& v, HFONT f, HFONT b) {
    const COLORREF fg = RGB(236, 238, 242), dim = RGB(150, 156, 168); int y = 32; bool any = false;
    static const wchar_t* const N[SP_N] = {L"Damage by spell (est.)", L"Healing by spell (est.)", L"Shields by spell"};
    for (int k = 0; k < SP_N; k++) {
        auto rows = ranked(v.t.spells[k]); if (rows.empty()) continue;
        any = true; double tot = 0; for (auto& r : rows) tot += r.second.amount;
        SelectObject(d, b); text(d, N[k], 10, y, 165, COL[k], DT_LEFT);
        SelectObject(d, f); text(d, k == SP_SHIELD ? L"casts" : L"hits", 176, y, 40, dim, DT_RIGHT); text(d, L"total", 218, y, 50, dim, DT_RIGHT);
        y += 24;
        for (size_t i = 0; i < rows.size() && i < MOST[k]; i++, y += 22) {
            auto& r = rows[i]; box(d, 10, y + 1, (int)((W - 20) * r.second.amount / rows[0].second.amount), 20, BAR[k]);
            text(d, wide(r.first), 14, y - 1, 162, fg, DT_LEFT); text(d, num3(r.second.hits), 176, y - 1, 40, dim, DT_RIGHT);
            text(d, num3(r.second.amount), 214, y - 1, 54, fg, DT_RIGHT); text(d, num3(100 * r.second.amount / tot) + L"%", 270, y - 1, 38, fg, DT_RIGHT);
        }
        y += 6;
    }
    if (!any) text(d, L"No spells yet", 10, 32, 200, dim, DT_LEFT);
}
static void paint(HDC d, const View& v) {
    const COLORREF bg = RGB(20, 22, 28), fg = RGB(236, 238, 242), dim = RGB(150, 156, 168), cd = RGB(240, 138, 93), ch = RGB(110, 205, 130), cs = RGB(105, 175, 245);
    box(d, 0, 0, W, height(v), bg); box(d, 0, 0, W, 28, g_unlocked ? RGB(92, 70, 30) : RGB(34, 38, 48));
    SetBkMode(d, TRANSPARENT);
    HFONT f = font(14, FW_NORMAL), b = font(14, FW_SEMIBOLD); HGDIOBJ old = SelectObject(d, b);
    wchar_t t[64]; int s = (int)(v.seconds + 0.5); swprintf(t, 64, L"%d:%02d", s / 60, s % 60);
    std::wstring title = !v.haveMe ? L"Waiting for character" : g_session ? std::wstring(L"Session  ") + t : !v.hasFight ? L"Ready" : (v.inFight ? std::wstring(L"Fight  ") : std::wstring(L"Last fight  ")) + t;
    text(d, title, 10, 2, 190, fg, DT_LEFT);
    SelectObject(d, f);
    text(d, g_unlocked ? L"drag me, F11 locks" : L"F8 tab  F9 view", 190, 2, 120, dim, DT_RIGHT);
    struct { const wchar_t* n; double v; COLORREF c; } L[3] = {{L"Damage", v.t.dmg, cd}, {L"Healing", v.t.heal, ch}, {L"Shielding", v.t.shield, cs}};
    for (int i = 0; i < 2; i++) {                            // tab strip
        box(d, i * W / 2, 28, W / 2, TABS, g_tab == i ? bg : RGB(28, 31, 39)); if (g_tab == i) box(d, i * W / 2, 28, W / 2, 2, cd);
        SelectObject(d, g_tab == i ? b : f); text(d, i ? L"Spells" : L"Meter", i * W / 2, 30, W / 2, g_tab == i ? fg : dim, DT_CENTER);
    }
    SetViewportOrgEx(d, 0, S(TABS), 0);
    if (g_tab) paintSpells(d, v, f, b);
    for (int i = 0; i < 3 && !g_tab; i++) {
        int y = 34 + i * 26;
        SelectObject(d, f); text(d, L[i].n, 10, y, 100, L[i].c, DT_LEFT);
        SelectObject(d, b); text(d, num3(L[i].v), 100, y, 110, fg, DT_RIGHT);
        SelectObject(d, f); text(d, v.seconds >= 1 ? num3(L[i].v / v.seconds) + L"/s" : L"-", 215, y, 95, dim, DT_RIGHT);
    }
    if (!g_tab && !v.rows.empty()) {
        box(d, 10, 116, W - 20, 1, RGB(60, 66, 80));
        text(d, L"Received from you", 10, 118, 150, dim, DT_LEFT); text(d, L"Heal", 150, 118, 75, ch, DT_RIGHT); text(d, L"Shield", 231, 118, 75, cs, DT_RIGHT);
        double top = v.rows[0].heal + v.rows[0].shield;
        for (size_t i = 0; i < v.rows.size() && i < 8; i++) {
            const Row& r = v.rows[i]; int y = 142 + (int)i * 24;
            int wh = top > 0 ? (int)((W - 20) * r.heal / top) : 0, ws = top > 0 ? (int)((W - 20) * r.shield / top) : 0;
            box(d, 10, y + 1, wh, 22, RGB(32, 62, 42)); box(d, 10 + wh, y + 1, ws, 22, RGB(30, 52, 80));
            SelectObject(d, r.me ? b : f);
            text(d, wide(r.name) + (r.me ? L" (you)" : L""), 14, y, 146, fg, DT_LEFT);
            text(d, num3(r.heal), 150, y, 75, fg, DT_RIGHT); text(d, num3(r.shield), 231, y, 75, fg, DT_RIGHT);
        }
    }
    SetViewportOrgEx(d, 0, 0, 0);
    SelectObject(d, old); DeleteObject(f); DeleteObject(b);
}
static View snapshot() { EnterCriticalSection(&g_cs); View v = g_tr.view(GetTickCount64(), g_session); LeaveCriticalSection(&g_cs); return v; }
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_NCHITTEST: return g_unlocked ? HTCAPTION : HTTRANSPARENT;
        case WM_EXITSIZEMOVE: { RECT r; GetWindowRect(h, &r); iniSet(L"x", c_x = r.left); iniSet(L"y", c_y = r.top); return 0; }
        case WM_PAINT: {
            PAINTSTRUCT p; HDC d = BeginPaint(h, &p); RECT r; GetClientRect(h, &r);
            HDC md = CreateCompatibleDC(d); HBITMAP bm = CreateCompatibleBitmap(d, r.right, r.bottom); HGDIOBJ o = SelectObject(md, bm);
            paint(md, snapshot()); BitBlt(d, 0, 0, r.right, r.bottom, md, 0, 0, SRCCOPY);
            SelectObject(md, o); DeleteObject(bm); DeleteDC(md); EndPaint(h, &p); return 0; }
    }
    return DefWindowProcW(h, m, w, l);
}
static bool pressed(int vk, bool& was) { bool d = (GetAsyncKeyState(vk) & 0x8000) != 0, r = d && !was; was = d; return r; }
static DWORD WINAPI overlay(void*) {
    WNDCLASSW c{}; c.lpfnWndProc = proc; c.hInstance = g_dll; c.lpszClassName = L"FareverPersonalMeter"; c.hCursor = LoadCursorW(0, (LPCWSTR)IDC_SIZEALL); RegisterClassW(&c);
    POINT pt{c_x + 20, c_y + 20};
    if (!MonitorFromPoint(pt, MONITOR_DEFAULTTONULL)) { c_x = 60; c_y = 220; }   // saved monitor is gone
    const DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT;
    HWND h = CreateWindowExW(ex, c.lpszClassName, L"Farever meter", WS_POPUP, c_x, c_y, S(W), S(118), 0, 0, g_dll, 0);
    if (!h) { logf("overlay window failed (%lu)", GetLastError()); return 0; }
    SetLayeredWindowAttributes(h, 0, (BYTE)(c_opacity * 255 / 100), LWA_ALPHA);
    bool k8 = false, k9 = false, k10 = false, k11 = false, shown = false; int lastH = 0; uint64_t next = 0;
    for (;;) {
        MSG m; while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        DWORD pid = 0; HWND fgw = GetForegroundWindow(); GetWindowThreadProcessId(fgw, &pid); bool mine = pid == GetCurrentProcessId();
        bool tab = pressed(VK_F8, k8), a = pressed(VK_F9, k9), b = pressed(VK_F10, k10), e = pressed(VK_F11, k11);
        if (mine && tab) { g_tab ^= 1; iniSet(L"tab", g_tab); next = 0; }
        if (mine && a) { g_session = !g_session; next = 0; }
        if (mine && b) g_hidden = !g_hidden;
        if (mine && e) { g_unlocked = !g_unlocked; SetWindowLongPtrW(h, GWL_EXSTYLE, g_unlocked ? ex & ~WS_EX_TRANSPARENT : ex); next = 0; }
        bool want = !g_hidden && mine;                       // out of the way when you alt-tab
        if (want != shown) { ShowWindow(h, want ? SW_SHOWNOACTIVATE : SW_HIDE); shown = want; next = 0; }
        uint64_t now = GetTickCount64();
        if (shown && now >= next) {
            next = now + 250; int nh = S(height(snapshot()));
            if (nh != lastH) { SetWindowPos(h, 0, 0, 0, S(W), nh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE); lastH = nh; }
            SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            InvalidateRect(h, 0, FALSE);
        }
        Sleep(15);
    }
}

#ifdef METER_TEST
// Test build only: draws the overlay into a bitmap and reports totals.
extern "C" __declspec(dllexport) void meter_test_dump(const wchar_t* path, double* out) {
    View v = snapshot(); out[0] = v.t.dmg; out[1] = v.t.heal; out[2] = v.t.shield; out[3] = v.t.hits; out[4] = (double)v.rows.size(); out[5] = g_dropped;
    int w = S(W), h = S(height(v)); HDC sd = GetDC(0), d = CreateCompatibleDC(sd);
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    void* px; HBITMAP bm = CreateDIBSection(d, &bi, 0, &px, 0, 0); SelectObject(d, bm); paint(d, v); GdiFlush();
    BITMAPFILEHEADER fh{}; fh.bfType = 0x4D42; fh.bfOffBits = sizeof fh + sizeof(BITMAPINFOHEADER); fh.bfSize = fh.bfOffBits + w * h * 4;
    FILE* f = _wfopen(path, L"wb"); if (f) { fwrite(&fh, sizeof fh, 1, f); fwrite(&bi.bmiHeader, sizeof(BITMAPINFOHEADER), 1, f); fwrite(px, 4, w * h, f); fclose(f); }
}
extern "C" __declspec(dllexport) void meter_test_session(int on) { g_session = on != 0; }
extern "C" __declspec(dllexport) void meter_test_tab(int t) { g_tab = t; }
extern "C" __declspec(dllexport) double meter_test_spell(int kind, const char* n) { EnterCriticalSection(&g_cs); double r = 0; auto& m = g_tr.session.spells[kind]; auto i = m.find(n); if (i != m.end()) r = i->second.amount; LeaveCriticalSection(&g_cs); return r; }
#endif

// ---------------------------------------------------------------- startup and dinput8 forwarding
static void cleanLogs(int keep) {
    std::vector<LogFile> files; WIN32_FIND_DATAW f; std::wstring dir = g_dir + L"\\logs\\";
    HANDLE h = FindFirstFileW((dir + L"*").c_str(), &f); if (h == INVALID_HANDLE_VALUE) return;
    do if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) files.push_back({f.cFileName, ((uint64_t)f.nFileSizeHigh << 32) | f.nFileSizeLow}); while (FindNextFileW(h, &f));
    FindClose(h);
    for (auto& n : logsToDelete(files, keep - 1, 50ull << 20)) DeleteFileW((dir + n).c_str());   // this session makes one more
}
static DWORD WINAPI boot(void*) {
    wchar_t p[MAX_PATH]; GetModuleFileNameW(g_dll, p, MAX_PATH); g_dir = p; g_dir = g_dir.substr(0, g_dir.find_last_of(L'\\')) + L"\\farever-meter";
    CreateDirectoryW(g_dir.c_str(), 0); CreateDirectoryW((g_dir + L"\\logs").c_str(), 0);
    c_x = (int)GetPrivateProfileIntW(L"meter", L"x", c_x, ini().c_str()); c_y = (int)GetPrivateProfileIntW(L"meter", L"y", c_y, ini().c_str());
    c_scale = std::clamp((int)GetPrivateProfileIntW(L"meter", L"scale", 100, ini().c_str()), 50, 300);
    c_opacity = std::clamp((int)GetPrivateProfileIntW(L"meter", L"opacity", 88, ini().c_str()), 20, 100);
    g_tab = GetPrivateProfileIntW(L"meter", L"tab", 0, ini().c_str()) == 1;
    iniSet(L"x", c_x); iniSet(L"y", c_y); iniSet(L"scale", c_scale); iniSet(L"opacity", c_opacity);
    int keep = std::clamp((int)GetPrivateProfileIntW(L"meter", L"keep_logs", 20, ini().c_str()), 1, 1000); iniSet(L"keep_logs", keep); cleanLogs(keep);
    SYSTEMTIME t; GetLocalTime(&t); wchar_t n[80];
    swprintf(n, 80, L"\\logs\\%04d%02d%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    g_raw = GetPrivateProfileIntW(L"meter", L"csv", 0, ini().c_str()) == 1; iniSet(L"csv", g_raw);
    g_log = _wfsopen((g_dir + n + L".log").c_str(), L"w", _SH_DENYWR); if (g_raw) g_csv = _wfsopen((g_dir + n + L".csv").c_str(), L"w", _SH_DENYWR);
    g_t0 = GetTickCount64();
    if (g_csv) fputs("ms,type,fields\n", g_csv);
    logf("farever meter v3.0.1");
    CreateThread(0, 0, overlay, 0, 0, 0);
    return worker(0);
}
static FARPROC real(const char* n) {
    static HMODULE m = [] { wchar_t p[MAX_PATH + 16]; GetSystemDirectoryW(p, MAX_PATH); wcscat(p, L"\\dinput8.dll"); return LoadLibraryW(p); }();
    return m ? GetProcAddress(m, n) : nullptr;
}
extern "C" {
HRESULT WINAPI px_Create(HINSTANCE a, DWORD b, REFIID c, void** d, void* e) { auto f = (HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, void**, void*))real("DirectInput8Create"); return f ? f(a, b, c, d, e) : E_FAIL; }
HRESULT WINAPI px_Unload() { auto f = (HRESULT(WINAPI*)())real("DllCanUnloadNow"); return f ? f() : S_FALSE; }
HRESULT WINAPI px_Class(REFCLSID a, REFIID b, void** c) { auto f = (HRESULT(WINAPI*)(REFCLSID, REFIID, void**))real("DllGetClassObject"); return f ? f(a, b, c) : E_FAIL; }
HRESULT WINAPI px_Reg() { auto f = (HRESULT(WINAPI*)())real("DllRegisterServer"); return f ? f() : E_FAIL; }
HRESULT WINAPI px_Unreg() { auto f = (HRESULT(WINAPI*)())real("DllUnregisterServer"); return f ? f() : E_FAIL; }
}
extern "C" BOOL WINAPI DllMain(HINSTANCE h, DWORD r, void*) {
    if (r == DLL_PROCESS_ATTACH) {
        g_dll = h; InitializeCriticalSection(&g_cs);
        HMODULE self; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&DllMain, &self);
        CreateThread(0, 0, boot, 0, 0, 0);
    }
    return TRUE;
}
