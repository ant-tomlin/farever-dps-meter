// Replays a recorded csv through the spell matcher: replay <file.csv> [-v]
#include "../src/spells.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
int main(int n, char** a) {
    std::ifstream f(a[1]); std::string l; SpellGuess g; std::vector<Labelled> out; uint64_t last = 0; std::string me; std::set<std::string> pets;
    struct R { double s = 0; int n = 0, c = 0; }; std::map<std::string, R> d, h;
    while (std::getline(f, l)) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        std::vector<std::string> v; std::stringstream s(l); std::string x; while (std::getline(s, x, ',')) v.push_back(x);
        if (v.size() < 3 || !isdigit(v[0][0])) continue;
        uint64_t t = strtoull(v[0].c_str(), 0, 10); last = std::max(last, t);
        if (v[1] == "me") { me = v[2]; g.newZone(); }
        if (v[1] == "cast") g.cast(t, v[2], v[3] == "1", v.size() > 4 ? atoll(v[4].c_str()) : 0);
        if (v[1] == "pet") pets.insert(v[2]);
        if (v[1] == "status") g.status(t, v[4], atoll(v[3].c_str()), v[3] == v[2] || v[3] == me, pets.count(v[2]) ? atoll(v[2].c_str()) : 0);
        if ((v[1] == "dmg" || v[1] == "heal") && v.size() >= 8) g.hit({t, atoll(v[3].c_str()), atof(v[4].c_str()), v[5] == "1", v[6] == "1", v[1] == "heal", atoi(v[7].c_str()), 0, pets.count(v[2]) ? atoll(v[2].c_str()) : 0});
        if (last > 300) g.flush(last - 300, out);            // rows can be slightly out of order in the file
    }
    g.flush(last + 9999, out); double T = 0; printf("main %d crit +%.0f%% attacks +%.0f%% ", g.mainStat(), 100 * g.critBonus[0], 100 * g.critBonus[1]); printf("stats %.2f %.2f %.2f %.2f scale %.2f %.2f\n", g.stats()[0], g.stats()[1], g.stats()[2], g.stats()[3], g.scaleOf(0), g.scaleOf(1));
    for (auto& o : out) { R& r = (o.h.heal ? h : d)[o.label]; r.s += o.h.amount; r.n++; r.c += o.h.crit; if (!o.h.heal) T += o.h.amount;
        if (n > 2) printf("%llu %s%.0f%s a%d t%d -> %s\n", (unsigned long long)o.h.t, o.h.heal ? "+" : "", o.h.amount, o.h.crit ? "c" : "", o.h.affinity, o.h.attack, o.label.c_str()); }
    for (auto* m : {&d, &h}) { std::vector<std::pair<double, std::string>> v; for (auto& r : *m) v.push_back({-r.second.s, r.first}); std::sort(v.begin(), v.end());
        for (auto& r : v) printf("%5.1f%% %7.0f  %3d hits %2d crits  %s\n", m == &d ? -r.first / T * 100 : 0, -r.first, (*m)[r.second].n, (*m)[r.second].c, r.second.c_str()); puts(""); }
}
