// Works out which spell caused each hit. The server does not say, so this weighs three clues for every spell that
// could be responsible: when it was cast, the damage type, and how big its hit should be. Pure code, unit tested.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>
#include <algorithm>
#include "spells_gen.h"

struct SpellHit { uint64_t t; int64_t dst; double amount; bool crit, attack, heal; int affinity; int fight = 0; int64_t pet = 0; };   // pet: which of my pets did it, 0 for me
struct Labelled { SpellHit h; std::string label; };

inline const char* spellLabel(const std::string& kind) {
    static const std::unordered_map<std::string, const char*> m = [] {
        std::unordered_map<std::string, const char*> r;
        for (auto& s : SPELL_NAMES) r.emplace(s.kind, s.label);
        for (auto& s : SPELLS) r.emplace(s.kind, s.label);
        return r; }();
    auto i = m.find(kind); return i == m.end() ? nullptr : i->second;
}

class SpellGuess {
public:
    double critBonus[2] = {0.5, 0.5};                        // spells, attacks: starting points, then measured from real crits
    // Everything learnt depends on the main stat, so a different class starts over.
    void mainStat(int i) {
        if (i == main) return;
        main = i; learnt.clear(); for (int a = 0; a < 2; a++) { crits[a].clear(); critBonus[a] = 0.5; }
        for (int k = 0; k < 4; k++) stat[k] = k == i ? 1.0 : 0.55;
        for (int w = 0; w < 2; w++) { votes[w].clear(); since[w] = 0; known[w] = false; scale[w] = 0; }
    }
    int mainStat() const { return main; }
    // A new zone starts with fresh buffs, and the game does not always report the old ones ending.
    void newZone() { auras.clear(); casts.clear(); }

    void cast(uint64_t t, const std::string& kind, bool running, int64_t pet = 0) {
        if (!pet) classSeen(classStat(kind));
        if (!steps(kind)) return;
        casts.push_back({t, kind, running, nextId++, pet});
        while (casts.size() > 4000) casts.pop_front();
    }
    int status(uint64_t t, const std::string& kind, int64_t dst, bool onMe, int64_t pet = 0) {
        if (!steps(kind)) return 0;
        int id = nextId++; auras[id] = {t, kind, dst, onMe, 0, pet}; return id;
    }
    void statusEnd(int id, uint64_t t) { auto i = auras.find(id); if (i != auras.end() && !i->second.end) i->second.end = t; }
    void hit(const SpellHit& h) { wait.push_back(h); }

    // Hits are held briefly, because the cast that explains one can be reported just after it.
    void flush(uint64_t now, std::vector<Labelled>& out, uint64_t hold = 250) {
        while (!wait.empty() && wait.front().t + hold <= now) {
            std::vector<SpellHit> b; uint64_t t0 = wait.front().t;
            while (!wait.empty() && wait.front().t <= t0 + 40) { b.push_back(wait.front()); wait.pop_front(); }
            batch(b, out);
        }
        while (!casts.empty() && casts.front().t + 20000 < now) casts.pop_front();
        for (auto i = auras.begin(); i != auras.end();) if (i->second.end && i->second.end + 2000 < now) i = auras.erase(i); else ++i;
        if (used.size() > 20000) used.clear();
    }
    const double* stats() const { return stat; }
    double scaleOf(int w) const { return scale[w]; }
private:
    struct Cast { uint64_t t; std::string kind; bool running; int id; int64_t pet; };
    struct Aura { uint64_t t; std::string kind; int64_t dst; bool onMe; uint64_t end = 0; int64_t pet = 0; };
    struct Cand { int step; double time; std::string key; bool once; double cost = 0; };
    struct Learnt { double v = 0; int n = 0; double plain = 0; int plainN = 0; };   // plain: normal hits only
    double stat[4] = {1, 1, 1, 1};                           // Strength, Dexterity, Faith, Intellect
    std::deque<double> crits[2]; std::deque<int> classes;
    std::deque<Cast> casts; std::map<int, Aura> auras; std::deque<SpellHit> wait;
    std::set<std::string> used; int nextId = 1, batchNo = 0;
    std::unordered_map<int, Learnt> learnt;                  // per spell step: how far real hits sit from the formula
    std::deque<std::pair<double, std::map<int, double>>> votes[2]; int since[2] = {0, 0}, main = 2; double scale[2] = {0, 0}; bool known[2] = {false, false};

    // Class skills carry the class in their name, which gives the stat its damage is built on.
    static int classStat(const std::string& k) {
        static const std::pair<const char*, int> C[] = {{"Warrior_", 0}, {"Rogue_", 1}, {"Priest_", 2}, {"Mage_", 3}};
        for (auto& c : C) if (!k.compare(0, strlen(c.first), c.first)) return c.second;
        return -1;
    }
    // Buffs from group members show up among my casts, so one foreign skill proves nothing: the recent majority decides.
    void classSeen(int c) {
        if (c < 0) return;
        classes.push_back(c); if (classes.size() > 40) classes.pop_front();
        size_t n = std::count(classes.begin(), classes.end(), c);
        if (n >= 3 && n * 2 > classes.size()) mainStat(c);
    }
    double plainSize(const SpellHit& h) const { return h.amount / (h.crit ? 1 + critBonus[h.attack] : 1); }
    static const std::vector<int>* steps(const std::string& k) {
        static const std::unordered_map<std::string, std::vector<int>> m = [] {
            std::unordered_map<std::string, std::vector<int>> r; int i = 0;
            for (auto& s : SPELLS) r[s.kind].push_back(i++);
            return r; }();
        auto i = m.find(k); return i == m.end() ? nullptr : &i->second;
    }
    double expected(const SpellStep& s) const {              // relative size, before gear and target armour
        double v = 0; for (int i = 0; i < 4; i++) v += s.co[i] * stat[i];
        return v + s.co[4] * 0.75 + s.co[5] * 2;
    }
    static bool fits(const SpellStep& s, const SpellHit& h) {
        if (s.heal != h.heal) return false;
        return h.heal || ((s.affinity < 0 || s.affinity + 1 == h.affinity) && s.attack == h.attack);
    }
    void candidates(const SpellHit& h, std::vector<Cand>& c) const {
        for (auto i = casts.rbegin(); i != casts.rend(); ++i) {
            double dt = (double)h.t - (double)i->t;
            if (dt > 15000) break;
            if (i->pet != h.pet) continue;
            for (int k : *steps(i->kind)) {
                const SpellStep& s = SPELLS[k]; if (!fits(s, h)) continue;
                double span = s.span * 1000, time; bool once = s.tick < 0.3f;
                if (s.scripted && !i->running) {
                    if (dt < -80 || dt > (s.proj ? 1500 : 220) + span) continue;
                    time = s.proj ? 0.4 : std::fabs(dt) / 200;
                } else if (s.scripted) {
                    if (dt < 0 || dt > 2500 + span) continue;
                    time = 1.2;
                } else {
                    double wait = i->running ? s.after * 1000 : 0, off = dt - s.delay * 1000 - 130 - wait;   // `after`: lands when the cast ends
                    if (off < -220 - wait / 2 || off > 500 + span + wait / 2 + (s.proj ? 1500 : 0)) continue;
                    time = span > 0 && off > 0 ? 0.2 + 0.4 * off / (span + 500) : std::fabs(off) / 400;
                    if (!i->running) time += 0.4;
                }
                c.push_back({k, time, std::to_string(i->id) + "/" + std::to_string(k) + "/" + std::to_string(h.dst), once});
            }
        }
        for (auto& a : auras) {
            const Aura& u = a.second;
            if (u.pet != h.pet || u.t > h.t + 60 || (u.end && h.t > u.end + 250)) continue;
            for (int k : *steps(u.kind)) {
                const SpellStep& s = SPELLS[k]; if (!s.status || !fits(s, h) || (!u.onMe && u.dst != h.dst)) continue;
                c.push_back({k, s.scripted ? 0.8 : 0.4, "b" + std::to_string(batchNo) + "/" + std::to_string(k) + "/" + std::to_string(h.dst), true});
            }
        }
    }
    // Fits how hard this character hits: an overall scale plus how the other stats compare with the main one.
    void vote(int w, const std::vector<Cand>& c, double lb) {
        std::map<int, double> v;
        for (auto& x : c) if (!SPELLS[x.step].dyn && SPELLS[x.step].stacks == 1) { double g = 1.0 / (1 + x.time); double& o = v[x.step]; o = std::max(o, g); }
        if (v.empty()) return;
        auto& q = votes[w]; q.push_back({lb, v}); if (q.size() > 200) q.pop_front();
        if (q.size() < 4 || (q.size() > 30 && ++since[w] < 20)) return;
        since[w] = 0; static const double R[] = {0.2, 0.35, 0.5, 0.65, 0.8, 1.0}; double best = -1, keep[4]; std::copy(stat, stat + 4, keep); double bestStat[4], at = scale[w];
        for (int third = 0; third < 4; third++) for (double r1 : R) for (double r2 : R) {   // gear favours at most two other stats
            if (third == main) continue;
            if (w && (third != (main ? 0 : 1) || r1 != R[0] || r2 != R[0])) continue;   // heals reuse the stats found from damage
            if (!w) { bool first = true; for (int k = 0; k < 4; k++) { if (k == main) stat[k] = 1; else if (k == third) stat[k] = R[0]; else { stat[k] = first ? r1 : r2; first = false; } } }
            double sc[500] = {};                             // histogram over the scale, 0.02 per bin from e^0
            for (auto& e : q) { double own[500] = {}; int lo = 500, hi = -1;
                for (auto& x : e.second) { int m = (int)((e.first - std::log(expected(SPELLS[x.first]))) / 0.02);
                    for (int i = std::max(0, m - 12); i <= std::min(499, m + 12); i++) { double d = (i - m) / 5.0; own[i] = std::max(own[i], x.second * std::exp(-d * d / 2)); lo = std::min(lo, i); hi = std::max(hi, i); } }
                for (int i = lo; i <= hi; i++) sc[i] += own[i]; }
            for (int i = 0; i < 500; i++) if (sc[i] > best) { best = sc[i]; at = i * 0.02 + 0.01; std::copy(stat, stat + 4, bestStat); }
        }
        std::copy(w ? keep : bestStat, (w ? keep : bestStat) + 4, stat); scale[w] = at; known[w] = true;
    }
    // Crit damage differs per character: compare crits with normal hits of the same spell.
    void critical(Learnt& l, double o, bool crit, bool attack) {
        if (!crit) { l.plainN++; l.plain += (o - l.plain) / std::min(l.plainN, 12); return; }
        if (l.plainN < 3) return;
        double r = o + std::log(1 + critBonus[attack]) - l.plain; if (r < 0.15 || r > 1.4) return;
        auto& q = crits[attack]; q.push_back(r); if (q.size() > 60) q.pop_front();
        if (q.size() < 8) return;
        std::vector<double> v(q.begin(), q.end()); std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end()); critBonus[attack] = std::exp(v[v.size() / 2]) - 1;
    }
    void batch(const std::vector<SpellHit>& b, std::vector<Labelled>& out) {
        batchNo++; size_t n = b.size();
        std::vector<std::vector<Cand>> c(n); std::vector<double> lb(n), ref(n, 0);
        for (size_t i = 0; i < n; i++) {
            lb[i] = std::log(plainSize(b[i])); candidates(b[i], c[i]); if (!b[i].pet) vote(b[i].heal, c[i], lb[i]);
            for (size_t j = 0; j < n; j++) if (j != i && b[j].attack && !b[j].heal) ref[i] = std::max(ref[i], plainSize(b[j]));
        }
        auto off = [&](size_t i, int k) {                    // distance from the formula, in log units
            return SPELLS[k].dyn ? (ref[i] > 0 ? lb[i] - std::log(ref[i]) : 0) : lb[i] - scale[b[i].heal] - std::log(expected(SPELLS[k])); };
        auto miss = [&](size_t i, int k, double usual) {     // signed distance from the usual size, at the best fitting stack count
            double m = off(i, k) - usual, best = m; for (int s = 2; s <= SPELLS[k].stacks; s++) if (double q = m - std::log(s); std::fabs(q) < std::fabs(best)) best = q;
            return best; };
        auto price = [&](size_t i, Cand& x) {
            const SpellStep& s = SPELLS[x.step]; auto l = learnt.find(x.step); bool trained = l != learnt.end() && l->second.n >= 3;
            double cost = x.time;
            if (s.dyn && ref[i] <= 0) cost += 2.5;
            else if (s.dyn && !trained) cost += 1.5;
            else if (known[b[i].heal]) {
                double d = std::fabs(miss(i, x.step, trained ? l->second.v : 0)), z = d / (trained ? 0.10 : 0.22);
                cost += std::min(z * z / 2, 2 + z);          // buffs move a hit, so big misses cost less than squared
            }
            if (x.once && used.count(x.key)) cost += 5;
            return cost; };
        std::vector<bool> done(n, false);
        for (size_t round = 0; round < n; round++) {         // most certain hit first
            double bc = 1e9; size_t bi = n; int bk = -1; double bm = 0;
            for (size_t i = 0; i < n; i++) if (!done[i]) {
                double a = 1e9, z = 1e9; int k = -1;
                for (size_t j = 0; j < c[i].size(); j++) { c[i][j].cost = price(i, c[i][j]); if (c[i][j].cost < a) { a = c[i][j].cost; k = (int)j; } }
                for (size_t j = 0; j < c[i].size(); j++) if (std::string(SPELLS[c[i][j].step].label) != (k < 0 ? "" : SPELLS[c[i][k].step].label)) z = std::min(z, c[i][j].cost);
                if (bi == n || a < bc) { bc = a; bi = i; bk = k; bm = z - a; }
            }
            done[bi] = true; const Cand* x = bk >= 0 && bc < 9 ? &c[bi][bk] : nullptr;
            if (x) {
                used.insert(x->key);
                if (bm > 1 && (known[b[bi].heal] || SPELLS[x->step].dyn) && (!SPELLS[x->step].dyn || ref[bi] > 0)) {
                    Learnt& l = learnt[x->step]; double o = l.v + miss(bi, x->step, l.v);
                    if (l.n < 3 || std::fabs(o - l.v) < 0.35) { l.n++; l.v += (o - l.v) / std::min(l.n, 12); }
                    if (!SPELLS[x->step].dyn && !b[bi].pet) critical(l, o, b[bi].crit, b[bi].attack);
                }
            }
            out.push_back({b[bi], x ? SPELLS[x->step].label : b[bi].pet ? "Pet" : "Unknown"});
        }
    }
};
