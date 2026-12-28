/*
 * aot_runner.c — 100% pure-AOT execution runner for NSO SNES ports.
 *
 * Replaces interp816.c + interp_bridge.c with zero runtime 65816 CPU
 * interpretation. Every frame slice, interrupt (NMI/IRQ), mid-function resume,
 * and indirect dispatch executes statically recompiled C functions from
 * g_dispatch_table and g_aot_resume_table.
 *
 * Reaching an unlifted PC fails loudly with a diagnostic naming the exact
 * target PC, (m,x) width flags, and call site so tools/snesrecomp/ can be
 * improved statically.
 */
#include "interp_bridge.h"

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu_state.h"
#include "common_cpu_infra.h"
#include "common_rtl.h"
#include "snes.h"
#include "apu.h"
#include "ppu_dma_trace.h"

/* ── Shared globals expected by runtime & generated code ─────────────────── */
uint32_t g_interp816_cur_pc = 0;
uint32_t g_interp_wlog_pc24 = 0;
void (*g_interp_bridge_pc_hook)(uint32_t pc24, int m_flag, int x_flag) = NULL;

/* ── Scheduler / deadline / unwind state ─────────────────────────────────── */
static uint64_t s_master_deadline = 0;
static uint64_t (*s_irq_deadline_fn)(void) = NULL;

static int s_sched_depth = 0;
static int s_in_interrupt = 0;
static int s_bounce_depth = 0;
static int s_bounce_recomp_base = -1;

static int s_unwind_active = 0;
static int s_unwind_is_deadline = 0;
static int s_next_unwind_is_deadline = 0;
static int s_took_wai = 0;
static uint32_t s_resume_pc = 0;
static int s_aot_captured = 0;

/* IRQ-poll I-flag latch (sampled at instruction boundaries). */
static int s_irq_poll_i = 0;
static int s_irq_poll_valid = 0;

/* Access-lead window for region-paced MMIO reads. */
static uint16_t s_io_lead_adr = 0;
static uint32_t s_io_lead_val = 0;
static int s_io_lead_active = 0;

/* Diagnostic counter for unlifted targets. */
static long s_unlifted_hits = 0;
static uint64_t s_native_resumes = 0;
static uint64_t s_cpu_cycles_base = 0;

/* ── Suspended AOT call-frame stack (AotResumeRec) ───────────────────────── */
typedef struct AotResumeRec {
    uint32_t pc;
    uint16_t s;
    uint16_t entry_s;
    uint8_t hrv;
    RecompReturn (*fn)(CpuState *);
} AotResumeRec;

#define AOT_RESUME_RECS 64
static AotResumeRec s_aot_resume[AOT_RESUME_RECS];
static int s_aot_resume_n = 0;

static void aot_resume_push(const AotResumeRec *chain, int k) {
    if (!k) return;
    while (s_aot_resume_n &&
           s_aot_resume[s_aot_resume_n - 1].entry_s <= chain[k - 1].entry_s)
        s_aot_resume_n--;
    for (int i = k - 1; i >= 0; i--) {
        if (s_aot_resume_n == AOT_RESUME_RECS) {
            memmove(s_aot_resume, s_aot_resume + 1,
                    sizeof s_aot_resume[0] * (AOT_RESUME_RECS - 1));
            s_aot_resume_n--;
        }
        s_aot_resume[s_aot_resume_n++] = chain[i];
    }
}

static void aot_resume_walk(int slot, uint32_t pc, uint16_t at_s,
                            AotResumeRec *chain, int k) {
    const int base = s_bounce_recomp_base < 0 ? 0 : s_bounce_recomp_base;
    int tail;
    uint16_t entry_s;
    uint8_t hrv;
    while (k < AOT_RESUME_RECS && slot >= base &&
           cpu_entry_frame(slot, &entry_s, &hrv, &tail) && (hrv == 2 || hrv == 3)) {
        if (at_s <= entry_s)
            chain[k++] = (AotResumeRec){ pc, at_s, entry_s, hrv, cpu_entry_frame_fn(slot) };
        while (tail && --slot >= base) {
            uint16_t e; uint8_t h;
            if (!cpu_entry_frame(slot, &e, &h, &tail)) { slot = base - 1; break; }
        }
        slot--;
        at_s = entry_s;
        pc = 0;
    }
    aot_resume_push(chain, k);
}

static void aot_resume_capture(const CpuState *cpu, uint32_t pc24) {
    if (!cpu || !cpu_aot_resume_count()) return;
    CpuTailcallContextSave tc;
    cpu_tailcall_context_save(&tc);
    if (tc.valid) return;
    AotResumeRec chain[AOT_RESUME_RECS];
    const int slot = g_recomp_yield_popped_top == g_recomp_stack_top
        ? g_recomp_stack_top : g_recomp_stack_top - 1;
    aot_resume_walk(slot, pc24 & 0xFFFFFFu, cpu->S, chain, 0);
}

static void aot_resume_note_return(uint32_t pc24, uint16_t sp) {
    while (s_aot_resume_n && sp > s_aot_resume[s_aot_resume_n - 1].entry_s)
        --s_aot_resume_n;
    if (s_aot_resume_n) {
        AotResumeRec *r = &s_aot_resume[s_aot_resume_n - 1];
        if (!r->pc && sp > r->s) {
            r->pc = pc24 & 0xFFFFFFu;
            r->s = sp;
        }
    }
}

static uint32_t aot_resume_return_pc(CpuState *cpu, uint16_t entry_s, uint8_t hrv) {
    const uint8_t *st = cpu->ram;
    const uint16_t lo = st[(uint16_t)(entry_s + 1u) & 0x1FFFu];
    const uint16_t hi = st[(uint16_t)(entry_s + 2u) & 0x1FFFu];
    const uint32_t bank = hrv == 3 ? st[(uint16_t)(entry_s + 3u) & 0x1FFFu] : cpu->PB;
    return (bank << 16) | (uint16_t)(((hi << 8) | lo) + 1u);
}


RecompReturn interp_bridge_aot_rti(CpuState *cpu, uint32_t popped_pc24);

/* ── Low-WRAM trampolines ─────────────────────────────────────────────────
 * Some games point an interrupt vector into low WRAM ($00-$3F/$80-$BF:0000-
 * $1FFF), where boot writes a small trampoline, typically `JML handler`
 * (Yu Yu Hakusho Final: native NMI $00:0560, IRQ $00:0564) or a bare RTI.
 * There is no compiled body for RAM, so follow the trampoline here: jump
 * opcodes move the PC on, RTI returns from the interrupt. Returns 1 when the
 * PC was a trampoline and was advanced/handled. */
static int pc_in_low_wram(uint32_t pc24) {
    uint32_t bank = (pc24 >> 16) & 0xFFu;
    uint32_t addr = pc24 & 0xFFFFu;
    return addr < 0x2000u && ((bank & 0x7Fu) < 0x40u) && bank != 0x7Eu && bank != 0x7Fu;
}

static int aot_follow_ram_trampoline(CpuState *cpu, uint32_t *pc_io) {
    uint32_t pc24 = *pc_io & 0xFFFFFFu;
    if (!pc_in_low_wram(pc24)) return 0;
    uint8_t bank = (uint8_t)(pc24 >> 16);
    uint16_t addr = (uint16_t)pc24;
    uint8_t op = cpu_read8(cpu, bank, addr);
    if (op == 0x5C) { /* JML long */
        uint32_t lo = cpu_read8(cpu, bank, (uint16_t)(addr + 1u));
        uint32_t hi = cpu_read8(cpu, bank, (uint16_t)(addr + 2u));
        uint32_t bk = cpu_read8(cpu, bank, (uint16_t)(addr + 3u));
        *pc_io = (bk << 16) | (hi << 8) | lo;
        cpu->PB = (uint8_t)bk;
        return 1;
    }
    if (op == 0x4C) { /* JMP abs */
        uint32_t lo = cpu_read8(cpu, bank, (uint16_t)(addr + 1u));
        uint32_t hi = cpu_read8(cpu, bank, (uint16_t)(addr + 2u));
        *pc_io = ((uint32_t)bank << 16) | (hi << 8) | lo;
        return 1;
    }
    if (op == 0x40) { /* RTI */
        cpu->S = (uint16_t)(cpu->S + 1u);
        cpu->P = cpu_read8(cpu, 0x00, cpu->S);
        cpu_p_to_mirrors(cpu);
        uint32_t rpc = cpu_read8(cpu, 0x00, (uint16_t)(cpu->S + 1u)) |
                       ((uint32_t)cpu_read8(cpu, 0x00, (uint16_t)(cpu->S + 2u)) << 8);
        cpu->S = (uint16_t)(cpu->S + 2u);
        uint32_t rpb = cpu->PB;
        if (!cpu->emulation) {
            cpu->S = (uint16_t)(cpu->S + 1u);
            rpb = cpu_read8(cpu, 0x00, cpu->S);
        }
        interp_bridge_aot_rti(cpu, (rpb << 16) | rpc);
        return 2;
    }
    return 0;
}

/* ── Unlifted target diagnostic (no interpreter fallback) ────────────────── */
static uint32_t s_seen[64];
static int s_seen_n = 0;

static void report_unlifted(const CpuState *cpu, const char *kind,
                            uint32_t target_pc24, uint32_t site_pc24) {
    ++s_unlifted_hits;
    uint32_t key = (target_pc24 & 0xFFFFFFu) |
                   ((uint32_t)(cpu ? (cpu->m_flag & 1) : 0) << 24) |
                   ((uint32_t)(cpu ? (cpu->x_flag & 1) : 0) << 25);
    for (int i = 0; i < s_seen_n; i++) {
        if (s_seen[i] == key) return;
    }
    if (s_seen_n < 64) s_seen[s_seen_n++] = key;
    fprintf(stderr,
            "[snes_aot] UNLIFTED %s target=$%06X (m=%u x=%u) site=$%06X S=$%04X PB=$%02X\n",
            kind, (unsigned)(target_pc24 & 0xFFFFFFu),
            cpu ? (unsigned)(cpu->m_flag & 1) : 0u,
            cpu ? (unsigned)(cpu->x_flag & 1) : 0u,
            (unsigned)(site_pc24 & 0xFFFFFFu),
            cpu ? (unsigned)cpu->S : 0u,
            cpu ? (unsigned)cpu->PB : 0u);
    fflush(stderr);
}

/* ── Master/APU credit hooks for compiled code ───────────────────────────── */
static uint64_t s_apu_pending_master = 0;

extern int snes_frame_counter;
extern const char *g_last_recomp_func;

struct AotTopBlock {
    uint32_t pc;
    const char *func;
    uint64_t cycles;
    uint64_t master;
    int count;
};
#define AOT_TOP_MAX 96

static FILE *s_aot_summary;
static uint64_t s_aot_base_cycles, s_aot_base_master;
static uint64_t s_aot_frame_cycles, s_aot_frame_master;
static uint32_t s_aot_frame;
static int s_aot_active, s_aot_blocks;
static struct AotTopBlock s_aot_top[AOT_TOP_MAX];
static int s_aot_top_n;

static void aot_summary_open(void) {
    if (s_aot_summary) return;
    const char *path = getenv("SNESRECOMP_AOT_SUMMARY_LOG");
    if (!path || !path[0]) return;
    s_aot_summary = fopen(path, "w");
    if (s_aot_summary) setvbuf(s_aot_summary, NULL, _IOFBF, 1 << 20);
}

static void aot_summary_reset(uint32_t frame, CpuState *cpu) {
    s_aot_frame = frame;
    s_aot_active = 1;
    s_aot_base_cycles = cpu->cycles;
    s_aot_base_master = cpu->master_cycles;
    s_aot_frame_cycles = 0;
    s_aot_frame_master = 0;
    s_aot_blocks = 0;
    s_aot_top_n = 0;
}

static void aot_summary_add(CpuState *cpu, uint32_t pc, const char *func,
                            uint64_t dc, uint64_t dm) {
    for (int i = 0; i < s_aot_top_n; i++) {
        if (s_aot_top[i].pc == pc && s_aot_top[i].func == func) {
            s_aot_top[i].cycles += dc;
            s_aot_top[i].master += dm;
            s_aot_top[i].count++;
            return;
        }
    }
    if (s_aot_top_n < AOT_TOP_MAX) {
        s_aot_top[s_aot_top_n++] = (struct AotTopBlock){ pc, func, dc, dm, 1 };
    } else {
        int worst = 0;
        for (int i = 1; i < AOT_TOP_MAX; i++)
            if (s_aot_top[i].cycles < s_aot_top[worst].cycles) worst = i;
        s_aot_top[worst] = (struct AotTopBlock){ pc, func, dc, dm, 1 };
    }
}

static void aot_summary_flush(uint32_t frame) {
    if (!s_aot_summary) return;
    for (int i = 1; i < s_aot_top_n; i++) {
        struct AotTopBlock t = s_aot_top[i];
        int j = i - 1;
        while (j >= 0 && s_aot_top[j].cycles < t.cycles) {
            s_aot_top[j + 1] = s_aot_top[j];
            j--;
        }
        s_aot_top[j + 1] = t;
    }
    fprintf(s_aot_summary, "f%04u cyc=%llu master=%llu blocks=%d\n",
            frame, (unsigned long long)s_aot_frame_cycles,
            (unsigned long long)s_aot_frame_master, s_aot_blocks);
    int n = s_aot_top_n < 12 ? s_aot_top_n : 12;
    for (int i = 0; i < n; i++)
        fprintf(s_aot_summary, "  pc=%06x func=%s cyc=%llu master=%llu n=%d\n",
                s_aot_top[i].pc, s_aot_top[i].func ? s_aot_top[i].func : "?",
                (unsigned long long)s_aot_top[i].cycles,
                (unsigned long long)s_aot_top[i].master, s_aot_top[i].count);
    fflush(s_aot_summary);
    s_aot_active = 0;
    s_aot_top_n = 0;
}

static void aot_summary_tick(CpuState *cpu) {
    aot_summary_open();
    if (!s_aot_summary) return;
    uint32_t frame = (uint32_t)snes_frame_counter;
    if (!s_aot_active || frame != s_aot_frame) {
        if (s_aot_active) aot_summary_flush(s_aot_frame);
        aot_summary_reset(frame, cpu);
        return;
    }
    uint64_t dc = cpu->cycles - s_aot_base_cycles;
    uint64_t dm = cpu->master_cycles - s_aot_base_master;
    s_aot_base_cycles = cpu->cycles;
    s_aot_base_master = cpu->master_cycles;
    s_aot_frame_cycles += dc;
    s_aot_frame_master += dm;
    s_aot_blocks++;
    aot_summary_add(cpu, g_interp_wlog_pc24, g_last_recomp_func, dc, dm);
}

static void aot_credit_master(CpuState *cpu, uint64 master) {
    (void)cpu;
    s_apu_pending_master += master;
}

static void aot_boundary_hook(CpuState *cpu) {
    if (s_apu_pending_master && g_snes) {
        uint64_t m = s_apu_pending_master;
        s_apu_pending_master = 0;
        if (g_snes->apu && rtl_apu_master_clock()) {
            snes_advance_master_cycles(g_snes, (uint32_t)m);
        }
    }
    aot_summary_tick(cpu);
}

/* ── Public timing / deadline / hook API ─────────────────────────────────── */
void interp_bridge_set_master_deadline(uint64_t deadline) {
    s_master_deadline = deadline;
}

void interp_bridge_set_irq_deadline(uint64_t (*fn)(void)) {
    s_irq_deadline_fn = fn;
}

void interp_bridge_reset(void) {
    s_master_deadline = 0;
    s_irq_deadline_fn = NULL;
    s_sched_depth = 0;
    s_in_interrupt = 0;
    s_bounce_depth = 0;
    s_bounce_recomp_base = -1;
    s_unwind_active = 0;
    s_unwind_is_deadline = 0;
    s_next_unwind_is_deadline = 0;
    s_took_wai = 0;
    s_resume_pc = 0;
    s_aot_captured = 0;
    s_irq_poll_i = 0;
    s_irq_poll_valid = 0;
    s_io_lead_adr = 0;
    s_io_lead_val = 0;
    s_io_lead_active = 0;
    s_aot_resume_n = 0;
    s_apu_pending_master = 0;
    s_unlifted_hits = 0;
    s_native_resumes = 0;
    s_cpu_cycles_base = 0;
    s_seen_n = 0;
}

void interp_bridge_irq_poll_reset(void) {
    s_irq_poll_valid = 0;
    s_irq_poll_i = 0;
}

void interp_bridge_irq_poll_sampled(CpuState *cpu, uint8 i) {
    (void)cpu;
    s_irq_poll_i = i ? 1 : 0;
    s_irq_poll_valid = 1;
}

uint8 interp_bridge_irq_poll_i(const CpuState *cpu) {
    if (s_irq_poll_valid) return (uint8)s_irq_poll_i;
    return cpu ? (uint8)(((cpu->P & 0x04u) != 0) ? 1 : 0) : 1u;
}

uint32_t interp_bridge_lle_resume_pc(void) {
    return s_resume_pc & 0xFFFFFFu;
}

int interp_bridge_lle_took_wai(void) {
    return s_took_wai;
}

int interp_bridge_in_lle_scheduler(void) {
    /* Pure-AOT runtime has no 65816 interpreter fallback:
     * - At function entry (has_lle_memory_poll guard before any block executes),
     *   g_recomp_frame_in_body is 0, so return 0 to execute the AOT body.
     * - Inside a block (WAI opcode $CB after cpu_aot_insn_begin), return 1 so
     *   WAI yields cleanly and halts the CPU until the next interrupt. */
    if (s_bounce_depth <= 0 || g_recomp_stack_top <= 0 || g_recomp_stack_top > 64)
        return 0;
    return g_recomp_frame_in_body[g_recomp_stack_top - 1] != 0;
}

int interp_bridge_lle_unwind_pending(void) {
    return s_unwind_active;
}

int interp_bridge_has_direct_paired_bounce(void) {
    if (s_bounce_depth <= 0) return 0;
    if (s_bounce_recomp_base < 0 || g_recomp_stack_top <= s_bounce_recomp_base + 1)
        return 1;
    const int base = s_bounce_recomp_base;
    const uint16_t root_s = g_cpu_entry_s[base];
    for (int i = base + 1; i < g_recomp_stack_top; i++) {
        if (g_cpu_entry_s[i] != root_s) return 0;
    }
    return 1;
}

int interp_bridge_return_targets_owner(uint16_t ret_s, uint16_t post_s) {
    (void)ret_s;
    (void)post_s;
    return 0;
}

int interp_bridge_aot_io_begin(CpuState *cpu, uint32 fetch, unsigned fetch_bytes) {
    (void)cpu; (void)fetch; (void)fetch_bytes;
    return 0;
}

void interp_bridge_aot_io_end(CpuState *cpu) {
    (void)cpu;
}

uint32_t interp_bridge_access_lead(uint16_t adr, uint32_t fallback) {
    if (s_io_lead_active && s_io_lead_adr == adr)
        return s_io_lead_val;
    return fallback;
}

void cpu_aot_insn_begin(const CpuState *cpu, uint32_t pc16) {
    if (g_recomp_stack_top > 0 && g_recomp_stack_top <= 64)
        g_recomp_frame_in_body[g_recomp_stack_top - 1] = 1;
    const uint32_t pc24 = ((uint32_t)cpu->PB << 16) | (pc16 & 0xFFFFu);
    if (g_interp_bridge_pc_hook)
        g_interp_bridge_pc_hook(pc24, cpu->m_flag ? 1 : 0, cpu->x_flag ? 1 : 0);
}

static int irq_deadline_hit(const CpuState *cpu) {
    if (!s_irq_deadline_fn || !cpu) return 0;
    uint64_t next_irq = s_irq_deadline_fn();
    return next_irq != 0 && cpu->master_cycles >= next_irq;
}

int interp_bridge_lle_master_deadline_reached(const CpuState *cpu) {
    if (!cpu || s_bounce_depth <= 0) return 0;
    const int hit_master = (s_master_deadline != 0 && cpu->master_cycles >= s_master_deadline);
    const int hit_irq = (!s_in_interrupt && irq_deadline_hit(cpu));
    if (hit_master || hit_irq) {
        /* If the active AOT frame was emitted without aot-resume cases
         * (g_cpu_entry_fn == NULL), yielding mid-function would land on an
         * unresumable PC on the next slice. Let it finish and return to a
         * resumable caller (bounded by a grace window so a spin loop cannot hang). */
        if (cpu_aot_resume_count() > 0 && g_recomp_stack_top > 0 &&
            cpu_entry_frame_fn(g_recomp_stack_top - 1) == NULL) {
            const uint64_t limit = hit_master ? s_master_deadline
                                              : (s_irq_deadline_fn ? s_irq_deadline_fn() : 0);
            if (limit != 0 && cpu->master_cycles < limit + 100000u) {
                return 0;
            }
        }
        s_next_unwind_is_deadline = 1;
        return 1;
    }
    return 0;
}

RecompReturn interp_bridge_aot_rti(CpuState *cpu, uint32_t popped_pc24) {
    s_resume_pc = popped_pc24 & 0xFFFFFFu;
    if (s_in_interrupt) {
        /* Unwind all nested interrupt frames (e.g. rewritten-return trampolines
         * inside NMI/IRQ) straight back to aot_run_loop so nothing runs past
         * RTI. Leave s_aot_captured untouched for main-line yields. */
        s_unwind_active = 1;
        s_unwind_is_deadline = 0;
        return (RecompReturn)RECOMP_RETURN_LLE_UNWIND_BASE;
    }
    s_aot_captured = 1;
    s_unwind_active = 1;
    s_unwind_is_deadline = 0;
    return (RecompReturn)RECOMP_RETURN_LLE_UNWIND_BASE;
}

RecompReturn interp_bridge_lle_yield_unwind(CpuState *cpu, uint32_t resume_pc24) {
    if (!s_aot_captured) aot_resume_capture(cpu, resume_pc24);
    s_aot_captured = 0;
    cpu_take_tailcall_return_context(NULL, NULL);
    s_resume_pc = resume_pc24 & 0xFFFFFFu;
    s_unwind_active = 1;
    s_unwind_is_deadline = s_next_unwind_is_deadline;
    if (!s_next_unwind_is_deadline && g_snes) {
        /* Detect WAI opcode ($CB) immediately preceding resume_pc24. */
        uint32_t prev = (resume_pc24 & 0xFF0000u) | ((resume_pc24 - 1u) & 0xFFFFu);
        if (snes_read(g_snes, prev) == 0xCBu) {
            s_took_wai = 1;
        }
    }
    s_next_unwind_is_deadline = 0;
    return (RecompReturn)RECOMP_RETURN_LLE_UNWIND_BASE;
}

/* ── Core pure-AOT execution loop ────────────────────────────────────────── */
static int aot_run_loop(CpuState *cpu, uint32_t entry_pc24, int is_interrupt) {
    g_cpu_aot_master_credit_hook = aot_credit_master;
    g_cpu_aot_instruction_boundary_hook = aot_boundary_hook;

    const int saved_in_irq = s_in_interrupt;
    const int saved_sched = s_sched_depth;
    const int saved_bounce = s_bounce_depth;
    const int saved_base = s_bounce_recomp_base;

    s_in_interrupt = is_interrupt;
    if (!is_interrupt) s_sched_depth++;
    s_bounce_depth++;
    s_bounce_recomp_base = g_recomp_stack_top;
    s_took_wai = 0;
    s_aot_captured = 0;
    s_unwind_active = 0;
    s_unwind_is_deadline = 0;
    s_next_unwind_is_deadline = 0;

    uint32_t pc = entry_pc24 & 0xFFFFFFu;
    s_resume_pc = pc;
    int zero_progress_hops = 0;

    for (int hop = 0; hop < 65536; hop++) {
        const uint64_t hop_start_cycles = cpu->master_cycles;
        const uint32_t hop_start_pc = pc;
        if (s_master_deadline != 0 && cpu->master_cycles >= s_master_deadline) {
            s_resume_pc = pc;
            break;
        }
        if (!is_interrupt && irq_deadline_hit(cpu)) {
            s_resume_pc = pc;
            break;
        }

        cpu->PB = (uint8_t)((pc >> 16) & 0xFFu);
        s_unwind_active = 0;
        if (pc_in_low_wram(pc) && !cpu_dispatch_has_entry(cpu, pc)) {
            uint32_t next = pc;
            int t = aot_follow_ram_trampoline(cpu, &next);
            if (t == 1) {
                pc = next;
                s_resume_pc = pc;
                continue;
            }
            if (t == 2) {
                pc = s_resume_pc;
                if (is_interrupt) break;
                continue;
            }
        }
        s_unwind_is_deadline = 0;

        /* 1. Check suspended AOT frame stack (if resuming a yielded frame). */
        int ran = 0;
        uint16_t resumed_entry_s = 0;
        uint8_t resumed_hrv = 0;
        if (!is_interrupt && s_aot_resume_n > 0) {
            while (s_aot_resume_n > 0 &&
                   cpu->S > s_aot_resume[s_aot_resume_n - 1].entry_s) {
                s_aot_resume_n--;
            }
            if (s_aot_resume_n > 0) {
                AotResumeRec *r = &s_aot_resume[s_aot_resume_n - 1];
                if (r->s == cpu->S && (!r->pc || cpu_dispatch_pc_matches(r->pc, pc))) {
                    RecompReturn (*fn)(CpuState *) = cpu_aot_resume_variant(cpu, pc, r->fn);
                    if (fn) {
                        resumed_entry_s = r->entry_s;
                        resumed_hrv = r->hrv;
                        s_aot_resume_n--;
                        s_native_resumes++;
                        (void)cpu_dispatch_resume_paired(cpu, pc, resumed_entry_s,
                                                         resumed_hrv, fn);
                        ran = 1;
                    }
                }
            }
        }

        /* 2. Direct function entry in g_dispatch_table. */
        if (!ran && cpu_dispatch_has_entry(cpu, pc)) {
            (void)cpu_dispatch_pc_paired(cpu, pc, 0);
            ran = 1;
        }

        /* 3. Frameless mid-function resume via g_aot_resume_table. */
        if (!ran) {
            RecompReturn (*fn)(CpuState *) = cpu_aot_resume_fn(cpu, pc);
            if (fn) {
                s_native_resumes++;
                (void)cpu_dispatch_resume_paired(cpu, pc, (uint16_t)(cpu->S - 1u), 0, fn);
                ran = 1;
            }
        }

        aot_boundary_hook(cpu);
        snes_refresh_charge();

        if (!ran) {
            report_unlifted(cpu, is_interrupt ? "interrupt" : "entry", pc, 0);
            s_resume_pc = pc;
            break;
        }

        if (s_unwind_active) {
            s_unwind_active = 0;
            s_aot_captured = 0;
            pc = s_resume_pc;
            if (s_unwind_is_deadline || s_took_wai) {
                break;
            }
            if (is_interrupt) {
                break;
            }
            if (cpu->master_cycles == hop_start_cycles && pc == hop_start_pc) {
                if (++zero_progress_hops >= 4) break;
            } else {
                zero_progress_hops = 0;
            }
            continue;
        }

        /* Normal return (RTS / RTL / RTI). */
        if (is_interrupt) {
            break;
        }
        if (resumed_hrv == 2 || resumed_hrv == 3) {
            uint32_t ret_pc = aot_resume_return_pc(cpu, resumed_entry_s, resumed_hrv);
            aot_resume_note_return(ret_pc, cpu->S);
            pc = ret_pc;
            s_resume_pc = pc;
            continue;
        }
        break;
    }

    s_in_interrupt = saved_in_irq;
    s_sched_depth = saved_sched;
    s_bounce_depth = saved_bounce;
    s_bounce_recomp_base = saved_base;
    return 1;
}

int interp_bridge_run(CpuState *cpu, uint32_t entry_pc24) {
    return aot_run_loop(cpu, entry_pc24, 0);
}

int interp_bridge_run_until_quiescent(CpuState *cpu, uint32_t entry_pc24) {
    return aot_run_loop(cpu, entry_pc24, 0);
}

int interp_bridge_run_interrupt(CpuState *cpu, uint32_t entry_pc24) {
    ppudma_note_interrupt(g_snes && g_snes->inNmi);
    return aot_run_loop(cpu, entry_pc24, 1);
}

/* ── Unlifted dispatch / call traps (zero interpreter fallback) ──────────── */
static RecompReturn try_aot_dispatch(CpuState *cpu, const char *kind,
                                     uint32_t target_pc24, uint32_t site_pc24,
                                     int has_tail_ctx, uint16_t entry_s, uint8_t hrv) {
    target_pc24 &= 0xFFFFFFu;
    /* PLP width switch: the tail continues at the instruction after PLP and
     * passes that same PC as the site, so site == target is expected there.
     * Any other site == target (e.g. COP re-entering itself) is still refused. */
    uint32_t prev = (target_pc24 & 0xFF0000u) | ((target_pc24 - 1u) & 0xFFFFu);
    int plp_width_switch = g_snes && snes_read(g_snes, prev) == 0x28u;
    if (site_pc24 && !plp_width_switch && cpu_dispatch_pc_matches(target_pc24, site_pc24)) {
        report_unlifted(cpu, kind, target_pc24, site_pc24);
        return RECOMP_RETURN_NORMAL;
    }
    if (cpu_dispatch_has_entry(cpu, target_pc24)) {
        cpu->PB = (uint8_t)(target_pc24 >> 16);
        if (has_tail_ctx && (hrv == 2 || hrv == 3)) {
            cpu_tailcall_inherit_return_context(entry_s, hrv);
            return cpu_dispatch_pc_paired(cpu, target_pc24, hrv);
        }
        return cpu_dispatch_pc_paired(cpu, target_pc24, 0);
    }
    RecompReturn (*fn)(CpuState *) = cpu_aot_resume_fn(cpu, target_pc24);
    if (fn) {
        cpu->PB = (uint8_t)(target_pc24 >> 16);
        s_native_resumes++;
        if (has_tail_ctx && (hrv == 2 || hrv == 3)) {
            return cpu_dispatch_resume_paired(cpu, target_pc24, entry_s, hrv, fn);
        }
        return cpu_dispatch_resume_paired(cpu, target_pc24, (uint16_t)(cpu->S - 1u), 0, fn);
    }
    report_unlifted(cpu, kind, target_pc24, site_pc24);
    s_resume_pc = target_pc24;
    return RECOMP_RETURN_NORMAL;
}

RecompReturn interp_tier_dispatch(CpuState *cpu, uint32 target_pc24) {
    return try_aot_dispatch(cpu, "dispatch", target_pc24, 0, 0, 0, 0);
}

RecompReturn interp_tier_dispatch_tail(CpuState *cpu, uint32 target_pc24,
                                       uint32 site_pc24, uint16 entry_s, uint8 hrv) {
    if (g_recomp_stack_top > 0 && g_cpu_entry_s[g_recomp_stack_top - 1] == entry_s)
        cpu_mark_caller_returns_verbatim();
    return try_aot_dispatch(cpu, "tail", target_pc24, site_pc24, 1, entry_s, hrv);
}

RecompReturn interp_tier_dispatch_popped_return(CpuState *cpu, uint32 target_pc24,
                                                uint32 site_pc24, uint16 entry_s) {
    (void)entry_s;
    return try_aot_dispatch(cpu, "popped_return", target_pc24, site_pc24, 0, 0, 0);
}

RecompReturn interp_tier_dispatch_rewritten_return(CpuState *cpu, uint32 target_pc24,
                                                   uint32 site_pc24) {
    uint32_t pc = target_pc24 & 0xFFFFFFu;
    if (!s_in_interrupt && s_bounce_depth > 0 &&
        (cpu_dispatch_has_entry(cpu, pc) || cpu_aot_resume_fn(cpu, pc) != NULL)) {
        cpu->PB = (uint8_t)(pc >> 16);
        s_resume_pc = pc;
        s_aot_captured = 1;
        s_unwind_active = 1;
        s_unwind_is_deadline = 0;
        return (RecompReturn)RECOMP_RETURN_LLE_UNWIND_BASE;
    }
    return try_aot_dispatch(cpu, "rewritten_return", target_pc24, site_pc24, 0, 0, 0);
}

RecompReturn interp_tier_run_call(CpuState *cpu, uint32 target_pc24,
                                  uint32 site_pc24) {
    return interp_tier_run_call_frame(cpu, target_pc24, site_pc24, 2, NULL);
}

RecompReturn interp_tier_run_call_frame(CpuState *cpu, uint32 target_pc24,
                                        uint32 site_pc24, uint8 frame_size,
                                        uint32 *out_return_pc) {
    if (out_return_pc) *out_return_pc = 0;
    target_pc24 &= 0xFFFFFFu;
    uint8_t saved_pb = cpu->PB;
    if (frame_size == 3) cpu->PB = (uint8_t)(target_pc24 >> 16);
    if (cpu_dispatch_has_entry(cpu, target_pc24)) {
        RecompReturn r = cpu_dispatch_pc_paired(cpu, target_pc24, frame_size);
        cpu->PB = saved_pb;
        return r;
    }
    RecompReturn (*fn)(CpuState *) = cpu_aot_resume_fn(cpu, target_pc24);
    if (fn) {
        s_native_resumes++;
        RecompReturn r = cpu_dispatch_resume_paired(cpu, target_pc24, cpu->S, frame_size, fn);
        cpu->PB = saved_pb;
        return r;
    }
    cpu->PB = saved_pb;
    report_unlifted(cpu, "call_frame", target_pc24, site_pc24);
    cpu->S = (uint16_t)(cpu->S + frame_size);
    return RECOMP_RETURN_NORMAL;
}

/* ── Hooks & stats (100% native AOT, 0 interpreted) ──────────────────────── */
void interp_bridge_set_pre_opcode_hook(uint32_t pc24, void (*hook)(CpuState *, uint32_t)) {
    (void)pc24;
    (void)hook;
}

long interp_tier_hit_count(void) { return s_unlifted_hits; }

void InterpExecutionObserveCpu(void) { s_cpu_cycles_base = g_cpu.cycles; }
void InterpExecutionRebaseCpu(void)  { s_cpu_cycles_base = g_cpu.cycles; }

void InterpExecutionShareGet(InterpExecutionShare *out) {
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->cpu_cycles = g_cpu.cycles;
    out->master_cycles = g_cpu.master_cycles;
    out->physical_cpu_cycles = g_cpu.cycles;
    out->accounted_cpu_cycles = g_cpu.cycles;
    out->native_cycles = g_cpu.cycles;
    out->native_resumes = s_native_resumes;
    out->aot_cycle_pct = 100.0;
    out->interp_cycle_pct = 0.0;
    out->idle_cycle_pct = 0.0;
}

void Tier2CoverageReset(void) {}
void Tier2CoverageTick(int frame) { (void)frame; }
void Tier2CoverageWriteManifest(const char *path, const char *rom_title) {
    (void)path; (void)rom_title;
}
void Tier2CoverageWriteDefaultManifest(const char *rom_title) { (void)rom_title; }


RecompReturn interp_tier_dispatch_interrupt(CpuState *cpu, uint32 target_pc24) {
    return try_aot_dispatch(cpu, "interrupt_tier", target_pc24, 0, 0, 0, 0);
}

RecompReturn interp_tier_dispatch_balanced(CpuState *cpu, uint32 target_pc24,
    uint32 site_pc24, uint16 entry_s, uint8 hrv, bool from_indirect) {
    (void)from_indirect;
    return try_aot_dispatch(cpu, "balanced", target_pc24, site_pc24, 1, entry_s, hrv);
}

RecompReturn interp_tier_dispatch_tail_ex(CpuState *cpu, uint32 target_pc24,
    uint32 site_pc24, uint16 entry_s, uint8 hrv, bool from_indirect) {
    (void)from_indirect;
    if (g_recomp_stack_top > 0 && g_cpu_entry_s[g_recomp_stack_top - 1] == entry_s)
        cpu_mark_caller_returns_verbatim();
    return try_aot_dispatch(cpu, "tail_ex", target_pc24, site_pc24, 1, entry_s, hrv);
}

RecompReturn interp_tier_dispatch_bank_miss(CpuState *cpu, uint32 addr_pc24,
                                            uint16 entry_s, uint8 hrv) {
    return try_aot_dispatch(cpu, "bank_miss", addr_pc24, 0, 1, entry_s, hrv);
}
