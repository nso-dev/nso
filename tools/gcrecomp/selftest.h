/* In-memory end-to-end self-test: synthetic DOL -> parse -> discover -> emit C
 * -> compile the generated C -> run it on a flat big-endian memory. */
#include <sys/wait.h>



static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = (uint8_t)v;
}

/* Encodes a branch from pc to target. */
static uint32_t enc_b(uint32_t pc, uint32_t target, int lk) { return 18u << 26 | ((target - pc) & 0x03FFFFFC) | (uint32_t)lk; }
static uint32_t enc_bc(uint32_t pc, uint32_t target, uint32_t bo, uint32_t bi) { return 16u << 26 | bo << 21 | bi << 16 | ((target - pc) & 0xFFFC); }
static uint32_t enc_d(uint32_t op, uint32_t rd, uint32_t ra, int32_t imm) { return op << 26 | rd << 21 | ra << 16 | ((uint32_t)imm & 0xFFFF); }
static uint32_t enc_x(uint32_t rd, uint32_t ra, uint32_t rb, uint32_t xo, uint32_t rc) { return 31u << 26 | rd << 21 | ra << 16 | rb << 11 | xo << 1 | rc; }

static int run_cmd(const char *cmd)
{
    int rc = system(cmd);
    return rc != -1 && WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
}

static int checks, fails;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); } } while (0)

static int selftest(void)
{
    enum { BASE = 0x80003100, TEXT_OFF = 0x100 };
    /* Layout:
     * 80003100 start: r3=5; r4=7; bl add; cmpwi r3,12; bne fail; r5=0; mtctr 3; loop: addi r5,r5,1; bdnz loop;
     *          lis r6,0x8000; addi r6,r6,0x1000; stw r5,0(r6); lwz r7,0(r6); mflr r8; blr
     * 80003xxx add: add r3,r3,r4; blr
     * fail: li r3,-1; blr */
    uint32_t code[64];
    int n = 0;
    uint32_t pc = BASE;
    #define EMIT(w) (code[n++] = (w), pc += 4)
    EMIT(enc_d(14, 3, 0, 5));
    EMIT(enc_d(14, 4, 0, 7));
    int bl_i = n; EMIT(0);                 /* bl add, patched */
    EMIT(enc_d(11, 0, 3, 12));             /* cmpwi r3,12 */
    int bne_i = n; EMIT(0);                /* bne fail, patched */
    EMIT(enc_d(14, 5, 0, 0));
    EMIT(enc_d(14, 0, 0, 3));
    EMIT(enc_x(0, 0, 0, 467, 0) | 0);      /* placeholder, replaced below: mtctr r0 */
    code[n - 1] = 31u << 26 | 0 << 21 | 9 << 16 | 467 << 1; /* mtspr 9 = mtctr r0 */
    uint32_t loop = pc;
    EMIT(enc_d(14, 5, 5, 1));
    EMIT(enc_bc(pc, loop, 16, 0));         /* bdnz loop */
    EMIT(enc_d(15, 6, 0, 0x8000));         /* lis r6,0x8000 */
    EMIT(enc_d(14, 6, 6, 0x1000));
    EMIT(enc_d(36, 5, 6, 0));              /* stw r5,0(r6) */
    EMIT(enc_d(32, 7, 6, 0));              /* lwz r7,0(r6) */
    EMIT(enc_x(8, 0, 0, 339, 0) | 8 << 16); /* mfspr 8 = mflr r8 */
    EMIT(0x4E800020);
    uint32_t add_fn = pc;
    EMIT(enc_x(3, 3, 4, 266, 0));          /* add r3,r3,r4 */
    EMIT(0x4E800020);
    uint32_t fail_fn = pc;
    EMIT(enc_d(14, 3, 0, -1));
    EMIT(0x4E800020);
    #undef EMIT
    code[bl_i] = enc_b(BASE + 4 * (uint32_t)bl_i, add_fn, 1);
    code[bne_i] = enc_bc(BASE + 4 * (uint32_t)bne_i, fail_fn, 4, 2); /* bne: BO=4, BI=EQ */

    static uint8_t dol[TEXT_OFF + sizeof code];
    memset(dol, 0, sizeof dol);
    put_be32(dol + 0x00, TEXT_OFF);
    put_be32(dol + 0x48, BASE);
    put_be32(dol + 0x90, (uint32_t)n * 4);
    put_be32(dol + 0x1C + 0, TEXT_OFF + (uint32_t)n * 4); /* data section 0: empty? size 0 -> ignored */
    put_be32(dol + 0xD8, 0x80004000);
    put_be32(dol + 0xDC, 0x100);
    put_be32(dol + 0xE0, BASE);
    for (int i = 0; i < n; i++) put_be32(dol + TEXT_OFF + 4 * i, code[i]);

    /* parser */
    Dol d;
    char err[256] = "";
    CHECK(dol_parse(dol, sizeof dol, &d, err, sizeof err) == 0, "dol_parse: %s", err);
    CHECK(d.section_count == 1 && d.sections[0].text && d.sections[0].addr == BASE, "section table");
    CHECK(d.entry == BASE && d.bss_addr == 0x80004000 && d.bss_size == 0x100, "entry/bss");
    uint32_t w = 0;
    CHECK(dol_read32(&d, BASE, &w) == 0 && w == code[0], "dol_read32");
    CHECK(dol_read32(&d, BASE + 4 * (uint32_t)n, &w) != 0, "out-of-range read rejected");
    Dol bad;
    CHECK(dol_parse(dol, 0x40, &bad, err, sizeof err) != 0, "short file rejected");
    static uint8_t trunc[TEXT_OFF + 4];
    memcpy(trunc, dol, sizeof trunc);
    CHECK(dol_parse(trunc, sizeof trunc, &bad, err, sizeof err) != 0, "truncated section rejected");

    /* decoder */
    Insn in;
    decode(BASE + 4 * (uint32_t)bl_i, code[bl_i], &in);
    CHECK(in.op == 18 && in.lk == 1 && (uint32_t)in.target == add_fn, "decode bl target");
    decode(BASE, code[0], &in);
    CHECK(in.op == 14 && in.rd == 3 && in.ra == 0 && in.simm == 5, "decode li");

    /* discovery + emission */
    const char *dir = "/tmp/grokbot/gcrecomp-selftest";
    run_cmd("rm -rf /tmp/grokbot/gcrecomp-selftest && mkdir -p /tmp/grokbot/gcrecomp-selftest");
    Program p = {0};
    CHECK(translate(dol, sizeof dol, dir, 0, &p, err, sizeof err) == 0, "translate: %s", err);
    CHECK(p.n == 3, "discovered %zu functions, expected 3", p.n);
    CHECK(p.unsupported == 0, "%zu unsupported instructions", p.unsupported);
    program_free(&p);

    /* compile generated C together with a runner */
    char srcdir[4096];
    long len = readlink("/proc/self/exe", srcdir, sizeof srcdir - 1);
    if (len < 0) { fprintf(stderr, "cannot locate self\n"); return 1; }
    srcdir[len] = '\0';
    *strrchr(srcdir, '/') = '\0';

    FILE *fp = fopen("/tmp/grokbot/gcrecomp-selftest/run.c", "w");
    if (!fp) { fprintf(stderr, "cannot write runner\n"); return 1; }
    fprintf(fp,
        "#include \"gcrecomp_ctx.h\"\n#include <stdio.h>\n"
        "extern uint8_t test_mem[0x2000];\n"
        "uint8_t t_r8(GcCtx*,uint32_t); uint16_t t_r16(GcCtx*,uint32_t); uint32_t t_r32(GcCtx*,uint32_t); uint64_t t_r64(GcCtx*,uint32_t);\n"
        "void t_w8(GcCtx*,uint32_t,uint8_t); void t_w16(GcCtx*,uint32_t,uint16_t); void t_w32(GcCtx*,uint32_t,uint32_t); void t_w64(GcCtx*,uint32_t,uint64_t); void t_un(GcCtx*,uint32_t,uint32_t);\n"
        "int main(void){ GcCtx c = {0}; c.read8=t_r8; c.read16=t_r16; c.read32=t_r32; c.read64=t_r64;\n"
        " c.write8=t_w8; c.write16=t_w16; c.write32=t_w32; c.write64=t_w64; c.unimplemented=t_un; c.lr = 0xFFFFFFF0u;\n"
        " gc_dispatch(&c, gc_entry_point);\n"
        " printf(\"%%u %%u %%u %%u %%u\\n\", c.gpr[3], c.gpr[5], c.gpr[7], c.gpr[8], gc_function_count); return 0; }\n");
    fclose(fp);

    /* The memory callbacks live in this binary, so link them from a small object compiled here. */
    char cmd[32768];
    snprintf(cmd, sizeof cmd,
        "cd %s && cc -std=c23 -Wall -Wextra -Werror -I'%s' -c gc_funcs.c -o gc_funcs.o && "
        "cc -std=c23 -Wall -Wextra -Werror -I'%s' -c gc_dispatch.c -o gc_dispatch.o && "
        "cc -std=c23 -Wall -Wextra -Werror -I'%s' -c '%s/selftest_mem.c' -o mem.o && "
        "cc -std=c23 -Wall -Wextra -Werror -I'%s' -c run.c -o run.o && "
        "cc gc_funcs.o gc_dispatch.o mem.o run.o -o run && ./run > out.txt",
        dir, srcdir, srcdir, srcdir, srcdir, srcdir);
    int rc = run_cmd(cmd);
    CHECK(rc == 0, "generated C failed to build or run (exit %d)", rc);
    unsigned r3 = 0, r5 = 0, r7 = 0, r8 = 0, nf = 0;
    fp = fopen("/tmp/grokbot/gcrecomp-selftest/out.txt", "r");
    if (fp) { if (fscanf(fp, "%u %u %u %u %u", &r3, &r5, &r7, &r8, &nf) != 5) r3 = 0; fclose(fp); }
    CHECK(r3 == 12, "r3 = %u, expected 12 (bl + add + blr)", r3);
    CHECK(r5 == 3 && r7 == 3, "r5 = %u r7 = %u, expected 3 (bdnz loop, stw/lwz)", r5, r7);
    CHECK(nf == 3, "function count %u", nf);
    CHECK(r8 == BASE + 4 * ((uint32_t)bl_i + 1), "mflr r8 = 0x%X", r8);

    printf("gcrecomp selftest: %d/%d checks passed\n", checks - fails, checks);
    return fails ? 1 : 0;
}
