#define INFINITY __builtin_inff()
#define NAN __builtin_nanf("")
#ifdef FLEET
static int fleet_pairs(void), fleet_single(void);
static void rust_dispatch_pair(void);
#define PAIR_ICALL case 0x40cfd0: sub_0040CFD0(); break; case 0x40cfe0: sub_0040CFE0(); break;
#else
#define PAIR_ICALL
#endif
// Additional guest ABI used by 0056C850 and triangle contacts.
static void run_query(void), run_island(void), run_bounds(void);
static void unexpected(unsigned va) {
    host(4, "unexpected guest call ");
    print(va);
    host(4, "\n");
    host(0x18, (void *)0x20026);
}
static double resultFP;
#undef RECOMP_ENTER
#undef RECOMP_CALL
#undef RECOMP_RETURN
#undef RECOMP_ICALL_LW
#define RECOMP_ENTER(x) const int returnsFP = (x) == 0x570910 || (x) == 0x529300
#define RECOMP_RETURN()                                                                                      \
    do {                                                                                                     \
        if (_fp_top != returnsFP)                                                                            \
            errors++;                                                                                        \
        if (returnsFP)                                                                                       \
            resultFP = _st[0];                                                                               \
        return;                                                                                              \
    } while (0)
#define RECOMP_CALL(f)                                                                                       \
    do {                                                                                                     \
        PUSH32(esp, 0);                                                                                      \
        f();                                                                                                 \
        if (FP_RESULT(f))                                                                                    \
            fp_push(resultFP);                                                                               \
    } while (0)
#define RECOMP_ICALL_LW(i, x) RECOMP_ICALL(x)
#define RECOMP_ICALL(x)                                                                                      \
    do {                                                                                                     \
        unsigned va = (x);                                                                                   \
        PUSH32(esp, 0);                                                                                      \
        switch (va) {                                                                                        \
        PAIR_ICALL case 0x56f2b0:                                                                                       \
            sub_0056F2B0();                                                                                  \
            break;                                                                                           \
        case 0x56f2d0:                                                                                       \
            sub_0056F2D0();                                                                                  \
            break;                                                                                           \
        case 0x565220:                                                                                       \
            sub_00565220();                                                                                  \
            break;                                                                                           \
        case 0x56d1c0:                                                                                       \
            sub_0056D1C0();                                                                                  \
            break;                                                                                           \
        case 0x56d330:                                                                                       \
            sub_0056D330();                                                                                  \
            break;                                                                                           \
        default:                                                                                             \
            unexpected(va);                                                                                  \
        }                                                                                                    \
    } while (0)
static int64_t nearest(float v) {
    int n = (int)v;
    float rem = __builtin_fabsf(v - n);
    if (rem > 0.5f || (rem == 0.5f && (n & 1)))
        n += v < 0 ? -1 : 1;
    return n;
}
#define fp_st0_to_i64(v, s, c) nearest(v)
#define SET_LO16(a, b) ((a) = ((a) & 0xffff0000u) | (uint16_t)(b))
#define LO16(x) ((uint16_t)(x))
#define RECOMP_HOOK(va) ((void)0)
uint32_t g_recomp_skip_function;
#include "carry.inc"
#undef fabs
#include "../runtime/guest/triangle_contact.h"
#undef fabs
#define fabs __builtin_fabs
#include "../runtime/guest/triangle_decode.h"
#define fo2TreeMode 1
#define fo2ReaderMode 1
#define fo2DecodeMode 2
#define fo2ClipMode 4
#define NFS_ICALL_RECORD(x)
#define NFS_ICALL_COUNT()
#define NFS_CALLER_SAVE
#define NFS_CALLER_RESTORE
#define RECOMP_RETADDR 0
#define RECOMP_REGS_OUT()
#define RECOMP_REGS_IN()
#define recomp_yield_hook 0
#define RECOMP_YIELD_EVERY 65536
#define g_backedges edges
#define fo2DecodeAudit(...)
#define fo2ClipAudit(...)
#define fo2ContactAudit(...)
#define mach_absolute_time() 0
static unsigned nfs_icall_va;
#ifdef VEHICLE
#define FP_RESULT(f) (f == sub_00570910 || f == sub_00529300)
#undef fabs
#include "../runtime/guest/terrain_triangle.h"
#include "../runtime/guest/wheel_face.h"
#include "../runtime/guest/wheel_edge.h"
#define terrainNative 1
#define wheelPlanes 1
#define wheelFaceNative 1
#define wheelEdgeNative 1
#define memcpy __builtin_memcpy
extern double atan2(double, double), cos(double);
#else
#define FP_RESULT(f) (f == sub_00570910)
#endif
#undef fabs
#define fabs __builtin_fabs
