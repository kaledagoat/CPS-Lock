#include "Scheduler.hpp"

#include <algorithm>
#include <cmath>

namespace cl {
    namespace {
        // How close to the cap the player's own clicking has to get to count as "reaching" it.
        constexpr double kCapTolerance = 0.10;
        // How many recent presses decide whether the player is at the cap.
        constexpr size_t kCapWindow = 3;
        // The perfect stream keeps going while the player keeps pressing at least this often (in clicks
        // at the locked rate). When they slow down or stop, at most one more stream click follows.
        constexpr double kSpamGrace = 1.5;
    }

    void Scheduler::configure(LockConfig const& config) {
        bool const spamWasOn = m_config.perfectSpam;
        m_config = config;
        m_config.tickRate = std::max(1.0, m_config.tickRate);
        // A click needs at least one tick down and one tick up.
        m_config.cps = std::clamp(m_config.cps, 0.5, m_config.tickRate / 2.0);
        m_config.spamPressShare = std::clamp(m_config.spamPressShare, 0.05, 0.95);
        m_config.maxBacklog = std::clamp(m_config.maxBacklog, 0, 10);
        if (spamWasOn && !m_config.perfectSpam && m_spamActive) {
            m_spamActive = false;
            if (m_gameDown) m_releaseOnNextTick = true;
        }
    }

    double Scheduler::interval() const {
        double const exact = m_config.tickRate / m_config.cps;
        if (!m_config.wholeTicks) return exact;
        // A gap that isn't a whole number of ticks can only be made by mixing longer and shorter ones
        // (35 CPS = 6.86 ticks: 7 7 7 7 7 7 6), which makes straight fly and wave spam wobble. Round up to
        // the next whole tick instead, so every gap is identical and the lock is never exceeded.
        return std::max(2.0, std::ceil(exact - 1e-6));
    }

    double Scheduler::effectiveCps() const {
        return m_config.tickRate / this->interval();
    }

    void Scheduler::emit(std::vector<bool>& out, int tick, bool down) {
        out.push_back(down);
        m_gameDown = down;
        if (down) m_gamePresses.push_back(tick);
    }

    int Scheduler::clicksLastSecond(int tick) const {
        int const window = static_cast<int>(std::lround(m_config.tickRate));
        int n = 0;
        for (int t : m_gamePresses) {
            if (t > tick - window) ++n;
        }
        return n;
    }

    bool Scheduler::reachedCap() const {
        if (m_userPresses.size() < kCapWindow) return false;
        double span = m_userPresses.back() - m_userPresses[m_userPresses.size() - kCapWindow];
        double averageGap = span / static_cast<double>(kCapWindow - 1);
        return averageGap <= this->interval() * (1.0 + kCapTolerance);
    }

    void Scheduler::startSpam(int tick) {
        m_spamActive = true;
        // Clicks still waiting for their slot are replaced by the stream; anything held is let go first.
        m_queue.clear();
        m_shiftedReleases = 0;
        m_nextSpamPress = std::max<double>(tick, m_lastPress + this->interval());
        if (m_gameDown) m_releaseOnNextTick = true;
    }

    Decision Scheduler::onPress(int tick) {
        m_userPresses.push_back(tick);
        while (m_userPresses.size() > 8) m_userPresses.pop_front();
        m_lastUserPress = tick;

        // ---- perfect spam: the player is clicking at (or past) the cap
        if (m_config.perfectSpam && (m_spamActive || this->reachedCap())) {
            if (!m_spamActive) this->startSpam(tick);
            ++m_spamSwallowedPresses;
            return Decision::Swallow;
        }

        double const iv = this->interval();

        // ---- plain cap: a click too soon after the last one is dropped, the rest go through untouched
        if (!m_config.evenSpacing) {
            if (tick + 0.5 < m_lastPress + iv) {
                ++m_dropReleases;
                return Decision::Swallow;
            }
            m_lastPress = tick;
            m_gameDown = true;
            m_gamePresses.push_back(tick);
            return Decision::PassThrough;
        }

        // ---- even spacing: the click waits for the next free slot on the rhythm (never earlier than
        // the player pressed). If the wait has grown too long, it's dropped instead.
        double const slot = std::max<double>(tick, m_lastPress + iv);
        if (slot - tick > m_config.maxBacklog * iv + 1e-9) {
            ++m_dropReleases;
            return Decision::Swallow;
        }
        m_lastPress = slot;
        int slotTick = std::max(static_cast<int>(std::lround(slot)), tick);
        if (slotTick == tick && m_queue.empty()) {
            m_gameDown = true;
            m_gamePresses.push_back(tick);
            return Decision::PassThrough;
        }
        m_queue.push_back({ slotTick, true });
        m_lastShift = slotTick - tick;
        m_lastQueuedPress = slotTick;
        ++m_shiftedReleases;
        return Decision::Swallow;
    }

    Decision Scheduler::onRelease(int tick) {
        if (m_spamSwallowedPresses > 0) {
            --m_spamSwallowedPresses;
            return Decision::Swallow;
        }
        if (m_dropReleases > 0) {
            --m_dropReleases;
            return Decision::Swallow;
        }
        if (m_shiftedReleases > 0) {
            // Its press was moved later, so the release moves with it (and always comes after it).
            --m_shiftedReleases;
            int at = std::max(tick + m_lastShift, m_lastQueuedPress + 1);
            if (!m_queue.empty()) at = std::max(at, m_queue.back().tick);
            m_queue.push_back({ at, false });
            return Decision::Swallow;
        }
        if (!m_queue.empty()) {
            m_queue.push_back({ std::max(tick, m_queue.back().tick), false });
            return Decision::Swallow;
        }
        m_gameDown = false;
        return Decision::PassThrough;
    }

    void Scheduler::collect(int tick, std::vector<bool>& out) {
        int const window = static_cast<int>(std::lround(m_config.tickRate));
        while (!m_gamePresses.empty() && m_gamePresses.front() <= tick - window) m_gamePresses.pop_front();

        if (m_releaseOnNextTick) {
            m_releaseOnNextTick = false;
            if (m_gameDown) this->emit(out, tick, false);
        }

        if (m_spamActive) {
            double const iv = this->interval();
            if (tick - m_lastUserPress > kSpamGrace * iv) {
                // The player slowed down or stopped: their own clicks take over again.
                m_spamActive = false;
                if (m_gameDown) this->emit(out, tick, false);
                return;
            }
            int const longest = std::max(1, static_cast<int>(std::floor(iv)) - 1);
            int const downTicks = std::clamp(static_cast<int>(std::lround(iv * m_config.spamPressShare)), 1, longest);
            if (m_gameDown && tick >= m_spamPressedAt + downTicks) this->emit(out, tick, false);
            if (!m_gameDown && tick >= static_cast<int>(std::lround(m_nextSpamPress))) {
                this->emit(out, tick, true);
                m_spamPressedAt = tick;
                m_lastPress = m_nextSpamPress;
                m_nextSpamPress += iv;
                // After a pause or a lag spike, carry on from now instead of bursting to catch up.
                if (m_nextSpamPress < tick + 1) m_nextSpamPress = tick + iv;
            }
            return;
        }

        while (!m_queue.empty() && m_queue.front().tick <= tick) {
            auto q = m_queue.front();
            m_queue.pop_front();
            this->emit(out, tick, q.down);
        }
    }

    void Scheduler::reset() {
        m_queue.clear();
        m_shiftedReleases = 0;
        m_spamActive = false;
        m_userPresses.clear();
        m_lastPress = -1e9;
        if (m_gameDown) m_releaseOnNextTick = true;
        // Releases still to come for presses that were swallowed stay swallowed.
    }
}
