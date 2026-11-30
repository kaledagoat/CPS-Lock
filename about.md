# CPS Lock

Locks your clicks to a set **CPS** (clicks per second), mainly for spam.

## What it does

- **The lock:** the game never gets more clicks per second than you set.
- **Even spacing** (setting, on by default): clicks that come too fast are moved onto an exact rhythm at your locked CPS. They're only ever moved later, never earlier. Turn it off and too-fast clicks are dropped instead.
- **Perfect spam at the cap** (setting, on by default): when your clicking reaches the locked CPS, the mod takes over with a perfectly straight stream at exactly that CPS, for as long as you keep spamming. Slow down and your own clicks take over again.

## Keys

- <cy>F7</c>: lock on / off
- <cy>Page Up / Page Down</c>: raise / lower the locked CPS

All keys can be changed in the settings. A small label in the corner shows the lock, whether the stream is running, how fast you click (**you**) and how many clicks the player actually gets (**game**). With the lock on, **game** never goes over the lock.

The lock runs before other mods' click hooks, so CPS counters, replay bots and similar mods only see the clicks that get through. Counters that read your keyboard or mouse directly will still show how fast you click.
