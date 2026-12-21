# Embed progress (Nov 18)
- 6b55d80 flashing fix committed (override-redirect + immediate reparent). Verified only on Xvfb :98 + dwm + picom (no real screen).
- Starship (SF64): IN PROGRESS. Builds (embed/starship/Makefile), runs headless via /tmp/ht/ht harness, same-process + cross-process state OK at title; mid-game cross-process load crashed in Audio_GetDrum -> added font mInstruments/mDrums fixups, retesting.
- Next: catalog entry + status.h + cfg key n64.starship_dir, make check, commit. Then SpaghettiKart, Lighthouse/BK, N64Recomp ports.
- Starship DONE: committed (embedded yes, states yes incl. cross-process; tested in NSO on :98 launch + End menu)
- SpaghettiKart/Lighthouse: skipped (heap C++ world / multi-thread). Recomp ports: not attempted (per-port runtime patches). Finalizing.
- Smash startup: Debug(-O0) build-us found; rebuilding Release in place (backup /tmp/ssb/BattleShip.debug). baseline: window ~2.2s, first real frame ~4.2s on Xvfb
- Smash: Release rebuild done (build-us in place). debug backup /tmp/ssb/BattleShip.debug. nothing to commit in NSO
