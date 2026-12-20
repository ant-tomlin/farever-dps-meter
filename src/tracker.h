// Pure bookkeeping: no Windows or game calls, so it can be unit tested.
#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <algorithm>

struct Ally { double heal = 0, shield = 0; };

struct Spell { double amount = 0; int hits = 0, crits = 0; };
enum { SP_DMG, SP_HEAL, SP_SHIELD, SP_N };

struct Totals {
    double dmg = 0, heal = 0, shield = 0;
    int hits = 0, crits = 0;
    std::map<int64_t, Ally> allies;
    std::map<std::string, Spell> spells[SP_N];
    bool empty() const { return dmg == 0 && heal == 0 && shield == 0; }
};

enum class Kind { Damage, Heal, Ignored };

struct Row { std::string name; double heal, shield; bool me; };

struct View {
    bool haveMe = false, inFight = false, hasFight = false;
    double seconds = 0;
    Totals t;
    std::vector<Row> rows;
};

class Tracker {
public:
    int64_t me = 0;
    Totals session, fight;
    double sessionSeconds = 0;
    int fightNo = 0;

    void hero(int64_t uid, const std::string& name, bool isMe) {
        if (!uid) return;
        heroes.insert(uid); pets.erase(uid);
        if (!name.empty()) names[uid] = name;
        if (isMe) { me = uid; mine.insert(uid); wasMe.insert(uid); }
    }
    // A creature appeared. Zones reuse ids, so whatever player had this one before is gone. True once it is known to be a pet.
    bool foe(int64_t uid, int64_t owner) {
        if (!uid || uid == me) return false;
        heroes.erase(uid); mine.erase(uid);
        int64_t r = root(owner);
        if (!owner || r == uid || !isHero(r)) { pets.erase(uid); return false; }
        pets[uid] = r; return true;
    }
    int64_t root(int64_t uid) const { auto i = pets.find(uid); return i == pets.end() ? uid : i->second; }   // a pet acts for its owner
    bool isPet(int64_t uid) const { return pets.count(uid) != 0; }
    bool isHero(int64_t uid) const { return heroes.count(uid) != 0; }
    bool isMine(int64_t uid) const { return mine.count(uid) != 0; }

    // A hit whose target is a player is a heal; everything else I cause is damage.
    Kind event(uint64_t now, int64_t src, int64_t dst, double amount, bool crit) {
        src = root(src); dst = root(dst);
        if (!isMine(src) || !(amount > 0)) return Kind::Ignored;
        bool heal = dst == src || isHero(dst);
        if (!heal && !active) begin(now);
        each([&](Totals& t) {
            if (heal) { t.heal += amount; t.allies[dst].heal += amount; }
            else { t.dmg += amount; t.hits++; if (crit) t.crits++; }
        });
        lastEvent = now;
        return heal ? Kind::Heal : Kind::Damage;
    }
    int currentFight() const { return active ? fightNo : 0; }
    // Spell names arrive a moment after the hit, so each one carries the fight it belongs to.
    void spell(int forFight, int kind, const std::string& name, double amount, bool crit) {
        auto add = [&](Totals& t) { Spell& s = t.spells[kind][name]; s.amount += amount; s.hits++; s.crits += crit; };
        add(session); if (forFight && forFight == fightNo) add(fight);
    }
    void shield(uint64_t now, int64_t dst, double amount) {
        if (!(amount > 0)) return;
        dst = root(dst);
        each([&](Totals& t) { t.shield += amount; t.allies[dst].shield += amount; });
        lastEvent = now;
    }
    // Returns true when a fight has just ended.
    bool tick(uint64_t now, bool inCombat) {
        if (inCombat) { if (!active) begin(now); lastCombat = now; return false; }
        if (!active) return false;
        uint64_t last = std::max(lastCombat, lastEvent);
        if (now < last + 3000) return false;
        active = false;
        // Heals cast after combat drops must not stretch the fight.
        endMs = std::max(lastCombat, start);
        if (endMs == start) endMs = std::max(lastEvent, start);
        sessionSeconds += (endMs - start) / 1000.0;
        return true;
    }
    double fightSeconds(uint64_t now) const {
        if (!fightNo) return 0;
        uint64_t e = active ? now : endMs;
        return e > start ? (e - start) / 1000.0 : 0;
    }
    std::string nameOf(int64_t uid) const {
        auto i = names.find(uid);
        return i == names.end() ? "Unknown" : i->second;
    }
    View view(uint64_t now, bool wantSession) const {
        View v;
        v.haveMe = me != 0; v.inFight = active; v.hasFight = fightNo > 0;
        v.t = wantSession ? session : fight;
        v.seconds = wantSession ? sessionSeconds + (active ? fightSeconds(now) : 0) : fightSeconds(now);
        std::map<std::string, Row> m;   // ids change between zones, names do not
        for (auto& a : v.t.allies) {
            bool self = wasMe.count(a.first) != 0;
            std::string n = self ? nameOf(me) : nameOf(a.first);
            Row& r = m.emplace(n, Row{n, 0, 0, self}).first->second;
            r.heal += a.second.heal; r.shield += a.second.shield;
        }
        for (auto& r : m) v.rows.push_back(r.second);
        std::sort(v.rows.begin(), v.rows.end(), [](const Row& a, const Row& b) { return a.heal + a.shield > b.heal + b.shield; });
        return v;
    }
private:
    std::set<int64_t> heroes, mine, wasMe;
    std::map<int64_t, int64_t> pets;                         // pet -> the player it belongs to
    std::map<int64_t, std::string> names;
    bool active = false;
    uint64_t start = 0, endMs = 0, lastCombat = 0, lastEvent = 0;
    void begin(uint64_t now) { active = true; start = now; endMs = now; lastCombat = 0; fight = Totals(); fightNo++; }
    template <class F> void each(F f) { f(session); if (active) f(fight); }
};

// A refreshed shield reports a new amount on the same status: only growth is new shielding.
struct ShieldMeter {
    double last = 0;
    double update(double amount) { double d = amount > last + 0.5 ? amount - last : 0; last = amount; return d; }
};
