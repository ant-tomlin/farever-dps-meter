// Runs the meter against the game's real libhl.dll (a copy), with lookalike classes and a busy, GC-heavy game thread.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <vector>
#include <cmath>
struct Ty; struct Fld { const wchar_t* n; Ty* t; int h; };
struct Ob { int nf, np, nb; const wchar_t* name; Ty* sup; Fld* f; void* proto; int* bind; void** gv; void* m; void* rt; };
struct Ty { int kind; Ob* o; void** vp; unsigned* mark; void* pad[4]; };
struct Ctx { void* alloc; void** fp; Ty** ft; };
static HMODULE L; template <class T> static void g(T& v, const char* n) { *(void**)&v = (void*)GetProcAddress(L, n); if (!v) { printf("missing %s\n", n); exit(2); } }
static int (*hash)(const wchar_t*, bool); static void* (*alloc)(Ty*); static void (*seti)(void*, int, void*, int); static void (*seti64)(void*, int, int64_t); static void (*setd)(void*, int, double); static void (*setp)(void*, int, void*, void*); static void (*gc)(); static void (*root)(void*);
static Ty *I32, *I64, *F64, *BO, *BY; static Ctx ctx;
static Ty* cls(const wchar_t* n, std::vector<std::pair<const wchar_t*, Ty*>> fs) {
    Ty* t = new Ty(); Ob* o = new Ob(); t->kind = 11; t->o = o; o->name = n; o->nf = (int)fs.size(); o->f = new Fld[fs.size() + 1]; o->m = &ctx; o->gv = new void*(nullptr);
    for (size_t i = 0; i < fs.size(); i++) o->f[i] = {fs[i].first, fs[i].second, hash(fs[i].first, true)};
    return t;
}
static void* (*allocArr)(Ty*, int); static Ty *ARR, *DYN, *AOBJ, *ADYN, *PROXY, *FLAGS, *ITEM, *STACK, *INV, *LOAD;
static int h(const wchar_t* s) { return hash(s, true); }
static Ty *FOE, *BOSS; static Ty *STR, *PLAYER, *HERO, *DMG, *SKILL, *STATUS, *SCTX, *JUNK;
struct HS { Ty* t; const wchar_t* b; int len; };
static void* keep[64]; static int nk;
static void* K(void* o) { keep[nk % 64] = o; nk++; return o; }
static void* S(const wchar_t* s) { HS* o = (HS*)alloc(STR); o->b = s; o->len = (int)wcslen(s); return o; }
static void* hero(int64_t uid, const wchar_t* n, bool me) { void* o = K(alloc(HERO)); void* p = K(alloc(PLAYER)); seti(p, h(L"isMe"), BO, me); setp(o, h(L"player"), PLAYER, p); setp(o, h(L"name"), STR, S(n)); seti64(o, h(L"__uid"), uid); return o; }
static void hit(int64_t s, int64_t d, double a, bool c, int aff = 1, bool at = false) { void* o = alloc(DMG); seti(o, h(L"affinityIndex"), I32, aff); seti(o, h(L"attack"), BO, at); seti64(o, h(L"source"), s); setd(o, h(L"amount"), a); seti(o, h(L"critical"), BO, c); seti64(o, h(L"target"), d); }
static void busy(int ms) { ULONGLONG e = GetTickCount64() + ms; while (GetTickCount64() < e) { for (int i = 0; i < 2000; i++) alloc(JUNK); Sleep(1); } }
int wmain(int, wchar_t** av) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    L = LoadLibraryW(av[1]); if (!L) { printf("no libhl (%lu)\n", GetLastError()); return 2; }
    void (*init)(); void (*reg)(void*); g(init, "hl_global_init"); g(reg, "hl_register_thread"); g(hash, "hl_hash_gen"); g(alloc, "hl_alloc_obj"); g(seti, "hl_dyn_seti"); g(seti64, "hl_dyn_seti64"); g(setd, "hl_dyn_setd"); g(setp, "hl_dyn_setp"); g(gc, "hl_gc_major"); g(root, "hl_add_root"); g(allocArr, "hl_alloc_array"); g(ARR, "hlt_array"); g(DYN, "hlt_dyn");
    g(I32, "hlt_i32"); g(I64, "hlt_i64"); g(F64, "hlt_f64"); g(BO, "hlt_bool"); g(BY, "hlt_bytes");
    int top; init(); reg(&top); for (auto& k : keep) root(&k);
    STR = cls(L"String", {{L"bytes", BY}, {L"length", I32}}); JUNK = cls(L"st.Junk", {{L"a", F64}, {L"b", F64}});
    PLAYER = cls(L"st.Player", {{L"name", STR}, {L"isMe", BO}});
    AOBJ = cls(L"hl.types.ArrayObj", {{L"length", I32}, {L"array", ARR}}); ADYN = cls(L"hl.types.ArrayDyn", {{L"array", AOBJ}}); PROXY = cls(L"hxbit.ArrayProxyData", {{L"array", ADYN}});
    FLAGS = cls(L"hxbit.EnumFlagsData", {{L"value", I32}});
    ITEM = cls(L"st.item.Weapon", {{L"kind", STR}, {L"flags", FLAGS}, {L"level", I32}, {L"upgradeLevel", I32}, {L"slots", PROXY}, {L"infusion", STR}, {L"infusionBonusStat", STR}, {L"rarity", STR}});
    STACK = cls(L"st.Stack", {{L"count", I32}, {L"item", ITEM}}); INV = cls(L"st.Equipment", {{L"content", AOBJ}}); LOAD = cls(L"st.Loadout", {{L"equipment", INV}, {L"inventory", INV}});
    HERO = cls(L"ent.Hero", {{L"removed", BO}, {L"__uid", I64}, {L"isInCombat", BO}, {L"player", PLAYER}, {L"name", STR}, {L"loadout", LOAD}});
    FOE = cls(L"ent.Foe", {{L"removed", BO}, {L"__uid", I64}, {L"summonOwner", HERO}}); BOSS = cls(L"ent.boss.Test", {}); BOSS->o->sup = FOE;
    DMG = cls(L"st.skill.DamageInfo", {{L"skill", STR}, {L"target", I64}, {L"source", I64}, {L"amount", F64}, {L"affinityIndex", I32}, {L"blocker", STR}, {L"critical", BO}, {L"attack", BO}, {L"log", STR}});
    SKILL = cls(L"st.skill.Skill", {{L"kind", STR}, {L"owner", HERO}, {L"runningCtx", HERO}});
    STATUS = cls(L"st.skill.Status", {{L"removed", BO}, {L"kind", STR}, {L"owner", HERO}, {L"weakInstigator", I64}, {L"shieldAmount", F64}});
    SCTX = cls(L"st.skill.SkillContext", {{L"skill", SKILL}, {L"startTime", F64}});
    HMODULE m = LoadLibraryW(av[2]); if (!m) { printf("no meter (%lu)\n", GetLastError()); return 2; }
    auto dump = (void (*)(const wchar_t*, double*))(void*)GetProcAddress(m, "meter_test_dump"); auto sess = (void (*)(int))(void*)GetProcAddress(m, "meter_test_session");
    busy(500); alloc(STATUS); busy(1000);                      // lets the meter find the runtime and arm
    static void *me, *al, *al2, *st, *sk; root(&me); root(&al); root(&al2); root(&st); root(&sk);
    me = hero(100, L"Alice", true); al = hero(200, L"Bob", false); al2 = hero(300, L"Carol", false); busy(500);
    static void *lo, *inv, *ao; root(&lo); root(&inv); root(&ao); ao = alloc(AOBJ); void* ar = allocArr(DYN, 4); setp(ao, h(L"array"), ARR, ar); seti(ao, h(L"length"), I32, 3);
    for (int i = 0; i < 2; i++) {                             // the third slot stays empty
        void* it = K(alloc(ITEM)); void* fl = K(alloc(FLAGS)); seti(fl, h(L"value"), I32, 1); setp(it, h(L"kind"), STR, S(i ? L"Head_ECrimson_Cle" : L"Sword_Craft")); setp(it, h(L"flags"), FLAGS, fl);
        seti(it, h(L"level"), I32, 35); seti(it, h(L"upgradeLevel"), I32, 2); if (!i) setp(it, h(L"rarity"), STR, S(L"Rare"));
        void* p = K(alloc(PROXY)); void* d = K(alloc(ADYN)); void* e = K(alloc(AOBJ)); seti(e, h(L"length"), I32, 1); setp(d, h(L"array"), AOBJ, e); setp(p, h(L"array"), ADYN, d); setp(it, h(L"slots"), PROXY, p);
        void* st = alloc(STACK); setp(st, h(L"item"), ITEM, it); ((void**)((char*)ar + 24))[i] = st;
    }
    inv = alloc(INV); setp(inv, h(L"content"), AOBJ, ao); lo = alloc(LOAD); setp(lo, h(L"equipment"), INV, inv); setp(me, h(L"loadout"), LOAD, lo); busy(5500);
    seti(me, h(L"isInCombat"), BO, 1);
    sk = alloc(SKILL); setp(sk, h(L"kind"), STR, S(L"Sword_Craft_Combo")); setp(sk, h(L"owner"), HERO, me);
    st = alloc(STATUS); setp(st, h(L"kind"), STR, S(L"Test_Shield")); setp(st, h(L"owner"), HERO, al); seti64(st, h(L"weakInstigator"), 100); setd(st, h(L"shieldAmount"), 500);
    void* other = K(alloc(STATUS)); setp(other, h(L"owner"), HERO, al); seti64(other, h(L"weakInstigator"), 200); setd(other, h(L"shieldAmount"), 9999);
    double dmg = 0, heal = 0; int hits = 0;
    if (wcscmp(av[3] ? av[3] : L"", L"demo") == 0) {          // draws the README pictures
        static void* k[6]; const wchar_t* kn[6] = {L"Sword_Base_Attack", L"Sword_Craft_Skill1", L"Shield_Avalanche_Skill1", L"Scepter_Storm_Passive", L"Priest_Prayer_Smite", L"Priest_Prayer_Life"};
        double am[6] = {26, 337, 400, 192, 300, 200}; int wait[6] = {180, 180, 430, 20, 20, 20};
        for (int i = 0; i < 6; i++) { root(&k[i]); k[i] = alloc(SKILL); setp(k[i], h(L"kind"), STR, S(kn[i])); setp(k[i], h(L"owner"), HERO, me); }
        const int seq[14] = {0, 1, 3, 4, 5, 0, 2, 3, 0, 1, 4, 0, 5, 3};
        for (int n = 0; n < 42; n++) { int i = seq[n % 14]; void* c = K(alloc(SCTX)); setp(c, h(L"skill"), SKILL, k[i]); setp(k[i], h(L"runningCtx"), HERO, i > 2 ? nullptr : c); busy(wait[i]);
            bool cr = n % 4 == 1; double a = am[i] * (cr ? 1.5 : 1); if (i == 5) { hit(100, 100, a, cr, 9); hit(100, 200, a, cr, 9); if (n % 3) hit(100, 300, a, cr, 9); } else hit(100, 9001, a, cr, i < 2 ? 2 : 3, i == 0); busy(250); }
        busy(500); double o[6]; dump(L"meter.bmp", o); ((void (*)(int))(void*)GetProcAddress(m, "meter_test_tab"))(1); dump(L"spells.bmp", o); fflush(stdout); ExitProcess(0);
    }
    for (int i = 0; i < 120; i++) {
        for (int j = 0; j < 12; j++) { hit(100, 9000 + j, 100 + j, j == 0); dmg += 100 + j; hits++; }
        hit(100, 200, 30, false); hit(100, 100, 12, false); hit(100, 300, 8, false); heal += 50;
        hit(200, 9000, 777, false); hit(9000, 100, 55, false);  // an ally's hit and a mob hitting me
        void* c = K(alloc(SCTX)); setp(c, h(L"skill"), SKILL, sk);
        if (i == 40) setd(st, h(L"shieldAmount"), 120);
        if (i == 80) setd(st, h(L"shieldAmount"), 500);
        busy(20); if (i % 20 == 0) gc();
    }
    // My pet's hits are mine, a friend's pet's are not, and healing a pet is healing.
    static void *pet, *pet2; root(&pet); root(&pet2); pet = alloc(FOE); seti64(pet, h(L"__uid"), 500); setp(pet, h(L"summonOwner"), HERO, me); pet2 = alloc(FOE); seti64(pet2, h(L"__uid"), 501); setp(pet2, h(L"summonOwner"), HERO, al);
    void* boss = K(alloc(BOSS)); seti64(boss, h(L"__uid"), 9001); busy(300);
    for (int i = 0; i < 10; i++) { hit(500, 9001, 40, false, 3); dmg += 40; hits++; hit(501, 9001, 999, false); hit(100, 500, 25, false); heal += 25; busy(30); }
    // A short real rotation, for the spells tab.
    static void* sks[4]; const wchar_t* kn[4] = {L"Sword_Base_Attack", L"Sword_Craft_Skill1", L"Shield_Avalanche_Skill1", L"Scepter_Storm_Passive"}; double am[4] = {26, 337, 400, 192};
    for (int i = 0; i < 4; i++) { root(&sks[i]); sks[i] = alloc(SKILL); setp(sks[i], h(L"kind"), STR, S(kn[i])); setp(sks[i], h(L"owner"), HERO, me); }
    for (int i = 0; i < 24; i++) {
        int k = i % 4; void* c = K(alloc(SCTX)); setp(c, h(L"skill"), SKILL, sks[k]); setp(sks[k], h(L"runningCtx"), HERO, k == 3 ? nullptr : c);
        busy(k == 3 ? 20 : k == 2 ? 430 : 180); hit(100, 9001, am[k], false, k < 2 ? 2 : 3, k == 0); dmg += am[k]; hits++; busy(150);
    }
    busy(400); seti(st, h(L"removed"), BO, 1); busy(300);
    double o[6]; dump(L"fight.bmp", o);
    auto tab = (void (*)(int))(void*)GetProcAddress(m, "meter_test_tab"); auto spell = (double (*)(int, const char*))(void*)GetProcAddress(m, "meter_test_spell"); tab(1); dump(L"spells.bmp", o);
    double q = spell(0, "Conquer"), z = spell(0, "Avalanche"), y = spell(0, "Storm Mark"), bs = spell(0, "Basic attacks"), un = spell(0, "Unknown");
    printf("Conquer %.0f want 2022 | Avalanche %.0f want 2400 | Storm Mark %.0f want 1152 | basics %.0f want 156 | unknown %.0f\n", q, z, y, bs, un);
    printf("damage %.0f want %.0f | heal %.0f want %.0f | shield %.0f want 880 | hits %.0f want %d | allies %.0f want 3 | dropped %.0f\n", o[0], dmg, o[1], heal, o[2], o[3], hits, o[4], o[5]);
    bool ok = o[0] == dmg && o[1] == heal && fabs(o[2] - 880) < 1 && o[3] == hits && o[4] == 3 && o[5] == 0 && q == 2022 && z == 2400 && y == 1152 && bs == 156;
    seti(me, h(L"isInCombat"), BO, 0); busy(4000); sess(1); dump(L"session.bmp", o);
    ok = ok && o[0] == dmg; printf("integration test %s\n", ok ? "passed" : "FAILED"); fflush(stdout); ExitProcess(!ok);
}
