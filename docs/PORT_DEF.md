CODING_STANDARD.md
  C23/raylib only. Ask in case it could make you rewrite a huge chunk of code. Explain why.
  Don't hand write new code without looking for raylib implementation first

PORT_DEF.md
  This document defines the steps of porting a decomp/recomp game to nso standards
  There are 4 stages of porting.
  How to add a game, step by step: docs/ADDING_GAMES.md

NESCORE (nescore)
  It a common ground for all the nes ports that runs on nso
  Games ported to nso don't have duplicated code, they share the same common
  engine that makes then very thin small and run with very little ram footprint
  They integrated seamlesly with nso menu.
  nes framework is referenced with nescore_ prefix on his names.
  Every new port added to nso should use the existent nescore instead of reimplementing new code. It means that we have absolutely no repeated code. Games only has absolutel his specific code that not other games has.
  Reference: docs/NESCORE.md

  Console vs. Cartridge
    Framework, systems/nes/runtime/nescore_*: anything that belongs to the NES
    hardware or to the NSO host. If a second NES game can reuse it without
    knowing which game is running, it belongs in nescore: PPU, video/no-limits,
    APU, standard mappers, pads, frame runner, snapshots/rewind/reset, pixel
    copy, shared nobuild helpers.
    Game repo, systems/nes/repos/<game>: anything specific to that cartridge:
    lifted game logic, game-specific structs/memory maps, custom game quirks,
    build-time ROM asset baking, and the thin module/nsomod.c adapter.
    The ROM is used only at build time, to bake its assets into the module.

  Stage 0:
    compile the original sources under systems/<id>/repos/victims/
    with our roms are under systems/<id>/roms/<game> to test it's working
    solve any possible compilation issues.
    copy all the code from victims/<game> to repos/<game>

    Stage 1:
      From now on we work only with our copy of the game and let victim alone
      Remove dependencies and all other languages. Only C23 allowed.
      Replace Makefile > nobuild.c

    Stage 2:
        Wire the port to nso interface (sdk/nsomod_glue.h + nescore), trigger the reveal flip animation
        It should be playable as it was on victim repo
        accept he global controller mapping keyboard and controller

    Stage 3:
      Suspend menu working features:
        Reset
        Close Game
        To Game Selection
        rewind
        save states
        crt geometry
        scanlines
        specific controller mapping
        no hardware limitations
