// Isolate 570542..570750. Both paths use the same synthetic leaf predicate.
// The fixed heap has 31 nodes, so at most four pending branches and 16 leaves.
#include <stdint.h>
#include "ipad4_qemu_boot.h"
struct Node { uint32_t tag, data; };
struct Query { int32_t lo[3], hi[3]; };
struct Frame {
    uint32_t pad[0x50/4];
    int32_t hi[3];
    uint32_t gap[(0xdc-0x5c)/4];
    int32_t lo[3];
    uint32_t gap2[(0x194-0xe8)/4];
    int32_t queryHi[3];
    uint32_t gap3[(0x1e4-0x1a0)/4];
    int32_t queryLo[3];
    uint32_t stack[(0x7e0-0x1f0)/4];
    Node leaves[16];
};
static_assert(__builtin_offsetof(Frame,leaves)==0x7e0);
struct Input { Node nodes[31]; Query query; };
struct Result {
    Frame frame;
    unsigned count;
#ifdef VERIFY
    Query visits[16];
    unsigned visited, edges, ids[16];
#endif
};
static inline bool check(Result* out,const Node* node,const int32_t* lo,const int32_t* hi) {
#ifdef VERIFY
    out->ids[out->visited]=node->tag;
    Query& q=out->visits[out->visited++];
    for(unsigned a=0;a<3;++a) { q.lo[a]=lo[a]; q.hi[a]=hi[a]; }
#endif
    return ((lo[0]^lo[1]^lo[2]^hi[0]^hi[1]^hi[2])&1)!=0;
}
#define ADDR(a) ((void*)(uintptr_t)(a))
#define memcpy __builtin_memcpy
#define MEM32(a) (*(uint32_t*)(a))
#define MEM16(a) (*(uint16_t*)(a))
#define MEM8(a) (*(uint8_t*)(a))
#define LO8(a) ((uint8_t)(a))
#define PUSH32(s,x) do { s-=4; MEM32(s)=x; } while(0)
#define RECOMP_CALL(f) eax=check(out,(Node*)ebx,(int32_t*)esi,(int32_t*)edx)
#define RECOMP_FLAGS_IN()
#ifdef VERIFY
#define RECOMP_BACKEDGE() do { out->edges++; } while(0)
#else
#define RECOMP_BACKEDGE()
#endif
#define CMP_B(a,b) ((a)<(b))
#define CMP_G(a,b) ((int32_t)(a)>(int32_t)(b))
#define CMP_L(a,b) ((int32_t)(a)<(int32_t)(b))
#define CMP_NE(a,b) ((a)!=(b))
#define TEST_NZ(a,b) ((a)&(b))
#define TEST_Z(a,b) (!TEST_NZ(a,b))
#define FK_NARROW(a,b) (a)
#define recomp_flags_pack(a,b,c,d) (a)
enum { FK_INC, FK_DEC, FK_CMP, FK_ADD, FK_TEST, FK_EFLAGS };
#define WALK(name) extern "C" __attribute__((noinline)) void name(Result* out,const Input* in)
template<bool fo2TreeMode> static inline __attribute__((always_inline)) void walk(Result* out,const Input* in) {
    // Reserve room below the scratch frame for the two pushed arguments.
    uint32_t esp=(uintptr_t)&out->frame, ebp=esp, edx=(uintptr_t)in->nodes;
    uint32_t eax,ebx=edx,ecx,edi=esp+0x220,esi,_flag_a,_flag_b,_flag_k,_cf;
    MEM32(esp+0x18)=MEM32(esp+0x24)=0;
    MEM32(esp+0x1c)=edx;
    MEM32(esp+0x20)=esp+0x7e0;
    MEM32(esp+0x3c)=edi+4;
    MEM32(esp+0x38)=edi+8;
    MEM32(esp+0x30)=edi+12;
    MEM32(esp+0x34)=edi+16;
    MEM32(esp+0x2c)=edi+20;
    MEM32(esp+0x48)=edi+24;
#include "tree.inc"
    out->count=MEM32(esp+0x18);
}
WALK(treeLifted) { walk<false>(out,in); }
#ifdef PLAYER
WALK(treeNative) { walk<true>(out,in); }
#else
WALK(treeNative) {
    struct Pending { Query bounds; const Node* node; } pending[4];
    unsigned depth=0, count=0;
    Query bounds;
    for(unsigned a=0;a<3;++a) {
        bounds.lo[a]=out->frame.lo[a];
        bounds.hi[a]=out->frame.hi[a];
    }
    const Node* node=in->nodes;
    for(;;) {
        unsigned tag=node->tag, a=tag&3;
        if ((tag&4) && a!=3) {
            auto left=(const Node*)((uintptr_t)in->nodes+(tag>>8));
            int32_t upper=int16_t(node->data), lower=int16_t(node->data>>16);
            bool visitRight=in->query.hi[a]>=lower;
            if (in->query.lo[a]<=upper) {
                if (visitRight) {
                    pending[depth]={bounds,left+1};
                    pending[depth++].bounds.lo[a]=lower;
                }
                bounds.hi[a]=upper;
                node=left;
                continue;
            }
            if (visitRight) {
                bounds.lo[a]=lower;
                node=left+1;
                continue;
            }
        } else if ((tag&4) && (node->data&127) && check(out,node,bounds.lo,bounds.hi)) {
            out->frame.leaves[count++]=*node;
        }
        if (!depth) break;
        bounds=pending[--depth].bounds;
        node=pending[depth].node;
    }
    out->count=count;
}
#endif
#ifdef VERIFY
constexpr unsigned N=4096;
#else
constexpr unsigned N=771;
#endif
static Input inputs[N];
struct Slot { uint32_t args[2]; Result result; };
static Slot slots[2][N];
template<unsigned v> static unsigned run() {
    unsigned t=ticks();
    for(unsigned i=0;i<N;++i)
        (v ? treeNative : treeLifted)(&slots[v][i].result,&inputs[i]);
    return ticks()-t;
}
static __attribute__((noinline)) void init() {
    unsigned seed=123;
    auto random=[&](){ seed=seed*1664525u+1013904223u; return seed>>16; };
    for(unsigned i=0;i<N;++i) {
        Input& in=inputs[i];
        for(unsigned j=0;j<31;++j) {
            // Split X, Y, Z, then split each X half once more.
            unsigned axis=j<1 ? 0 : j<3 ? 1 : j<7 ? 2 : 0;
            int center=j<7 ? 0 : j<11 ? -16384 : 16384;
            int upper=center+5,lower=center-4;
#ifdef VERIFY
            axis=random()%3;
            upper=int16_t(random()); lower=int16_t(random());
#endif
            in.nodes[j]=j<15 ? Node{((2*j+1)<<11)|4|axis,uint16_t(upper)|(uint32_t(lower)<<16)}
                              : Node{(j<<9)|7,j};
#ifdef VERIFY
            if (random()%17==0) in.nodes[j].tag=0;
            if (j>=15 && random()%7==0) in.nodes[j].data=0;
#endif
        }
        for(unsigned a=0;a<3;++a) {
            int lo=i%2 ? -21000 : 21000;
            int hi=lo+10;
#if defined(MIXED)
            if (a==0) { lo=-20; hi=20; }
#elif defined(WIDE)
            lo=-30000; hi=30000;
#endif
#ifdef VERIFY
            lo=int16_t(random()); hi=lo+int(random());
#endif
            in.query.lo[a]=lo; in.query.hi[a]=hi;
            for(auto& batch:slots) {
                Frame& f=batch[i].result.frame;
                f.queryLo[a]=lo; f.queryHi[a]=hi;
                f.lo[a]=-32768; f.hi[a]=32767;
            }
        }
    }
}
extern "C" void bench() {
    init();
    unsigned errors=0, t=ticks();
    asm volatile(".rept 16000; nop; .endr" ::: "memory");
    unsigned k=ticks()-t, l=run<0>(), n=run<1>();
    for(unsigned i=0;i<N;++i) {
        auto& x=slots[0][i].result;
        auto& y=slots[1][i].result;
        errors+=x.count!=y.count;
        for(unsigned j=0;j<x.count;++j) {
            errors+=x.frame.leaves[j].tag!=y.frame.leaves[j].tag;
            errors+=x.frame.leaves[j].data!=y.frame.leaves[j].data;
        }
#ifdef VERIFY
#ifdef PLAYER
        errors+=x.edges!=y.edges;
        for(unsigned j=0;j<3;++j) {
            errors+=x.frame.lo[j]!=y.frame.lo[j];
            errors+=x.frame.hi[j]!=y.frame.hi[j];
        }
#endif
        errors+=x.visited!=y.visited;
        for(unsigned j=0;j<x.visited;++j) for(unsigned a=0;a<3;++a) {
            if (!a) errors+=x.ids[j]!=y.ids[j];
            errors+=x.visits[j].lo[a]!=y.visits[j].lo[a];
            errors+=x.visits[j].hi[a]!=y.visits[j].hi[a];
        }
#endif
    }
    host(4,"cal="); print(k); host(4," lifted="); print(l);
    host(4," native="); print(n); host(4," errors="); print(errors);
    host(4,"\n"); host(0x18,(void*)0x20026);
}
