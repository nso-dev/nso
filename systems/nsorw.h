/* nsorw.h - NSO's shared rewind history for in-process port modules (C++, module side).
 *
 * A port names the memory that makes up its game state (its heaps, its save / audio contexts...);
 * NsoRwStart makes one copy of it (the "shadow", at load time, so the first snapshot costs nothing),
 * and each NsoRwSave then keeps only what changed since the last one, as runs of 64-byte pieces of the
 * older bytes, so going back puts those bytes back one ticket at a time. Large anonymous mappings
 * (malloc / mmap heaps) are watched by the kernel (userfaultfd write-protect, async, and PAGEMAP_SCAN,
 * Linux 6.7+), so a snapshot only looks at the pages written since the previous one; everything else
 * (or everything, without that kernel support) is compared each time. A snapshot of a game that
 * changes a few MB a second costs well under a millisecond, instead of copying the whole state.
 *
 * Extracted from SpaghettiKart's module (systems/n64/spaghettikart/spaghettimod.cpp, Rw*), which
 * keeps its own copy for now. Used by: Majora's Mask (2s2h, mm/2s2h/BenPort.cpp). */
#pragma once
#include <cstddef>
#include <cstdint>

struct NsoRwRegion { void* p; size_t len; };
struct NsoRwTicket { uint64_t run, seq; };   /* run 0 = no state */

constexpr int kNsoRwKeep = 640;              /* tickets kept at most (NSO keeps fewer) */

/* The regions (at most 8; total under 4 GB); budget = bytes of history kept (the oldest go first).
 * Copies the state once. False: no history (NSO's rewind stays empty). */
bool NsoRwStart(const NsoRwRegion* regions, unsigned n, size_t budget);
bool NsoRwOn();
/* The state now becomes the next ticket. */
bool NsoRwSave(NsoRwTicket* out);
/* True if t is still in the history (NsoRwLoad would succeed). */
bool NsoRwHas(const NsoRwTicket& t);
/* The memory back to ticket t; the tickets after it are gone. */
bool NsoRwLoad(const NsoRwTicket& t);
/* Drops the history and the shadow (the regions stay as they are). */
void NsoRwStop();
