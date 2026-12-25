// 0044E0F0 x4 -> 0056C850 -> 0042BCC0 on the same chassis and terrain.
// These are the physics stages, not the intervening 004725C0 game logic.
enum { CAR = BODY - 0x1b0, ENV = 0x60000 };
static Fo2WheelCache cache;
static unsigned wheel_scratch[18432 / 4];
extern int update_tire_forces(void *, unsigned, unsigned, float, float);
extern int update_wheel_suspension(void *, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned *,
                                   Fo2WheelCache *, unsigned *, unsigned);
void __aeabi_memclr(void *d, unsigned n) { memset(d, 0, n); }
#undef MEM16
#define MEM16(a) (*(volatile uint16_t *)ADDR(a))
static void setup_car(unsigned trial) {
    unsigned kind = trial % 8;
    MEM32(0x8da758) = ENV;
    MEM32(ENV + 0x24) = TERRAIN;
    MEM32(ENV + 0x1b4 + 12) = 1;
    MEM32(ENV + 0x1b4 + 7 * 20 + 12) = 1;
    F(0x6d5fb0) = F(CAR + 0x1e08) = 0.01f;
    F(0x6d5fac) = F(CAR + 0x1e0c) = 100;
    F(CAR + 0x1db4) = 1;
    F(BODY + 0x10c) = 1200;
    F(BODY + 0xdc) = 1.f / 1200;
    F(BODY + 0xd8) = kind == 5 ? -30 : 16;
    F(BODY + 0xf4) = -11772;
    F(BODY + 52) *= 0.1f;
    F(BODY + 48) = kind == 3 ? 1.f / 32 : 0;
    unsigned B = CAR + 0x1e5c;
    F(B) = 0.012f;
    F(B + 4) = 0.025f;
    F(B + 8) = 0.08f;
    F(B + 12) = 0.9f;
    F(B + 16) = -80;
    F(B + 20) = 13000;
    F(B + 28) = 52000;
    F(B + 32) = 3.2f;
    F(B + 40) = 4;
    F(B + 44) = 160;
    F(B + 48) = 1.2f;
    F(B + 52) = -0.025f;
    F(B + 56) = 1.15f;
    F(B + 60) = -0.02f;
    F(B + 64) = 0.03f;
    for (unsigned i = 0; i < 4; i++) {
        unsigned w = CAR + 0xaf0 + 0x3a0 * i, q = w + 0x208, s = CAR + 0x18ac + i * 64;
        for (unsigned j = 0; j < 3; j++)
            F(w - 0xb0 + 20 * j) = 1;
        MEM32(w + 0x210) = CAR;
        MEM32(w + 0x258) = B;
        MEM32(w + 0x250) = i;
        MEM32(w + 0x244) = kind != 0;
        MEM32(w + 4) = 1;
        F(w + 0x21c) = 0.25f;
        F(w + 0x224) = 25;
        F(w + 0x228) = 0.23f;
        F(w - 0x80) = F(q - 4) = (i & 1) ? 0.5f : -0.5f;
        F(w - 0x7c) = -0.3f;
        F(w - 0x78) = F(q + 4) = (i & 2) ? 0.5f : -0.5f;
        F(w + 0x260) = 1;
        F(w + 0x254) = 3000;
        F(w + 0x28c) = 1.2f;
        F(w + 0x290) = 1.8f;
        F(w + 0x294) = 0.1f;
        F(w + 0x29c) = 0.2f;
        F(w + 0x2c) = kind == 5 ? -108.f : 120.f;
        F(q - 0x284) = -0.8f;
        F(s - 32) = 5000;
        F(s - 28) = F(s - 24) = 100;
        F(s - 20) = 0.6f;
        F(s - 16) = 0.05f;
        F(s - 12) = 0.75f;
        F(s - 8) = 0.6f;
    }
    if (kind == 4) {
        for (unsigned i = 0; i < 4; i++) {
            F(CAR + 0xaf0 + 0x3a0 * i + 0x2c) = 0;
            F(CAR + 0xaf0 + 0x3a0 * i + 0x230) = 400;
        }
    }
    if (kind == 7) {
        F(BODY + 0xd0) = -27;
        for (unsigned i = 0; i < 4; i++)
            F(CAR + 0xaf0 + 0x3a0 * i + 0x2c) = 300;
    }
    for (unsigned side = 0; side < 2; side++) {
        MEM32(TREE + 8 + 8 * side) = (side * 64 << 9) | (3 << 6) | 7;
        unsigned n = kind == 1 ? 1 : 4;
        MEM32(TREE + 12 + 8 * side) = n | ((side * 64) << 13);
        for (unsigned j = 0; j < n; j++) {
            unsigned base = 9 * j;
            MEM32(DATA + side * 64 + j * 4) = (base << 8) | ((base + 3) << 16) | ((base + 6) << 24);
            int x = side ? 8 : -8, z = j % 2 ? 8 : -8;
            for (unsigned k = 0; k < 3; k++) {
                unsigned v = VERT + side * 128 + 2 * base + 6 * k;
                MEM16(v) = x - 2 + (k == 2 ? 8 : 0) + (kind == 3 ? 3 : 0);
                MEM16(v + 2) = kind == 0 ? 64 : -8 - (int)(j / 2) + (kind == 6 && k == 2 ? 2 : 0);
                MEM16(v + 4) = z - 2 + (k == 1 ? 8 : 0);
            }
        }
    }
}
__attribute__((noinline)) static void vehicle_step(void) {
    for (unsigned i = 0; i < 4; i++) {
        ecx = CAR + 0xaf0 + i * 0x3a0;
        esp = TOP - 4;
#ifdef PLAYER_CHECK
        if (DISPATCH_PLAYER) fo2RustDispatch(2,sub_0044E0F0);
        else
#endif
        if (DIRECT_WHEELS) {
            if (update_tire_forces(ram, sizeof ram, ecx, F(0x6d5fb0), F(0x6d5fac)) < 0)
                errors++;
            esp += 4;
        } else
            sub_0044E0F0();
        if (esp != TOP)
            errors++;
    }
    esp = TOP - 12;
    MEM32(esp + 4) = WORLD;
    F(esp + 8) = 0.01f;
    sub_0056C850();
    if (esp != TOP)
        errors++;
    esp = TOP - 4;
    edi = CAR;
#if defined(PLAYER_CHECK) && !defined(PLAYER_COST)
    // At the exact yield threshold a retry must see the untouched car.
    static unsigned suspensionCost, originalCar[0x291c / 4];
    unsigned beforeEdges = edges;
    if (mode == 4) {
        for (unsigned j = 0; j < sizeof(originalCar); j += 4)
            originalCar[j / 4] = MEM32(CAR + j);
        unsigned consumed = 0;
        if (update_wheel_suspension(ram, sizeof ram, CAR, ENV, esp, 0, wheel_scratch,
                                    &cache, &consumed, suspensionCost) >= 0 || consumed)
            errors++;
        for (unsigned j = 0; j < sizeof(originalCar); j += 4)
            if (originalCar[j / 4] != MEM32(CAR + j))
                errors++;
    }
#endif
#ifdef PLAYER_CHECK
    if (DISPATCH_PLAYER) fo2RustDispatch(3,sub_0042BCC0);
    else
#endif
    if (DIRECT_WHEELS) {
        if (update_wheel_suspension(ram, sizeof ram, CAR, ENV, esp, 0, wheel_scratch, &cache, &edges, ~0u) < 0)
            errors++;
        esp += 4;
    } else
        sub_0042BCC0();
#if defined(PLAYER_CHECK) && !defined(PLAYER_COST)
    if (!mode)
        suspensionCost = edges - beforeEdges;
#endif
    if (edi != CAR)
        errors++;
    edi = 0x12345678;
}
