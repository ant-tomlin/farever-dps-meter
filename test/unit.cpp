#include "../src/tracker.h"
#include "../src/spells.h"
#include "../src/logs.h"
#include <cstdio>
static int bad;
#define CHECK(c) do { if (!(c)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
int main() {
    Tracker t; t.hero(1, "Alice", true); t.hero(2, "Bob", false); t.hero(3, "", false);
    CHECK(t.event(1000, 2, 99, 50, false) == Kind::Ignored);          // someone else's hit
    CHECK(t.event(1000, 1, 99, 0, false) == Kind::Ignored);
    CHECK(t.event(1000, 1, 2, 10, false) == Kind::Heal); CHECK(t.fightNo == 0);   // healing alone opens no fight
    CHECK(t.event(2000, 1, 99, 100, true) == Kind::Damage); CHECK(t.fightNo == 1);
    t.tick(2050, true); t.event(3000, 1, 2, 40, false); t.event(3000, 1, 1, 5, false); t.event(3000, 1, 3, 7, false); t.shield(4000, 2, 300);
    CHECK(!t.tick(12000, true)); CHECK(!t.tick(13000, false)); CHECK(t.tick(15100, false)); CHECK(!t.tick(15200, false));
    CHECK(t.fightSeconds(99999) == 10.0); CHECK(t.sessionSeconds == 10.0);
    View v = t.view(99999, false); CHECK(v.t.dmg == 100 && v.t.heal == 52 && v.t.shield == 300 && v.t.crits == 1);
    CHECK(v.rows.size() == 3 && v.rows[0].name == "Bob" && v.rows[0].heal == 40 && v.rows[0].shield == 300);
    CHECK(t.view(99999, true).t.heal == 62);
    t.hero(11, "Alice", true); t.hero(12, "Bob", false);          // new ids after a zone change
    t.event(100000, 11, 12, 8, false); v = t.view(100000, true);
    CHECK(v.rows.size() == 3); CHECK(v.rows[0].heal == 58); CHECK(t.event(100000, 11, 99, 1, false) == Kind::Damage);
    CHECK(t.fightNo == 2 && t.fight.heal == 0);
    ShieldMeter s; CHECK(s.update(300) == 300); CHECK(s.update(120) == 0); CHECK(s.update(300) == 180); CHECK(s.update(300) == 0); CHECK(s.update(0) == 0);
    t.spell(2, SP_DMG, "Conquer", 50, true); t.spell(1, SP_DMG, "Conquer", 7, false);   // a late name from an older fight
    CHECK(t.fight.spells[SP_DMG]["Conquer"].amount == 50 && t.session.spells[SP_DMG]["Conquer"].amount == 57 && t.session.spells[SP_DMG]["Conquer"].crits == 1);
    { std::vector<LogFile> f = {{L"20260101-000000.log", 10}, {L"20260101-000000.csv", 10}, {L"20260102-000000.log", 10}, {L"20260103-000000.log", 10}, {L"notes.txt", 999}, {L"my-best-fight00.log", 999}, {L"20260101-000000.txt", 999}};
      auto d = logsToDelete(f, 2, 1000); CHECK(d.size() == 2 && d[0].substr(0, 15) == L"20260101-000000" && d[1].substr(0, 15) == L"20260101-000000");
      CHECK(logsToDelete(f, 9, 1000).empty()); CHECK(logsToDelete(f, 9, 15).size() == 3); CHECK(logsToDelete(f, 0, 1000).size() == 4); }
    // Pets act for their owner, and a reused id never keeps its old meaning.
    { Tracker p; p.hero(1, "Alice", true); p.hero(2, "Bob", false);
      CHECK(p.event(1000, 50, 99, 10, false) == Kind::Ignored);
      CHECK(p.foe(50, 1)); CHECK(p.foe(60, 2)); CHECK(!p.foe(99, 0)); CHECK(!p.foe(70, 99));
      CHECK(p.event(1000, 50, 99, 10, false) == Kind::Damage); CHECK(p.event(1000, 60, 99, 10, false) == Kind::Ignored);
      CHECK(p.event(1000, 1, 50, 5, false) == Kind::Heal); CHECK(p.event(1000, 1, 60, 7, false) == Kind::Heal);
      View w = p.view(2000, true); CHECK(w.t.dmg == 10 && w.t.heal == 12 && w.rows.size() == 2 && w.rows[0].name == "Bob" && w.rows[0].heal == 7 && w.rows[1].me);
      CHECK(!p.foe(2, 0)); CHECK(p.event(3000, 1, 2, 5, false) == Kind::Damage);                  // a mob now has Bob's old id
      CHECK(!p.foe(50, 0)); CHECK(p.event(3000, 50, 99, 5, false) == Kind::Ignored);
      p.hero(8, "Alice", true); CHECK(!p.foe(1, 0)); CHECK(p.event(3000, 1, 99, 5, false) == Kind::Ignored); }
    { SpellGuess c; CHECK(c.mainStat() == 2); for (int i = 0; i < 3; i++) c.cast(i, "Mage_RayOfSpark", true); CHECK(c.mainStat() == 3);
      c.cast(9, "Warrior_BattleShoutStatus", true); CHECK(c.mainStat() == 3); }                   // a friend's buff is not my class
    { SpellGuess z; std::vector<Labelled> o;                        // buffs end with the zone, and stacked heals keep their name
      for (int i = 0; i < 40; i++) { uint64_t b = 1000 + i * 4000; int a = z.status(b - 500, "Mace_Benediction_Status", 1, true);
        z.cast(b, "Priest_Prayer_Life", true); z.hit({b + 130, 1, 200, false, false, true, 9}); z.hit({b + 900, 1, 40.0 * (1 + i % 5), false, false, true, 9}); z.statusEnd(a, b + 900); z.flush(b + 3000, o); }
      int ben = 0, life = 0; for (auto& x : o) { ben += x.label == "Benediction"; life += x.label == "Prayer: Life"; } CHECK(ben == 40 && life == 40);
      z.status(400000, "Sword_Craft_Passive_Status", 1, true); z.newZone(); z.hit({500000, 1, 15, false, false, true, 9}); o.clear(); z.flush(510000, o); CHECK(o.size() == 1 && o[0].label == "Unknown"); }
    { SpellGuess r; std::vector<Labelled> o;                        // charged skills land when released, food and flasks when the bar ends
      for (int i = 0; i < 12; i++) { uint64_t b = 1000 + i * 9000; r.cast(b, "Warrior_Rage_Strike", true); r.hit({b + 430, 9, 112, false, false, false, 2});
        r.cast(b + 1500, "GA_Craft_Skill1", true); r.hit({b + 1500 + (i % 3 ? 3450u : 2500u), 9, i % 3 ? 420.0 : 280.0, false, false, false, 2}); r.flush(b + 8000, o); }
      r.cast(200000, "ConsumeFlask", true); r.hit({201080, 1, 100, false, false, true, 0}); r.cast(210000, "ConsumeFood", true); r.hit({213050, 1, 100, false, false, true, 0}); r.flush(220000, o);
      std::map<std::string, int> m; for (auto& x : o) m[x.label]++; CHECK(m["Rampage"] == 12 && m["Raging Smash"] == 12 && m["Flask"] == 1 && m["Food"] == 1); }
    // A scripted rotation with known answers: two spells close together, plus a buff that adds a hit to every swing.
    SpellGuess g; std::vector<Labelled> out; int aura = g.status(900, "Priest_Talent_PurgingStrikes_Status", 1, true); CHECK(aura > 0);
    CHECK(std::string(spellLabel("Sword_Craft_Skill1")) == "Conquer"); CHECK(!spellLabel("Nope"));
    for (int i = 0; i < 30; i++) {
        uint64_t b = 1000 + i * 4000;
        g.cast(b, "Sword_Base_Attack", true); g.hit({b + 300, 9, 26, false, true, false, 2}); g.hit({b + 300, 9, 30, false, false, false, 3});
        g.cast(b + 1000, "Sword_Craft_Skill1", true); g.hit({b + 1180, 9, 337, false, false, false, 2}); g.hit({b + 1180, 8, 337 * 1.54, true, false, false, 2});
        g.cast(b + 1100, "Shield_Avalanche_Skill1", true); g.hit({b + 1530, 9, 400, false, false, false, 3});
        g.flush(b + 3900, out);
    }
    g.hit({200000, 9, 5000, false, false, false, 1}); g.flush(300000, out);   // nothing was cast that could do this
    std::map<std::string, int> n; for (auto& o : out) n[o.label]++;
    CHECK(out.size() == 151); CHECK(n["Basic attacks"] == 30); CHECK(n["Purging Strikes"] == 30); CHECK(n["Conquer"] == 60); CHECK(n["Avalanche"] == 30); CHECK(n["Unknown"] == 1);
    if (bad) printf("%d FAILED\n", bad); else printf("unit tests passed\n");
    return bad;
}
