#include "DeferredGate.hpp"
#include "CircleLifecycle.hpp"
#include "NativeRetry.hpp"
#include "PlayerLifecycle.hpp"
#include <memory>
#include "Agent.hpp"
#include "Sensors.hpp"
#include "Pacing.hpp"
#include <iostream>
#include <sstream>
#include <string>

namespace {
void check(bool condition, char const* message) {
    if (!condition) throw std::runtime_error(message);
}
template<class F> void rejects(F&& function) {
    bool rejected = false;
    try { function(); } catch (std::exception const&) { rejected = true; }
    check(rejected, "invalid data was accepted");
}
void models() {
    gdai::Evolution trainer(8, .15, 17);
    auto fingerprint = gdai::levelFingerprint("level-data-a");
    check(fingerprint != gdai::levelFingerprint("level-data-b"), "edited level shares model key");
    gdai::Model model{fingerprint, 3, 42.5, trainer.current()};
    std::stringstream stream;
    gdai::writeModel(stream, model);
    auto loaded = gdai::readModel(stream, fingerprint);
    check(loaded.brain.weights == model.brain.weights, "model weights lost precision");
    check(loaded.decisionTicks == 3 && loaded.fitness == 42.5, "model metadata changed");
    auto text = stream.str();
    rejects([&] { std::istringstream input(text); gdai::readModel(input, fingerprint + 1); });
    rejects([&] { std::istringstream input(text.substr(0, text.size() / 2)); gdai::readModel(input, fingerprint); });
    rejects([&] { std::istringstream input(text + "unexpected"); gdai::readModel(input, fingerprint); });
    rejects([&] { std::istringstream input("GD-AI-1 48 16 0 0 0"); gdai::readModel(input, 0); });
    rejects([&] { gdai::Evolution invalid(1); });
    auto broken = model.brain;
    broken.weights[0] = std::numeric_limits<double>::infinity();
    rejects([&] { trainer.seedChampion(broken, 30); });
}
void learning() {
    // A reproducible sensor-response task, not a claim of solving GD: hold
    // for obstacles below and release for obstacles above. Fitness rewards
    // the network's predictions; no target action is built into the trainer.
    auto fitness = [](gdai::Brain const& brain) {
        double error = 0;
        for (int i = 0; i < 12; ++i) {
            gdai::Observation observation{};
            double height = (i - 5.5) / 6;
            observation[19] = height;
            observation[18] = .2 + (i % 3) * .1;
            error += std::abs(brain.evaluate(observation) - (height < 0 ? 1 : -1));
        }
        return 99.0 * (1.0 - error / 24);
    };
    gdai::Evolution evolution(32, .2, 12345);
    double initial = -1;
    for (int i = 0; i < 32 * 120; ++i) {
        evolution.finish(fitness(evolution.current()));
        if (i == 31) initial = evolution.bestFitness();
    }
    check(evolution.generation() == 121 && evolution.individual() == 1, "generation boundaries wrong");
    check(evolution.bestFitness() > initial + 5, "selection and mutation did not improve the policy");
    check(evolution.bestFitness() > 90, "policy did not learn sensor response");
    auto best = evolution.best().weights;
    auto record = evolution.bestFitness();
    for (int i = 0; i < 64; ++i) evolution.finish(0);
    check(evolution.best().weights == best && evolution.bestFitness() == record, "regression replaced champion");
    std::cout << "Sensor-response learning: " << initial << "% -> " << record << "%\n";
    gdai::Evolution clone(8, .15, 5);
    clone.seedChampion(evolution.best(), record);
    check(clone.current().weights == best, "loaded champion not evaluated first");
    clone.finish(100, false);
    check(clone.bestFitness() < 100, "rounded percent counted as native completion");
    clone.finish(0, true);
    check(clone.bestFitness() == 100, "native completion not rewarded");
    gdai::Brain idle;
    gdai::Observation input{};
    check(!idle.held(input, false) && idle.held(input, true), "hysteresis does not preserve state");
    input[0] = std::numeric_limits<double>::quiet_NaN();
    check(std::isfinite(evolution.best().evaluate(input)), "NaN observation escaped sanitization");
}
void sensors() {
    gdai::Neighbors neighbors;
    neighbors.add({900, 0, 20, 20, 1});
    neighbors.add({30, 0, 20, 20, 1});
    neighbors.add({10, -20, 10, 10, .5});
    neighbors.add({std::numeric_limits<double>::quiet_NaN(), 0, 10, 10, 1});
    gdai::Observation input{};
    neighbors.encode(input);
    check(input[18] == 10.0 / 420 && input[22] == .5, "nearest solid not first");
    check(input[23] == 30.0 / 420 && input[27] == 1, "nearest hazard lost");
    check(input[28] == 0 && input[32] == 0, "out of range object entered sensors");
    gdai::Neighbors crowded;
    for (int i = 100; i >= 1; --i) crowded.add({double(i), 0, 1, 1, 1});
    crowded.encode(input);
    check(input[18] == 1.0 / 420 && input[43] == 6.0 / 420, "bounded neighbor selection failed");
}
void pacing() {
    gdai::Pacing pacing;
    pacing.setSpeed(2);
    check(pacing.beginFrame(1.0 / 60), "pacing rejected frame");
    int updates = 0;
    while (pacing.takeUpdate(1.0 / 60)) ++updates;
    check(updates == 2, "2x pacing incorrect");
    pacing.pause();
    check(!pacing.beginFrame(10), "pause advanced simulation");
    pacing.resume();
    check(!pacing.beginFrame(10), "resume consumed paused time");
    pacing.setSpeed(0);
    check(pacing.maximum() && pacing.beginFrame(.01) && pacing.takeUpdate(.01), "maximum pacing failed");
}
}
void checkDeferredTransitions() {
    gdai::DeferredGate gate;
    auto death = gate.request();
    check(death.has_value(), "death did not queue a transition");
    check(!gate.request(), "one death queued two transitions");
    check(gate.take(*death), "queued death transition was lost");
    check(!gate.take(*death), "death transition ran twice");
    auto stopped = gate.request();
    gate.cancel();
    auto newRun = gate.request();
    check(newRun.has_value() && !gate.take(*stopped), "old run callback survived Stop/new Start");
    check(!gate.request(), "stale callback consumed the new run ticket");
    check(gate.take(*newRun), "new run transition was cancelled by an old callback");
    auto exiting = gate.request();
    gate.cancel();
    check(!gate.take(*exiting), "level exit/manual reset left a valid callback");

}

void checkCircleLifecycle() {
    struct Owner { bool alive = true; int callbacks = 0; } level;
    struct FakeWave {
        Owner* m_delegate;
        Owner* m_target;
        bool action = true, timer = true, parent = true;
        bool removedWithCleanup = false;
        void stopAllActions() { action = false; }
        void unscheduleAllSelectors() { timer = false; }
        void removeFromParentAndCleanup(bool cleanup) { parent = false; removedWithCleanup = cleanup; }
        void advance() {
            if (action && m_delegate) {
                check(m_delegate->alive, "circle callback reached a destroyed level registry");
                ++m_delegate->callbacks;
            }
            if (timer && m_target) check(m_target->alive, "circle timer followed a destroyed target");
        }
    };
    FakeWave retired{&level, &level};
    FakeWave ordinary{&level, &level};
    ordinary.advance();
    check(level.callbacks == 1, "unrelated live circle was changed");
    gdai::retireCircle(retired);
    check(retired.removedWithCleanup && !retired.parent, "retired circle was not detached with cleanup");
    check(!retired.action && !retired.timer && !retired.m_delegate && !retired.m_target,
        "retired circle retained an asynchronous callback");
    level.alive = false;
    retired.advance(); // A later action-manager/timer pass must not call the old owner.
    gdai::retireCircle(retired); // Cleanup remains harmless if exit follows reset.
    retired.advance();
    check(level.callbacks == 1, "retired circle still invoked its former owner");
}

void checkNativeRetry() {
    gdai::NativeRetry retry;
    check(!retry.waiting() && !retry.takeResult(), "playing state produced a death result");
    check(retry.beginDeath() && retry.waiting(), "death did not enter native waiting state");
    check(!retry.beginDeath(), "duplicate player death created a second retry");
    check(!retry.tick(0.2), "normal death animation timed out early");
    check(retry.takeResult() && !retry.takeResult(), "death result was not consumed exactly once");
    check(retry.waiting(), "scoring forced an early reset before the native callback");
    retry.reset(); // The real native reset callback starts the next attempt.
    check(!retry.waiting() && !retry.takeResult(), "native reset retained stale death state");
    check(!retry.tick(10), "ordinary play triggered a retry timeout");
    check(retry.beginDeath() && retry.takeResult(), "next attempt lost its own death result");
    check(!retry.tick(4.9), "native retry timeout occurred too early");
    check(!retry.tick(-1) && !retry.tick(std::numeric_limits<double>::quiet_NaN()), "invalid deltas changed native wait");
    check(retry.tick(0.2), "missing native retry did not time out");
    retry.reset(); // Stop/new Start cancels the pending result as well.
    check(retry.beginDeath() && retry.takeResult() && !retry.tick(0.1), "new run inherited the old timeout");
}

void checkPlayerLifecycle() {
    int expectedLevel = 1, replacementLevel = 2;
    check(gdai::playerOwnerMatches(&expectedLevel, &expectedLevel, &expectedLevel), "valid player effect owner rejected");
    check(!gdai::playerOwnerMatches(&expectedLevel, nullptr, &expectedLevel), "effect accepted a null active controller");
    check(!gdai::playerOwnerMatches(&expectedLevel, &replacementLevel, &expectedLevel), "old effect crossed into a replacement level");
    check(!gdai::playerOwnerMatches(nullptr, nullptr, nullptr), "null owners passed equality checks");
    check(!gdai::playerOwnerMatches(&expectedLevel, &expectedLevel, &replacementLevel), "wrong player owner accepted");

    struct Node {
        int* stops;
        bool actions = true, scheduled = true, dropChildren = false;
        std::vector<std::shared_ptr<Node>> children;
        explicit Node(int* count) : stops(count) {}
        void stopAllActions() {
            ++*stops; actions = false;
            if (dropChildren) children.clear();
        }
    };
    struct Handle { std::shared_ptr<Node> node; Node* data() const { return node.get(); } };
    int rootStops = 0, childStops = 0, unrelatedStops = 0;
    auto player = std::make_shared<Node>(&rootStops);
    player->dropChildren = true;
    player->children.push_back(std::make_shared<Node>(&childStops));
    std::weak_ptr<Node> child = player->children.front();
    auto unrelated = std::make_shared<Node>(&unrelatedStops);
    auto snapshot = [](Node* node) {
        std::vector<Handle> result;
        for (auto const& child : node->children) result.push_back({child});
        return result;
    };
    check(gdai::cancelActionTree(player.get(), snapshot) == 2, "player child was lost during action cleanup");
    check(rootStops == 1 && childStops == 1, "queued player/child effects did not both get cancelled");
    check(child.expired(), "snapshot retained the detached child after cleanup ended");
    check(player->scheduled && unrelated->scheduled && unrelated->actions && unrelatedStops == 0,
        "action cleanup changed native updates or unrelated level nodes");
    check(gdai::cancelActionTree(static_cast<Node*>(nullptr), snapshot) == 0, "null player cleanup failed");
}

int main() {
    try { checkPlayerLifecycle(); checkNativeRetry(); checkCircleLifecycle(); checkDeferredTransitions(); models(); learning(); sensors(); pacing(); std::cout << "All GD-AI core tests passed\n"; }
    catch (std::exception const& error) { std::cerr << error.what() << '\n'; return 1; }
}
