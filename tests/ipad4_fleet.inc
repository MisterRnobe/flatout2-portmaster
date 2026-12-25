// Keep the player chassis and wheels intact. Other bodies live beyond the car.
#define DIRECT_WHEELS (mode != 0)
#define NATIVE_PAIR
#define NATIVE_BOX_CLIP
#define NATIVE_BOX_REDUCE
#include "ipad4_pair_rust.inc"
extern unsigned process_vehicle_pairs(unsigned char *, unsigned, void *, void *,
                                      void (*)(unsigned, unsigned, unsigned, unsigned), unsigned *);
static unsigned chassis(unsigned i) { return BODY + (i ? 0x2000 + 512 * i : 0); }
static void setup_pairs(unsigned n, unsigned trial) {
    unsigned pair = END - 3584;
    for (unsigned i = 0; i < n; ++i) {
        unsigned b = chassis(i);
        MEM32(b + 0xac) = b;
        MEM32(b + 0xa0) = MEM32(b + 0xa4) = 1;
        MEM32(b + 0x8c) = 100;
        if (i) {
            F(b + 48) = .51f * i;
            F(b + 56) = .23f * i;
            F(b + 0xd0) = -3.f * i;
            F(b + 0xd8) = 5.f * i;
            F(b + 0x10c) = 950 + 100 * i;
            F(b + 0xdc) = 1 / F(b + 0x10c);
            F(b + 0xf4) = -9.81f * F(b + 0x10c);
        }
        for (unsigned j = 0; j < i; ++j, pair += 32) {
            unsigned other = chassis(j);
            MEM32(pair + 4) = other + 64;
            MEM32(pair + 8) = MEM32(b + 0x98);
            MEM32(pair + 16) = (b + 64) | 1;
            MEM32(pair + 20) = MEM32(other + 0x98);
            MEM32(b + 0x98) = pair + 4;
            MEM32(other + 0x98) = pair + 16;
        }
    }
    MEM32(WORLD + 0x20748) = trial % 2;
}
static void register_pair(unsigned w, unsigned a, unsigned b, unsigned out) {
    edi = b;
    PUSH32(esp, 0);
    PUSH32(esp, out);
    PUSH32(esp, a);
    PUSH32(esp, w);
    RECOMP_CALL(sub_0056A850);
}
static int fleet_single(void) { return mode == 2; }
static int fleet_pairs(void) {
    if (mode != 3)
        return 0;
    unsigned frame = esp, w = MEM32(ebp + 8);
    esp -= 160;
    unsigned ok = process_vehicle_pairs(ram, w, ADDR(frame + 0x170), ADDR(esp), register_pair, &edges);
    esp = frame;
    if (!ok) {
        errors++;
        return 0;
    }
    MEM32(frame + 0x18) = w + 0x914 + 56 * MEM32(w + 0xf714);
    return 1;
}
