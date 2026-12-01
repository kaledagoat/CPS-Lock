#include "Scheduler.hpp"

#include <Geode/binding/PlayLayer.hpp>
#include <Geode/loader/GameEvent.hpp>
#include <Geode/loader/Mod.hpp>
#include <Geode/loader/ModEvent.hpp>
#include <Geode/loader/SettingV3.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/ui/Label.hpp>
#include <Geode/ui/Notification.hpp>
#include <Geode/utils/casts.hpp>

#include <algorithm>
#include <cmath>
#include <deque>
#include <string>
#include <vector>

using namespace geode::prelude;

// ---------------------------------------------------------------------------------------------- state

namespace {
    constexpr int kJumpButton = 1;
    constexpr double kDefaultTickRate = 240.0; // GD 2.2 without a TPS bypass
    constexpr double kMinCps = 1.0;
    constexpr double kMaxCps = 120.0; // a click needs at least one tick down and one up

    cl::Scheduler g_players[2];
    int g_tick = 0;
    bool g_inTick = false;    // inside one of the game's physics ticks
    bool g_injecting = false; // handing the scheduler's own clicks to the game
    double g_timestamps[2] = { 0.0, 0.0 };

    // The game's real tick rate, measured from the length of its ticks (a TPS bypass changes it).
    double g_tickRate = kDefaultTickRate;
    std::vector<float> g_tickLengths;

    // Inputs the game hands over mid-tick apply on the current tick, otherwise on the next one.
    int currentTick() { return g_inTick ? g_tick : g_tick + 1; }

    // Presses during the last second of game time, for the label.
    struct ClickRate {
        std::deque<int> ticks;
        void add(int tick) { ticks.push_back(tick); }
        int count(int now) {
            int const window = static_cast<int>(std::lround(g_tickRate));
            while (!ticks.empty() && ticks.front() <= now - window) ticks.pop_front();
            return static_cast<int>(ticks.size());
        }
    };
    ClickRate g_yourClicks; // what you pressed (player 1)
    ClickRate g_gameClicks; // what player 1 actually received, counted where CPS counters count it

    Mod* mod() { return Mod::get(); }
    bool lockOn() { return mod()->getSettingValue<bool>("enabled"); }

    cl::LockConfig readConfig() {
        cl::LockConfig c;
        c.cps = std::clamp(mod()->getSettingValue<double>("cps"), kMinCps, kMaxCps);
        c.evenSpacing = mod()->getSettingValue<bool>("even-spacing");
        c.perfectSpam = mod()->getSettingValue<bool>("perfect-spam");
        c.spamPressShare = static_cast<double>(mod()->getSettingValue<int64_t>("spam-press-length")) / 100.0;
        c.maxBacklog = static_cast<int>(mod()->getSettingValue<int64_t>("max-backlog"));
        c.wholeTicks = mod()->getSettingValue<bool>("whole-ticks");
        c.tickRate = g_tickRate;
        return c;
    }

    // "15" or, when whole ticks round it down, "35 (34.3)".
    std::string describeLock(cl::Scheduler const& s) {
        double const set = s.config().cps;
        double const real = s.effectiveCps();
        return std::fabs(real - set) > 0.05 ? fmt::format("{:g} ({:.1f})", set, real) : fmt::format("{:g}", set);
    }

    // Keep the lock in step with the game's tick rate: a median of recent tick lengths, applied once it
    // has really changed (so one odd tick can't shift the rhythm).
    void noteTickLength(float dt) {
        if (!(dt > 0.f) || dt > 0.1f) return;
        g_tickLengths.push_back(dt);
        if (g_tickLengths.size() > 32) g_tickLengths.erase(g_tickLengths.begin());
        if (g_tickLengths.size() < 8) return;
        auto sorted = g_tickLengths;
        std::sort(sorted.begin(), sorted.end());
        double const rate = 1.0 / sorted[sorted.size() / 2];
        if (std::fabs(rate - g_tickRate) > g_tickRate * 0.01) {
            g_tickRate = rate;
            for (auto& s : g_players) {
                auto c = s.config();
                c.tickRate = rate;
                s.configure(c);
            }
        }
    }

    void applyConfig() {
        auto c = readConfig();
        for (auto& s : g_players) s.configure(c);
    }

    void resetAll() {
        for (auto& s : g_players) s.reset();
    }

    bool isLive(GJBaseGameLayer* layer) {
        auto play = typeinfo_cast<PlayLayer*>(layer);
        return play && play == PlayLayer::get();
    }

    bool lockApplies(int player) {
        return lockOn() && (player == 0 || mod()->getSettingValue<bool>("player-2"));
    }

    void toast(std::string text) {
        Notification::create(text, NotificationIcon::Info, 0.8f)->show();
    }
}

// ---------------------------------------------------------------------------------------------- input

class $modify(CLGameLayer, GJBaseGameLayer) {
    static void onModify(auto& self) {
        // Run before every other mod's handleButton hook (CPS counters, replay bots, input mods). Clicks
        // the lock drops or moves then never reach them, and everything after the lock sees exactly the
        // clicks the game gets.
        (void)self.setHookPriority("GJBaseGameLayer::handleButton", Priority::First);
    }

    void handleButton(bool down, int button, bool isPlayer1) {
        if (g_injecting || button != kJumpButton || !isLive(this)) {
            return GJBaseGameLayer::handleButton(down, button, isPlayer1);
        }
        int const player = isPlayer1 ? 0 : 1;
        int const tick = currentTick();
        if (down && player == 0) g_yourClicks.add(tick);
        if (!lockApplies(player)) {
            return GJBaseGameLayer::handleButton(down, button, isPlayer1);
        }

        auto decision = down ? g_players[player].onPress(tick) : g_players[player].onRelease(tick);
        if (decision == cl::Decision::PassThrough) {
            return GJBaseGameLayer::handleButton(down, button, isPlayer1);
        }
        g_timestamps[player] = m_timestamp;
    }

    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        if (isLive(this)) {
            ++g_tick;
            g_inTick = true;
            noteTickLength(dt);
            // Clicks the scheduler made for this tick go in before the game handles its input queue.
            // (Collected even while the lock is off, so anything it still holds gets let go.)
            std::vector<bool> events;
            for (int player = 0; player < 2; ++player) {
                events.clear();
                g_players[player].collect(g_tick, events);
                for (bool down : events) {
                    double saved = m_timestamp;
                    m_timestamp = g_timestamps[player];
                    g_injecting = true;
                    // Through the game's own entry point, so the click runs through every mod's
                    // handleButton hook (counters, bots...) before the game, like a real one.
                    static_cast<GJBaseGameLayer*>(this)->handleButton(down, kJumpButton, player == 0);
                    g_injecting = false;
                    m_timestamp = saved;
                }
            }
        }
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
        g_inTick = false;
    }
};

// ---------------------------------------------------------------------------------------------- counting

class $modify(CLPlayerObject, PlayerObject) {
    bool pushButton(PlayerButton button) {
        bool const result = PlayerObject::pushButton(button);
        if (button == PlayerButton::Jump) {
            auto play = PlayLayer::get();
            if (play && play->m_player1 == this) g_gameClicks.add(currentTick());
        }
        return result;
    }
};

// ---------------------------------------------------------------------------------------------- label

namespace {
    // Small corner readout: the lock, the stream state, how fast you click and how many clicks the
    // player actually gets. With the lock on, "game" should never go over the lock.
    class CpsReadout : public CCNode {
    public:
        static CpsReadout* create() {
            auto ret = new CpsReadout();
            if (ret->init()) {
                ret->autorelease();
                return ret;
            }
            delete ret;
            return nullptr;
        }

        bool init() override {
            if (!CCNode::init()) return false;
            m_label = geode::Label::create("", "bigFont.fnt");
            m_label->setAnchorPoint(ccp(0.f, 1.f));
            m_label->setScale(0.32f);
            this->addChild(m_label);
            this->scheduleUpdate();
            this->update(0.f);
            return true;
        }

        void update(float) override {
            bool show = mod()->getSettingValue<bool>("show-label");
            this->setVisible(show);
            if (!show) return;
            auto win = CCDirector::get()->getWinSize();
            this->setPosition(ccp(6.f, win.height - 26.f));
            auto const& s = g_players[0];
            int const you = g_yourClicks.count(g_tick);
            int const game = g_gameClicks.count(g_tick);
            if (lockOn()) {
                m_label->setText(fmt::format(
                    "CPS lock {}{}  |  you {}  game {}{}", describeLock(s), s.spamming() ? "  STREAM" : "", you, game,
                    std::fabs(g_tickRate - kDefaultTickRate) > 2.0 ? fmt::format("  |  {:.0f} TPS", g_tickRate) : std::string()
                ));
            }
            else {
                m_label->setText(fmt::format("CPS lock off  |  you {}  game {}", you, game));
            }
            m_label->setColor(mod()->getSettingValue<ccColor3B>("label-color"));
            m_label->setOpacity(static_cast<GLubyte>(std::clamp<int64_t>(mod()->getSettingValue<int64_t>("label-opacity"), 30, 255)));
        }

    private:
        geode::Label* m_label = nullptr;
    };
}

// ---------------------------------------------------------------------------------------------- level

class $modify(CLPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        g_tick = 0;
        g_yourClicks = {};
        g_gameClicks = {};
        for (auto& s : g_players) s = cl::Scheduler();
        applyConfig();
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        if (auto readout = CpsReadout::create()) {
            readout->setID("cps-readout"_spr);
            this->addChild(readout, 1000);
        }
        return true;
    }

    void resetLevel() {
        resetAll();
        PlayLayer::resetLevel();
    }

    void onQuit() {
        resetAll();
        PlayLayer::onQuit();
    }
};

// ---------------------------------------------------------------------------------------------- settings & keys

$on_mod(Loaded) {
    applyConfig();
    // Any setting change (CPS, spacing, stream...) takes effect right away, even mid-level.
    listenForAllSettingChanges([](std::string_view, std::shared_ptr<SettingV3>) { applyConfig(); });
    listenForSettingChanges<bool>("enabled", [](bool on) {
        if (!on) resetAll();
    });
}

$on_game(Loaded) {
    listenForKeybindSettingPresses("toggle-key", [](Keybind const&, bool down, bool repeat, double) {
        if (!down || repeat) return;
        bool on = !lockOn();
        mod()->setSettingValue<bool>("enabled", on);
        if (!on) resetAll();
        toast(on ? fmt::format("CPS lock on ({})", describeLock(g_players[0])) : std::string("CPS lock off"));
    });
    auto nudge = [](double direction) {
        double step = std::max(0.1, mod()->getSettingValue<double>("cps-step"));
        double cps = std::clamp(mod()->getSettingValue<double>("cps") + direction * step, kMinCps, kMaxCps);
        cps = std::round(cps * 10.0) / 10.0;
        mod()->setSettingValue<double>("cps", cps);
        applyConfig();
        toast(fmt::format("CPS lock: {}", describeLock(g_players[0])));
    };
    listenForKeybindSettingPresses("cps-up-key", [nudge](Keybind const&, bool down, bool, double) {
        if (down) nudge(+1.0);
    });
    listenForKeybindSettingPresses("cps-down-key", [nudge](Keybind const&, bool down, bool, double) {
        if (down) nudge(-1.0);
    });
}
