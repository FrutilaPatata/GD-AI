# Crash investigation evidence

Scope: GD-AI only. GD-Bot is restored to v0.1.19 behavior in its v0.1.24 release.

Artifact: installed GeometryDash.exe, SHA-256 `4eee06d5c2e2213b4ba2b1f6233dd426bbdd0e9b29d7c375e499516b6f8f69d5`.
Method: local read-only `objdump` disassembly and supplied Geode crash/log records. REA MCP/CLI and native decompiler providers were unavailable; these are ordinary shell observations, not REA Evidence or a new runtime capture. No game process was attached for this analysis.

## Observed

- Crash PC `0x1404f59cc`: `PlayerObject::spawnCircle` reads `[rcx + 0x3a68]`, with RCX = 0 in the supplied crash.
- The preceding instructions read the current PlayLayer from GameManager at offset `0x230`. The function configures a circle's delegate using that same level at offset `0x3938`, then accesses the circle registry. It assumes that the global level exists.
- The native PlayLayer destructor at `0x1405037ff` compares GameManager's current level with itself and clears that field at `0x140503808` when equal. This is a static code path; it does not establish that this destructor caused the reported crash.
- The latest Geode log reaches the native death reset and reports valid scheduler callbacks before and after it. The prior observer did not cover the spawnCircle PC, so its empty diagnostic file provides no contrary evidence.

## Inferences and remaining unknowns

- A delayed visual action lacks a valid active-level context at the crash. Why the global level becomes null remains unresolved.
- The AI previously stored only a raw session owner pointer. A retained session owner and a retained exit-callback scope enforce its lifetime while controlled.
- Cancelling player action trees before reset/exit addresses future spawnCircle callbacks, which were not covered by clearing only circles already in the level registry.
- Owner mismatch guards cancel only assisted visual callbacks; they do not restore or overwrite the global controller and do not prove the underlying ownership issue resolved.

## Verification status

- Source regression tests cover action cancellation ordering, child survival during cleanup, owner null/replacement rejection, and native retry result consumption.
- Windows compilation and package checks are required before installation.
- In-game retry validation and the exact cause of controller invalidation remain unresolved.
