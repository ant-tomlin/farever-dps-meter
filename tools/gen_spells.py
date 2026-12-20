#!/usr/bin/env python3
"""Builds src/spells_gen.h from the game's data.cdb. Rerun after a balance patch:
   python3 -I tools/pak.py <game>/res.light.pak data.cdb /tmp/data.cdb && python3 -I tools/gen_spells.py /tmp/data.cdb src/spells_gen.h"""
import json, re, sys
d = json.load(open(sys.argv[1])); S = {s['name']: s for s in d['sheets']}
L = lambda n: S[n].get('lines', [])
K = {s['id']: s for s in L('skill')}
AFF = {a['id']: i for i, a in enumerate(L('affinity'))}
APT = {a['id']: a for a in L('aptitude')}
PRIM = ['Strength', 'Dexterity', 'Faith', 'Intellect']
def prim(aps):
    """share of each primary stat that an item's aptitudes stand for"""
    v = [0.0] * 4
    for a in aps:
        for s in APT[a]['atbScaling']:
            if s.get('statGroup') == 0 and s['endAtb'] in PRIM: v[PRIM.index(s['endAtb'])] += 1
    t = sum(v); return [x / t for x in v] if t else None
owner = {}
for i in L('item'):
    p = prim([a['ref'] for a in i.get('aptitudes') or []])
    if p:
        for s in i.get('skills') or []:
            if i.get('level') != 50 and 'est' not in i['id']: owner.setdefault(s['skill'], p)
def name(k, depth=0):
    s = K[k]; n = (s.get('texts') or {}).get('name') or ''
    if not n or '::' in n:
        refs = (s.get('texts') or {}).get('refs') or {}; m = re.search(r'::(ref\d*)_name::', n)
        r = refs.get(m.group(1)) if m else None
        if r in K and depth < 4: return name(r, depth + 1)
        base = re.sub(r'_(Status|Buff|Stack|Shield|Mark|Proc|Recast|Auto|Debuff|Dot|Counter)\d*$', '', k)
        if base != k and base in K and depth < 4: return name(base, depth + 1)
        n = re.sub(r'^(Priest|Warrior|Mage|Rogue)_(Talent_)?', '', k).replace('_', ' '); n = re.sub(r'(?<=[a-z])(?=[A-Z])', ' ', n)
    return n
def val(v, vars_, dflt=0.0):
    if isinstance(v, str): v = vars_.get(v)
    return float(v) if isinstance(v, (int, float)) else dflt
LABEL = {'Scepter_Storm_Passive': 'Storm Mark'}   # the same blast under two names
rows = []
for k, s in K.items():
    ty = s.get('type'); attack = ty in (0, 1, 2, 3, 4)
    vars_ = s.get('vars') or {}; status = s.get('nature') == 4
    src = owner.get(k) or owner.get(re.sub(r'_(Status|Mark|Sub\w*|Recast|Shield\w*)\d*$', '', k))
    if not src:
        for o in owner:                       # sub skills share their weapon's prefix
            if len(o) > 8 and k.startswith('_'.join(o.split('_')[:2]) + '_'): src = owner[o]; break
    flies = any((st.get('props') or {}).get('projectile') for st in s.get('steps') or [])
    # The cast bar can outlast the skill itself. Charged skills hit harder the longer they are held (holdSteps stages).
    bars = [t for t in s.get('steps') or [] if t.get('type') == 3]
    bar = max([val(t.get('duration'), vars_) for t in bars] or [0.0])
    stages = max([(((t.get('props') or {}).get('casting') or {}).get('holdSteps') or 0) for t in bars] or [0])
    casttime = val(s.get('duration'), vars_)
    if stages or not casttime or bar - casttime > 1: casttime = max(casttime, bar)     # the matcher absorbs smaller gaps
    for st in s.get('steps') or []:
        loop = (st.get('props') or {}).get('loop') or {}; tick = val(loop.get('tick'), vars_)
        dur = val(st.get('duration'), vars_)
        if dur < 0: dur = val(s.get('duration'), vars_, 10.0)
        ticks = max(1, round(dur / tick)) if tick and dur else 1
        for e in st.get('effects') or []:
            if e.get('effect') not in (0, 1): continue
            co = [0.0] * 6; foe = False          # Str Dex Faith Int | weapon power (item unknown) | vitality or health
            for c in e.get('scaling') or []:
                cond = c.get('conds') or {}
                if cond.get('maxRank') and cond['maxRank'] < 3: continue
                a, r = c.get('atb'), c.get('ratio') or 0
                if a in PRIM: co[PRIM.index(a)] += r
                elif a == 'WeaponPower':
                    if src: co[:4] = [x + r * y for x, y in zip(co[:4], src)]
                    else: co[4] += r
                elif a == 'AllAttributes': co[:4] = [x + r / 4 for x in co[:4]]
                elif a in ('Vitality', 'MaxHealth'): co[5] += r * (3 if a == 'MaxHealth' else 1)
                else: foe = True
            if foe and not any(co): continue
            dyn = not any(co)                    # no formula: the spell's script sets the amount
            if dyn and e.get('dynVal') is None and not status: continue
            if loop.get('flags', 0) & 1: co = [x / ticks for x in co]
            proj = flies; after = casttime if st.get('on') in (7, 2) and casttime > 0 and not status else 0.0
            stage = (st.get('cond') or {}).get('castHoldStep')
            if stages and stage and after: after = bar * stage / stages
            most = ((s.get('props') or {}).get('status') or {}).get('maxStacks') or 1     # ScaleWithStacks: one hit, times the stacks used
            stacks = (10 if most < 0 else min(most, 10)) if (e.get('flags') or 0) & 1 else 1
            # `on` 13 = only played by the spell's script, 0/7 = runs with the cast
            rows.append((k, name(k), AFF.get(e.get('affinity'), -1), e['effect'], attack, status, dyn, st.get('on') == 13,
                         val(st.get('delay'), vars_), dur if tick or st.get('type') == 4 and dur else 0.0, tick, proj, after, co, stacks))
# Flasks and food heal through their own scripts, when the cast bar ends.
for k, lab in (('ConsumeFlask', 'Flask'), ('ConsumeFood', 'Food')):
    if k in K: rows.append((k, lab, -1, 1, False, False, True, False, 0.0, 0.0, 0.0, False, max(val(t.get('duration'), {}) for t in K[k]['steps'] if t.get('type') == 3), [0.0] * 6, 1))
esc = lambda t: json.dumps(t, ensure_ascii=False)
with open(sys.argv[2], 'w', encoding='utf8') as f:
    f.write('// Generated by tools/gen_spells.py from the game data. Do not edit.\n#pragma once\n'
            'struct SpellStep { const char *kind, *label; int affinity; bool heal, attack, status, dyn, scripted; float delay, span, tick; bool proj; float after; float co[6]; int stacks; };\n'
            'static const SpellStep SPELLS[] = {\n')
    b = lambda x: 'true' if x else 'false'
    for r in rows:
        lab = LABEL.get(r[0]) or ('Basic attacks' if re.search(r'_Base_Attack\d*$', r[0]) else r[1])
        f.write('{%s,%s,%d,%s,%s,%s,%s,%s,%.3ff,%.3ff,%.3ff,%s,%.2ff,{%s},%d},\n' % (esc(r[0]), esc(lab), r[2], b(r[3] == 1), b(r[4]), b(r[5]), b(r[6]), b(r[7]), r[8], r[9], r[10], b(r[11]), r[12], ','.join('%.4ff' % x for x in r[13]), r[14]))
    f.write('};\n// Every spell name, for shields and casts.\nstruct SpellName { const char *kind, *label; };\nstatic const SpellName SPELL_NAMES[] = {\n')
    for k, s in K.items():
        if re.match(r'Priest_|Warrior_|Mage_|Rogue_|Trinket|Infusion|Enchant|Stone|Infused', k) or k in owner or (s.get('type') in (7, 8, 24)):
            f.write('{%s,%s},\n' % (esc(k), esc(name(k))))
    f.write('};\n')
print(len(rows), 'steps', AFF)
