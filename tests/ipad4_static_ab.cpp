// Static track only. Reconstruct candidate groups from the route, not a guest trace.
#include "track_fixture.h"
#include "../runtime/scene/track_selection.h"
#include <chrono>
#include <unordered_map>
#include <map>

using namespace fo2scene;
using track_fixture::Entry;
using Clock=std::chrono::steady_clock;
using Point=std::array<float,3>;
struct View {
    Matrix camera=identity;
    std::map<unsigned,std::vector<unsigned>> groups;
};
struct Table {
    std::vector<Entry> rows;
    std::unordered_map<unsigned,unsigned> lookup;
    std::vector<unsigned> dense;
    ShadowTree tree;
};
static constexpr unsigned base=0x10000;
static volatile uint64_t sink;

// Model the identity-transform branch in scene_capture.inc. Keep the same
// group boundaries and order. The table owns both buffers until consumption.
template<int mode>
static uint64_t submit(const Table& table,const View& view,const TrackSelection& selection,
                       std::vector<const Item*>* audit=nullptr) {
    uint64_t sum=0;
    for (auto& [mat,objects]:view.groups) {
        Packet packet;
        std::vector<unsigned> refs;
        if constexpr (mode>=2) refs.reserve(objects.size());
        else packet.items.reserve(objects.size());
        for (auto object:objects) {
            unsigned index;
            if constexpr (mode==0) {
                auto it=table.lookup.find(object);
                if (it==table.lookup.end()) std::abort();
                index=it->second;
            } else {
                const unsigned offset=object-base;
                if (offset%52 || offset/52>=table.dense.size()) std::abort();
                index=table.dense[offset/52];
            }
            if (index>=table.rows.size() || table.rows[index].material!=mat) std::abort();
            if constexpr (mode==3) {
                if (!visibleBox(table.rows[index].box,view.camera,selection.projection)) continue;
            } else if (!selection.visible[index]) continue;
            if constexpr (mode>=2) refs.push_back(index);
            else packet.items.push_back(table.rows[index].item);
            if (audit) audit->push_back(&table.rows[index].item);
        }
        auto consume=[&,material=mat](const Item& item) {
            const auto& m=item.mesh;
            sum=sum*131+material+m.vb+17*m.ib+item.first()+m.start+item.count();
        };
        if constexpr (mode>=2) for (auto i:refs) consume(table.rows[i].item);
        else for (auto& item:packet.items) consume(item);
    }
    return sum;
}

static void bench(std::vector<Entry>& entries,unsigned fixed) {
    Table table;
    table.dense.resize(fixed,UINT32_MAX);
    for (auto& e:entries) if (e.id<fixed) {
        table.lookup.emplace(base+52*e.id,table.rows.size());
        table.dense[e.id]=table.rows.size();
        table.rows.push_back(std::move(e));
    }
    table.tree.build(table.rows);
    Matrix p{};
    p[0]=.9f; p[5]=1.2f; p[10]=1.00025f; p[11]=1; p[14]=-.1f;
    std::vector<View> views;
    Point prev{},pos{};
    assert(std::fread(prev.data(),sizeof prev,1,stdin)==1);
    while (std::fread(pos.data(),sizeof pos,1,stdin)) {
        float x=pos[0]-prev[0],z=pos[2]-prev[2],d=std::hypot(x,z);
        if (d<1) continue;
        x/=d; z/=d;
        for (int j=0;j<8;++j) {
            auto& v=views.emplace_back();
            auto& c=v.camera;
            c[0]=z; c[2]=-x; c[8]=x; c[10]=z;
            for (int k=0;k<3;++k) c[12+k]=prev[k]+(pos[k]-prev[k])*j/8;
            c[13]+=2;
            for (auto& e:table.rows) {
                float dx=c[12]-std::clamp(c[12],e.box.lo[0],e.box.hi[0]);
                float dz=c[14]-std::clamp(c[14],e.box.lo[2],e.box.hi[2]);
                if (dx*dx+dz*dz<=300*300) v.groups[e.material].push_back(base+52*e.id);
            }
        }
        prev=pos;
    }
    assert(!views.empty());
    TrackSelection selection;
    size_t candidates=0,visible=0;
    for (auto& v:views) {
        selection.select(table.rows,table.tree,v.camera,p);
        for (auto& g:v.groups) candidates+=g.second.size();
        std::vector<const Item*> a,b,c,d;
        auto ref=submit<0>(table,v,selection,&a);
        assert(ref==submit<1>(table,v,selection,&b));
        assert(ref==submit<2>(table,v,selection,&c));
        assert(ref==submit<3>(table,v,selection,&d));
        assert(a==b && a==c && a==d);
        visible+=a.size();
    }
    assert(visible);
    printf("static=%zu views=%zu candidates=%zu visible=%zu matched, item=%zu bytes, dense=%zu bytes\n",
           table.rows.size(),views.size(),candidates,visible,sizeof(Item),fixed*sizeof(unsigned));
    std::vector<double> samples[5];
    auto us=[](auto t){return std::chrono::duration<double,std::micro>(Clock::now()-t).count();};
    for (int round=0;round<12;++round) for (int j=0;j<4;++j) {
        int mode=round%2 ? 3-j : j;
        for (auto& v:views) {
            auto t=Clock::now();
            if (mode!=3) {
                selection.select(table.rows,table.tree,v.camera,p);
                if (round>=2) samples[4].push_back(us(t));
            }
            t=Clock::now();
            sink=mode==0 ? submit<0>(table,v,selection) :
                 mode==1 ? submit<1>(table,v,selection) :
                 mode==2 ? submit<2>(table,v,selection) : submit<3>(table,v,selection);
            if (round>=2) samples[mode].push_back(us(t));
        }
    }
    const char* names[]={"lookup+copy","dense+copy","dense+refs","refs+inline-cull","selection"};
    for (int i=0;i<5;++i) {
        auto& a=samples[i];
        std::sort(a.begin(),a.end());
        double total=0;
        for (auto v:a) total+=v;
        printf("%s mean %.2f median %.2f p95 %.2f us/view\n",names[i],total/a.size(),a[a.size()/2],a[95*a.size()/100]);
    }
}

int main(int argc,char** argv) {
    assert(argc==2);
    fo2content::Pack pack(argv[1],fo2content::sha);
    unsigned size,draws=0,billboards=0;
    assert(std::fread(&size,4,1,stdin)==1 && size && size<=32u<<20);
    fo2content::Bytes bytes(size);
    assert(std::fread(bytes.data(),1,size,stdin)==size);
    track_fixture::load(pack,bytes,draws,billboards,
        [](auto& entries,unsigned,unsigned fixed,auto&){bench(entries,fixed);});
}
