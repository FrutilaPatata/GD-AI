# GD-AI

An experimental, offline neural agent for **Geometry Dash 2.2091 / Geode 6.1.0**, built for Windows x64 (including Proton). Mod ID: `fp.gd-ai`.

The agent plays with a small neural network and learns through neuroevolution. Each network gets an attempt. Networks that travel farther become parents for the next generation, with mutations and occasional fresh networks. The best network is saved separately for each level and level revision.

No cloud service, API key, Python installation, or ChatGPT subscription is required. This starts without pretrained game knowledge; learning difficult levels can take many attempts and success is not guaranteed. It does not enumerate all click sequences.

> **AI disclosure:** This project was vibe-coded with **GPT-6.1 Sol**.

## How to use

The pause menu has one compact **GD-AI** launcher at the lower left. It opens a separate control panel; actions no longer cover the native resume buttons, music slider or coin indicators. When both mods are installed, their launchers share a small dock in separate slots. Closing the panel returns to the paused level.

1. Install `fp.gd-ai.geode` in your game's `geode/mods` folder and restart Geometry Dash.
2. Open a classic level in normal mode, without a Start Pos. Stop GD-Bot and disable other input playback/recording mods before starting GD-AI.
3. Pause, open the small **GD-AI** button at the lower left, and select **Train AI** in its panel. The level restarts from 0%; the agent controls jump/hold/release and retries after death.
4. Read the overlay for the generation, network, attempts, progress and best result. Press **Esc** to pause. **Resume** continues; **Stop AI** stops without restarting.
5. Select **pause → GD-AI → Settings** to configure the next training session. **Training speed** `1` is normal speed; `0` uses as much simulation time as possible while yielding to the UI. Audio is not accelerated.
6. After training, use **Play best** to run the saved network once at normal speed. It ends on death, the attempt tick limit, or the native finish signal.

The best model is written immediately after an improved attempt to the mod's save folder, under `models/level-ID-FINGERPRINT.model`. **Continue from saved model** resumes evolution from that champion. Saved models retain their original decision interval. Disable this setting to train a fresh population; an older, higher-scoring file remains until the new population beats it. Models contain a policy, not an SLC replay.

AI attempts run in test mode and do not intentionally submit level completions. Training stops on the actual finish animation trigger, not on a rounded percentage. A saved policy is not independently verified; **Play best** is the way to test it again. Stop does not restore normal scoring until the next ordinary level reset.

## What the agent observes

The network has 48 inputs, 16 hidden `tanh` units and one output. Its inputs include progress, height, vertical velocity, grounded state, gravity, **native portal speed**, previous button state, time features, the eight game modes, size, and the six nearest solid/hazard/slope bounding boxes. It reads current object bounds at each decision so moving objects can be observed. A small output dead zone prevents numerical noise from toggling the button.

**Ticks per decision** defaults to 4 (60 decisions per second at native 240 TPS). Set it to 1 for finer timing, at a higher CPU cost. The trainer retains elite policies, mutates weights and injects new networks. Fitness is the maximum level percentage reached; a native finish outranks a death at rounded 100%.

## Limits

- Classic levels only. Practice, Start Pos, platformer and independent two-player controls are rejected. Shared-input dual sections are not rejected, but the network only observes player 1.
- This first version uses approximate axis-aligned bounds. It does not understand triangle shapes, slope orientation, trigger logic, or future motion. It does not explicitly observe orbs, pads or portals before touching them. These limitations matter in complex levels such as GRIEF.
- Native speed portals change the observation and remain controlled by the game. Training acceleration changes simulation throughput, without rescaling native physics or the 240 TPS decision clock. Half ticks and other TPS modifications are rejected.
- A policy trained on one level is not a general solver. The same game seed is used for attempts, but moving/trigger-heavy levels may still replay differently. Edited level data gets a separate model file.
- Object sensing scans the level's object list at each decision. Large decorated levels can be expensive, especially with maximum training speed.

## Build and test

Portable core tests require CMake 3.28+ and a C++23 compiler:

```sh
cmake -S . -B build-tests -DGDAI_TESTS_ONLY=ON -DCMAKE_BUILD_TYPE=Debug
cmake --build build-tests --parallel 2
ctest --test-dir build-tests --output-on-failure
```

For the mod, install the official Geode CLI and SDK **6.1.0**, set `GEODE_SDK`, and build for **Win64** using a compatible Windows C++ toolchain. GitHub Actions builds the core tests and the Windows `.geode` package. Its checkout steps support this repository's SHA-256 Git object format.

The tests check improvement on a reproducible sensor-response learning task, champion preservation, generation transitions, checkpoint precision and invalid data rejection, bounded obstacle selection, and pause/speed pacing. They are not an in-game completion test.

Automatic retries yield to the next frame. Resets and attempt transitions are queued through Geode before the scheduler traverses its targets, rather than rebuilding nodes inside the game-update loop. Stop, a manual reset, a new run or leaving the level cancels old queued work. Pending retries stay paused until Resume.

The initial Start uses a full restart. Subsequent retries use the native normal-mode `resetLevel` route instead of repeatedly clearing full-restart/checkpoint state. The first three resets record read-only scheduler diagnostics in the Geode log, including any active target with an invalid update callback. These diagnostics do not remove callbacks or disable other mods.

Before a forced assisted reset, tracked circle effects have their actions and scheduled callbacks cancelled and their owner/follow pointers cleared. They are then detached and removed from the level's circle registry while retained by a temporary snapshot. This prevents delayed death/transition-circle cleanup from reaching a registry that has already been reset. Circles delegated to another owner are left alone.

### Native death retries and crash context

After death, the bot records the attempt result and lets the existing native death animation issue the next reset. It does not cancel that callback or force an additional reset. Inputs remain suspended until the native reset arrives, and death-effect time runs at the normal engine rate even during accelerated search. If the callback does not arrive within five unpaused seconds, the bot stops with a message instead of forcing another reset. Initial Start, completion and explicit tick limits still use queued resets.

While a bot is active, a small Windows exception observer can save `diagnostics/runtime-crash-PID-TIME.txt` in the mod's save directory for the known invalid scheduler-dispatch failure. It records register addresses and the last observed target class/module without patching code, adding breakpoints, changing registers or suppressing the normal crash handler. It is removed on Stop, quit and level exit. These diagnostics do not monitor ordinary play.

Start is blocked while the player is already dead: Resume, let the native death retry finish, then pause and start the bot. This also prevents Stop followed by Start from competing with an old death callback.

The AI keeps a strong reference to its controlled level until the session is cleared on level exit or a new Start. Before assisted resets and exit it cancels queued actions on the players and their child nodes, without cancelling their scheduled updates or unrelated level-object actions. A delayed player circle callback is rejected if its level no longer matches the active controller; the agent stops on lost context and never writes a replacement into the game's global level pointer. Owner reference counts and parent/global-owner addresses are logged around the first resets.

The reset and quit hooks call `::releaseBotInput()` explicitly. This releases the jump button; it must never be replaced with an unqualified `release()`, which resolves to the inherited `CCObject::release()` and can destroy the level after repeated attempts.
