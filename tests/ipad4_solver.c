#include <stdint.h>
#include <stddef.h>
#include "boot.inc"
#include "flags.inc"
static unsigned char ram[0x900000] __attribute__((aligned(16)));
#define ADDR(a) (ram + (uint32_t)(a))
#define MEM16(a) (*(uint16_t *)ADDR(a))
#define MEM32(a) (*(uint32_t *)ADDR(a))
#define MEM64(a) (*(uint64_t *)ADDR(a))
#define LO8(a) ((uint8_t)(a))
#define HI8(a) ((uint8_t)((a) >> 8))
#define SET_LO8(a, b) ((a) = ((a) & ~255u) | (uint8_t)(b))
#define PUSH32(s, v)                                                                                         \
    do {                                                                                                     \
        uint32_t val = (v);                                                                                  \
        (s) -= 4;                                                                                            \
        MEM32(s) = val;                                                                                      \
    } while (0)
#define POP32_VAL(s) ((s) += 4, MEM32((s) - 4))
#define _fp_top ((int)(window + 16 - _st))
#define fp_push(x)                                                                                           \
    do {                                                                                                     \
        __typeof__(*_st) val = (x);                                                                          \
        *--_st = val;                                                                                        \
    } while (0)
#define fp_pop() (*_st++)
#define MEM8(a) (*ADDR(a))
#define F(a) (*(float *)ADDR(a))
#define fp_xch(i)                                                                                            \
    do {                                                                                                     \
        __typeof__(*_st) tmp = _st[i];                                                                       \
        _st[i] = _st[0];                                                                                     \
        _st[0] = tmp;                                                                                        \
    } while (0)
#define sqrt __builtin_sqrt
#define sqrtf __builtin_sqrtf
#define fabs __builtin_fabs
static unsigned eax, ebx, ecx, edx, edi, esi, ebp, esp, edges;
static volatile unsigned errors;
#ifdef VERIFY
static unsigned snapshot[4][0x340 / 4], pass_id, call_id;
static unsigned solver_rows;
static unsigned lambda[4][3], native_calls, guest_calls, breakable;
static void check_solver(unsigned s, unsigned n, unsigned output) {
    if (call_id >= 4) {
        errors++;
        return;
    }
    if (n != 1 && n != 3) {
        ++errors;
        return;
    }
    static unsigned expected_rows[4];
    if (!output) {
        solver_rows = n;
        if (!pass_id)
            expected_rows[call_id] = n;
        else if (n != expected_rows[call_id])
            ++errors;
    }
    if (output) {
        for (unsigned k = 0; k < n; k++) {
            unsigned val = MEM32(s + 0x240 + k * 4);
            unsigned *ref = &lambda[call_id][k];
            if (!pass_id)
                *ref = val;
            else if (*ref != val) {
                host(4, " lambda ");
                print(k);
                host(4, " ");
                print(*ref);
                host(4, "/");
                print(val);
                ++errors;
            }
        }
        ++call_id;
        return;
    }
    for (unsigned i = 0; i < 0x340; i += 4) {
        if (i < 0x180   ? i >= n * 32 * (1 + (MEM32(0x42028 + call_id * 256) != 0))
            : i < 0x240 ? (i - 0x180) / 32 >= n || i % 32 >= 4 * n
                        : (i >= 0x2c0 && i < 0x300) || i % 32 >= 4 * n)
            continue;
        unsigned *v = &snapshot[call_id][i / 4];
        if (!pass_id)
            *v = MEM32(s + i);
        else if (*v != MEM32(s + i)) {
            host(4, " diff ");
            print(i);
            host(4, " ");
            print(*v);
            host(4, "/");
            print(MEM32(s + i));
            errors++;
        }
    }
}
static void audit(unsigned s, unsigned n, unsigned output) {
    if (output)
        native_calls++;
    check_solver(s, n, output);
}
#define RECOMP_ENTER(x)                                                                                      \
    do {                                                                                                     \
        if ((x) == 0x574a50) {                                                                               \
            if (pass_id == 2)                                                                                \
                guest_calls++;                                                                               \
            check_solver(esp + 48, MEM32(esp + 8), 0);                                                       \
        }                                                                                                    \
    } while (0)
#define LCP_DONE() check_solver(esp, solver_rows, 1)
#else
#define audit 0
#define LCP_DONE()
#define RECOMP_ENTER(x)
#endif
#define RECOMP_RETURN()                                                                                      \
    do {                                                                                                     \
        if (_fp_top)                                                                                         \
            errors++;                                                                                        \
        return;                                                                                              \
    } while (0)
#define RECOMP_CALL(f)                                                                                       \
    do {                                                                                                     \
        PUSH32(esp, 0);                                                                                      \
        f();                                                                                                 \
    } while (0)
#define RECOMP_FLAGS_OUT()
#define RECOMP_FLAGS_IN()
#define RECOMP_BACKEDGE() (++edges)
#define FO2_SLOT(r, x) MEM32((r) + (x))
#define RECOMP_ICALL_LW(i, target)                                                                           \
    do {                                                                                                     \
        switch (target) {                                                                                    \
        case 0x56f2b0:                                                                                       \
            RECOMP_CALL(sub_0056F2B0);                                                                       \
            break;                                                                                           \
        case 0x56f2d0:                                                                                       \
            RECOMP_CALL(sub_0056F2D0);                                                                       \
            break;                                                                                           \
        default:                                                                                             \
            __builtin_trap();                                                                                \
        }                                                                                                    \
    } while (0)
#define RECOMP_ITAIL(x) __builtin_trap()
static void MEMSET32(void *d, unsigned x, unsigned n) {
    while (n)
        ((unsigned *)d)[--n] = x;
}
void *memmove(void *dst, const void *src, unsigned n) {
    unsigned char *d = dst;
    const unsigned char *s = src;
    if (d > s) {
        while (n) {
            --n;
            d[n] = s[n];
        }
    } else
        for (unsigned i = 0; i < n; ++i)
            d[i] = s[i];
    return dst;
}
void *memset(void *dst, int v, unsigned n) {
    while (n)
        ((unsigned char *)dst)[--n] = v;
    return dst;
}
void __aeabi_memclr4(void *d, unsigned n) { memset(d, 0, n); }
void __aeabi_memclr8(void *d, unsigned n) { memset(d, 0, n); }
static int64_t g_st_i64[8];
#ifdef WORLD_STEP
#include "ipad4_world.inc"
#endif
#ifdef PAIR_TEST
extern double atan2(double, double);
#define RECOMP_ICALL(target) do { \
    switch (target) { \
    case 0x40cfd0: RECOMP_CALL(sub_0040CFD0); break; \
    case 0x40cfe0: RECOMP_CALL(sub_0040CFE0); break; \
    default: __builtin_trap(); \
    } \
} while (0)
#endif
#include "lift.inc"
#ifdef WORLD_STEP
#undef RECOMP_CALL
#define RECOMP_CALL(f) do { PUSH32(esp,0); f(); } while(0)
#endif

enum {
    WORLD = 0x10000,
    BODIES = 0x40000,
    JOINTS = BODIES + 8,
    BODY = 0x41000,
#ifdef VERIFY_LIMITS
    END = 0x46000,
#elif defined(VEHICLE)
    END = 0x46000,
#else
    END = 0x43000,
#endif
    TOP = 0x800000
};
#ifndef PAIR_TEST
#ifndef WORLD_STEP
static unsigned expected[(END - BODIES) / 4], expected_edges;
static unsigned seed;
static float random_value(void) {
    seed = 1664525u * seed + 1013904223u;
    return (int)(seed >> 8) * (1.f / 8388608) - 1.f;
}
__attribute__((noinline)) static void setup(unsigned trial) {
    unsigned scene = trial % 8,
             n = scene == 1                 ? 8
                 : scene == 4 || scene >= 6 ? 2
                                            : 1,
             m = scene < 2    ? 0
                 : scene == 7 ? 4
                              : 1;
#ifdef VERIFY_LIMITS
    // Exercise both the last local inertia and the first guest overflow slot.
    scene = 6;
    n = 31 + trial % 3;
    m = 1;
#endif
    seed = trial + 123;
    memset(ADDR(BODIES), 0, END - BODIES);
    memset(ADDR(WORLD + 0x870), 0, 0x1000);
    memset(ADDR(TOP - 0x2000), 0, 0x2000);
    MEM32(BODIES) = BODIES + 16;
    MEM32(BODIES + 4) = BODIES + 16 + n * 4;
    unsigned joint_list = BODIES + (n > 8 ? 256 : 64);
    MEM32(JOINTS) = joint_list;
    MEM32(JOINTS + 4) = joint_list + m * 4;
    F(WORLD + 0x20724) = 0.01f;
    F(WORLD + 0x20728) = 100.f;
    F(WORLD + 0x20730) = F(WORLD + 0x20734) = 0;
    F(WORLD + 0x20738) = 1e-5f;
    F(WORLD + 0x2073c) = 0.2f;
    if (trial >= 8)
        F(WORLD + 0x20738) = 0.0002f;
    for (unsigned i = 0; i < n; i++) {
        unsigned b = BODY + 512 * i;
#ifdef VERIFY_LIMITS
        if (i >= 8) b += 0x400; // Skip the joint and contact records.
#endif
        unsigned shape = b + 0x180;
        MEM32(BODIES + 16 + 4 * i) = b;
        MEM32(b + 0xbc) = shape;
        F(b + 0x10c) = 2 + i;
        F(b + 0xdc) = 1 / F(b + 0x10c);
        F(b + 0xc8) = 0.6f;
        F(b + 0xcc) = 0.8f;
        F(b) = F(b + 20) = 0.28f;
        F(b + 4) = 0.96f;
        F(b + 16) = -0.96f;
        F(b + 40) = 1;
        for (unsigned j = 0; j < 12; j += 4) {
            F(shape + 32 + j) = 2 + random_value();
            F(shape + 48 + j) = 1 / F(shape + 32 + j);
            F(b + 48 + j) = random_value();
            F(b + 0xd0 + j) = 4 * random_value();
            F(b + 0xe0 + j) = (trial % 5 ? 2 : 30) * random_value();
            F(b + 0xf0 + j) = 30 * random_value();
            F(b + 0x100 + j) = random_value();
        }
        if (trial >= 8) {
            MEM32(b + 0xb8) = (trial % 7 == 0) ? 0x40000 : 0;
            float x = random_value(), y = random_value(), z = random_value(), w = 1;
            float k = 1 / sqrtf(x * x + y * y + z * z + w * w);
            x *= k;
            y *= k;
            z *= k;
            w *= k;
            F(b + 0xc0) = x;
            F(b + 0xc4) = y;
            F(b + 0xc8) = z;
            F(b + 0xcc) = w;
            F(b) = 1 - 2 * (y * y + z * z);
            F(b + 4) = 2 * (x * y + w * z);
            F(b + 8) = 2 * (x * z - w * y);
            F(b + 16) = 2 * (x * y - w * z);
            F(b + 20) = 1 - 2 * (x * x + z * z);
            F(b + 24) = 2 * (y * z + w * x);
            F(b + 32) = 2 * (x * z + w * y);
            F(b + 36) = 2 * (y * z - w * x);
            F(b + 40) = 1 - 2 * (x * x + y * y);
        }
        if (trial < 8)
            F(b + 0xd4) = i ? 1 : -2;
    }
    for (unsigned i = 0; i < m; i++) {
        unsigned a = BODY + 0x1000 + 256 * i, p = a + 128;
        MEM32(joint_list + i * 4) = a;
        MEM32(a) = 0x67bc0c;
        MEM32(a + 8) = scene == 2 ? 0 : 4 + (scene >= 5) + (trial % 3 == 0 ? 2 : 0);
        MEM32(a + 0x18) = BODY;
        MEM32(a + 0x28) = n == 2 && (i % 2 == 0) ? BODY + 512 : 0;
#ifdef VERIFY_LIMITS
        MEM32(a + 0x28) = MEM32(BODIES + 16 + 4 * (n - 1));
        if (trial >= 3) MEM32(a + 0x34) = p + 64;
#endif
        MEM32(a + 0x38) = p;
        F(a + 0x3c) = 0.4f;
        F(a + 0x40) = 0.7f;
        F(p) = random_value();
        F(p + 8) = random_value();
        F(p + 16) = 1;
        F(p + 48) = 0.03f + random_value() * 0.02f;
        if (trial >= 8) {
            if (scene != 2)
                MEM32(a + 8) |= ((trial / 8) % 8) << 3;
            F(a + 16) = 0.6f;
            F(p + 12) = 0.36f;
            F(p + 16) = 0.48f;
            F(p + 20) = 0.8f;
            if (trial % 3) {
                F(p + 16) = -0.8f;
                F(p + 20) = 0.48f;
            }
            F(p + 48) = 0.6f * random_value();
            if (trial >= 8192) {
                F(a + 0x40) = (trial % 13 == 0) ? 0.f : 2.f + 2.f * random_value();
                F(a + 0x3c) = 0.5f + 0.5f * random_value();
                F(a + 16) = 1.f + 0.9f * random_value();
            }
            if (trial % 11 == 0)
                MEM32(a + 0x34) = p + 64;
        }
    }
    // Axis-aligned central contact, with one or both tangent residuals
    // exactly zero. Exercise both free and saturated first tangents.
    if (trial >= 8192 && trial < 8224 && scene == 5) {
        unsigned a = BODY + 0x1000, p = a + 128;
        MEMSET32(ADDR(BODY + 0x30), 0, 3);
        MEMSET32(ADDR(BODY + 0xe0), 0, 3);
        MEMSET32(ADDR(BODY + 0xf0), 0, 3);
        MEMSET32(ADDR(BODY + 0x100), 0, 3);
        MEMSET32(ADDR(p), 0, 6);
        F(p + 16) = 1;
        F(p + 48) = 0.01f;
        MEM32(a + 8) = 5;
        MEM32(a + 0x34) = 0;
        F(a + 64) = 0.5f;
        F(BODY + 0xd0) = trial < 8200 ? 0.f : trial < 8208 ? 0.25f : 2.f;
        F(BODY + 0xd4) = -1;
        F(BODY + 0xd8) = trial >= 8216 ? 1.f : 0.f;
    }
    esp = TOP - 8;
    MEM32(esp + 4) = WORLD;
    edx = BODIES;
    ecx = JOINTS;
    edi = esi = ebx = ebp = 0x12345678;
    eax = edges = 0;
}
#endif
static void contact(unsigned world, unsigned joint, unsigned pair, unsigned matrices, unsigned sp) {
#ifdef VERIFY
    if (pass_id == 2) {
        if (!MEM32(joint + 0x34))
            ++errors;
        breakable++;
    }
#endif
    esp = sp;
    PUSH32(esp, matrices);
    PUSH32(esp, pair);
    PUSH32(esp, joint);
    PUSH32(esp, world);
    RECOMP_CALL(sub_00572FB0);
    if (esp != sp)
        errors++;
}
static void solve(unsigned world, unsigned n, unsigned s) {
    esp = s;
    PUSH32(esp, s + 0x340);
    PUSH32(esp, s + 0x320);
    PUSH32(esp, s + 0x2a0);
    PUSH32(esp, s + 0x280);
    PUSH32(esp, s + 0x2c0);
    PUSH32(esp, s + 0x300);
    PUSH32(esp, s + 0x240);
    PUSH32(esp, s + 0x180);
    PUSH32(esp, 0);
    PUSH32(esp, n);
    PUSH32(esp, world + 0x870);
    RECOMP_CALL(sub_00574A50);
    LCP_DONE();
    if (esp != s)
        errors++;
}
extern unsigned step_rigid_bodies(void *, unsigned, unsigned, unsigned, unsigned,
                                  void (*)(unsigned, unsigned, unsigned, unsigned, unsigned),
                                  void (*)(unsigned, unsigned, unsigned), unsigned,
                                  void (*)(unsigned, unsigned, unsigned));
__attribute__((noinline)) static void rust_entry(unsigned native) {
    unsigned top = esp;
    unsigned extra = step_rigid_bodies(ram, MEM32(top + 4), edx, ecx, top, contact, solve, native, audit);
    edges += extra;
    esp = top + 8;
}
#ifndef WORLD_STEP
void bench(void) {
#include "constants.inc"
#ifdef VERIFY_MOTION
    // Eight free bodies. Feed each output into the next step so a one-bit
    // rotation error cannot be hidden by reinitializing the transforms.
    static unsigned before[(END - BODIES) / 4];
    setup(9);
    unsigned step = 0;
    for (; step < 1000 && !errors; ++step) {
        for (unsigned i = 0; i < 8; ++i) {
            unsigned b = BODY + 512 * i;
            F(b + 0xf0) = ((int)((step + i) % 13) - 6) * 0.125f;
            F(b + 0x104) = ((int)((step + i) % 17) - 8) * 0.0625f;
        }
        for (unsigned j = 0; j < (END - BODIES) / 4; ++j)
            before[j] = MEM32(BODIES + 4 * j);
        for (unsigned pass = 0; pass < 2; ++pass) {
            esp = TOP - 8;
            MEM32(esp + 4) = WORLD;
            edx = BODIES;
            ecx = JOINTS;
            eax = edges = 0;
            if (pass)
                rust_entry(1);
            else
                sub_00573780();
            if (esp != TOP || esi != 0x12345678 || edi != esi || ebx != esi || ebp != esi)
                errors++;
            if (!pass)
                expected_edges = edges;
            else if (edges != expected_edges)
                errors++;
            for (unsigned j = 0; j < (END - BODIES) / 4; ++j) {
                unsigned addr = BODIES + 4 * j;
                if (!pass) {
                    expected[j] = MEM32(addr);
                    MEM32(addr) = before[j];
                } else if (expected[j] != MEM32(addr)) {
                    host(4, "motion mismatch at ");
                    print(addr);
                    errors++;
                    break;
                }
            }
        }
        for (unsigned i = 0; i < 8; i++) {
            unsigned b = BODY + 512 * i;
            for (unsigned k = 0; k < 16; k++)
                if (!__builtin_isfinite(F(b + k * 4)))
                    errors++;
        }
    }
    host(4, "steps=");
    print(step);
    host(4, " errors=");
    print(errors);
    host(4, "\n");
    host(0x18, (void *)0x20026);
    return;
#endif
#ifdef VERIFY_LIMITS
    const unsigned trials = 6;
#elif defined(VERIFY)
    const unsigned trials = 65536;
#else
    const unsigned trials = 8;
#endif
    for (unsigned i = 0; i < trials && !errors; i++)
        for (unsigned pass = 0; pass < 3; pass++) {
            setup(i);
#ifdef VERIFY
            pass_id = pass;
            call_id = 0;
#endif
            unsigned begin = ticks();
            if (pass)
                rust_entry(pass - 1);
            else
                sub_00573780();
            unsigned elapsed = ticks() - begin;
#ifdef VERIFY
            // Each active fixture joint must reach the real guest solver.
            if (call_id != (i % 8 < 3 ? 0 : i % 8 == 7 ? 4 : 1))
                ++errors;
#endif
#ifndef VERIFY
            host(4, "t=");
            print(elapsed);
            host(4, "\n");
#endif
            if (esp != TOP || ebx != 0x12345678 || esi != ebx || edi != ebx || ebp != ebx ||
                F(WORLD + 0x20730) != 0.01f || F(WORLD + 0x20734) != 100.f)
                errors++;
            if (!pass)
                expected_edges = edges;
            else if (edges != expected_edges) {
                host(4, "edges ");
                print(expected_edges);
                host(4, "/");
                print(edges);
                errors++;
            }
            for (unsigned j = 0; j < (END - BODIES) / 4; j++) {
                unsigned x = MEM32(BODIES + 4 * j);
                if (!pass)
                    expected[j] = x;
                else if (expected[j] != x) {
                    host(4, " offset ");
                    print(4 * j + BODIES - BODY);
                    host(4, " ");
                    print(expected[j]);
                    host(4, "/");
                    print(x);
                    errors++;
                    break;
                }
            }
            if (errors) {
                host(4, " trial ");
                print(i);
                host(4, " pass ");
                print(pass);
                break;
            }
        }
#ifdef VERIFY
    host(4, "native=");
    print(native_calls);
    host(4, " guest=");
    print(guest_calls);
    host(4, " breakable=");
    print(breakable);
#endif
    host(4, " errors=");
    print(errors);
    host(4, "\n");
    host(0x18, (void *)0x20026);
}

#endif
#endif // PAIR_TEST
