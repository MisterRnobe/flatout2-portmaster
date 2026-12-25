// Isolate the actual 005692B0 -> 005691C0 pair ABI. No integration or
// rendering.
#define PAIR_TEST
#include "ipad4_solver.c"
enum { A = BODY, B = A + 0x400, OUT = B + 0x400, GUARD = 0x57abfe13 };
typedef struct {
    float matrix[16];
    unsigned split;
    float boxes[3][6];
} BodyFixture;
typedef struct {
    BodyFixture car[2];
    unsigned limit;
} Pair;
#include "pairs.inc"

static void body(unsigned b, const BodyFixture *src) {
    unsigned shape = b + 0x180;
    for (unsigned i = 0; i < 16; ++i)
        F(b + 4 * i) = src->matrix[i];
    MEM32(b + 0xb8) = 3 | (src->split << 7);
    MEM32(b + 0xbc) = shape;
    // Separate the child array from the embedded shape in differential tests.
#ifdef VERIFY_PAIR
    unsigned children = b + 0x300;
#else
    unsigned children = shape + 32;
#endif
    MEM32(shape + 4) = children;
    for (unsigned i = 0; i < 3; ++i)
        for (unsigned j = 0; j < 6; ++j)
            F((i ? children + 24 * (i - 1) : shape + 8) + 4 * j) = src->boxes[i][j];
}
#ifdef VERIFY_PAIR
// All starting vertices and contact budgets in both winding directions.
static void check_selection_cases(void) {
    const float ring[8][2] = {{1, 0},  {.75f, .75f},   {0, 1},  {-.75f, .75f},
                              {-1, 0}, {-.75f, -.75f}, {0, -1}, {.75f, -.75f}};
    esp = TOP;
    for (unsigned stride = 1; stride <= 7; stride += 6)
        for (unsigned n = 1; n <= 8; ++n) {
            for (unsigned i = 0; i < n; ++i) {
                unsigned k = ((8 * i / n) * stride) & 7;
                F(OUT + 8 * i) = ring[k][0];
                F(OUT + 8 * i + 4) = ring[k][1];
            }
            for (unsigned limit = 1; limit <= n; ++limit)
                for (unsigned first = 0; first < n; ++first) {
                    edx = OUT;
                    PUSH32(esp, OUT + 64);
                    PUSH32(esp, first);
                    PUSH32(esp, limit);
                    PUSH32(esp, n);
                    check_selection();
                    esp += 16;
                }
        }
    if (esp != TOP || selectionsChecked != 408)
        errors++;
    selectionsChecked = indicesChecked = 0;
}
// Exercise boundaries independently of SAT, which can reject a touching face.
static void check_clip_boundaries(void) {
    unsigned half = OUT, quad = OUT + 8, dst = OUT + 40;
    F(half) = F(half + 4) = 1;
    esp = TOP;
    for (int l = -2; l < 2; ++l)
        for (int r = l + 1; r <= 2; ++r)
            for (int b = -2; b < 2; ++b)
                for (int t = b + 1; t <= 2; ++t) {
                    F(quad) = F(quad + 24) = l;
                    F(quad + 8) = F(quad + 16) = r;
                    F(quad + 4) = F(quad + 12) = b;
                    F(quad + 20) = F(quad + 28) = t;
                    PUSH32(esp, dst);
                    PUSH32(esp, quad);
                    PUSH32(esp, half);
                    check_clip();
                    esp += 12;
                }
    const float diamond[8] = {0, -1.5f, 1.5f, 0, 0, 1.5f, -1.5f, 0};
    for (unsigned i = 0; i < 8; i++)
        F(quad + 4 * i) = diamond[i];
    PUSH32(esp, dst);
    PUSH32(esp, quad);
    PUSH32(esp, half);
    check_clip();
    esp += 12;
    if (eax != 8 || esp != TOP || clipsChecked != 101)
        errors++;
    clipsChecked = verticesChecked = 0;
}
#endif
__attribute__((noinline)) static void end_pair(void) { asm volatile("" ::: "memory"); }
void bench(void) {
#include "constants.inc"
#ifdef VERIFY_PAIR
    check_clip_boundaries();
    check_selection_cases();
#endif
    for (unsigned i = 0; i < sizeof(pairs) / sizeof(*pairs); ++i) {
        const Pair *p = pairs + i;
        memset(ADDR(TOP - 4096), 0, 4096);
        body(A, p->car);
        body(B, p->car + 1);
        for (unsigned j = 0; j < 8 * 14 + 2; ++j)
            MEM32(OUT - 4 + 4 * j) = GUARD;
        esi = A;
        edi = B;
        ebx = ebp = 0x12345678;
        eax = edx = ecx = edges = 0;
        esp = TOP - 16;
        MEM32(esp + 4) = WORLD;
        MEM32(esp + 8) = OUT;
        MEM32(esp + 12) = p->limit;
        unsigned start = ticks();
#if defined(NATIVE_PAIR) && !defined(VERIFY_PAIR)
        rust_dispatch_pair();
#else
        sub_005691C0();
#endif
        unsigned elapsed = ticks() - start;
        end_pair();
#ifdef VERIFY_PAIR
        unsigned original[8 * 14], expectedHits = eax, expectedEdges = edges;
        if (esp != TOP || esi != A || edi != B || ebp != 0x12345678 || ebx != ebp ||
            MEM32(OUT - 4) != GUARD || MEM32(OUT + 8 * 56) != GUARD)
            errors++;
        for (unsigned j = 0; j < 8 * 14; ++j) {
            original[j] = MEM32(OUT + 4 * j);
            MEM32(OUT + 4 * j) = GUARD;
        }
        memset(ADDR(TOP - 4096), 0, 4096);
        body(A, p->car);
        body(B, p->car + 1);
        eax = edx = ecx = edges = 0;
        esp = TOP - 16;
        MEM32(esp + 4) = WORLD;
        MEM32(esp + 8) = OUT;
        MEM32(esp + 12) = p->limit;
        rust_dispatch_pair();
        unsigned mismatch = 0;
        while (mismatch < 8 * 14 && original[mismatch] == MEM32(OUT + 4 * mismatch))
            ++mismatch;
        if (eax != expectedHits || edges != expectedEdges || mismatch != 8 * 14) {
            if (errors < 10) {
                host(4, "case ");
                print(i);
                host(4, " hits ");
                print(expectedHits);
                host(4, "/");
                print(eax);
                host(4, " edges ");
                print(expectedEdges);
                host(4, "/");
                print(edges);
                if (mismatch < 8 * 14) {
                    host(4, " word ");
                    print(mismatch);
                    host(4, " ");
                    print(original[mismatch]);
                    host(4, "/");
                    print(MEM32(OUT + 4 * mismatch));
                }
                host(4, "\n");
            }
            errors++;
        }
#endif
        unsigned limit = p->limit;
        if (p->car[0].split != p->car[1].split && limit < 8)
            limit *= 2;
        if (esp != TOP || esi != A || edi != B || ebx != 0x12345678 || ebp != ebx || eax > limit ||
            MEM32(OUT - 4) != GUARD || MEM32(OUT + 8 * 56) != GUARD)
            errors++;
        for (unsigned j = eax; j < 8; ++j)
            for (unsigned k = 0; k < 56; k += 4)
                if (MEM32(OUT + 56 * j + k) != GUARD)
                    errors++;
        unsigned hash = 0;
        for (unsigned j = 0; j < eax && j < 8; ++j) {
            unsigned c = OUT + j * 56;
            float norm = 0;
            for (unsigned k = 0; k < 7; ++k) {
                unsigned addr = c + (k == 6 ? 48 : 4 * k);
                float v = F(addr);
                if (!__builtin_isfinite(v))
                    errors++;
                if (k >= 3 && k < 6)
                    norm += v * v;
                hash = (hash * 33) ^ MEM32(addr);
            }
            // Axis-aligned, single hulls have a known minimum penetration.
            if (!p->car[0].split && !p->car[1].split && p->car[1].matrix[0] == 1.f &&
                p->car[1].matrix[5] == 1.f) {
                float depth = 1.9f - fabs(p->car[1].matrix[12]);
                float dy = 1.3f - fabs(p->car[1].matrix[13]);
                float dz = 4.2f - fabs(p->car[1].matrix[14]);
                if (dy < depth)
                    depth = dy;
                if (dz < depth)
                    depth = dz;
                if (fabs(F(c + 48) - depth) > .0001f)
                    errors++;
            }
            if (norm < 0.999f || norm > 1.001f || F(c + 48) < -0.0001f)
                errors++;
        }
        host(4, "ticks=");
        print(elapsed);
        host(4, " hits=");
        print(eax);
        host(4, " hash=");
        print(hash);
        host(4, " errors=");
        print(errors);
        host(4, "\n");
    }
#ifdef VERIFY_PAIR
    host(4, "clips=");
    print(clipsChecked);
    host(4, " vertices=");
    print(verticesChecked);
    host(4, " selections=");
    print(selectionsChecked);
    host(4, " indices=");
    print(indicesChecked);
    host(4, "\n");
#endif
    host(0x18, (void *)0x20026);
}
