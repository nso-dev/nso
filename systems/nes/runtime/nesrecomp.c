/* nesrecomp.c - build-time translator of an NES game's 6502 code into C23 on the shared runtime (nes_cpu.h).
 *
 *   nesrecomp ROM.nes CODE.ranges PREFIX OUT.c
 *
 * CODE.ranges lists where the game's instructions are: one "bank start end" line per run of consecutive
 * instructions (hex addresses, end exclusive; bank = the 16 KB PRG bank, the last one at $C000). Every
 * instruction becomes a few calls to the runtime's cycle helpers with its operands as constants, so the
 * translated game makes the same bus cycles as the console. Control stays in C (labels and gotos) until
 * an interrupt, the frame end or a bank switch is due, or a jump leaves the known code (RTS, RTI, JMP (ind));
 * then PREFIX_run's dispatcher picks the translated block for the new PC. No PRG bytes are copied out: tables,
 * music and samples, and the opcode fetches themselves, read the PRG the module loads from the user's ROM at run
 * time (Nes.prg). The output is a build product of the user's ROM: it goes to ignored build output only. */
#define _POSIX_C_SOURCE 200809L
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { M_NONE, M_IMM, M_ZP, M_ZPX, M_ZPY, M_ABS, M_ABSX, M_ABSY, M_INDX, M_INDY, M_IND, M_REL, M_IMP, M_ACC };
static const int mode_len[] = { 0, 2, 2, 2, 2, 3, 3, 3, 2, 2, 3, 2, 1, 1 };
typedef struct { const char *m; int mode; } Op;
static const Op ops[256] = {
    [0x00] = { "BRK", M_IMP },
    [0x01] = { "ORA", M_INDX },
    [0x05] = { "ORA", M_ZP },
    [0x06] = { "ASL", M_ZP },
    [0x08] = { "PHP", M_IMP },
    [0x09] = { "ORA", M_IMM },
    [0x0A] = { "ASL", M_ACC },
    [0x0D] = { "ORA", M_ABS },
    [0x0E] = { "ASL", M_ABS },
    [0x10] = { "BPL", M_REL },
    [0x11] = { "ORA", M_INDY },
    [0x15] = { "ORA", M_ZPX },
    [0x16] = { "ASL", M_ZPX },
    [0x18] = { "CLC", M_IMP },
    [0x19] = { "ORA", M_ABSY },
    [0x1D] = { "ORA", M_ABSX },
    [0x1E] = { "ASL", M_ABSX },
    [0x20] = { "JSR", M_ABS },
    [0x21] = { "AND", M_INDX },
    [0x24] = { "BIT", M_ZP },
    [0x25] = { "AND", M_ZP },
    [0x26] = { "ROL", M_ZP },
    [0x28] = { "PLP", M_IMP },
    [0x29] = { "AND", M_IMM },
    [0x2A] = { "ROL", M_ACC },
    [0x2C] = { "BIT", M_ABS },
    [0x2D] = { "AND", M_ABS },
    [0x2E] = { "ROL", M_ABS },
    [0x30] = { "BMI", M_REL },
    [0x31] = { "AND", M_INDY },
    [0x35] = { "AND", M_ZPX },
    [0x36] = { "ROL", M_ZPX },
    [0x38] = { "SEC", M_IMP },
    [0x39] = { "AND", M_ABSY },
    [0x3D] = { "AND", M_ABSX },
    [0x3E] = { "ROL", M_ABSX },
    [0x40] = { "RTI", M_IMP },
    [0x41] = { "EOR", M_INDX },
    [0x45] = { "EOR", M_ZP },
    [0x46] = { "LSR", M_ZP },
    [0x48] = { "PHA", M_IMP },
    [0x49] = { "EOR", M_IMM },
    [0x4A] = { "LSR", M_ACC },
    [0x4C] = { "JMP", M_ABS },
    [0x4D] = { "EOR", M_ABS },
    [0x4E] = { "LSR", M_ABS },
    [0x50] = { "BVC", M_REL },
    [0x51] = { "EOR", M_INDY },
    [0x55] = { "EOR", M_ZPX },
    [0x56] = { "LSR", M_ZPX },
    [0x58] = { "CLI", M_IMP },
    [0x59] = { "EOR", M_ABSY },
    [0x5D] = { "EOR", M_ABSX },
    [0x5E] = { "LSR", M_ABSX },
    [0x60] = { "RTS", M_IMP },
    [0x61] = { "ADC", M_INDX },
    [0x65] = { "ADC", M_ZP },
    [0x66] = { "ROR", M_ZP },
    [0x68] = { "PLA", M_IMP },
    [0x69] = { "ADC", M_IMM },
    [0x6A] = { "ROR", M_ACC },
    [0x6C] = { "JMP", M_IND },
    [0x6D] = { "ADC", M_ABS },
    [0x6E] = { "ROR", M_ABS },
    [0x70] = { "BVS", M_REL },
    [0x71] = { "ADC", M_INDY },
    [0x75] = { "ADC", M_ZPX },
    [0x76] = { "ROR", M_ZPX },
    [0x78] = { "SEI", M_IMP },
    [0x79] = { "ADC", M_ABSY },
    [0x7D] = { "ADC", M_ABSX },
    [0x7E] = { "ROR", M_ABSX },
    [0x81] = { "STA", M_INDX },
    [0x84] = { "STY", M_ZP },
    [0x85] = { "STA", M_ZP },
    [0x86] = { "STX", M_ZP },
    [0x88] = { "DEY", M_IMP },
    [0x8A] = { "TXA", M_IMP },
    [0x8C] = { "STY", M_ABS },
    [0x8D] = { "STA", M_ABS },
    [0x8E] = { "STX", M_ABS },
    [0x90] = { "BCC", M_REL },
    [0x91] = { "STA", M_INDY },
    [0x94] = { "STY", M_ZPX },
    [0x95] = { "STA", M_ZPX },
    [0x96] = { "STX", M_ZPY },
    [0x98] = { "TYA", M_IMP },
    [0x99] = { "STA", M_ABSY },
    [0x9A] = { "TXS", M_IMP },
    [0x9D] = { "STA", M_ABSX },
    [0xA0] = { "LDY", M_IMM },
    [0xA1] = { "LDA", M_INDX },
    [0xA2] = { "LDX", M_IMM },
    [0xA4] = { "LDY", M_ZP },
    [0xA5] = { "LDA", M_ZP },
    [0xA6] = { "LDX", M_ZP },
    [0xA8] = { "TAY", M_IMP },
    [0xA9] = { "LDA", M_IMM },
    [0xAA] = { "TAX", M_IMP },
    [0xAC] = { "LDY", M_ABS },
    [0xAD] = { "LDA", M_ABS },
    [0xAE] = { "LDX", M_ABS },
    [0xB0] = { "BCS", M_REL },
    [0xB1] = { "LDA", M_INDY },
    [0xB4] = { "LDY", M_ZPX },
    [0xB5] = { "LDA", M_ZPX },
    [0xB6] = { "LDX", M_ZPY },
    [0xB8] = { "CLV", M_IMP },
    [0xB9] = { "LDA", M_ABSY },
    [0xBA] = { "TSX", M_IMP },
    [0xBC] = { "LDY", M_ABSX },
    [0xBD] = { "LDA", M_ABSX },
    [0xBE] = { "LDX", M_ABSY },
    [0xC0] = { "CPY", M_IMM },
    [0xC1] = { "CMP", M_INDX },
    [0xC4] = { "CPY", M_ZP },
    [0xC5] = { "CMP", M_ZP },
    [0xC6] = { "DEC", M_ZP },
    [0xC8] = { "INY", M_IMP },
    [0xC9] = { "CMP", M_IMM },
    [0xCA] = { "DEX", M_IMP },
    [0xCC] = { "CPY", M_ABS },
    [0xCD] = { "CMP", M_ABS },
    [0xCE] = { "DEC", M_ABS },
    [0xD0] = { "BNE", M_REL },
    [0xD1] = { "CMP", M_INDY },
    [0xD5] = { "CMP", M_ZPX },
    [0xD6] = { "DEC", M_ZPX },
    [0xD8] = { "CLD", M_IMP },
    [0xD9] = { "CMP", M_ABSY },
    [0xDD] = { "CMP", M_ABSX },
    [0xDE] = { "DEC", M_ABSX },
    [0xE0] = { "CPX", M_IMM },
    [0xE1] = { "SBC", M_INDX },
    [0xE4] = { "CPX", M_ZP },
    [0xE5] = { "SBC", M_ZP },
    [0xE6] = { "INC", M_ZP },
    [0xE8] = { "INX", M_IMP },
    [0xE9] = { "SBC", M_IMM },
    [0xEA] = { "NOP", M_IMP },
    [0xEC] = { "CPX", M_ABS },
    [0xED] = { "SBC", M_ABS },
    [0xEE] = { "INC", M_ABS },
    [0xF0] = { "BEQ", M_REL },
    [0xF1] = { "SBC", M_INDY },
    [0xF5] = { "SBC", M_ZPX },
    [0xF6] = { "INC", M_ZPX },
    [0xF8] = { "SED", M_IMP },
    [0xF9] = { "SBC", M_ABSY },
    [0xFD] = { "SBC", M_ABSX },
    [0xFE] = { "INC", M_ABSX },
};

#define MAX_BANKS 32
#define CHUNK 384                 /* instructions per C function */

static uint8_t *prg;
static uint32_t banks;
static uint8_t kind[MAX_BANKS][0x4000];   /* 0 data, 1 instruction start, 2 instruction byte */

static void die(const char *msg, const char *arg)
{
    fprintf(stderr, "nesrecomp: %s%s%s\n", msg, arg ? " " : "", arg ? arg : "");
    exit(1);
}

static uint16_t org(uint32_t bank) { return bank == banks - 1 ? 0xC000 : 0x8000; }
static uint8_t byte_at(uint32_t bank, uint16_t addr) { return prg[bank * 0x4000u + (addr & 0x3FFFu)]; }

/* the bank code at addr runs from: the fixed bank above $C000 */
static bool is_start(uint32_t bank, uint16_t addr)
{
    if (addr >= 0xC000) bank = banks - 1;
    else if (addr < 0x8000 || bank == banks - 1) return false;
    return kind[bank][addr & 0x3FFF] == 1;
}

static int chunk_of[MAX_BANKS][0x4000];

static bool rw_mode(const char *m)
{
    return !strcmp(m, "STA") || !strcmp(m, "STX") || !strcmp(m, "STY") || !strcmp(m, "ASL") || !strcmp(m, "LSR") ||
           !strcmp(m, "ROL") || !strcmp(m, "ROR") || !strcmp(m, "INC") || !strcmp(m, "DEC");
}

static bool is(const char *m, const char *a) { return !strcmp(m, a); }

/* jump to a known address: a goto inside the chunk, else back to the dispatcher */
static void emit_go(FILE *o, uint32_t bank, int chunk, uint16_t to)
{
    uint32_t b = to >= 0xC000 ? banks - 1 : bank;
    if (is_start(bank, to) && to >= 0x8000 && chunk_of[b][to & 0x3FFF] == chunk && b == bank)
        fprintf(o, " goto L%04X;", to);
    else
        fprintf(o, " RET(0x%04X);", to);
}

static void emit_insn(FILE *o, uint32_t bank, int chunk, uint16_t a)
{
    uint8_t op = byte_at(bank, a);
    const Op *d = &ops[op];
    int len = mode_len[d->mode];
    uint8_t b1 = len > 1 ? byte_at(bank, (uint16_t)(a + 1)) : 0, b2 = len > 2 ? byte_at(bank, (uint16_t)(a + 2)) : 0;
    uint16_t w = (uint16_t)(b1 | (b2 << 8)), next = (uint16_t)(a + len);
    char addr[64] = "", val[96] = "";
    bool wr = rw_mode(d->m);
    fprintf(o, "L%04X:", a);
    if (is(d->m, "JSR")) {
        fprintf(o, " F(0x%04X); F(0x%04X); nes_jsr(n, 0x%04X); X(0x%04X);", a, (uint16_t)(a + 1), a, w);
        emit_go(o, bank, chunk, w);
        fputc('\n', o);
        return;
    }
    fprintf(o, " F(0x%04X);", a);
    if (len > 1) fprintf(o, " F(0x%04X);", (uint16_t)(a + 1));
    if (len > 2) fprintf(o, " F(0x%04X);", (uint16_t)(a + 2));
    switch (d->mode) {
    case M_ZP: snprintf(addr, sizeof addr, "0x%02X", b1); break;
    case M_ZPX: snprintf(addr, sizeof addr, "nes_zpx(n, 0x%02X)", b1); break;
    case M_ZPY: snprintf(addr, sizeof addr, "nes_zpy(n, 0x%02X)", b1); break;
    case M_ABS: snprintf(addr, sizeof addr, "0x%04X", w); break;
    case M_ABSX: snprintf(addr, sizeof addr, "nes_absx_%c(n, 0x%04X)", wr ? 'w' : 'r', w); break;
    case M_ABSY: snprintf(addr, sizeof addr, "nes_absy_%c(n, 0x%04X)", wr ? 'w' : 'r', w); break;
    case M_INDX: snprintf(addr, sizeof addr, "nes_indx(n, 0x%02X)", b1); break;
    case M_INDY: snprintf(addr, sizeof addr, "nes_indy_%c(n, 0x%02X)", wr ? 'w' : 'r', b1); break;
    default: break;
    }
    if (d->mode == M_IMM) snprintf(val, sizeof val, "0x%02X", b1);
    else snprintf(val, sizeof val, "nes_read(n, %s)", addr);
    const char *m = d->m;
    static const char *const reads[] = { "ADC", "AND", "EOR", "LDA", "LDX", "LDY", "ORA", "SBC", "BIT" };
    for (size_t i = 0; i < sizeof reads / sizeof reads[0]; i++)
        if (is(m, reads[i])) {
            char lc[4] = { (char)(m[0] + 32), (char)(m[1] + 32), (char)(m[2] + 32), 0 };
            fprintf(o, " nes_%s(n, %s);", lc, val);
            goto done;
        }
    if (is(m, "CMP") || is(m, "CPX") || is(m, "CPY")) {
        fprintf(o, " nes_cmp(n, NES_%c, %s);", is(m, "CMP") ? 'A' : m[2], val);
        goto done;
    }
    if (is(m, "STA") || is(m, "STX") || is(m, "STY")) {
        fprintf(o, " nes_write(n, %s, NES_%c);", addr, m[2]);
        goto done;
    }
    if (is(m, "ASL") || is(m, "LSR") || is(m, "ROL") || is(m, "ROR") || is(m, "INC") || is(m, "DEC")) {
        char lc[4] = { (char)(m[0] + 32), (char)(m[1] + 32), (char)(m[2] + 32), 0 };
        if (d->mode == M_ACC) fprintf(o, " nes_implied(n, 0x%04X); NES_A = nes_%s_v(n, NES_A);", next, lc);
        else fprintf(o, " NES_RMW(n, %s, nes_%s_v);", addr, lc);
        goto done;
    }
    if (d->mode == M_REL) {
        static const char *const br[][2] = {
            { "BCC", "!(NES_P & NES_C)" }, { "BCS", "(NES_P & NES_C)" }, { "BEQ", "(NES_P & NES_Z)" },
            { "BNE", "!(NES_P & NES_Z)" }, { "BMI", "(NES_P & NES_N)" }, { "BPL", "!(NES_P & NES_N)" },
            { "BVC", "!(NES_P & NES_V)" }, { "BVS", "(NES_P & NES_V)" },
        };
        uint16_t to = (uint16_t)(next + (int8_t)b1);
        for (size_t i = 0; i < 8; i++)
            if (is(m, br[i][0])) fprintf(o, " if (nes_branch(n, %s, 0x%04X, %d) != 0x%04X) { X(0x%04X);", br[i][1], next, (int8_t)b1, next, to);
        emit_go(o, bank, chunk, to);
        fprintf(o, " }");
        goto done;
    }
    static const char *const imp[][2] = {
        { "CLC", "NES_P &= (uint8_t)~NES_C;" }, { "CLD", "NES_P &= (uint8_t)~NES_D;" }, { "CLI", "NES_P &= (uint8_t)~NES_I;" },
        { "CLV", "NES_P &= (uint8_t)~NES_V;" }, { "SEC", "NES_P |= NES_C;" }, { "SED", "NES_P |= NES_D;" },
        { "SEI", "NES_P |= NES_I;" }, { "DEX", "nes_ldx(n, (uint8_t)(NES_X - 1));" }, { "DEY", "nes_ldy(n, (uint8_t)(NES_Y - 1));" },
        { "INX", "nes_ldx(n, (uint8_t)(NES_X + 1));" }, { "INY", "nes_ldy(n, (uint8_t)(NES_Y + 1));" }, { "TAX", "nes_ldx(n, NES_A);" },
        { "TAY", "nes_ldy(n, NES_A);" }, { "TSX", "nes_ldx(n, NES_SP);" }, { "TXA", "nes_lda(n, NES_X);" },
        { "TXS", "NES_SP = NES_X;" }, { "TYA", "nes_lda(n, NES_Y);" }, { "NOP", "" },
    };
    for (size_t i = 0; i < sizeof imp / sizeof imp[0]; i++)
        if (is(m, imp[i][0])) {
            fprintf(o, " nes_implied(n, 0x%04X); %s", next, imp[i][1]);
            goto done;
        }
    if (is(m, "PHA") || is(m, "PHP") || is(m, "PLA") || is(m, "PLP")) {
        fprintf(o, " nes_%c%c%c(n, 0x%04X);", m[0] + 32, m[1] + 32, m[2] + 32, next);
        goto done;
    }
    if (is(m, "JMP") && d->mode == M_ABS) {
        fprintf(o, " X(0x%04X);", w);
        emit_go(o, bank, chunk, w);
        fputc('\n', o);
        return;
    }
    if (is(m, "JMP")) fprintf(o, " RET(nes_ind(n, 0x%04X));\n", w);
    else if (is(m, "RTS")) fprintf(o, " RET(nes_rts(n, 0x%04X));\n", next);
    else if (is(m, "RTI")) fprintf(o, " RET(nes_rti(n, 0x%04X));\n", next);
    else if (is(m, "BRK")) fprintf(o, " RET(nes_brk(n, 0x%04X));\n", a);
    else die("unhandled mnemonic", m);
    return;
done:
    fprintf(o, " X(0x%04X);", next);
    /* falls through to the next instruction when it follows in this chunk */
    uint32_t b = next >= 0xC000 ? banks - 1 : bank;
    if (!(next >= 0x8000 && is_start(bank, next) && b == bank && chunk_of[b][next & 0x3FFF] == chunk)) emit_go(o, bank, chunk, next);
    fputc('\n', o);
}

int main(int argc, char **argv)
{
    if (argc != 5) die("usage: nesrecomp ROM.nes CODE.ranges PREFIX OUT.c", NULL);
    const char *prefix = argv[3];
    FILE *f = fopen(argv[1], "rb");
    if (!f) die("cannot open", argv[1]);
    uint8_t hdr[16];
    if (fread(hdr, 1, 16, f) != 16 || memcmp(hdr, "NES\x1a", 4) != 0) die("not an iNES file:", argv[1]);
    banks = hdr[4];
    if (banks == 0 || banks > MAX_BANKS) die("unsupported PRG size", NULL);
    prg = malloc(banks * 0x4000u);
    if (!prg || fread(prg, 1, banks * 0x4000u, f) != banks * 0x4000u) die("short ROM", argv[1]);
    fclose(f);

    f = fopen(argv[2], "r");
    if (!f) die("cannot open", argv[2]);
    unsigned b, s, e;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        if (sscanf(line, "%u %x %x", &b, &s, &e) != 3 || b >= banks || s < org(b) || e > org(b) + 0x4000u || s >= e)
            die("bad range line:", line);
        for (unsigned a = s; a < e;) {
            const Op *d = &ops[byte_at(b, (uint16_t)a)];
            if (!d->m) die("not an official opcode in a code range:", line);
            int len = mode_len[d->mode];
            if (a + (unsigned)len > e) die("instruction crosses the range end:", line);
            kind[b][a & 0x3FFF] = 1;
            for (int i = 1; i < len; i++) kind[b][(a + i) & 0x3FFF] = 2;
            a += (unsigned)len;
        }
    }
    fclose(f);

    /* chunks: runs of instructions, cut every CHUNK instructions */
    int nchunks[MAX_BANKS] = { 0 };
    for (uint32_t bk = 0; bk < banks; bk++) {
        int count = 0, c = -1;
        for (uint32_t i = 0; i < 0x4000; i++) {
            chunk_of[bk][i] = -1;
            if (kind[bk][i] != 1) continue;
            if (c < 0 || count == CHUNK) {
                c = nchunks[bk]++;
                count = 0;
            }
            chunk_of[bk][i] = c;
            count++;
        }
    }

    FILE *o = fopen(argv[4], "w");
    if (!o) die("cannot write", argv[4]);
    fprintf(o, "/* generated by systems/nes/runtime/nesrecomp.c from the user's ROM: never commit */\n");
    fprintf(o, "#include \"nes_cpu.h\"\n#include \"nes_interp.h\"\n\n");
    fprintf(o, "#define F(a) nes_fetch(n, a, nes_prg(n, a))\n");
    fprintf(o, "#define RET(to) do { n->s.cpu.pc = (to); return; } while (0)\n");
    fprintf(o, "#define X(to) do { if (nes_must_exit(n)) RET(to); } while (0)\n\n");
    for (uint32_t bk = 0; bk < banks; bk++)
        for (int c = 0; c < nchunks[bk]; c++) {
            fprintf(o, "static void b%u_%d(Nes *n)\n{\n    switch (n->s.cpu.pc) {\n", bk, c);
            for (uint32_t i = 0; i < 0x4000; i++)
                if (kind[bk][i] == 1 && chunk_of[bk][i] == c) fprintf(o, "    case 0x%04X: goto L%04X;\n", org(bk) + i, org(bk) + i);
            fprintf(o, "    default: n->fault = true; return;\n    }\n");
            for (uint32_t i = 0; i < 0x4000; i++)
                if (kind[bk][i] == 1 && chunk_of[bk][i] == c) emit_insn(o, bk, c, (uint16_t)(org(bk) + i));
            fprintf(o, "}\n\n");
        }
    fprintf(o, "typedef struct { uint16_t lo, hi; void (*fn)(Nes *); } Chunk;\n");
    for (uint32_t bk = 0; bk < banks; bk++) {
        fprintf(o, "static const Chunk chunks%u[] = {\n", bk);
        for (int c = 0; c < nchunks[bk]; c++) {
            int lo = -1, hi = -1;
            for (int i = 0; i < 0x4000; i++)
                if (chunk_of[bk][i] == c) {
                    if (lo < 0) lo = i;
                    hi = i;
                }
            fprintf(o, "    { 0x%04X, 0x%04X, b%u_%d },\n", org(bk) + lo, org(bk) + hi, bk, c);
        }
        fprintf(o, "    { 0, 0, 0 },\n};\n");
    }
    fprintf(o, "static const Chunk *const bank_chunks[%u] = {", banks);
    for (uint32_t bk = 0; bk < banks; bk++) fprintf(o, " chunks%u,", bk);
    fprintf(o, " };\n\n");
    fprintf(o,
            "/* run translated code until the PPU reaches the end of the frame (scanline 240); false on an unknown PC */\n"
            "bool %s_run(Nes *n)\n"
            "{\n"
            "    while (!n->s.frame_done) {\n"
            "        uint16_t pc = n->s.cpu.pc;\n"
            "        n->s.bank_switched = false;\n"
            "        if (pc < 0x8000) {\n"
            "            if (!nes_interp_step(n)) return false;   /* code in RAM: the reference interpreter */\n"
            "            continue;\n"
            "        }\n"
            "        const Chunk *c = bank_chunks[pc >= 0xC000 ? %uu : n->s.prg_bank %% %uu];\n"
            "        while (c->fn && c->hi < pc) c++;\n"
            "        if (!c->fn || c->lo > pc) return false;\n"
            "        c->fn(n);\n"
            "        if (n->fault) return false;\n"
            "        if (nes_irq_pending(n)) nes_interrupt(n);\n"
            "    }\n"
            "    n->s.frame_done = false;\n"
            "    return true;\n"
            "}\n",
            prefix, banks - 1, banks);
    fclose(o);

    return 0;
}
