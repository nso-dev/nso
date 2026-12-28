# tools/gcrecomp

NSO's GameCube (PowerPC 750CXe / Gekko) static recompiler, pure C23, no dependencies.
Built with the single root nobuild.h.

    cd tools/gcrecomp
    ./nobuild                      # builds ./gcrecomp
    ./nobuild test                 # builds and runs the in-memory self-test
    ./gcrecomp --list game.dol     # sections + discovered functions
    ./gcrecomp game.dol out/       # writes out/gc_funcs.c and out/gc_dispatch.c

Generated C includes gcrecomp_ctx.h (registers, CR/LR/CTR/XER, memory callbacks,
gc_dispatch). Compile gc_funcs.c and gc_dispatch.c with -I tools/gcrecomp against a
GameCube runtime that fills the GcCtx memory callbacks.

v1 coverage: integer arithmetic/logic, shifts/rotates, compares, D-form and common
X-form loads/stores, b/bc/bclr/bcctr (incl. bl, blr, bdnz), mflr/mtlr/mfctr/mtctr/
mfxer/mtxer, GQR SPRs, mfcr/mtcrf, scalar FP load/store. Paired singles (opcode 4,
psq_l/psq_st) and FP arithmetic are emitted as gc_unimplemented calls and counted.
