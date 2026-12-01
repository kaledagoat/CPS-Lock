# v1.1.0
- New setting "Perfectly even clicks" (on by default): every gap between clicks is the same whole number of ticks, so straight fly and wave spam stay level. Before, a CPS that doesn't divide the game's 240 ticks evenly mixed gaps (35 CPS went 7 7 7 7 7 7 6), which made high-CPS spam wobble. The lock rounds down to the nearest rate it can hold evenly and the label shows it, e.g. "35 (34.3)"
- The lock follows the game's real tick rate instead of assuming 240, so it keeps the right CPS with a TPS bypass; the label shows the tick rate when it isn't 240

# v1.0.1
- Other mods' CPS counters now see the locked clicks: the lock runs before their click hooks, so dropped or moved clicks never reach them, and the lock's own clicks go through them like real ones
- The label now shows how fast you click (you) next to how many clicks the player actually gets (game), and stays visible with the lock off so you can compare

# v1.0.0
- CPS lock with even spacing (or plain dropping) and an optional perfect stream once you spam at the cap
- Hotkeys to toggle the lock and change the CPS in game, plus an on-screen CPS label
