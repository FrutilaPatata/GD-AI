# v0.1.7

- Fix the input-release helper name colliding with the inherited CCObject::release method inside PlayLayer hooks.
- Qualify every input-release call explicitly, so reset and quit release the jump button without decrementing the level reference count.
- Document the v0.1.6 crash evidence and the C++ name-lookup cause. In-game retry validation remains required.
- Leave GD-Bot unchanged.

# v0.1.6

- Retain the AI-controlled PlayLayer for the session and keep it alive through exit callbacks.
- Cancel pending player/child actions before assisted reset or exit while preserving scheduled updates and unrelated level-object actions.
- Reject delayed player circle effects when their owner no longer matches the active level; stop the agent if its context is lost instead of assigning a global pointer.
- Add owner/reference/parent diagnostics and capture the reported PlayerObject::spawnCircle failure address.
- Add action-tree lifetime and owner-mismatch regression tests.
- Keep these changes confined to GD-AI. GD-Bot is restored separately to its working baseline.

# v0.1.5

- Block Start on an already-dead player until the native retry finishes.
- Let the engine own retries after death instead of cancelling its selector and forcing a second reset.
- Process each death result once, preserve native death effects/timing, and resume bot inputs on the real reset callback.
- Keep queued resets for initial Start, actual completion and explicit tick limits.
- Preserve native retry callbacks across pause/resume and stop if no retry arrives within five unpaused seconds.
- Add read-only crash-context files only while a bot is active, recording the failing scheduler target's last observed RTTI class/module. No code patches, breakpoints, exception swallowing or automatic recovery.
- Add death/scoring/native-reset/timeout lifecycle regression tests.

# v0.1.4

- Retire tracked circle effects before automated resets and assisted level exit.
- Stop their pending actions and scheduled selectors, clear owner/follow callbacks, then unregister and detach them with strong snapshot references.
- Address CCCircleWave::removeMeAndCleanup callbacks running after their level registry was reset.
- Leave circles delegated to other owners and unrelated level-object actions untouched.
- Add a delayed-circle-cleanup lifecycle regression test.

# v0.1.3

- Use the normal native resetLevel path for retries after the initial full restart.
- Keep next-frame scheduling, deterministic seeds and reset warmup guards.
- Add bounded, read-only Windows scheduler diagnostics before/after the first three resets.
- Report invalid active update targets instead of silently skipping or modifying other mods' callbacks.

# v0.1.2

- Defer automatic attempt transitions to Geode's next-frame main-thread queue, before scheduler traversal.
- Never call fullReset from the active game-update loop; yield after death, finish or attempt timeout.
- Coalesce repeated reset requests and cancel stale callbacks on Stop, manual reset, new runs and level exit.
- Retain the target layer until the queued callback returns and preserve pending transitions across pause/resume.
- Add deferred-transition lifecycle regression tests.

# v0.1.1

- Replace overlapping pause-menu buttons with one compact launcher per mod in a shared lower-left dock.
- Move actions and settings into a modal panel with a close button and clear running/stopped status.
- Keep native pause buttons, sliders and coin indicators clear; assign separate launcher slots regardless of mod load order.
- Close the panel before resuming a level or opening settings; preserve Stop and pause/resume behavior.

# v0.1.0

- Add offline neural-network policies trained with population-based evolution.
- Observe player state, native speed portals and nearby obstacle bounds.
- Add Train AI, Play best, Stop AI and settings controls to the pause menu.
- Save and load a best model for each level revision.
- Add responsive training acceleration, pause/resume and real finish detection.
- Add portable learning/model tests and a SHA-256-compatible Windows build workflow.
