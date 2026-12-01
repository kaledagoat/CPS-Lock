# CPS Lock

A Geode mod for Geometry Dash 2.2 (built against **Geode SDK v6.1.0 / GD 2.2091**) that locks your clicks to a set CPS, mainly for spam.

- **Even spacing** (default): clicks faster than the lock are moved onto an exact rhythm at the locked CPS. They are only ever moved later; a click that would have to wait more than *Even spacing: clicks that may wait* slots is dropped. Off: too-fast clicks are dropped and the rest keep their exact timing.
- **Perfect spam at the cap** (default): once your last three presses average at least the locked rate (within 10%), the mod takes over with a perfectly even stream at exactly the locked CPS (non-integer tick intervals are spread so the average is exact). It stops within one stream click of you slowing down or stopping.
- Works per physics tick (240 per second), on player 1's jump button (player 2 optional). Clicks the mod makes are handed to the game through its own `handleButton`, at the start of the tick they belong to.
- **Perfectly even clicks** (default): the interval is rounded up to a whole number of ticks so every gap is identical (rounds the lock down, never above it). The tick rate is measured from `processCommands`' tick length, so a TPS bypass keeps the CPS right.
- Keys: **F7** toggles, **Page Up / Page Down** change the CPS (step is a setting). Optional corner label: `you` = your presses, `game` = presses `PlayerObject::pushButton` received, both over the last second.
- The `handleButton` hook runs at `Priority::First` and the lock's own clicks go back in through the game's entry point, so other mods hooked on `handleButton` or later (CPS counters, bots) see exactly the clicks the game gets.

## Layout

| File | What it does |
|---|---|
| `src/Scheduler.cpp` | The lock itself: no game dependencies, fully testable |
| `src/main.cpp` | Hooks (`GJBaseGameLayer::handleButton`, `processCommands`, `PlayerObject::pushButton`, `PlayLayer`), settings, keys, label |
| `tests/scheduler_test.cpp` | Scripted click patterns checked against what the game receives |

Run the tests without the game: `clang++ -std=c++23 -Isrc tests/scheduler_test.cpp src/Scheduler.cpp -o scheduler_test && ./scheduler_test`

## Building

Push to GitHub: `.github/workflows/multi-platform.yml` builds Windows, macOS, iOS and Android with `geode-sdk/build-geode-mod`. Download **Build Output** from the Actions tab and put the `.geode` file in your Geode `mods` folder. Locally: `geode build`.

Status: the lock logic is unit-tested and the mod compiles against the Geode v6.1.0 headers; it hasn't been run in the game yet.
