// Build & run (no game needed):
//   clang++ -std=c++23 -Isrc tests/scheduler_test.cpp src/Scheduler.cpp -o scheduler_test && ./scheduler_test
//
// Plays scripted click patterns through the scheduler and checks what the game would receive.
#include "Scheduler.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace cl;

namespace {
    int failures = 0;
    void expect(bool ok, char const* what) {
        std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
        if (!ok) ++failures;
    }

    struct GameEvent {
        int tick;
        bool down;
    };

    struct Result {
        std::vector<GameEvent> events; // what the game saw, in order
        int doublePresses = 0;         // press while already down
        int doubleReleases = 0;        // release while already up
        bool stuckDown = false;        // still held at the end
        std::vector<int> spamTicks;    // ticks where the scheduler was streaming
    };

    // A player who presses at the given ticks and holds each press for `hold` ticks.
    Result play(LockConfig cfg, std::vector<int> const& presses, int hold, int endTick, int resetAt = -1) {
        Scheduler s;
        s.configure(cfg);
        Result r;
        bool down = false;
        auto apply = [&](int tick, bool d) {
            if (d && down) ++r.doublePresses;
            if (!d && !down) ++r.doubleReleases;
            down = d;
            r.events.push_back({ tick, d });
        };
        std::vector<GameEvent> user;
        for (int p : presses) {
            user.push_back({ p, true });
            user.push_back({ p + hold, false });
        }
        std::stable_sort(user.begin(), user.end(), [](auto const& a, auto const& b) { return a.tick < b.tick; });

        size_t u = 0;
        std::vector<bool> out;
        for (int t = 0; t <= endTick; ++t) {
            if (t == resetAt) s.reset();
            out.clear();
            s.collect(t, out);
            for (bool d : out) apply(t, d);
            if (s.spamming()) r.spamTicks.push_back(t);
            while (u < user.size() && user[u].tick == t) {
                auto e = user[u++];
                auto decision = e.down ? s.onPress(t) : s.onRelease(t);
                if (decision == Decision::PassThrough) apply(t, e.down);
            }
        }
        r.stuckDown = down;
        return r;
    }

    std::vector<int> pressTicks(Result const& r) {
        std::vector<int> out;
        for (auto const& e : r.events) if (e.down) out.push_back(e.tick);
        return out;
    }

    int minGap(std::vector<int> const& ticks) {
        int g = 1 << 30;
        for (size_t i = 1; i < ticks.size(); ++i) g = std::min(g, ticks[i] - ticks[i - 1]);
        return g;
    }

    std::vector<int> every(int start, int step, int count) {
        std::vector<int> v;
        for (int i = 0; i < count; ++i) v.push_back(start + i * step);
        return v;
    }
}

int main() {
    // ---- even spacing, player spamming faster than the lock (24 CPS vs 15)
    {
        LockConfig cfg;
        cfg.cps = 15;
        cfg.perfectSpam = false;
        auto r = play(cfg, every(0, 10, 48), 4, 600);
        auto p = pressTicks(r);
        std::printf("\nEven spacing, 24 CPS into a 15 lock: %zu presses, smallest gap %d ticks (lock = 16)\n", p.size(), minGap(p));
        expect(minGap(p) >= 15, "presses are never closer than the lock allows");
        expect(r.doublePresses == 0 && r.doubleReleases == 0 && !r.stuckDown, "every press has its own release, nothing stuck");
        expect(p.size() <= 2 * 15 + 2, "no more than 15 clicks a second get through");
    }

    // ---- even spacing, slower than the lock: untouched
    {
        LockConfig cfg;
        cfg.cps = 15;
        auto r = play(cfg, every(5, 40, 10), 6, 500);
        auto p = pressTicks(r);
        bool same = p == every(5, 40, 10);
        std::printf("\nEven spacing, 6 CPS into a 15 lock: %zu presses, unchanged %d\n", p.size(), same);
        expect(same && r.spamTicks.empty(), "clicks slower than the lock go through on their own tick, no stream");
    }

    // ---- even spacing, slightly too fast pair: second click moved later, not dropped
    {
        LockConfig cfg;
        cfg.cps = 15;
        cfg.perfectSpam = false;
        auto r = play(cfg, { 0, 10, 100 }, 3, 200);
        auto p = pressTicks(r);
        std::printf("\nEven spacing, clicks at 0, 10, 100: game got");
        for (int t : p) std::printf(" %d", t);
        std::printf("\n");
        expect(p.size() == 3 && p[1] == 16 && p[2] == 100, "a click that comes 6 ticks early is moved onto the rhythm (tick 16)");
        expect(r.doublePresses == 0 && r.doubleReleases == 0 && !r.stuckDown, "its release moves with it");
    }

    // ---- plain cap (even spacing off)
    {
        LockConfig cfg;
        cfg.cps = 15;
        cfg.evenSpacing = false;
        cfg.perfectSpam = false;
        auto r = play(cfg, every(0, 10, 48), 4, 600);
        auto p = pressTicks(r);
        bool untouched = std::all_of(p.begin(), p.end(), [](int t) { return t % 10 == 0; });
        std::printf("\nCap only, 24 CPS into a 15 lock: %zu presses, smallest gap %d\n", p.size(), minGap(p));
        expect(minGap(p) >= 16 && untouched, "too-fast clicks are dropped, the rest keep their own timing");
        expect(r.doublePresses == 0 && r.doubleReleases == 0 && !r.stuckDown, "dropped clicks' releases are dropped too");
    }

    // ---- perfect spam: player spams at ~17 CPS with a 15 lock
    {
        LockConfig cfg;
        cfg.cps = 15;
        std::vector<int> spam;
        int t = 0;
        for (int i = 0; i < 40; ++i) { spam.push_back(t); t += (i % 3 == 0) ? 12 : 15; } // uneven human spam ~17 CPS
        int last = spam.back();
        auto r = play(cfg, spam, 5, last + 200);
        auto p = pressTicks(r);
        // gaps once streaming
        std::vector<int> gaps;
        for (size_t i = 1; i < p.size(); ++i) if (p[i - 1] >= 30 && p[i] <= last) gaps.push_back(p[i] - p[i - 1]);
        bool perfect = !gaps.empty() && std::all_of(gaps.begin(), gaps.end(), [](int g) { return g == 16; });
        int after = 0;
        for (int x : p) if (x > last) ++after;
        std::printf("\nPerfect spam, uneven ~17 CPS into a 15 lock: %zu presses, stream gaps all 16 = %d, clicks after you stop = %d\n",
            p.size(), perfect, after);
        expect(perfect, "once at the cap, the clicks become a perfectly even 15 CPS stream");
        expect(after <= 1, "the stream stops right after the player stops");
        expect(r.doublePresses == 0 && r.doubleReleases == 0 && !r.stuckDown, "stream presses and releases stay paired");
    }

    // ---- perfect spam at a lock that isn't a whole number of ticks (13 CPS = 18.46 ticks)
    {
        LockConfig cfg;
        cfg.cps = 13;
        cfg.wholeTicks = false;
        auto r = play(cfg, every(0, 15, 80), 5, 1300);
        auto p = pressTicks(r);
        int inSecond = 0;
        for (int x : p) if (x >= 240 && x < 480) ++inSecond;
        std::printf("\nPerfect spam at 13 CPS (whole ticks off): %d clicks in one second\n", inSecond);
        expect(inSecond == 13, "the stream averages exactly the locked CPS");
    }

    // ---- perfectly even clicks: every gap identical, even when the CPS isn't a whole number of ticks
    for (double cps : { 35.0, 45.0, 13.0 }) {
        LockConfig cfg;
        cfg.cps = cps;
        auto r = play(cfg, every(0, 3, 400), 1, 1300); // spamming far past the cap
        auto p = pressTicks(r);
        std::vector<int> gaps;
        for (size_t i = 1; i < p.size(); ++i) if (p[i - 1] >= 60 && p[i] <= 1150) gaps.push_back(p[i] - p[i - 1]);
        bool same = !gaps.empty() && std::all_of(gaps.begin(), gaps.end(), [&](int g) { return g == gaps.front(); });
        int most = 0;
        for (size_t i = 0; i < p.size(); ++i) {
            int n = 0;
            for (size_t j = i; j < p.size() && p[j] < p[i] + 240; ++j) ++n;
            most = std::max(most, n);
        }
        Scheduler probe;
        probe.configure(cfg);
        std::printf("\nWhole ticks at %g CPS: every gap %d ticks = %d, runs at %.2f CPS, most in any second %d\n",
            cps, gaps.empty() ? 0 : gaps.front(), same, probe.effectiveCps(), most);
        expect(same, "every stream gap is the same number of ticks");
        expect(most <= static_cast<int>(cps), "never more clicks in a second than the lock");
        expect(r.doublePresses == 0 && r.doubleReleases == 0 && !r.stuckDown, "presses and releases stay paired");
    }

    // ---- a faster game (TPS bypass): the rhythm follows the real tick rate
    {
        LockConfig cfg;
        cfg.cps = 15;
        cfg.tickRate = 480;
        auto r = play(cfg, every(0, 6, 300), 2, 1900);
        auto p = pressTicks(r);
        std::vector<int> gaps;
        for (size_t i = 1; i < p.size(); ++i) if (p[i - 1] >= 120 && p[i] <= 1750) gaps.push_back(p[i] - p[i - 1]);
        bool all32 = !gaps.empty() && std::all_of(gaps.begin(), gaps.end(), [](int g) { return g == 32; });
        std::printf("\n15 CPS at 480 ticks a second: stream gaps all 32 ticks = %d\n", all32);
        expect(all32, "at 480 TPS a 15 CPS stream is a click every 32 ticks");
    }

    // ---- level restart while the stream holds the button
    {
        LockConfig cfg;
        cfg.cps = 15;
        auto r = play(cfg, every(0, 12, 10), 5, 300, 60);
        expect(r.doublePresses == 0 && r.doubleReleases == 0 && !r.stuckDown, "a restart mid-stream leaves nothing held");
    }

    std::printf("\n%s (%d failures)\n", failures ? "TESTS FAILED" : "ALL TESTS PASSED", failures);
    return failures ? 1 : 0;
}
