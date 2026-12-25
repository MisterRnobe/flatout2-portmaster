// The two guest helpers use the same scratch layout as box_pair.rs.
// Stack grows down below the reserved 136-byte scratch region.
typedef struct {
    float half[2], quad[8], clipped[16];
    unsigned selected[8];
} PairScratch;
_Static_assert(sizeof(PairScratch) == 136, "box scratch");
static unsigned guest_offset(const void *p) { return (const unsigned char *)p - ram; }
#ifdef VERIFY_PAIR
extern unsigned clip_box_face(PairScratch *, unsigned *);
static unsigned clipsChecked, verticesChecked;
extern void select_face_contacts(PairScratch *, unsigned, unsigned, unsigned, unsigned *);
static unsigned selectionsChecked, indicesChecked;
static void check_selection(void) {
    unsigned count = MEM32(esp), limit = MEM32(esp + 4), deepest = MEM32(esp + 8), out = MEM32(esp + 12);
    unsigned start = edges, cost = 0;
    PairScratch s = {0};
    if (count > 8 || limit > count || deepest >= count)
        __builtin_trap();
    for (unsigned i = 0; i < 2 * count; i++)
        s.clipped[i] = F(edx + 4 * i);
    RECOMP_CALL(sub_00566840);
    select_face_contacts(&s, count, limit, deepest, &cost);
    ++selectionsChecked;
    indicesChecked += limit;
    if (cost != edges - start)
        errors++;
    for (unsigned i = 0; i < limit; ++i) {
        if (s.selected[i] != MEM32(out + 4 * i)) {
            if (!errors) {
                host(4, "selection ");
                print(count);
                host(4, "/");
                print(limit);
                host(4, " start=");
                print(deepest);
                host(4, " idx=");
                print(i);
                host(4, " guest=");
                print(MEM32(out + 4 * i));
                host(4, " rust=");
                print(s.selected[i]);
                host(4, "\n");
            }
            errors++;
        }
    }
}
static void check_clip(void) {
    unsigned half = MEM32(esp), quad = MEM32(esp + 4), out = MEM32(esp + 8);
    unsigned start = edges, cost = 0;
    PairScratch s = {0};
    for (unsigned i = 0; i < 2; ++i)
        s.half[i] = F(half + 4 * i);
    for (unsigned i = 0; i < 8; ++i)
        s.quad[i] = F(quad + 4 * i);
    RECOMP_CALL(sub_00566260);
    unsigned count = clip_box_face(&s, &cost);
    ++clipsChecked;
    verticesChecked += count;
    if (count != eax || count > 8 || cost != edges - start) {
        errors++;
        return;
    }
    for (unsigned i = 0; i < 2 * count; ++i) {
        unsigned word;
        __builtin_memcpy(&word, s.clipped + i, 4);
        if (word != MEM32(out + 4 * i))
            errors++;
    }
}
#endif
#ifdef NATIVE_BOX_CLIP
#define PAIR_CLIP 0
#else
#define PAIR_CLIP clip_pair
static unsigned clip_pair(PairScratch *s) {
    PUSH32(esp, guest_offset(s->clipped));
    PUSH32(esp, guest_offset(s->quad));
    PUSH32(esp, guest_offset(s->half));
    RECOMP_CALL(sub_00566260);
    esp += 12;
    return eax;
}
#endif
#ifdef NATIVE_BOX_REDUCE
#define PAIR_REDUCE 0
#else
#define PAIR_REDUCE reduce_pair
static void reduce_pair(PairScratch *s, unsigned count, unsigned limit, unsigned deepest) {
    edx = guest_offset(s->clipped);
    PUSH32(esp, guest_offset(s->selected));
    PUSH32(esp, deepest);
    PUSH32(esp, limit);
    PUSH32(esp, count);
    RECOMP_CALL(sub_00566840);
    esp += 16;
}
#endif
extern unsigned collide_oriented_boxes(const void *, const void *, const void *, const void *, void *,
                                       unsigned, PairScratch *, unsigned (*)(PairScratch *),
                                       void (*)(PairScratch *, unsigned, unsigned, unsigned), unsigned *);
static __attribute__((noinline)) void rust_box_pair(void) {
    unsigned top = esp, cost = 0;
    esp = (top - 144) & ~15u;
    eax = collide_oriented_boxes(ADDR(MEM32(top + 4)), ADDR(MEM32(top + 8)), ADDR(ecx), ADDR(eax),
                                 ADDR(MEM32(top + 12)), MEM32(top + 16), (void *)ADDR(esp), PAIR_CLIP,
                                 PAIR_REDUCE, &cost);
    if (esp != ((top - 144) & ~15u))
        errors++;
    edges += cost;
    esp = top + 20;
}

#ifdef NATIVE_PAIR
extern unsigned collide_vehicle_pair(const unsigned char *, unsigned, unsigned, void *, unsigned,
                                     PairScratch *, unsigned *);
static __attribute__((noinline)) void rust_dispatch_pair(void) {
    unsigned top = esp;
    PairScratch *scratch = (void *)ADDR((top - 144) & ~15u);
    eax = collide_vehicle_pair(ram, esi, edi, ADDR(MEM32(top + 8)), MEM32(top + 12), scratch, &edges);
    esp = top + 16;
}
#endif
