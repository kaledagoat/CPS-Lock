#pragma once

#include <cstdint>
#include <deque>
#include <vector>

namespace cl {
    struct LockConfig {
        double cps = 15.0;          // the lock: never more clicks per second than this
        bool evenSpacing = true;    // re-space clicks onto an exact rhythm (off: drop clicks that come too fast)
        bool perfectSpam = true;    // when the player's clicking reaches the cap, take over with a perfect stream
        double spamPressShare = 0.5; // part of each perfect-spam click the button is held down (0..1)
        int maxBacklog = 2;          // even spacing: clicks that may wait for their slot before extra ones are dropped
        bool wholeTicks = true;      // every gap the same whole number of ticks (rounds the lock down to fit)
        double tickRate = 240.0;     // physics ticks per second (measured from the game)
    };

    enum class Decision : uint8_t {
        PassThrough, // hand the player's own input to the game unchanged
        Swallow,     // keep it from the game; the scheduler makes its own events
    };

    // Turns the player's presses and releases on one button into the clicks the game should see.
    // Works in physics ticks; has no game dependencies so it can be tested on its own.
    class Scheduler {
    public:
        void configure(LockConfig const& config);
        LockConfig const& config() const { return m_config; }

        // The player's own input, landing on `tick`.
        Decision onPress(int tick);
        Decision onRelease(int tick);

        // The events (true = press, false = release) to hand to the game at the start of `tick`.
        // Call once per tick with increasing ticks.
        void collect(int tick, std::vector<bool>& out);

        // Level restart, or the lock being switched off: queued clicks are forgotten and anything the
        // scheduler is holding down is let go on the next tick.
        void reset();

        bool gameHolding() const { return m_gameDown; }
        bool spamming() const { return m_spamActive; }
        // Presses the game received during the last second, for the on-screen counter.
        int clicksLastSecond(int tick) const;
        // Ticks between two clicks at the locked rate.
        double interval() const;
        // The rate the lock actually runs at (lower than the setting when whole ticks round it down).
        double effectiveCps() const;

    private:
        void emit(std::vector<bool>& out, int tick, bool down);
        bool reachedCap() const;
        void startSpam(int tick);

        LockConfig m_config;

        // what the game currently thinks the button is doing
        bool m_gameDown = false;
        bool m_releaseOnNextTick = false;
        std::deque<int> m_gamePresses;

        // the player's own presses (most recent last)
        std::deque<int> m_userPresses;

        // shared rhythm: exact time of the last press the game got
        double m_lastPress = -1e9;

        // cap / even spacing
        struct Queued {
            int tick;
            bool down;
        };
        std::deque<Queued> m_queue;
        int m_dropReleases = 0;     // releases to swallow because their press was dropped
        int m_shiftedReleases = 0;  // releases whose press was queued, so they are queued too
        int m_lastShift = 0;        // how far the last queued press was moved
        int m_lastQueuedPress = -1;

        // perfect spam
        bool m_spamActive = false;
        double m_nextSpamPress = 0.0;
        int m_spamPressedAt = 0;
        int m_lastUserPress = -1000000;
        int m_spamSwallowedPresses = 0; // player presses taken over by the stream, whose releases follow
    };
}
