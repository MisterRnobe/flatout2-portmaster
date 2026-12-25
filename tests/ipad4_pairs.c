// Whole 005692B0, including contact registration and both body-list passes.
#define PAIR_TEST
#include "ipad4_solver.c"
enum { ARRAY = 0x32000, PAIRS = 0x33000, STOP = 0x54000, LIST = WORLD + 0x8dc };
static unsigned snapshot[(STOP - WORLD) / 4], expected_edges;
extern unsigned process_vehicle_contacts(unsigned char *, unsigned, void *, void *,
                                         void (*)(unsigned, unsigned, unsigned, unsigned), unsigned *);

static void register_contact(unsigned world, unsigned a, unsigned b, unsigned dst) {
    edi = b;
    PUSH32(esp, 0);
    PUSH32(esp, dst);
    PUSH32(esp, a);
    PUSH32(esp, world);
    RECOMP_CALL(sub_0056A850);
}
static __attribute__((noinline)) void run_batch(void) {
    if (mode != 2) {
        sub_005692B0();
        return;
    }
    unsigned top = esp, frame = ((top - 4) & ~15u) - 0x330;
    unsigned saved = edi;
    esp = frame - 160;
    if (!process_vehicle_contacts(ram, MEM32(top + 4), ADDR(frame + 0x170), ADDR(esp), register_contact,
                                  &edges)) {
#ifdef CHECK_BATCH
        errors++; // None of the differential fixtures should fall back.
#endif
        esp = top;
        sub_005692B0();
        return;
    }
    edi = saved;
    esp = top + 8;
}
static __attribute__((noinline)) void end_batch(void) { asm volatile("" ::: "memory"); }
static void setup(unsigned count, unsigned reduced, unsigned seed, unsigned initial) {
    memset(ADDR(WORLD), 0, STOP - WORLD);
    memset(ADDR(TOP - 8192), 0x51, 8192);
    MEM32(WORLD + 0x904) = ARRAY;
    MEM32(WORLD + 0x908) = ARRAY + 4 * count;
    MEM32(WORLD + 0x20748) = reduced;
    MEM32(WORLD + 0xf714) = initial;
    MEM32(WORLD + 0x8ec) = ARRAY + 1024;
    MEM32(WORLD + 0x8f0) = ARRAY + 1032;
    for (unsigned i = 0; i < 1024; i++)
        MEM32(WORLD + 0xf720 + i * 68) = 0x67bc0c;
    unsigned last = LIST;
    unsigned cars = count > 15 ? 16 : count + 1;
    for (unsigned i = 0; i < cars; i++) {
        unsigned b = BODY + 1024 * i, shape = b + 0x180, node = b + 0x200;
        MEM32(last + 4) = node;
        MEM32(node + 8) = b;
        last = node;
        MEM32(b + 0x26c) = b;
        MEM32(b + 0xb8) = 0x801 | (((seed + i) % 3 == 0) ? 128 : 0) | (i == 0 ? 0x8000 : 0);
        MEM32(b + 0xbc) = shape;
        MEM32(b + 0x114) = 123;
        F(b + 0x118) = 0.4f + 0.01f * i;
        MEM32(shape + 4) = shape + 64;
        for (unsigned j = 0; j < 3; j++) {
            unsigned s = j ? shape + 64 + 24 * (j - 1) : shape + 8;
            F(s + 8) = j == 0 ? 0 : j == 1 ? -1.05f : 1.05f;
            F(s + 12) = .95f;
            F(s + 16) = .65f;
            F(s + 20) = j ? 1.05f : 2.1f;
        }
        float c = (i + seed) % 3 ? .8f : 1.f, s = c == 1 ? 0.f : .6f;
        F(b) = F(b + 40) = c;
        F(b + 8) = -s;
        F(b + 32) = s;
        F(b + 20) = F(b + 60) = 1;
        F(b + 48) = 1.35f * (i % 4);
        F(b + 52) = .07f * (i % 3);
        F(b + 56) = 2.1f * (i / 4);
        if (seed % 7)
            for (unsigned j = 0; j < 3; j++) {
                F(b + 0xd0 + 4 * j) = .3f * ((int)((i * 17 + seed * 3 + j) % 13) - 6);
                F(b + 0xe0 + 4 * j) = .09f * ((int)((i * 19 + seed + j) % 7) - 3);
            }
    }
    MEM32(last + 4) = LIST;
    MEM32(WORLD + 0x8e8) = cars;
    unsigned k = 0;
    for (unsigned gap = 1; gap < cars && k < count; gap++)
        for (unsigned i = 0; i + gap < cars && k < count; i++, k++) {
            unsigned p = PAIRS + 32 * k;
            MEM32(ARRAY + 4 * k) = p;
            MEM32(p) = 0x1234;
            MEM32(p + 4) = BODY + 1024 * i + 0x200 + (k & 1);
            MEM32(p + 16) = BODY + 1024 * (i + gap) + 0x200 + ((k >> 1) & 1);
        }
    esp = TOP - 8;
    MEM32(esp + 4) = WORLD;
    eax = edx = ecx = edges = 0;
    edi = 1;
    esi = 2;
    ebx = 3;
    ebp = 4;
}
#ifdef CHECK_BATCH
static void check_declines(void) {
    // Put exceptional flags on the last car so earlier pairs cannot be
    // partially committed before the guest takes over.
    const unsigned last = BODY + 8 * 1024;
    const unsigned flags[] = {0x40, 0x100, 2, 0, 0};
    for (unsigned k = 0; k < 5; k++) {
        setup(8, 0, 1, 0);
        MEM32(last + 0xb8) |= flags[k];
        if (k == 3)
            MEM32(last + 0x154) = 1;
        if (k == 4)
            MEM32(WORLD + 0x2074c) = 1;
        for (unsigned j = 0; j < (STOP - WORLD) / 4; j++)
            snapshot[j] = MEM32(WORLD + 4 * j);
        if (process_vehicle_contacts(ram, WORLD, ADDR(TOP - 512), ADDR(TOP - 768), register_contact,
                                     &edges) ||
            edges)
            errors++;
        for (unsigned j = 0; j < (STOP - WORLD) / 4; j++)
            if (snapshot[j] != MEM32(WORLD + 4 * j))
                errors++;
    }
}
#endif

void bench(void) {
#include "constants.inc"
    MEM32(0x67bc14) = 0x565220;
#include "batches.inc"
#ifdef CHECK_BATCH
    check_declines();
#endif
    for (unsigned i = 0; i < sizeof(batches) / sizeof(*batches); i++) {
        const unsigned *v = batches[i];
        for (mode = 0; mode < 3; mode++) {
            setup(v[0], v[1], v[2], v[3]);
            unsigned start = ticks();
            run_batch();
            unsigned elapsed = ticks() - start;
            end_batch();
            if (esp != TOP || edi != 1 || esi != 2 || ebx != 3 || ebp != 4)
                errors++;
            if (!mode)
                expected_edges = edges;
            if (edges != expected_edges)
                errors++;
            for (unsigned j = 0; j < (STOP - WORLD) / 4; j++) {
                unsigned val = MEM32(WORLD + 4 * j);
                if (!mode)
                    snapshot[j] = val;
                else if (snapshot[j] != val) {
                    host(4, "diff ");
                    print(WORLD + 4 * j);
                    host(4, " ");
                    print(snapshot[j]);
                    host(4, " ");
                    print(val);
                    host(4, "\n");
                    errors++;
                    break;
                }
            }
            print(elapsed);
            host(4, " ");
            print(MEM32(WORLD + 0xf714) - v[3]);
            host(4, " ");
            print(edges);
            host(4, " ");
            print(errors);
            host(4, "\n");
            if (errors)
                host(0x18, (void *)0x20026);
        }
    }
    host(0x18, (void *)0x20026);
}
