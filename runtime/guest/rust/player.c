// Forest-only ARM bridge. Called between RECOMP_REGS_OUT and RECOMP_REGS_IN.
// Only the main guest thread owns scratch. Never call guest code from Rust.
#ifndef PLAYER_CHECK
#include "recomp_types.h"
#include <stdio.h>
extern unsigned fo2RustBytes(void);
extern int fo2RustRegion(unsigned, unsigned, int);
extern int query_terrain_contacts(void *, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, int,
                                  unsigned, void *, unsigned *, void *);
extern unsigned step_rigid_bodies(void *, unsigned, unsigned, unsigned, unsigned,
                                  void (*)(unsigned, unsigned, unsigned, unsigned, unsigned),
                                  void (*)(unsigned, unsigned, unsigned), unsigned,
                                  void (*)(unsigned, unsigned, unsigned));
extern int update_tire_forces(void *, unsigned, unsigned, float, float);
extern int update_wheel_suspension(void *, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned *,
                                   void *, unsigned *, unsigned);
#endif

int fo2RustMode; // 0 off, 1 compare and retain C, 2 C baseline, 3 Rust with fallback
typedef struct {
    unsigned calls, used, fallback, errors;
} PhysicsCounts;
static PhysicsCounts totals[4];
static struct {
    unsigned count, length, busy;
    struct {
        unsigned address, size;
    } span[40];
    unsigned char before[16384], after[16384];
} txn;

#ifndef PLAYER_CHECK
static const char *parts[] = {"query", "island", "tire", "suspension"};
#define COUNT(x) __atomic_fetch_add(&(x), 1, __ATOMIC_RELAXED)
#define READ_COUNT(x) __atomic_load_n(&(x), __ATOMIC_RELAXED)
void fo2RustReport(void) {
    if (!fo2RustMode)
        return;
    for (unsigned i = 0; i < 4; i++) {
        PhysicsCounts *t = &totals[i];
        // Present may overlap a new physics call on the producer thread.
        unsigned used = READ_COUNT(t->used), fallback = READ_COUNT(t->fallback);
        unsigned calls = fo2RustMode == 2 ? READ_COUNT(t->calls) : used + fallback;
        fprintf(stderr, "[FO2 RUST] part=%s calls=%u used=%u fallback=%u errors=%u\n", parts[i], calls, used,
                fallback, READ_COUNT(t->errors));
    }
}
#else
#define COUNT(x) __atomic_fetch_add(&(x), 1, __ATOMIC_RELAXED)
#endif

static int readableBlock(unsigned va, unsigned size) { return va && !(va & 3) && fo2RustRegion(va, size, 0); }
static int saveBlock(unsigned va, unsigned size) {
    if (!va || (va & 3) || txn.count >= 40 || size > sizeof(txn.before) - txn.length ||
        !fo2RustRegion(va, size, 1))
        return 0;
    txn.span[txn.count].address = va;
    txn.span[txn.count++].size = size;
#ifdef PLAYER_COST
    snapshotCopy(txn.before + txn.length, (void *)ADDR(va), size);
#else
    __builtin_memcpy(txn.before + txn.length, (void *)ADDR(va), size);
#endif
    txn.length += size;
    return 1;
}
static void rollback(int compare) {
    unsigned offset = 0;
    for (unsigned i = 0; i < txn.count; i++) {
        void *dst = (void *)ADDR(txn.span[i].address);
        unsigned size = txn.span[i].size;
        if (compare)
            __builtin_memcpy(txn.after + offset, dst, size);
        __builtin_memcpy(dst, txn.before + offset, size);
        offset += size;
    }
}
static unsigned difference(void) {
    unsigned offset = 0;
    for (unsigned i = 0; i < txn.count; i++) {
        unsigned va = txn.span[i].address;
        for (unsigned j = 0; j < txn.span[i].size; j++)
            if (*(unsigned char *)ADDR(va + j) != txn.after[offset++])
                return va + j;
    }
    return 0;
}
static float physicsFloat(unsigned va) {
    float f;
    __builtin_memcpy(&f, (void *)ADDR(va), 4);
    return f;
}
// The loaded level owns the packed buffers throughout a physics call.
static int validTerrain(unsigned t) {
    return readableBlock(t, 64) && fo2RustRegion(MEM32(t + 52), 8, 0) && fo2RustRegion(MEM32(t + 56), 1, 0) &&
           fo2RustRegion(MEM32(t + 60), 6, 0);
}
static int validList(unsigned v, unsigned limit) {
    if (!readableBlock(v, 8))
        return 0;
    unsigned start = MEM32(v), end = MEM32(v + 4);
    return start == end ||
           (end > start && !(end & 3) && end - start <= limit * 4 && readableBlock(start, end - start));
}
static int prepareIsland(unsigned world, unsigned bodies, unsigned joints, unsigned top) {
    if (!readableBlock(world, 0x20740) || !validList(bodies, 32) || !validList(joints, 128) || top < 0x1100 ||
        !fo2RustRegion(top - 0x1100, 0x1100, 1) || !saveBlock(world + 0x20730, 8))
        return 0;
    for (unsigned i = MEM32(bodies); i < MEM32(bodies + 4); i += 4) {
        unsigned b = MEM32(i);
        if (!saveBlock(b, 0x114) || !readableBlock(MEM32(b + 0xbc), 64))
            return 0;
    }
    for (unsigned i = MEM32(joints); i < MEM32(joints + 4); i += 4) {
        unsigned j = MEM32(i);
        if (!readableBlock(j, 0x44))
            return 0;
        if (!(MEM32(j + 8) & 4))
            continue;
        if (MEM32(j) != 0x67bc0c || MEM32(j + 0x34) || !readableBlock(MEM32(j + 0x38), 52))
            return 0;
        for (unsigned k = 0; k < 2; k++) {
            unsigned b = MEM32(j + 24 + 16 * k);
            if (k && !b)
                continue;
            unsigned n = 1;
            while (n < txn.count && txn.span[n].address != b)
                n++;
            if (n == txn.count)
                return 0;
        }
    }
    return 1;
}
typedef struct {
    unsigned a, c, d, top, cost;
} PhysicsReturn;
// Tires and suspension reject before writing. Audit still needs every
// output byte for the second execution on the original inputs.
static int outputBlock(unsigned va, unsigned size) {
    return fo2RustMode == 1 ? saveBlock(va, size) : va && !(va & 3) && fo2RustRegion(va, size, 1);
}
static int attemptPhysics(unsigned part, unsigned bytes, unsigned budget, PhysicsReturn *r) {
    unsigned top = r->top;
    void *base = (void *)ADDR(0);
    if ((top & 3) || (part < 2 && !readableBlock(top, part == 0 ? 32 : 8)))
        return 0;
    if (part == 0) {
        static unsigned scratch[6436 / 4], staged[32 * 56 / 4];
        unsigned t = MEM32(top + 8), b = MEM32(top + 12), out = MEM32(top + 16), mat = MEM32(top + 20);
        if (!validTerrain(t) || !readableBlock(b, 236) || !readableBlock(MEM32(b + 0xbc), 32) ||
            !readableBlock(mat, 64 * 20) || !outputBlock(out, 32 * 56) || !outputBlock(top + 16, 4))
            return 0;
        int n = query_terrain_contacts(base, bytes, t, b, out, mat, MEM32(top + 24), MEM32(top + 28) != 0,
                                       g_fpu_cw, (void *)scratch, &r->cost, staged);
        if (n < 0 || r->cost >= budget || scratch[0] > 32)
            return 0;
        // The guest advances past all raw hits, including records that were
        // later reduced. Commit exactly that prefix, never the unused tail.
        unsigned written = scratch[0] * 56;
        if (written) {
#ifdef PLAYER_COST
            snapshotCopy((void *)ADDR(out), (void *)staged, written);
#else
            __builtin_memcpy((void *)ADDR(out), staged, written);
#endif
        }
        MEM32(top + 16) += written;
        r->a = n;
        r->top += 32;
    } else if (part == 1) {
        unsigned world = MEM32(top + 4);
        if (!prepareIsland(world, r->d, r->c, top))
            return 0;
        r->cost = step_rigid_bodies(base, world, r->d, r->c, top, 0, 0, 1, 0);
        if (r->cost == ~0u)
            return 0;
        r->top += 8;
    } else if (part == 2) {
        unsigned w = r->c;
        // No guest loop edges, no stack access and no failure after the first store.
        if (!budget || w < 0xb0 || !outputBlock(w - 0xb0, 0xb0 + 0x2ac))
            return 0;
        unsigned car = MEM32(w + 0x210);
        if (MEM32(w + 0x244) && physicsFloat(w + 0x254) > 0.01f &&
            (!outputBlock(car, 0x2bc) || !readableBlock(MEM32(w + 0x258), 0x44)))
            return 0;
        int active = update_tire_forces(base, bytes, w, physicsFloat(0x6d5fb0), physicsFloat(0x6d5fac));
        if (active < 0)
            return 0;
        float spin = physicsFloat(w + 0x2c);
        r->a = ((active ? car + 0x2b0 : 0) & 0xffff0000u) | 0x3000 |
               (spin < 0    ? 0x100
                : spin == 0 ? 0x4000
                            : 0);
        r->c = active ? top - 0xd0 + 0x78 : MEM32(w + 0x21c);
        if (active)
            r->d = top - 0xd0 + 0x2c;
        r->top += 4;
    } else {
        static unsigned scratch[18432 / 4];
        static uint64_t wheelCache[2056 / 8];
        unsigned car = g_edi, env = MEM32(0x8da758);
        if (!readableBlock(env, 0x1774) || !validTerrain(MEM32(env + 0x24)) || top < 0x1128 ||
            !fo2RustRegion(top - 0x1128, 0x1128, 1) || !outputBlock(car, 0x291c))
            return 0;
        if (update_wheel_suspension(base, bytes, car, env, top, g_fpu_cw, scratch, (void *)wheelCache,
                                    &r->cost, budget) < 0)
            return 0;
        unsigned last = car + 0xcf8 + 3 * 0x3a0;
        r->a = car + 0x28bc;
        r->c = 4;
        r->d = MEM32(last + 0x3c) ? MEM32(last + 0x5c) : 0;
        r->top += 4;
    }
    return 1;
}
void fo2RustDispatch(unsigned part, void (*original)(void)) {
    unsigned bytes;
    if (!fo2RustMode || !(bytes = fo2RustBytes()) || txn.busy) {
        original();
        return;
    }
    PhysicsCounts *t = &totals[part];
    COUNT(t->calls);
    if (fo2RustMode == 2) {
        original();
        return;
    }
    txn.busy = 1;
    txn.count = txn.length = 0;
    unsigned start = g_backedges;
    PhysicsReturn r = {g_eax, g_ecx, g_edx, g_esp, 0};
    // A cooperative yield must occur inside the original guest frame.
    unsigned budget = start < RECOMP_YIELD_EVERY ? RECOMP_YIELD_EVERY - start : 0;
    if (!attemptPhysics(part, bytes, budget, &r) || r.cost >= budget) {
        rollback(0);
        txn.busy = 0;
        COUNT(t->fallback);
        original();
        return;
    }
    COUNT(t->used);
    if (fo2RustMode == 1) {
        rollback(1);
        original();
        unsigned diff = difference();
        // 005692B0 consumes only EAX from the query. 0056C850 ignores island volatile registers.
        if (diff || g_esp != r.top || g_backedges != start + r.cost || (part != 1 && g_eax != r.a) ||
            (part >= 2 && (g_ecx != r.c || g_edx != r.d))) {
            if (COUNT(t->errors) == 0) {
#ifndef PLAYER_CHECK
                fprintf(stderr, "[FO2 RUST] mismatch=%s va=%08x edges=%u/%u regs=%x,%x,%x/%x,%x,%x\n",
                        parts[part], diff, g_backedges - start, r.cost, g_eax, g_ecx, g_edx, r.a, r.c, r.d);
#endif
            }
        }
    } else {
        g_eax = r.a;
        g_ecx = r.c;
        g_edx = r.d;
        g_esp = r.top;
        g_backedges = start + r.cost;
    }
    txn.busy = 0;
}
