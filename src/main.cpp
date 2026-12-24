#include <Geode/Geode.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <Geode/ui/Notification.hpp>
#include <Geode/binding/LevelSettingsObject.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include "PauseControls.hpp"
#include "DeferredGate.hpp"
#include "SchedulerAudit.hpp"
#include "AttemptEffects.hpp"
#include "NativeRetry.hpp"
#include "RuntimeCrash.hpp"
#include "Agent.hpp"
#include "Sensors.hpp"
#include "Pacing.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>

using namespace geode::prelude;
namespace {
struct Session {
    PlayLayer* owner = nullptr;
    Ref<PlayLayer> ownerLifetime;
    bool initialReset = true;
    gdai::NativeRetry nativeRetry;
    gdai::SchedulerAudit schedulerAudit;
    std::unique_ptr<gdai::Evolution> evolution;
    gdai::Brain playback;
    gdai::Pacing pacing;
    Ref<CCLabelBMFont> status;
    std::filesystem::path modelPath;
    uint64_t fingerprint = 0, tick = 0, maxTicks = 0, maxAttempts = 0;
    int decisionTicks = 4;
    double progress = 0, savedFitness = -1;
    bool active = false, training = false, injecting = false, held = false;
    bool resetting = false, pending = false, completed = false, resync = false;
    bool awaitingReset = false;
    bool originalTestMode = false, restoreTestMode = false;
} session;
gdai::DeferredGate transitionGate;
gdai::RuntimeCrash runtimeCrash;

bool ours(GJBaseGameLayer* layer) { return session.owner && layer == static_cast<GJBaseGameLayer*>(session.owner); }
bool paused() { return session.owner && (session.owner->m_isPaused || session.pacing.paused()); }

void cancelRestart() {
    if (!session.owner) return;
    auto method = static_cast<void (CCObject::*)()>(&PlayLayer::delayedResetLevel);
    session.owner->unschedule(reinterpret_cast<cocos2d::SEL_SCHEDULE>(method));
}
// Use an explicit global helper name: CCObject::release() frees the level.
void releaseBotInput() {
    if (!session.owner) return;
    session.injecting = true;
    session.owner->handleButton(false, 1, true);
    session.injecting = false;
    session.held = false;
}
void stop(std::string const& message) {
    if (session.owner && session.ownerLifetime.data() == session.owner)
        gdai::retirePlayerActions(session.owner);
    runtimeCrash.disarm();
    bool nativeDeath = session.nativeRetry.waiting();
    session.nativeRetry.reset();
    transitionGate.cancel();
    session.active = false;
    session.pending = false;
    session.awaitingReset = false;
    if (!nativeDeath) cancelRestart();
    if (session.owner && PlayLayer::get() == session.owner) ::releaseBotInput();
    else session.held = false;
    if (session.status) { session.status->removeFromParent(); session.status = nullptr; }
    log::info("GD-AI: {}", message);
    Notification::create(message, NotificationIcon::Info, 4.f)->show();
}
void restartNow() {
    if (!session.owner) return;
    auto owner = session.owner;
    session.awaitingReset = false;
    cancelRestart();
    session.resetting = true;
    bool initial = session.initialReset;
    session.initialReset = false;
    session.schedulerAudit.inspect("before restart");
    if (initial) owner->fullReset();
    else owner->resetLevel(); // Match the native normal-mode death retry.
    if (session.owner == owner) {
        session.schedulerAudit.inspect("after restart");
        session.resetting = false;
    }
}

gdai::Observation observe(PlayLayer* layer) {
    gdai::Observation result{};
    auto p = layer->m_player1;
    if (!p) return result;
    auto x = p->getPositionX(), y = p->getPositionY();
    result[0] = layer->getCurrentPercent() / 100.0;
    result[1] = std::clamp(double(y) / 900.0, -1.0, 1.0);
    result[2] = std::clamp(p->m_yVelocity / 20.0, -1.0, 1.0);
    result[3] = p->m_isOnGround ? 1 : -1;
    result[4] = p->m_isUpsideDown ? -1 : 1;
    result[5] = double(p->m_playerSpeed) / 1.6;
    result[6] = session.held ? 1 : -1;
    result[7] = std::sin(double(session.tick) / 30.0);
    result[8] = std::cos(double(session.tick) / 30.0);
    size_t mode = p->m_isShip ? 1 : p->m_isBall ? 2 : p->m_isBird ? 3 : p->m_isDart ? 4 :
        p->m_isRobot ? 5 : p->m_isSpider ? 6 : p->m_isSwing ? 7 : 0;
    result[9 + mode] = 1;
    result[17] = p->m_vehicleSize;
    gdai::Neighbors neighbors;
    if (layer->m_objects) for (auto object : CCArrayExt<GameObject*>(layer->m_objects)) {
        if (!object || object->m_isDisabled || object->m_isDisabled2) continue;
        double kind = 0;
        switch (object->m_objectType) {
            case GameObjectType::Hazard: case GameObjectType::AnimatedHazard: kind = 1; break;
            case GameObjectType::Solid: case GameObjectType::Breakable: kind = 0.5; break;
            case GameObjectType::Slope: kind = -0.5; break;
            default: continue;
        }
        // Read current bounds, so moving obstacles are not frozen at level load.
        auto rect = object->getObjectRect();
        auto dx = rect.getMidX() - x;
        if (p->m_isGoingLeft) dx = -dx;
        neighbors.add({dx, rect.getMidY() - y, rect.size.width, rect.size.height, kind});
    }
    neighbors.encode(result);
    return result;
}

void saveChampion() {
    auto& evolution = *session.evolution;
    if (!evolution.hasBest() || evolution.bestFitness() <= session.savedFitness) return;
    std::filesystem::create_directories(session.modelPath.parent_path());
    auto temporary = session.modelPath; temporary += ".tmp";
    auto backup = session.modelPath; backup += ".bak";
    {
        std::ofstream file(temporary, std::ios::trunc | std::ios::binary);
        file.exceptions(std::ios::failbit | std::ios::badbit);
        gdai::writeModel(file, {session.fingerprint, session.decisionTicks, evolution.bestFitness(), evolution.best()});
        file.close();
    }
    // Windows rename does not replace an existing destination. Keep the last
    // good checkpoint until the complete new file is in place.
    bool hadPrevious = std::filesystem::exists(session.modelPath);
    if (hadPrevious) {
        std::filesystem::remove(backup);
        std::filesystem::rename(session.modelPath, backup);
    }
    try { std::filesystem::rename(temporary, session.modelPath); }
    catch (...) {
        if (hadPrevious) std::filesystem::rename(backup, session.modelPath);
        throw;
    }
    session.savedFitness = evolution.bestFitness();
    log::info("Saved best network: {:.3f}% -> {}", session.savedFitness, session.modelPath.string());
}

void finishEpisode() {
    if (!session.active || !session.pending) return;
    auto completed = session.completed;
    bool nativeDeath = session.nativeRetry.waiting();
    if (nativeDeath) session.schedulerAudit.inspect("death bookkeeping, no manual reset");
    session.pending = false;
    if (nativeDeath && !session.nativeRetry.takeResult()) return;
    if (!nativeDeath) cancelRestart();
    ::releaseBotInput();
    if (!session.training) {
        stop(completed ? "GD-AI: best model reached the finish!" : "GD-AI: best model attempt ended");
        return;
    }
    auto& evolution = *session.evolution;
    bool improved = evolution.finish(session.progress, completed);
    if (improved) {
        try { saveChampion(); }
        catch (std::exception const& error) {
            log::error("Could not save network: {}", error.what());
            stop("GD-AI: model save failed; check the log");
            return;
        }
    }
    if (completed) { stop("GD-AI: level completed! Best model saved."); return; }
    if (session.maxAttempts && evolution.attempts() >= session.maxAttempts) {
        stop("GD-AI: training attempt limit reached"); return;
    }
    if (nativeDeath) {
        session.pacing.setSpeed(session.pacing.speed());
        return; // The existing native death animation owns the next reset.
    }
    restartNow();
}

void queueTransition() {
    if (!session.owner || !session.active || (!session.pending && !session.awaitingReset)) return;
    if (!session.nativeRetry.waiting()) cancelRestart();
    auto ticket = transitionGate.request();
    if (!ticket) return;
    Ref<PlayLayer> owner = session.owner;
    geode::queueInMainThread([owner, ticket = *ticket] {
        if (!transitionGate.take(ticket) || session.owner != owner.data() || !session.active) return;
        if (paused()) return; // Pending state survives until Resume.
        if (CCScheduler::get()->m_bUpdateHashLocked) { queueTransition(); return; }
        if (session.evolution && session.evolution->attempts() < 3)
            log::info("Deferred transition outside scheduler traversal: pending death/finish={}, tick={}", session.pending, session.tick);
        if (session.pending) finishEpisode();
        else if (session.awaitingReset) restartNow();
    });
}

void drawStatus() {
    if (!session.status) {
        session.status = CCLabelBMFont::create("", "chatFont.fnt");
        session.status->setAnchorPoint({0, 1});
        session.status->setPosition({8, CCDirector::sharedDirector()->getWinSize().height - 8});
        session.owner->addChild(session.status, 10000);
        session.status->setID("gd-ai-status");
    }
    std::string text;
    if (session.training) {
        auto& e = *session.evolution;
        text = fmt::format("GD-AI | Gen {} | Network {}/{} | Attempts {}\nProgress {:.2f}% | Best {:.2f}% | Tick {} | Rate {}x\nNative speed {:.2f} | Esc: pause",
            e.generation(), e.individual(), e.population(), e.attempts(), session.progress,
            std::max(0.0, e.bestFitness()), session.tick, session.pacing.speed(),
            session.owner->m_player1 ? session.owner->m_player1->m_playerSpeed : 0.f);
    } else text = fmt::format("GD-AI | Play best | {:.2f}% | Tick {}\nEsc: pause", session.progress, session.tick);
    session.status->setString(text.c_str());
    auto width = session.status->getContentSize().width;
    session.status->setScale(width > 0 ? std::min(0.5f, (CCDirector::sharedDirector()->getWinSize().width - 16) / width) : 0.5f);
}
}

class $modify(AICommands, GJBaseGameLayer) {
    void handleButton(bool down, int button, bool player1) {
        if (ours(this) && session.active && !session.injecting) return;
        GJBaseGameLayer::handleButton(down, button, player1);
    }
    void processCommands(float dt, bool halfTick, bool lastTick) {
        if (ours(this) && session.active && !session.resetting && !session.pending && !session.awaitingReset && !session.nativeRetry.waiting() && !paused()) {
            if (halfTick || !std::isfinite(dt) || std::abs(dt - 1.f / 240.f) > 0.00001f) {
                stop("GD-AI: requires native 240 TPS without half ticks");
            } else if (session.maxTicks && session.tick >= session.maxTicks) {
                session.pending = true;
            } else if (m_player1 && !m_player1->m_isDead) {
                auto progress = session.owner->getCurrentPercent();
                if (std::isfinite(progress)) session.progress = std::max(session.progress, double(progress));
                bool held = session.held;
                if (session.tick % session.decisionTicks == 0) {
                    auto& brain = session.training ? session.evolution->current() : session.playback;
                    held = brain.held(observe(session.owner), session.held);
                }
                if (session.resync || held != session.held) {
                    session.injecting = true;
                    GJBaseGameLayer::handleButton(held, 1, true);
                    session.injecting = false;
                }
                session.resync = false;
                session.held = held;
                ++session.tick;
            }
        }
        GJBaseGameLayer::processCommands(dt, halfTick, lastTick);
    }
    void update(float dt) {
        if (!ours(this) || !session.active || session.resetting) { GJBaseGameLayer::update(dt); return; }
        if (PlayLayer::get() != session.owner) {
            log::error("AI owner lost its active level: owner={}, global={}, refs={}, parent={}",
                fmt::ptr(session.owner), fmt::ptr(PlayLayer::get()), session.owner->retainCount(), fmt::ptr(session.owner->getParent()));
            session.owner->unscheduleUpdate();
            stop("GD-AI: level context changed; agent stopped");
            return;
        }
        if (paused()) return;
        if (session.nativeRetry.waiting()) {
            session.schedulerAudit.stage("waiting for native death reset");
            if (session.pending) queueTransition();
            GJBaseGameLayer::update(dt); // Vanilla timing while death effects finish.
            if (ours(this) && session.active && session.nativeRetry.tick(dt))
                stop("GD-AI: native retry did not arrive; restart the level manually");
            return;
        }
        if (session.pending || session.awaitingReset) { queueTransition(); return; }
        if (!session.pacing.beginFrame(dt)) return;
        auto stepDt = std::min(dt, 1.f / 30.f);
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(20);
        while (ours(this) && session.active && !paused() && session.pacing.takeUpdate(stepDt)) {
            GJBaseGameLayer::update(stepDt);
            // Never rebuild scheduled nodes during CCScheduler::update.
            if (ours(this) && session.active && session.pending) {
                queueTransition();
                break;
            }
            if (std::chrono::steady_clock::now() >= deadline) break;
        }
        if (ours(this) && session.active) drawStatus();
    }
};

class $modify(AIPlayLayer, PlayLayer) {
    void pauseGame(bool unfocused) {
        bool active = session.owner == this && session.active;
        if (active) {
            session.pacing.pause();
            if (!session.nativeRetry.waiting()) cancelRestart();
        }
        PlayLayer::pauseGame(unfocused);
        if (active && !m_isPaused && session.active) session.pacing.resume();
    }
    void resume() {
        bool active = session.owner == this && session.active;
        PlayLayer::resume();
        if (active && session.active) { session.pacing.resume(); session.resync = true; }
    }
    void resetLevel() {
        bool own = session.owner == this;
        bool nativeDeath = own && session.nativeRetry.waiting();
        if (own && session.active && nativeDeath && session.pending) finishEpisode();
        if (own && (session.active || session.restoreTestMode)) {
            gdai::retirePlayerActions(this);
            session.schedulerAudit.observeOwner(this);
            if (session.evolution && session.evolution->attempts() < 3)
                log::info("AI owner before reset: owner={}, global={}, refs={}, parent={}",
                    fmt::ptr(this), fmt::ptr(PlayLayer::get()), retainCount(), fmt::ptr(getParent()));
        }
        if (own && session.active && nativeDeath) session.schedulerAudit.inspect("before native death reset");
        bool previousResetting = session.resetting;
        if (own) {
            transitionGate.cancel();
            session.nativeRetry.reset();
            session.pacing.setSpeed(session.pacing.speed());
            session.awaitingReset = false;
            ::releaseBotInput();
            session.resetting = true;
            session.pending = session.completed = session.resync = false;
            session.tick = 0; session.progress = 0;
            if (session.active) m_randomSeed = m_replayRandSeed = m_recordSeed = 0;
        }
        if (own && !nativeDeath && (session.active || session.restoreTestMode)) {
            auto count = gdai::retireAttemptCircles(this);
            if (count && session.evolution && session.evolution->attempts() < 3)
                log::info("Retired {} circle effects before reset (actions, timers and delegates cleared)", count);
        }
        PlayLayer::resetLevel();
        if (own && (session.active || session.restoreTestMode)) {
            session.schedulerAudit.observeOwner(this);
            if (session.evolution && session.evolution->attempts() < 3)
                log::info("AI owner after reset: owner={}, global={}, refs={}, parent={}",
                    fmt::ptr(this), fmt::ptr(PlayLayer::get()), retainCount(), fmt::ptr(getParent()));
        }
        if (own && session.active && nativeDeath) session.schedulerAudit.inspect("after native death reset");
        if (own) {
            session.resetting = previousResetting;
            if (session.active) { m_isTestMode = true; m_randomSeed = m_replayRandSeed = m_recordSeed = 0; }
            else if (session.restoreTestMode) { m_isTestMode = session.originalTestMode; session.restoreTestMode = false; }
        }
    }
    void destroyPlayer(PlayerObject* player, GameObject* object) {
        PlayLayer::destroyPlayer(player, object);
        if (session.owner == this && session.active && !session.resetting && player->m_isDead && !session.pending) {
            if (session.nativeRetry.beginDeath()) session.pending = true;
            // Preserve the game's death action and its normal reset callback.
        }
    }
    void playEndAnimationToPos(CCPoint position) {
        if (session.owner == this && session.active) {
            if (!session.resetting && !session.pending && !session.nativeRetry.waiting() && !paused()) {
                session.completed = true; session.pending = true;
            }
            return;
        }
        PlayLayer::playEndAnimationToPos(position);
    }
    void levelComplete() {
        if (session.owner == this && (session.active || session.restoreTestMode)) return;
        PlayLayer::levelComplete();
    }
    void onQuit() {
        Ref<PlayLayer> keepAlive;
        if (session.owner == this) {
            keepAlive = this;
            runtimeCrash.disarm();
            if (session.active || session.restoreTestMode) {
                gdai::retirePlayerActions(this);
                gdai::retireAttemptCircles(this);
            }
            session.active = false; cancelRestart(); ::releaseBotInput();
            transitionGate.cancel();
            session = Session{};
        }
        PlayLayer::onQuit();
    }
    void onExit() {
        Ref<PlayLayer> keepAlive;
        if (session.owner == this) {
            keepAlive = this;
            runtimeCrash.disarm();
            if (session.active || session.restoreTestMode) {
                gdai::retirePlayerActions(this);
                gdai::retireAttemptCircles(this);
            }
            transitionGate.cancel(); session = Session{};
        }
        PlayLayer::onExit();
    }
};

class $modify(AIPlayerEffects, PlayerObject) {
    void spawnCircle() {
        bool assisted = session.owner && session.ownerLifetime.data() == session.owner &&
            (session.active || session.restoreTestMode) &&
            (this == session.owner->m_player1 || this == session.owner->m_player2);
        if (assisted && !gdai::playerOwnerMatches(
                static_cast<GJBaseGameLayer*>(session.owner),
                static_cast<GJBaseGameLayer*>(PlayLayer::get()), m_gameLayer)) {
            log::warn("Cancelled late AI player circle: player={}, owner={}, player layer={}, current={}",
                fmt::ptr(this), fmt::ptr(session.owner), fmt::ptr(m_gameLayer), fmt::ptr(PlayLayer::get()));
            if (session.active && !session.resetting) {
                if (PlayLayer::get() != session.owner) session.owner->unscheduleUpdate();
                stop("GD-AI: late effect lost its level; agent stopped");
            }
            return;
        }
        PlayerObject::spawnCircle();
    }
};

class $modify(AIPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        controls();
    }
    void controls() {
        gdai::addPauseLauncher(this, "fp.gd-ai/controls", "GD-AI", this,
            menu_selector(AIPauseLayer::onOpenControls), 1);
    }
    void onOpenControls(CCObject*) {
        auto popup = gdai::PauseControls::create(this, "GD-AI",
            session.active ? "Agent is running" : "Agent is stopped", {
                {"Train AI", !session.active, [this] { onTrain(nullptr); }},
                {"Play best", !session.active, [this] { onPlay(nullptr); }},
                {"Stop AI", session.active, [this] { onStop(nullptr); }},
                {"Settings", true, [this] { onSettings(nullptr); }}
            });
        if (popup) popup->show();
    }

    void onSettings(CCObject*) { geode::openSettingsPopup(Mod::get()); }
    void onStop(CCObject*) { if (session.active) stop("GD-AI stopped"); controls(); }
    void onTrain(CCObject*) { start(true); }
    void onPlay(CCObject*) { start(false); }
    void start(bool training) {
        if (session.active) return;
        auto play = PlayLayer::get();
        if (!play || !play->m_level) return;
        if (play->m_player1 && play->m_player1->m_isDead) {
            FLAlertLayer::create("GD-AI", "Resume and let the current death animation finish, then pause and start the agent. This avoids a competing reset.", "OK")->show();
            return;
        }
        if (play->m_isPlatformer || play->m_isPracticeMode || play->m_startPosObject ||
            (play->m_levelSettings && play->m_levelSettings->m_twoPlayerMode)) {
            FLAlertLayer::create("GD-AI", "Use a classic level in normal mode without a Start Pos or independent two-player controls.", "OK")->show();
            return;
        }
        bool originalTestMode = session.owner == play && session.restoreTestMode ? session.originalTestMode : play->m_isTestMode;
        runtimeCrash.disarm();
        transitionGate.cancel();
        session = Session{};
        session.owner = play;
        session.ownerLifetime = play;
        session.training = training;
        session.originalTestMode = originalTestMode;
        session.restoreTestMode = true;
        session.fingerprint = gdai::levelFingerprint(play->m_level->m_levelString);
        session.modelPath = std::filesystem::path(Mod::get()->getSaveDir().string()) / "models" /
            fmt::format("level-{}-{}.model", play->m_level->m_levelID.value(), session.fingerprint);
        try {
            auto mod = Mod::get();
            session.decisionTicks = int(mod->getSettingValue<int64_t>("decision-ticks"));
            session.maxTicks = mod->getSettingValue<int64_t>("max-ticks");
            session.maxAttempts = mod->getSettingValue<int64_t>("max-attempts");
            session.pacing.setSpeed(training ? mod->getSettingValue<double>("training-speed") : 1.0);
            auto seed = uint64_t(std::chrono::high_resolution_clock::now().time_since_epoch().count());
            session.evolution = std::make_unique<gdai::Evolution>(mod->getSettingValue<int64_t>("population"),
                mod->getSettingValue<double>("mutation"), seed);
            auto backup = session.modelPath; backup += ".bak";
            if (!std::filesystem::exists(session.modelPath) && std::filesystem::exists(backup))
                std::filesystem::rename(backup, session.modelPath);
            if (std::filesystem::exists(session.modelPath)) {
                std::ifstream file(session.modelPath, std::ios::binary);
                auto model = gdai::readModel(file, session.fingerprint);
                session.savedFitness = model.fitness;
                if (!training || mod->getSettingValue<bool>("load-best")) {
                    session.decisionTicks = model.decisionTicks;
                    session.evolution->seedChampion(model.brain, model.fitness);
                    session.playback = model.brain;
                }
            } else if (!training) {
                FLAlertLayer::create("GD-AI", "No saved model for this version of the level. Use Train AI first.", "OK")->show();
                return;
            }
        } catch (std::exception const& error) {
            log::error("Cannot start GD-AI: {}", error.what());
            FLAlertLayer::create("GD-AI", "Could not load the model or settings. Check the Geode log. Existing models were kept.", "OK")->show();
            return;
        }
        session.schedulerAudit.observeOwner(play);
        if (!runtimeCrash.arm(&session.schedulerAudit, std::filesystem::path(Mod::get()->getSaveDir().string()) / "diagnostics"))
            log::warn("Runtime crash diagnostic file could not be opened");
        session.active = true;
        session.awaitingReset = true;
        play->m_isTestMode = true;
        log::info("GD-AI started: training={}, model={}, decision ticks={}", training, session.modelPath.string(), session.decisionTicks);
        onResume(nullptr);
        queueTransition();
    }
};
