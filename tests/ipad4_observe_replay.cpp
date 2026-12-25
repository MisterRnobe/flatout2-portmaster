// CPU replay of the captured sort, group and mesh inputs. Never submits draws.
// All addresses below are 32-bit trace keys, never native pointers.
#include "../runtime/guest/scene_reader.h"
#include <chrono>
#include <cstdio>
#include <stdexcept>
using namespace fo2guest;
using namespace fo2scene;
static void checkLine(bool ok, int line) {
    if (!ok) throw std::runtime_error("Invalid input or replay divergence at "+std::to_string(line));
}
#define require(test) checkLine((test),__LINE__)
using Bytes=std::vector<uint8_t>;
struct Reads {
    std::unordered_map<uint64_t,Bytes> records;
    void put(unsigned k,const Bytes& data) { records[(uint64_t(k)<<32)+data.size()]=data; }
    bool operator()(uint32_t a,void* out,size_t n) const {
        auto it=records.find((uint64_t(a)<<32)+n);
        if (it==records.end()) return false;
        std::memcpy(out,it->second.data(),n);
        return true;
    }
};
static const Reads* source;
static const void* viewBytes(uint32_t addr,size_t n) {
    auto it=source->records.find((uint64_t(addr)<<32)+n);
    return it==source->records.end() ? nullptr : it->second.data();
}
struct Input {
    Instance instance{};
    unsigned index=0;
    std::array<uint32_t,13> expected{};
};
struct Group {
    std::vector<SceneSort::Entry> plan;
    Reads reads;
    std::vector<Input> inputs;
};
struct Bucket {
    std::vector<SceneBucket::Draw> draws;
    std::vector<uint32_t> addresses;
    std::vector<Group> groups;
    SortOrder order{};
    Reads reads;
};
using View=std::array<Bucket,20>;
static std::vector<View> load(FILE* f) {
    std::vector<View> views;
    std::vector<unsigned> stack;
    Reads sorting;
    Group* group=nullptr;
    unsigned outer=0;
    unsigned h[3];
    while (auto n=std::fread(h,1,sizeof h,f)) {
        unsigned tag=h[0],key=h[1],len=h[2];
        require(n==sizeof h && len<=16*1024*1024);
        Bytes data(len);
        require(!len || std::fread(data.data(),1,len,f)==len);
        auto word=[&](size_t i) {
            uint32_t v;
            require(4*i+4<=len);
            std::memcpy(&v,data.data()+4*i,4);
            return v;
        };
        if (tag==1) {
            require(stack.empty() && key==160+views.size() && views.size()<64);
            views.emplace_back();
            continue;
        }
        require(!views.empty());
        auto& view=views.back();
        if (tag==2) {
            if (stack.empty()) { sorting.records.clear(); outer=key; }
            stack.push_back(key);
        } else if (tag==3) {
            require(!stack.empty());
            stack.pop_back();
            group=nullptr;
        } else if (tag==4) {
            if (group) group->reads.put(key,data);
            else if (len==4) sorting.put(key,data);
        } else if (tag==6) {
            auto& b=view.at(key);
            b.addresses.push_back(word(0));
            b.addresses.push_back(word(1));
            unsigned size=b.addresses.size();
            b.draws.push_back({size-1,0,word(1)?size:0,word(2),word(3)});
        } else if (tag==5) {
            auto& b=view.at(key);
            if (b.groups.empty()) {
                b.reads=std::move(sorting);
                b.order=outer==0x554380 ? SortOrder::TwoPass :
                        outer==0x554670 ? SortOrder::Depth : SortOrder::Material;
            }
            group=&b.groups.emplace_back();
            require(len && len%sizeof(SceneSort::Entry)==0);
            group->plan.resize(len/sizeof(SceneSort::Entry));
            std::memcpy(group->plan.data(),data.data(),len);
        } else if (tag==12) {
            require(group);
            auto& in=group->inputs.emplace_back();
            in.instance.object=key;
            in.index=word(0);
            in.instance.transformKey=word(1);
        } else if (tag==13 || tag==14) {
            if (tag==14 && !stack.empty() && stack.back()==0x557140) continue;
            require(group && !group->inputs.empty());
            auto& in=group->inputs.back();
            require(in.instance.object==key);
            if (tag==13) {
                require(len==64);
                std::memcpy(in.instance.world.data(),data.data(),64);
            } else {
                require(len==52);
                std::memcpy(in.expected.data(),data.data(),52);
            }
        }
    }
    require(std::feof(f) && stack.empty() && views.size()==64);
    return views;
}
struct Stored {
    unsigned header[13]{},v[10]{},ib=0;
    Mesh mesh{};
};
struct Result {
    unsigned groups=0,instances=0,draws=0,hits=0;
    uint64_t digest=0;
};
template<bool delta,bool audit=true>
static Result run(const std::vector<View>& views) {
    std::unordered_map<unsigned,Stored> cache;
    SceneSort plan;
    Frame frame;
    Streams streams;
    Result result;
    for (auto& view:views) {
        frame.clear();
        streams.advance();
        SceneRecords records;
        for (unsigned slot=0;slot<20;++slot) {
            auto& b=view[slot];
            if (b.groups.empty()) continue;
            records[slot]={&b.draws,&b.addresses};
            auto read=[&](unsigned a,void* dst,size_t n){return b.reads(a,dst,n);};
            require(plan.prepare(read,records[slot],b.order));
            size_t i=0;
            for (auto& g:b.groups) {
                unsigned n=g.plan.size();
                require(i+n<=plan.entries.size() && plan.groupEnd(i)==i+n &&
                        !std::memcmp(plan.entries.data()+i,g.plan.data(),n*sizeof(SceneSort::Entry)));
                SceneGroup group{plan.entries.data()+i,n,&records,slot};
                auto get=[&](unsigned a,void* dst,size_t bytes){return g.reads(a,dst,bytes);};
                require(appendGroup(frame,get,0,slot,g.plan[0].material,group));
                ++result.groups;
                result.instances+=n;
                i+=n;
                source=&g.reads;
                GroupHeaders headers;
                for (auto& input:g.inputs) {
                    const auto& inst=input.instance;
                    Mesh m{};
                    unsigned a=inst.object;
                    bool hit=false;
                    if constexpr (delta) {
                        auto it=cache.find(a);
                        if (it!=cache.end()) {
                            auto& e=it->second;
                            unsigned h[13],v[10],ib;
                            hit=get(a,h,52) && !std::memcmp(e.header,h,52) &&
                                get(h[9],v,40) && !std::memcmp(e.v,v,40) &&
                                get(h[10]+28,&ib,4) && e.ib==ib;
                            if (hit) { m=e.mesh; m.instance=input.index; m.world=inst.world; ++result.hits; }
                        }
                    }
                    MeshReuse reuse{&streams,viewBytes};
                    if (n>1) reuse.headers=&headers;
                    if (!hit) {
                        require(readMesh(get,inst,input.index,m,16u<<20,&reuse));
                        if (!m.vb && !reuse.vertex) reuse.vertex=streams.resolve(a,false,m.updatedVertices);
                        if (!m.ib && !reuse.index) reuse.index=streams.resolve(a,true,m.updatedIndices);
                        if constexpr (delta) if (m.vb && m.ib) {
                            auto& e=cache[a];
                            require(get(a,e.header,52) && get(e.header[9],e.v,40) && get(e.header[10]+28,&e.ib,4));
                            e.mesh=m;
                        }
                    }
                    // Trace metadata follows spring deformation, which detaches the vertex buffer.
                    if (slot==7 && isSpring(vehiclePart(get,slot,g.plan[0].material))) m.base=m.vb=0;
                    const unsigned fields[]={m.vertices,m.triangles,m.stride,m.base,m.minimum,m.start,
                        m.vb,m.ib,m.instance,m.strip,m.uvOffset};
                    require(!std::memcmp(fields,input.expected.data(),sizeof fields) && m.world==inst.world);
                    for (auto v:fields) result.digest=result.digest*131+v;
                    if constexpr (audit) {
                        for (auto v:reuse.vertex ? reuse.vertex->bytes : m.updatedVertices)
                            result.digest=result.digest*131+v;
                        for (auto v:reuse.index ? reuse.index->bytes : m.updatedIndices)
                            result.digest=result.digest*131+v;
                    }
                    ++result.draws;
                }
            }
            require(i==plan.entries.size());
        }
    }
    source=nullptr;
    return result;
}
int main(int argc,char** argv) {
    require(argc==2);
    auto file=std::fopen(argv[1],"rb");
    require(file);
    auto views=load(file);
    std::fclose(file);
    auto a=run<false>(views),b=run<true>(views);
    require(a.digest==b.digest && b.groups && b.draws);
    std::printf("%zu frames, %u groups, %u instances, %u mesh builds, %u reused, matched\n",
                views.size(),b.groups,b.instances,b.draws,b.hits);
    using Clock=std::chrono::steady_clock;
    std::vector<double> times[2];
    for (int i=0;i<24;++i) {
        bool cached=i%4==1 || i%4==2;
        auto start=Clock::now();
        auto sample=cached ? run<true,false>(views) : run<false,false>(views);
        auto elapsed=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
        require(sample.draws==a.draws && sample.hits==(cached ? b.hits : 0));
        if (i>=4) times[cached].push_back(elapsed/views.size());
    }
    for (auto& t:times) {
        std::sort(t.begin(),t.end());
        std::printf("median %.2f us/frame (host sort, groups, mesh reads)\n",(t[4]+t[5])/2);
    }
}
