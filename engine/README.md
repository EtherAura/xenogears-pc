# engine/: the Enhanced engine's game C

This tree is the game C of the **Enhanced** engine (`xenogears-enhanced`,
`cmake -DXG_ENGINE=enhanced`). It started as a copy of `src/` and `include/`
with every `PLATFORM_PC` conditional resolved to the PC side
(`tools/fork_engine.py`; the generating commit and file hashes are in
`FORK_MANIFEST.json`). From the fork on it is edited freely: none of the
matching rules apply here, there is no PS1 build of it, and nothing in it
has to stay byte-exact. `src/` remains the matching decompilation and the
**Original** engine, which the Enhanced engine never changes.

What does carry over: the clean-room rule (facts from other projects, never
their code), the 64-bit conventions of the port (`uptr`/`sptr`, no `long`,
no libc from game code, `PORT_TODO` where something is still missing), and
the shared platform layer in `port/` (GPU, SPU, CD, input, settings, UI),
which both engines compile unchanged.

The two engines ran the same program at the fork point. Since then engine/
has diverged by design, so no check compares the two source trees file for
file. What is checked:

- `tools/fork_engine.py --verify` checks the fork's resolver: it rebuilds
  every file of the fork from the commit it was generated from (the hashes
  in `FORK_MANIFEST.json`), and checks that resolving today's `src/` still
  gives the compiler the same PC program.
- `tools/fork_drift.py --gate` is the drift check: the PC changes made in
  `src/` and `include/` since `FORK_MANIFEST.json`'s `synced_through` that
  engine/ has not received (each is mirrored here by hand, or listed with
  a reason in its `drift_allow`).
- The PC hook headers are not forked: `include/pc_*.h` is the one copy both
  engines compile, and each `engine/include/pc_*.h` only includes it
  (except `pc_state.h`, which each engine keeps its own).

Both checks need the history of the repository the fork was made in. The
public repository has neither that history nor `tools/fork_drift.py`, and
its gates skip both. `tools/engine_diff.py` replays the same input on both
engines and compares frames, audio and game-state invariants. Every change
here is measured against the Original with that tool; what it changes on
purpose is written down in `docs/ENGINE_PLAN.md`.
