# Farever DPS Meter

An in-game damage, healing and shielding meter addon for Farever (Windows). Works with Warrior, Rogue, Mage and Priest.

**Works with the Obral Ascent update.**

![Meter tab](docs/meter.png) ![Spells tab](docs/spells.png)

- Your damage, healing and shielding, in total and per second
- What each ally received from you
- A breakdown by spell
- Pets and summons count toward their owner
- Last fight or whole session

It shows **your own numbers only**, not your group's. Since the Obral Ascent update, the game sends damage to your PC in a new format, and in testing only your own hits arrived. Your teammates' damage never reaches your game, so there is nothing for a meter to read.

The meter only reads from the game and never connects to the internet.

## Before you install

- This is an unofficial fan project, not made or approved by Shiro Games. It loads into the game and hooks one function. **Use it at your own risk**, and check the game's rules first.
- Antivirus software may flag it, because it is an unsigned DLL that hooks a game. The full source is here if you would rather build it yourself.
- A game update can break it. If the game misbehaves after a patch, remove it first.

## Install

1. Close the game.
2. Download [farever-meter.zip](https://github.com/ant-tomlin/farever-dps-meter/releases/latest/download/farever-meter.zip). Older versions are on the [Releases page](https://github.com/ant-tomlin/farever-dps-meter/releases).
3. Put `dinput8.dll` in the folder that contains `Farever.exe`. In Steam: right click Farever, Manage, Browse local files.
4. Start the game. The meter appears on the left.

Only one `dinput8.dll` mod can be installed at a time. If that file is already there, it belongs to another mod, so back it up first.

**Uninstall:** close the game, then delete `dinput8.dll` and the `farever-meter` folder.

## Keys

| Key | Action |
|---|---|
| F8 | Switch between Meter and Spells |
| F9 | Switch between last fight and session |
| F10 | Hide or show |
| F11 | Unlock to drag, press again to lock |

Settings are in `farever-meter\meter.ini`: `x`, `y`, `scale` and `opacity` (percent), `keep_logs` and `csv`. Restart the game after editing.

## How accurate is it?

Totals and shields come straight from the game. **Damage and healing by spell are estimates**, because the game does not tell your computer which spell caused a hit. The meter works it out from timing, damage type and expected size. It gets better after a minute or so of fighting, and anything that fits nothing is listed as Unknown.

Only Priest has been tested in real play so far. The other classes pass simulated fights, so reports from them are very welcome.

Known limits:
- In duels, hits on other players count as healing.
- Spell names are in English only.

## Logs and privacy

Each session writes a `.log` to `farever-meter\logs` with fight summaries and your gear. Logs stay on your computer, but they include **character names, yours and other players'**, so check them before sharing.

Old logs are deleted when the game starts. The newest 20 sessions are kept, up to 50 MB in total. Change `keep_logs` to keep more or fewer sessions. Other files in that folder are never touched, so rename a log to keep it.

`csv=1` also records every event. Turn it on when reporting a wrong spell name.

## Building

Needs Bash and Python with `pip install ziglang`.

```
./build.sh            # everything goes into build/
PY=/path/to/python ./build.sh
```

Tests:

```
build/unit.exe                                  # totals, pets, matcher
build/classes.exe -v                            # simulated fight for each class
build/host.exe <libhl.dll> <meter_test.dll>     # the meter against a copy of the game's runtime
build/replay.exe <session.csv> [-v]             # a recorded csv through the spell matcher
```

After a balance patch, regenerate the spell table:

```
python3 tools/pak.py <game>/res.light.pak data.cdb data.cdb
python3 tools/gen_spells.py data.cdb src/spells_gen.h
```

| File | What it does |
|---|---|
| `src/meter.cpp` | Hook, reading the game, overlay, dinput8 forwarding |
| `src/tracker.h` | Fights, totals, allies, pets |
| `src/spells.h` | Works out which spell caused a hit |
| `src/logs.h` | Picks which old logs to delete |
| `src/spells_gen.h` | Generated from the game's data |

## Support

The meter is free, and every feature always will be. If it helps you, you can [leave a tip](https://buy.stripe.com/dRm14pa0s4Oj65Z5hS77O00) to support my work on it. Tips are optional and unlock nothing. They do not go to Shiro Games.

## License

MIT, see `LICENSE`. Uses [MinHook](https://github.com/TsudaKageyu/minhook), see `third_party/MinHook-LICENSE.txt`. Farever and its spell names and data belong to Shiro Games.
