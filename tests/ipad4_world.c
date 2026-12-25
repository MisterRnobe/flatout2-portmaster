#define WORLD_STEP
#include "ipad4_solver.c"
void __aeabi_memcpy(void *dst, const void *src, unsigned n) {
    for (unsigned i = 0; i < n; ++i)
        ((char *)dst)[i] = ((const char *)src)[i];
}
void __aeabi_memcpy4(void *d, const void *s, unsigned n) { __aeabi_memcpy(d, s, n); }
void __aeabi_memcpy8(void *d, const void *s, unsigned n) { __aeabi_memcpy(d, s, n); }
void __aeabi_memmove(void *dst, const void *src, unsigned n) {
    if ((uintptr_t)dst < (uintptr_t)src)
        __aeabi_memcpy(dst, src, n);
    else
        while (n) {
            --n;
            ((char *)dst)[n] = ((const char *)src)[n];
        }
}
typedef struct {
    unsigned rawHits, leafCount, recordCount;
    unsigned leaves[256 * 2], records[256 * 4], reduced[5 * 14];
} QueryScratch;
_Static_assert(sizeof(QueryScratch) == 6436, "Rust scratch layout");
static QueryScratch queryScratch;
extern int query_terrain_contacts(void *, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, int,
                                  unsigned, QueryScratch *, unsigned *, void *);
extern void transform_box_bounds(float *, const float *, const float *, const float *);
extern void transform_box_bounds_simd(float *, const float *, const float *, const float *);
static unsigned mode;
#ifdef FLEET
#include "ipad4_fleet.inc"
#else
#define chassis(i) (BODY + 512 * (i))
#endif
#ifdef PLAYER_CHECK
#define g_eax eax
#define g_ecx ecx
#define g_edx edx
#define g_esp esp
#define g_edi edi
#define g_fpu_cw 0
#define RECOMP_YIELD_EVERY 65536
static unsigned fo2RustBytes(void) { return sizeof ram; }
#ifdef PLAYER_COST
// Modes: C baseline, direct Rust + SIMD bounds, direct Rust with lifted
// bounds, and the same lifted bounds with the player dispatch.
#define DISPATCH_PLAYER (mode == 0 || mode == 3)
#define DIRECT_WHEELS (mode == 1 || mode == 2)
static unsigned regionCalls, copiedBytes;
__attribute__((noinline)) static int fo2RustRegion(unsigned a, unsigned n, int write) {
    ++regionCalls;
    return a && a < sizeof ram && n <= sizeof ram - a;
}
// Bare metal has no iOS libc. Model the aligned snapshot copy separately
// from the byte loop used by the rest of the freestanding test harness.
__attribute__((noinline)) static void snapshotCopy(unsigned char *dst, const unsigned char *src, unsigned n) {
    copiedBytes += n;
    while (n >= 64) {
        __builtin_memcpy(dst, src, 64);
        dst += 64;
        src += 64;
        n -= 64;
    }
    while (n) {
        __builtin_memcpy(dst, src, 4);
        dst += 4;
        src += 4;
        n -= 4;
    }
}
#else
#define DISPATCH_PLAYER 1
static int fo2RustRegion(unsigned a,unsigned n,int write) { return a && a<sizeof ram && n<=sizeof ram-a; }
#endif
void fo2RustDispatch(unsigned,void (*)(void));
#endif
#ifndef DIRECT_WHEELS
#define DIRECT_WHEELS (mode & 2)
#endif
#ifdef FLEET
#define world_mode (mode ? 3 : 0)
#elif defined(PLAYER_COST)
#define world_mode 3
#elif defined(VEHICLE)
#define world_mode ((mode & 1) ? 3 : 0)
#else
#define world_mode mode
#endif
static void run_query(void) {
#ifdef PLAYER_CHECK
    if (DISPATCH_PLAYER) {
        fo2RustDispatch(0,sub_00570040);
        return;
    }
#endif
    if (!(world_mode & 1)) {
        sub_00570040();
        return;
    }
    int n = query_terrain_contacts(ram, sizeof ram, MEM32(esp + 8), MEM32(esp + 12), MEM32(esp + 16),
                                   MEM32(esp + 20), MEM32(esp + 24), MEM32(esp + 28) != 0, 0, &queryScratch,
                                   &edges, 0);
    if (n < 0)
        unexpected(0x570040);
    MEM32(esp + 16) += queryScratch.rawHits * 56;
    eax = n;
    esp += 32;
}
static void run_bounds(void) {
#ifdef PLAYER_CHECK
#ifdef PLAYER_COST
    if (mode != 1)
#endif
    {
        sub_0056D6D0();
        return;
    }
#endif
    if (!(world_mode & 1)) {
        sub_0056D6D0();
        return;
    }
    transform_box_bounds_simd((void *)ADDR(ecx), (void *)ADDR(MEM32(esp + 4)), (void *)ADDR(MEM32(esp + 8)),
                              (void *)ADDR(MEM32(esp + 12)));
    esp += 16;
}
static void run_island(void) {
#ifdef PLAYER_CHECK
    if (DISPATCH_PLAYER) {
        fo2RustDispatch(1,sub_00573780);
        return;
    }
#endif
    if (world_mode & 2)
        rust_entry(1);
    else
        sub_00573780();
}
enum {
    TERRAIN = 0x50000,
    TREE = TERRAIN + 256,
    DATA = TREE + 256,
    VERT = DATA + 256,
    MAT = VERT + 512,
    LIST = WORLD + 0x8dc,
    NODES = END - 4096
};
#ifdef VEHICLE
#include "ipad4_vehicle.inc"
#ifdef PLAYER_CHECK
#include "../runtime/guest/rust/player.c"
#endif
#endif
static void terrain(unsigned kind) {
    for (unsigned a = 0; a < 3; a++) {
        F(TERRAIN + 4 * a) = 16;
        F(TERRAIN + 12 + 4 * a) = 1.f / 16;
        MEM32(TERRAIN + 24 + 4 * a) = -256;
        MEM32(TERRAIN + 36 + 4 * a) = 256;
    }
    F(MAT + 4) = 0.7f;
    F(MAT + 8) = 0.4f;
    MEM32(TERRAIN + 52) = TREE;
    MEM32(TERRAIN + 56) = DATA;
    MEM32(TERRAIN + 60) = VERT;
    MEM8(MAT + 12) = 1;
    MEM32(TREE) = (8 << 8) | 4;
    MEM32(TREE + 4) = 8 | (-8u << 16);
    for (unsigned side = 0; side < 2; side++) {
        unsigned n = kind == 0 ? 1 : 4;
        unsigned data = DATA + side * 64;
        MEM32(TREE + 8 + 8 * side) = (side * 64 << 9) | ((side ? 5 : 3) << 6) | 7;
        MEM32(TREE + 12 + 8 * side) = n | ((side * 64) << 13) | ((kind == 4 && !side) << 7);
        for (unsigned j = 0; j < n; j++) {
            unsigned base = 9 * j;
            unsigned p = data + j * (side ? 3 : 4);
            MEM8(p) = 0;
            if (side) {
                unsigned packed = base | ((base + 3) << 5) | ((base + 6) << 10);
                MEM8(p + 1) = packed;
                MEM8(p + 2) = packed >> 8;
            } else {
                MEM8(p + 1) = base;
                MEM8(p + 2) = base + 3;
                MEM8(p + 3) = base + 6;
            }
            int x = side ? 4 : -6, z = (int)j * 4 - 10;
            if (kind == 1)
                z += 80;
            if (kind == 6)
                x += (side ? 80 : -80);
            if (kind == 4)
                z += 12;
            if (kind == 5)
                x += 32;
            for (unsigned k = 0; k < 3; k++) {
                unsigned v = VERT + side * 128 + 2 * base + 6 * k;
                MEM16(v) = x + (k == 2 ? 4 : 0);
                MEM16(v + 2) = kind == 7 ? (side ? 80 : -80) : -12;
                MEM16(v + 4) = z + (k == 1 ? 4 : 0);
            }
        }
    }
}
static void vector(unsigned a, unsigned storage) {
    MEM32(a) = MEM32(a + 4) = storage;
    MEM32(a + 8) = storage + 256;
}
__attribute__((noinline)) static void setup(unsigned trial) {
    unsigned kind = trial % 8;
    memset(ADDR(WORLD), 0, 0x20800);
    memset(ADDR(BODIES), 0, END - BODIES);
    memset(ADDR(TOP - 0x10000), 0, 0x10000);
    terrain(kind == 7 ? 2 : kind);
    for (unsigned i = 0; i < 4; i++)
        F(WORLD + 20 * i) = 1;
    F(WORLD + 0x20724) = 0.01f;
    F(WORLD + 0x20728) = 100.f;
    F(WORLD + 0x20738) = 1e-5f;
    F(WORLD + 0x2073c) = 0.2f;
    MEM32(WORLD + 0xf718) = TERRAIN;
    MEM32(WORLD + 0xf71c) = MAT;
    vector(WORLD + 0x8ec, BODIES);
    vector(WORLD + 0x8f8, BODIES + 256);
    vector(WORLD + 0x904, BODIES + 512);
    for (unsigned i = 0; i < 64; i++)
        MEM32(WORLD + 0xf720 + i * 68) = 0x67bc0c;
    unsigned n = kind == 7 ? 4 : kind == 6 || kind == 3 ? 2 : 1;
#ifdef VEHICLE
#ifdef FLEET
    n = 2 + kind % 3;
#else
    n = 1;
#endif
#endif
    MEM32(LIST + 12) = n;
    MEM32(LIST + 4) = NODES;
    MEM32(LIST) = NODES + 12 * (n - 1);
    for (unsigned i = 0; i < n; i++) {
        unsigned b = chassis(i), shape = b + 0x180, node = NODES + 12 * i;
        MEM32(node) = i ? node - 12 : LIST;
        MEM32(node + 4) = i + 1 < n ? node + 12 : LIST;
        MEM32(node + 8) = b;
        MEM32(b + 0xbc) = shape;
        MEM32(b + 0x130) = MEM32(b + 0x134) = b + 0x130;
        MEM32(b + 0xb8) = 3;
        F(b + 0x10c) = 2 + i;
        F(b + 0xdc) = 1 / F(b + 0x10c);
        F(b + 0x118) = 0.5f;
        F(b + 0xcc) = 1;
        F(b + 60) = 1;
        for (unsigned j = 0; j < 3; j++) {
            F(b + 20 * j) = 1;
            F(shape + 20 + 4 * j) = 1;
            F(shape + 32 + j * 4) = 2 + j;
            F(shape + 48 + j * 4) = 1 / F(shape + 32 + j * 4);
        }
        F(b + 48) = kind == 5 ? 2 : 0;
        F(b + 0xd4) = -1;
        F(b + 0xf4) = -19.6f;
        if (trial >= 8) {
            F(b + 0xd0) = ((int)(trial % 43) - 20) * 0.1f;
            F(b + 0xe8) = ((int)(trial % 59) - 30) * 0.01f;
            F(b + 52) = ((int)(trial % 31) - 15) * 0.025f;
        }
    }
#ifdef VEHICLE
    setup_car(trial);
#ifdef FLEET
    setup_pairs(n,trial);
#ifdef DETAILED_TERRAIN
    // 00569EE6 selects SAT depth and a limit of five contacts.
    for (unsigned i = 0; i < n; i++)
        MEM32(chassis(i) + 0xb8) |= 0x01000000u;
#endif
#endif
#else
    if (kind == 3) {
        // A persistent joint connects two bodies in the same island.
        unsigned joint = NODES + 256, point = joint + 128;
        MEM32(joint) = 0x67bc0c;
        MEM32(joint + 8) = 5;
        MEM32(joint + 24) = BODY;
        MEM32(joint + 40) = BODY + 512;
        MEM32(joint + 56) = point;
        F(joint + 64) = 0.7f;
        F(point + 12) = 1;
        F(point + 48) = 0.02f;
        for (unsigned i = 0; i < 2; i++) {
            unsigned list = BODY + 512 * i + 0x130, node = point + 64 + 12 * i, link = joint + 0x24 - i * 16;
            MEM32(list) = MEM32(list + 4) = node;
            MEM32(node) = MEM32(node + 4) = list;
            MEM32(node + 8) = link;
            MEM32(link) = joint;
        }
    }
#endif
    // Sorted sweep endpoints on X and Z. Initial ranges enclose the bodies.
    for (unsigned axis = 0; axis < 2; axis++) {
        unsigned prev = 0;
        for (unsigned k = 0; k < 2 * n; k++) {
            unsigned b = chassis(k % n), high = k >= n, e = b + 64 + axis * 32 + high * 16;
            MEM32(e) = high ? 1000000 : -1000000;
            MEM32(e + 4) = prev;
            MEM32(e + 12) = (b + 64) | (high ? 2 : 1);
            if (prev)
                MEM32(prev + 8) = e;
            else
                MEM32(WORLD + 64 + 4 * axis) = e;
            prev = e;
        }
    }
    esp = TOP - 12;
    MEM32(esp + 4) = WORLD;
    F(esp + 8) = 0.01f;
    ebx = esi = edi = ebp = 0x12345678;
    eax = ecx = edx = edges = 0;
}
static unsigned expected[0x20800 / 4 + (END - BODIES) / 4], saved_edges;
__attribute__((noinline)) static void end_sample(void) { asm volatile("" ::: "memory"); }
void bench(void) {
#include "constants.inc"
#ifdef CHECK_WORLD
    const unsigned trials = 1024;
#else
    const unsigned trials = 8;
#endif
#if defined(PLAYER_CHECK) && !defined(PLAYER_COST)
    const unsigned variants = 5;
#else
    const unsigned variants = 4;
#endif
    for (unsigned i = 0; i < trials && !errors; i++)
        for (mode = 0; mode < variants; mode++) {
            setup(i);
#ifdef PLAYER_COST
            regionCalls = copiedBytes = 0;
            fo2RustMode = mode == 0 ? 2 : 3;
#elif defined(PLAYER_CHECK)
            // Fifth pass forces rollback after each Rust calculation. The test
            // lift increments edges without actually yielding to a scheduler.
            fo2RustMode = mode == 4 ? 3 : mode;
            if (mode == 4) edges = RECOMP_YIELD_EVERY;
#endif
            unsigned begin = ticks();
#ifdef VEHICLE
            vehicle_step();
#else
            sub_0056C850();
#endif
            unsigned elapsed = ticks() - begin;
#ifdef FLEET
#ifndef CHECK_WORLD
            end_sample();
#endif
            unsigned pair_count=(MEM32(WORLD+0x908)-MEM32(WORLD+0x904))/4;
            unsigned hits=MEM32(WORLD+0xf714), body_hits=0;
            for (unsigned k=0;k<hits && k<1024;k++)
                body_hits+=MEM32(WORLD+0xf720+68*k+0x28)!=0;
            unsigned cars=2+(i%8)%3;
            if (pair_count!=cars*(cars-1)/2 || !body_hits || (i%8 && hits==body_hits))
                errors++;
#ifndef CHECK_WORLD
            host(4,"pairs=");print(pair_count);
            host(4," body_hits=");print(body_hits);host(4," ");
#endif
#endif
#ifdef PLAYER_CHECK
            if (mode == 4) edges -= RECOMP_YIELD_EVERY;
#endif
#ifndef CHECK_WORLD
#ifndef FLEET
            end_sample();
#endif
            host(4, "t=");
            print(elapsed);
            host(4, " hits=");
            print(MEM32(WORLD + 0xf714));
#ifdef PLAYER_COST
            host(4, " regions="); print(regionCalls);
            host(4, " bytes="); print(copiedBytes);
#endif
            host(4, "\n");
#endif
            if (MEM32(WORLD + 0xf714) != MEM32(WORLD + 0x20720) || MEM32(WORLD + 0xf714) > 64)
                errors++;
            if (esp != TOP || ebx != 0x12345678 || esi != ebx || edi != ebx || ebp != ebx)
                errors++;
            if (!mode)
                saved_edges = edges;
            else if (saved_edges != edges) {
                host(4, "edges ");
                print(saved_edges);
                host(4, "/");
                print(edges);
                errors++;
            }
            for (unsigned j = 0; j < sizeof(expected); j += 4) {
                unsigned addr = j < 0x20800 ? WORLD + j : BODIES + j - 0x20800;
                // The LCP owns a transient work area containing pointers into
                // the guest stack. Its output is checked through the bodies.
                if (addr >= WORLD + 0x870 && addr < WORLD + 0x8d0)
                    continue;
                if (!mode)
                    expected[j / 4] = MEM32(addr);
                else if (expected[j / 4] != MEM32(addr)) {
                    host(4, " diff ");
                    print(addr);
                    host(4, " ");
                    print(expected[j / 4]);
                    host(4, "/");
                    print(MEM32(addr));
                    errors++;
                    break;
                }
            }
            if (errors) {
                host(4, " trial ");
                print(i);
                host(4, " mode ");
                print(mode);
                break;
            }
        }
#ifdef PLAYER_CHECK
    for(unsigned i=0;i<4;i++) {
#ifdef PLAYER_COST
        if (!totals[i].used || totals[i].fallback || totals[i].errors) {
#else
        if(!totals[i].used || !totals[i].fallback || totals[i].errors) {
#endif
            host(4," part="); print(i); host(4," used="); print(totals[i].used);
            host(4," mismatches="); print(totals[i].errors); errors++;
        }
    }
#endif
    host(4, " errors=");
    print(errors);
    host(4, "\n");
    host(0x18, (void *)0x20026);
}
