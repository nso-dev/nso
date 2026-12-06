/* nsorw.cpp - see nsorw.h. Extracted from systems/n64/spaghettikart/spaghettimod.cpp (Rw*). */
#include "nsorw.h"

#include <fcntl.h>
#include <linux/fs.h>
#include <linux/userfaultfd.h>
#include <malloc.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

namespace {
constexpr size_t kPage = 4096, kPiece = 64;
constexpr unsigned kMaxReg = 8, kMaxTrk = 16;

struct Region { uintptr_t lo, hi; size_t base; };
struct Range { uintptr_t lo, hi; };   /* page aligned, inside a region, watched by the kernel */

struct Rw {
    Region reg[kMaxReg] = {};
    unsigned n = 0;
    size_t total = 0, budget = 0;
    uint8_t* shadow = nullptr;
    size_t shadowLen = 0;
    std::vector<uintptr_t> plain;     /* pages not watched: compared each time */
    Range trk[kMaxTrk] = {};
    unsigned ntrk = 0;
    std::vector<uintptr_t> dirty;
    std::vector<uint8_t> tmp;
    uint64_t run = 0, top = 0;
    int nrec = 0;
    size_t kept = 0;
    std::vector<uint8_t> rec[kNsoRwKeep];   /* by seq % kNsoRwKeep: runs of { uint32 off, uint32 len, len old bytes } */
    int uffd = -1, pagemap = -1;
    std::vector<page_region> wr;
    ~Rw() {
        if (uffd >= 0) close(uffd);
        if (pagemap >= 0) close(pagemap);
        if (shadow) munmap(shadow, shadowLen);
    }
} *RW = nullptr;
uint64_t gRuns = 0;

size_t Off(uintptr_t p) {
    for (unsigned r = 0; r < RW->n; r++)
        if (p >= RW->reg[r].lo && p < RW->reg[r].hi) return RW->reg[r].base + (p - RW->reg[r].lo);
    return SIZE_MAX;
}

bool Span(uintptr_t p, uintptr_t* a, uintptr_t* b) {   /* [a, b): the part of page p inside the state */
    for (unsigned r = 0; r < RW->n; r++)
        if (p + kPage > RW->reg[r].lo && p < RW->reg[r].hi) {
            *a = std::max(p, RW->reg[r].lo);
            *b = std::min(p + kPage, RW->reg[r].hi);
            return true;
        }
    return false;
}

/* The anonymous mappings inside the state, watched by the kernel from now on. False: none (all plain). */
bool TrackStart() {
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return false;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        unsigned long a, b, ino;
        char perm[8];
        int path = 0;
        if (sscanf(line, "%lx-%lx %7s %*s %*s %lu %n", &a, &b, perm, &ino, &path) < 4 || ino != 0 || perm[1] != 'w')
            continue;
        if (path > 0 && line[path] && line[path] != '\n') continue;   /* [heap], [stack]... */
        for (unsigned r = 0; r < RW->n; r++) {
            const uintptr_t lo = std::max<uintptr_t>(a, (RW->reg[r].lo + kPage - 1) / kPage * kPage);
            const uintptr_t hi = std::min<uintptr_t>(b, RW->reg[r].hi / kPage * kPage);
            if (hi > lo && hi - lo >= 16 * kPage && RW->ntrk < kMaxTrk) RW->trk[RW->ntrk++] = { lo, hi };
        }
    }
    fclose(f);
    if (!RW->ntrk) return false;
    RW->uffd = int(syscall(SYS_userfaultfd, O_CLOEXEC | O_NONBLOCK | UFFD_USER_MODE_ONLY));
    if (RW->uffd < 0) return false;
    uffdio_api api{};
    api.api = UFFD_API;
    api.features = UFFD_FEATURE_WP_ASYNC | UFFD_FEATURE_WP_UNPOPULATED;
    RW->pagemap = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
    if (RW->pagemap < 0 || ioctl(RW->uffd, UFFDIO_API, &api) != 0) return false;
    for (unsigned k = 0; k < RW->ntrk; k++) {
        uffdio_register reg{};
        reg.range = { RW->trk[k].lo, RW->trk[k].hi - RW->trk[k].lo };
        reg.mode = UFFDIO_REGISTER_MODE_WP;
        uffdio_writeprotect wp{};
        wp.range = reg.range;
        wp.mode = UFFDIO_WRITEPROTECT_MODE_WP;
        if (ioctl(RW->uffd, UFFDIO_REGISTER, &reg) != 0 || ioctl(RW->uffd, UFFDIO_WRITEPROTECT, &wp) != 0) return false;
    }
    return true;
}

/* Adds the watched pages written since the last call to dirty (and write-protects them again). */
bool TrackScan() {
    RW->wr.resize(512);
    for (unsigned k = 0; k < RW->ntrk; k++)
        for (uintptr_t at = RW->trk[k].lo; at < RW->trk[k].hi;) {
            pm_scan_arg a{};
            a.size = sizeof a;
            a.flags = PM_SCAN_WP_MATCHING | PM_SCAN_CHECK_WPASYNC;
            a.start = at;
            a.end = RW->trk[k].hi;
            a.vec = reinterpret_cast<uintptr_t>(RW->wr.data());
            a.vec_len = RW->wr.size();
            a.category_mask = PAGE_IS_WRITTEN;
            a.return_mask = PAGE_IS_WRITTEN;
            const long n = ioctl(RW->pagemap, PAGEMAP_SCAN, &a);
            if (n < 0 || a.walk_end <= at) return false;
            for (long i = 0; i < n; i++)
                for (uintptr_t p = RW->wr[i].start; p < RW->wr[i].end; p += kPage) RW->dirty.push_back(p);
            at = a.walk_end;
        }
    return true;
}

bool Dirty() {   /* pages that may differ from shadow */
    RW->dirty.clear();
    if (!TrackScan()) return false;
    RW->dirty.insert(RW->dirty.end(), RW->plain.begin(), RW->plain.end());
    return true;
}

void DropOldest() {
    std::vector<uint8_t>& r = RW->rec[(RW->top - uint64_t(RW->nrec) + 1) % kNsoRwKeep];
    RW->kept -= r.size();
    std::vector<uint8_t>().swap(r);
    RW->nrec--;
}

void Put(size_t off, size_t len) {   /* shadow bytes [off, off + len) into the game's memory */
    for (unsigned r = 0; r < RW->n && len; r++) {
        const size_t rl = RW->reg[r].hi - RW->reg[r].lo;
        if (off < RW->reg[r].base || off >= RW->reg[r].base + rl) continue;
        const size_t n = std::min(RW->reg[r].base + rl - off, len);
        memcpy(reinterpret_cast<void*>(RW->reg[r].lo + (off - RW->reg[r].base)), RW->shadow + off, n);
        off += n;
        len -= n;
    }
}
}  // namespace

void NsoRwStop() {
    if (!RW) return;
    delete RW;
    RW = nullptr;
    malloc_trim(0);
}

bool NsoRwOn() { return RW != nullptr; }

bool NsoRwStart(const NsoRwRegion* regions, unsigned n, size_t budget) {
    NsoRwStop();
    if (!regions || !n || n > kMaxReg) return false;
    RW = new (std::nothrow) Rw;
    if (!RW) return false;
    RW->budget = budget;
    for (unsigned i = 0; i < n; i++) {
        if (!regions[i].p || !regions[i].len) continue;
        const uintptr_t lo = reinterpret_cast<uintptr_t>(regions[i].p);
        RW->reg[RW->n++] = { lo, lo + regions[i].len, RW->total };
        RW->total += regions[i].len;
    }
    if (!RW->n || RW->total >= (size_t(1) << 32)) { NsoRwStop(); return false; }   /* offsets are 32-bit */
    if (!TrackStart()) {   /* no kernel help: every page is compared each time */
        if (RW->uffd >= 0) { close(RW->uffd); RW->uffd = -1; }
        RW->ntrk = 0;
    }
    RW->shadowLen = (RW->total + kPage - 1) / kPage * kPage;
    void* sh = mmap(nullptr, RW->shadowLen, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (sh == MAP_FAILED) { RW->shadowLen = 0; NsoRwStop(); return false; }
    RW->shadow = static_cast<uint8_t*>(sh);
    try {
        RW->dirty.reserve(4096);
        for (unsigned r = 0; r < RW->n; r++)
            for (uintptr_t p = RW->reg[r].lo / kPage * kPage; p < RW->reg[r].hi; p += kPage) {
                bool w = false;
                for (unsigned k = 0; k < RW->ntrk && !w; k++) w = p >= RW->trk[k].lo && p < RW->trk[k].hi;
                if (!w) RW->plain.push_back(p);
            }
        std::vector<uint64_t> pm(4096);   /* the first copy: watched pages that hold anything */
        for (unsigned k = 0; k < RW->ntrk; k++)
            for (uintptr_t at = RW->trk[k].lo; at < RW->trk[k].hi;) {
                const size_t cnt = std::min<size_t>(pm.size(), (RW->trk[k].hi - at) / kPage);
                const ssize_t got = pread(RW->pagemap, pm.data(), cnt * 8, off_t(at / kPage * 8));
                if (got != ssize_t(cnt * 8)) { NsoRwStop(); return false; }
                for (size_t i = 0; i < cnt; i++)
                    if (pm[i] & (uint64_t(3) << 62)) {   /* present or swapped */
                        const uintptr_t p = at + i * kPage;
                        const uint64_t* w = reinterpret_cast<const uint64_t*>(p);
                        bool zero = true;
                        for (size_t z = 0; z < kPage / 8 && zero; z++) zero = w[z] == 0;
                        if (!zero) memcpy(RW->shadow + Off(p), w, kPage);
                    }
                at += cnt * kPage;
            }
    } catch (...) { NsoRwStop(); return false; }
    for (uintptr_t p : RW->plain) {
        uintptr_t a, b;
        if (Span(p, &a, &b)) memcpy(RW->shadow + Off(a), reinterpret_cast<const void*>(a), b - a);
    }
    RW->run = ++gRuns;
    RW->top = 1;   /* ticket 1: the state as copied */
    return true;
}

bool NsoRwSave(NsoRwTicket* out) {
    if (out) *out = { 0, 0 };
    if (!RW) return false;
    std::vector<uint8_t>& t = RW->tmp;
    t.clear();
    size_t runAt = 0, runEnd = 0;
    bool open_ = false;
    try {
        if (!Dirty()) { NsoRwStop(); return false; }
        for (uintptr_t p : RW->dirty) {
            uintptr_t a, b;
            if (!Span(p, &a, &b)) continue;
            const size_t off = Off(a), len = b - a;
            uint8_t *mem = reinterpret_cast<uint8_t*>(a), *sh = RW->shadow + off;
            if (!memcmp(mem, sh, len)) continue;
            for (size_t c = 0; c < len; c += kPiece) {
                const size_t n = std::min(kPiece, len - c);
                if (!memcmp(mem + c, sh + c, n)) continue;
                if (!open_ || runEnd != off + c) {
                    const uint32_t hd[2] = { uint32_t(off + c), 0 };
                    runAt = t.size();
                    t.insert(t.end(), reinterpret_cast<const uint8_t*>(hd), reinterpret_cast<const uint8_t*>(hd) + 8);
                    open_ = true;
                }
                t.insert(t.end(), sh + c, sh + c + n);
                uint32_t l;
                memcpy(&l, t.data() + runAt + 4, 4);
                l += uint32_t(n);
                memcpy(t.data() + runAt + 4, &l, 4);
                runEnd = off + c + n;
                memcpy(sh + c, mem + c, n);
            }
        }
    } catch (...) { NsoRwStop(); return false; }   /* shadow is half updated */
    if (RW->nrec == kNsoRwKeep - 1) DropOldest();
    while (RW->nrec > 0 && RW->kept + t.size() > RW->budget) DropOldest();
    RW->top++;
    std::vector<uint8_t>& slot = RW->rec[RW->top % kNsoRwKeep];
    try { slot.assign(t.begin(), t.end()); } catch (...) { NsoRwStop(); return false; }
    slot.shrink_to_fit();
    RW->kept += slot.size();
    RW->nrec++;
    if (t.capacity() > (size_t(8) << 20)) std::vector<uint8_t>().swap(t);
    if (out) *out = { RW->run, RW->top };
    return true;
}

bool NsoRwHas(const NsoRwTicket& t) {
    return RW && t.run == RW->run && t.seq <= RW->top && t.seq >= RW->top - uint64_t(RW->nrec);
}

bool NsoRwLoad(const NsoRwTicket& t) {
    if (!NsoRwHas(t)) return false;
    bool ok = true;
    try { ok = Dirty(); } catch (...) { ok = false; }
    if (!ok) { NsoRwStop(); return false; }   /* the game is as it was, no history */
    for (uintptr_t p : RW->dirty) {   /* back to shadow (the newest ticket) where the game wrote since */
        uintptr_t a, b;
        if (!Span(p, &a, &b)) continue;
        const uint8_t* sh = RW->shadow + Off(a);
        if (memcmp(reinterpret_cast<void*>(a), sh, b - a)) memcpy(reinterpret_cast<void*>(a), sh, b - a);
    }
    for (; RW->top > t.seq; RW->top--, RW->nrec--) {   /* then one ticket back at a time */
        std::vector<uint8_t>& r = RW->rec[RW->top % kNsoRwKeep];
        const uint8_t *p = r.data(), *end = p + r.size();
        while (p + 8 <= end) {
            uint32_t off, len;
            memcpy(&off, p, 4);
            memcpy(&len, p + 4, 4);
            if (size_t(off) + len > RW->total || p + 8 + len > end) break;
            memcpy(RW->shadow + off, p + 8, len);
            Put(off, len);
            p += 8 + len;
        }
        RW->kept -= r.size();
        std::vector<uint8_t>().swap(r);
    }
    return true;
}
