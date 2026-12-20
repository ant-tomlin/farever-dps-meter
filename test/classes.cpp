// Plays a made up rotation for each class, with gear stats, armour and crit sizes the matcher is not told about,
// and checks how much of the damage ends up under the right name.
#include "../src/spells.h"
#include <cstdio>
#include <random>
struct Use { const char* kind; double every; bool status; int64_t pet; };
struct Class { const char* name; int main; double stat[4]; double critSpell, critAttack, armour[2]; std::vector<Use> uses; };
int main(int n, char**) {
    const Class C[] = {
        {"Warrior", 0, {210, 95, 60, 60}, 0.62, 0.80, {0.60, 0.75}, {{"Sword_Base_Attack", 1.1, false, 0}, {"Sword_Craft_Combo", 4.3, false, 0}, {"Sword_Start_Skill1", 8.9, false, 0}, {"Warrior_Rage_Strike", 6.1, false, 0}, {"Warrior_Charge", 15.7, false, 0}, {"Warrior_SurgingForce", 21.3, false, 0}}},
        {"Rogue", 1, {120, 230, 60, 60}, 0.75, 1.00, {0.70, 0.80}, {{"Axe_Base_Attack", 1.0, false, 0}, {"Axe_Boomerang_Combo", 4.1, false, 0}, {"Axe_Boomerang_Skill1", 7.7, false, 0}, {"Rogue_Shadowstep", 13.9, false, 0}, {"Rogue_Poison_DeadlyStatus", 1.0, true, 0}}},
        {"Mage", 3, {60, 60, 130, 240}, 0.50, 0.50, {0.80, 0.65}, {{"Staff_Base_Attack", 1.3, false, 0}, {"Mage_StaticNova", 11.3, false, 0}, {"Mage_Talent_MagicBurnMark_Burn", 2.0, true, 0}, {"Mage_Conduit_Projectile", 3.7, false, 0}, {"Mage_SparkGolem_StaticNova", 9.1, false, 77}, {"Mage_SparkGolem_RayOfSpark", 6.3, false, 77}}},
        {"Priest", 2, {120, 60, 220, 90}, 0.54, 0.70, {0.70, 0.75}, {{"Mace_Base_Attack", 1.1, false, 0}, {"Mace_Benediction_Combo", 4.3, false, 0}, {"Mace_Benediction_Skill1", 6.7, false, 0}, {"Priest_RadiantVerdict", 16.1, false, 0}, {"Priest_Prayer_Smite", 8.3, false, 0}, {"Priest_FaithfulWinds", 25.7, false, 0}}},
    };
    int bad = 0;
    for (auto& c : C) {
        std::mt19937 r(7); auto u = [&](double a, double b) { return std::uniform_real_distribution<double>(a, b)(r); };
        struct Ev { uint64_t t; int k; std::string kind; int64_t pet; SpellHit h; std::string want; }; std::vector<Ev> ev;
        std::string intro = std::string(c.name) + "_Talent_Intro"; for (int i = 0; i < 5; i++) ev.push_back({(uint64_t)(100 + i), 0, intro, 0, {}, ""});
        SpellGuess g; std::vector<std::pair<uint64_t, std::string>> want; const uint64_t END = 240000;
        for (auto& x : c.uses) {
            std::vector<const SpellStep*> st; for (auto& s : SPELLS) if (!strcmp(s.kind, x.kind) && !s.heal && !s.dyn && !s.scripted) st.push_back(&s);
            if (st.empty()) { printf("%s: no usable step for %s\n", c.name, x.kind); bad++; continue; }
            if (x.status) g.status(900, x.kind, 9, false, x.pet);
            for (double t = 1000 + u(0, 900); t < END; t += x.every * 1000 * u(0.95, 1.1)) {
                uint64_t b = (uint64_t)t; if (!x.status) ev.push_back({b, 0, x.kind, x.pet, {}, ""});
                for (auto s : st) {
                    double v = s->co[4] * 200 + s->co[5] * 300; for (int k = 0; k < 4; k++) v += s->co[k] * c.stat[k];
                    bool crit = u(0, 1) < 0.3; v *= c.armour[s->affinity > 1] * u(0.98, 1.02) * (crit ? 1 + (s->attack ? c.critAttack : c.critSpell) : 1);
                    uint64_t at = b + (x.status ? 0 : (uint64_t)((s->delay + s->after) * 1000 + 130));
                    if (v > 0) ev.push_back({at, 1, "", x.pet, {at, 9, v, crit, s->attack, false, s->affinity + 1, 0, x.pet}, s->label});
                }
            }
        }
        std::stable_sort(ev.begin(), ev.end(), [](const Ev& a, const Ev& b) { return a.t < b.t; });
        std::map<std::pair<uint64_t, double>, std::string> truth; std::vector<Labelled> out;
        for (auto& e : ev) { if (e.k) { truth[{e.h.t, e.h.amount}] = e.want; g.hit(e.h); } else g.cast(e.t, e.kind, true, e.pet); if (e.t > 300) g.flush(e.t - 1, out); }
        g.flush(END + 9999, out); double all = 0, ok = 0; std::map<std::string, double> wrong;
        for (auto& o : out) { all += o.h.amount; auto& w = truth[{o.h.t, o.h.amount}]; if (w == o.label) ok += o.h.amount; else wrong[w + " -> " + o.label] += o.h.amount; }
        bool pass = g.mainStat() == c.main && ok / all > 0.9; bad += !pass;
        printf("%-8s main stat %s  right name for %.1f%% of damage  crit +%.0f%%/+%.0f%% (real +%.0f%%/+%.0f%%)  %s\n", c.name, g.mainStat() == c.main ? "ok" : "WRONG", 100 * ok / all, 100 * g.critBonus[0], 100 * g.critBonus[1], 100 * c.critSpell, 100 * c.critAttack, pass ? "passed" : "FAILED");
        if (n > 1) for (auto& w : wrong) printf("     %5.1f%% %s\n", 100 * w.second / all, w.first.c_str());
    }
    return bad;
}
