// Producer-only bridge from a validated sorted group to the packed material
// and buffer queues. Resolve the whole group before changing any live state.
namespace {
struct PackedGroup {
    uint32_t device=0,wrapper=0,proxy=0,setup=0;
    uint32_t textures[4]{};
    std::vector<fo2guest::GroupGeometry> geometry;

    std::vector<fo2guest::DriverPalette> palettes;
    // 5AD4DA updates a subrange of an existing mesh after a deformation.
    // Repeated entries share the dirty bit, so only the first draw uploads.
    void updateVertices(const fo2guest::GroupGeometry& g) {
        const auto flags=read32(g.object+8);
        if (!(flags&0x4000)) return;
        const auto out=g.update+48;
        const uint32_t args[12]={g.stream,g.updateOffset,g.vertexBytes,out,0};
        const auto lock=fo2SubmitResource(0,11,args,true);
        if (!lock || uint32_t(lock) || !read32(out)) throw GuestStop("Group update lock rejected");
        std::memmove(ptr(read32(out),g.vertexBytes),ptr(g.vertexData,g.vertexBytes),g.vertexBytes);
        const auto unlock=fo2SubmitResource(0,12,args,true);
        if (!unlock || uint32_t(unlock)) throw GuestStop("Group update unlock rejected");
        write32(out,0);
        write32(out+12,g.vertexBytes);
        *static_cast<uint8_t*>(ptr(g.update+32,1))=0;
        write32(g.object+8,flags&~0x4000u);
    }
    uint32_t vertexRing=0,indexRing=0;
    bool ringReady(uint32_t ring,bool index,uint32_t bytes) {
        const auto size=index ? 56u : 64u;
        return ring && ring<=UINT32_MAX-(size-1) && memory->writable(ring,size) &&
               read32(ring)==(index ? 0x67dad8u : 0x67dae8u) &&
               read32(ring+(index ? 28 : 36)) && bytes<=read32(ring+size-12) &&
               !read32(ring+size-16) && (read32(ring+size-24)&0x200);
    }
    void upload(uint32_t ring,bool index,uint32_t data,uint32_t bytes,uint32_t stride,
                uint32_t format,uint32_t& handle,uint32_t& first) {
        const uint32_t tail=ring+(index ? 40 : 48);
        handle=read32(tail-12);
        fo2guest::GroupRing cursor{read32(ring+8)};
        const auto capacity=read32(tail+4);
        if (!cursor.reserve(capacity,index ? 2 : read32(ring+28),stride,bytes))
            throw GuestStop("Invalid group upload range");
        if (!index) {
            write32(ring+24,format);
            write32(ring+28,stride);
            write32(tail+8,capacity/stride);
        }
        const uint32_t args[12]={handle,cursor.offset,bytes,tail,cursor.offset ? 0x1000u : 0x2000u};
        const auto lock=fo2SubmitResource(0,11,args,true);
        if (!lock || uint32_t(lock) || !read32(tail)) throw GuestStop("Group upload lock rejected");
        std::memcpy(ptr(read32(tail),bytes),ptr(data,bytes),bytes);
        const auto unlock=fo2SubmitResource(0,12,args,true);
        if (!unlock || uint32_t(unlock)) throw GuestStop("Group upload unlock rejected");
        first=cursor.first;
        write32(tail,0);
        write32(tail+12,bytes);
        write32(ring+8,cursor.offset+bytes);
        write32(ring+12,first+bytes/stride);
        write32(ring+16,cursor.remaining-bytes);
        write32(ring+20,cursor.available-bytes/stride);
        *static_cast<uint8_t*>(ptr(tail-16,1))=0;
    }
    const char* prepare(const fo2scene::Frame& frame) {
        const auto batch=frame.batches.back();
        const auto m=batch.material;
        device=read32(0x8da788);
        if (!device || !m || m>UINT32_MAX-147 || !memory->readable(m,148)) return "material";
        wrapper=read32(m+16);
        if (!wrapper || wrapper>UINT32_MAX-143 || !memory->writable(wrapper,144)) return "wrapper";
        const auto table=read32(wrapper);
        if (!table || table>UINT32_MAX-19 || !memory->readable(table,20)) return "table";
        setup=read32(table+4);
        const auto draw=read32(table+16);
        if (read32(table+8)!=0x5b1650 || read32(table+12)!=0x5b1090 ||
            !(((setup==0x5ace80 || setup==0x5b18e0) && draw==0x5acf00) ||
              (setup==0x5b1040 && draw==0x5b10c0) ||
              (setup==0x5b1610 && draw==0x5b1690))) return "variant";
        if ((batch.bucket==17)!=(setup==0x5b1610)) return "palette";
        if (batch.bucket==17) {
            if (read32(m+140)!=26 || read32(m+144)!=17 || batch.count>128) return "driver";
            palettes.resize(batch.count);
        }
        if ((read32(wrapper+0x50)&0x70) || (read32(m+0x68)&0x80) || read32(m+20)>15)
            return "parameters";
        proxy=read32(wrapper+0x54);
        auto it=gameMaterials.find(proxy);
        if (it==gameMaterials.end() || it->second.active || it->second.device!=device) return "proxy";
        for (unsigned i=0;i<4;++i) {
            uint32_t tex=read32(m+i*4);
            if (tex && (tex>UINT32_MAX-83 || !memory->readable(tex+80,4))) return "texture";
            textures[i]=tex ? read32(tex+80) : 0;
        }
        geometry.resize(batch.count);
        for (unsigned i=0;i<batch.count;++i) {
            auto& g=geometry[i];
            if (!g.prepare(frame.instances[batch.first+i].object,readSceneGuest)) return "geometry";
            if (batch.bucket==17 && (read32(g.object)!=m || !memory->writable(g.object+4,4) ||
                !palettes[i].prepare(frame.instances[batch.first+i].transformKey,readSceneGuest))) return "pose";
            if (g.update) {
                if (!memory->writable(g.update,64) || read32(g.update)!=0x67dae8 ||
                    (read32(g.update+40)&0x200) || read32(g.update+48) ||
                    g.updateOffset+g.vertexBytes>read32(g.update+52) ||
                    !memory->readable(g.vertexData,g.vertexBytes) || !memory->writable(g.object+8,4))
                    return "update";
            } else if (g.vertexData) {
                const auto list=read32(0x8e5e10);
                if (!list || !memory->readable(list,4)) return "stream";
                vertexRing=read32(list);
                if (!memory->readable(g.vertexData,g.vertexBytes) || !memory->writable(g.object+8,4) ||
                    !ringReady(vertexRing,false,g.vertexBytes)) return "vertices";
            }
            if (g.indexData) {
                indexRing=read32(0x8da77c);
                if (!memory->readable(g.indexData,g.indexBytes) ||
                    !ringReady(indexRing,true,g.indexBytes)) return "indices";
            }
            if (setup==0x5b1040 && g.tint && !memory->readable(g.tint,16)) return "tint";
        }
        return nullptr;
    }
    void state(unsigned method,unsigned a,unsigned b=0,unsigned c=0) const {
        const uint32_t args[]={device,a,b,c};
        if (!fo2QueueState(method,args)) throw GuestStop("Group state rejected "+hex(method));
    }
    void cached(uint32_t address,unsigned index,uint32_t value) const {
        if (read32(address)==value) return;
        state(57,index,value);
        write32(address,value);
    }
    uint32_t begin(uint32_t m) {
        if (setup==0x5b1040) write32(0x8e5df4,1);
        // 5ACF70 mirrors the renderer's scalar and sampler state.
        const auto blend=read32(m+20),flags=read32(m+104);
        if (blend) {
            cached(0x8e5670,19,read32(0x69be60+blend*8));
            cached(0x8e5674,20,read32(0x69be64+blend*8));
        }
        cached(0x8e5664,15,flags&64);
        if (flags&64) cached(0x8e5668,24,read32(m+24));
        cached(0x8e566c,27,blend!=0);
        cached(0x8e5678,14,(flags&2) ? 0 : read32(0x8e56b0));
        cached(0x8e5680,23,read32(0x8e56b8));
        cached(0x8e567c,22,(flags&1) ? 1 : read32(0x8e56b4));
        const auto changed=read32(0x8e5688)^flags;
        for (unsigned i=0;i<4;++i) {
            const auto bit=4u<<i;
            if (changed&bit) state(69,i/2,1+i%2,(flags&bit) ? 3 : 1);
        }
        write32(0x8e5688,flags);
        write32(0x8e569c,m);
        write32(0x8e5698,wrapper);
        fo2_material_textures(proxy,textures[0],textures[1],textures[2],textures[3]);
        for (unsigned i=0;i<4;++i) write32(wrapper+0x58+4*i,textures[i]);
        const auto decl=read32(wrapper+0x84);
        if (read32(0x8da7b8)!=decl) {
            state(87,decl);
            write32(0x8da7b8,decl);
            write32(0x8da7bc,read32(wrapper+0x88));
        }
        if (setup!=0x5b1040 && setup!=0x5b1610 && submitGameRegisters(0,false)<=1)
            throw GuestStop("Group vector rejected");
        fo2_capture_material(proxy);
        if (setup==0x5b18e0) {
            std::memcpy(ptr(0x8e5b70,48),ptr(0x8e83e0,48),48);
            state(94,64,0x8e5b70,3);
        }
        return 1;
    }
    void draw(uint32_t index,const fo2scene::Instance& item) {
        auto& g=geometry[index];
        if (setup==0x5b1610) {
            write32(g.object+4,item.transformKey);
            if (!fo2QueueDriverPalette(device,palettes[index])) throw GuestStop("Driver palette rejected");
        }
        if (setup==0x5b1040 || setup==0x5b1610) {
            if (setup==0x5b1040 && g.tint) state(94,32,g.tint,1);
            const auto key=item.flags&0xffff0000u;
            if (read32(0x8e5df8) || key!=read32(0x8e5dfc)) {
                if (fo2_material_registers(key)<=1) throw GuestStop("Group lighting rejected");
                write32(0x8e5dfc,key);
                write32(0x8e5df8,0);
            }
        }
        if (read32(0x8e5df4)) {
            write32(0x8e5df4,0);
            write32(0x8e5e04,0);
            fo2guest::EffectRegisters bank;
            if (!bank.prepareTransforms(readSceneGuest) || fo2SubmitRegisters(device,bank,false)<=1)
                throw GuestStop("Group transform rejected");
        }
        cached(0x8e5684,25,read32(0x8e56bc));
        cached(0x8e5680,23,read32(0x8e56b8));
        auto r=g.range;
        if (g.update) updateVertices(g);
        else if (g.vertexData) {
            uint32_t base;
            upload(vertexRing,false,g.vertexData,g.vertexBytes,g.stride,g.format,g.stream,base);
            write32(g.object+8,read32(g.object+8)&~0x4000u);
            if (r.indexed) r.base=base;
            else r.start=base;
        }
        if (g.indexData) upload(indexRing,true,g.indexData,g.indexBytes,2,0,g.indices,r.start);
        if (read32(0x8da7ac)!=g.stream || read32(0x8da7b0)!=g.stride) {
            if (!fo2_bind_buffer(device,0,g.stream,g.stride)) throw GuestStop("Group stream rejected");
            write32(0x8da7ac,g.stream);
            write32(0x8da7b0,g.stride);
        }
        if (g.indices && read32(0x8da7c0)!=g.indices) {
            if (!fo2_bind_buffer(device,1,g.indices,0)) throw GuestStop("Group indices rejected");
            write32(0x8da7c0,g.indices);
        }

        if (!fo2_draw_range(device,r.indexed,r.strip ? 5 : 4,r.start,r.triangles,r.base,r.minimum,r.vertices))
            throw GuestStop("Group range rejected");
    }
    void depth(uint32_t mode) { write32(0x8e56b8,mode); }
    void pass(uint32_t index) {
        fo2_bind_material(proxy,index);
        write32(wrapper+0x8c,index);
    }
    void end() {
        write32(wrapper+0x8c,UINT32_MAX);
        fo2_restore_material(proxy);
        write32(0x8e5698,0);
        write32(0x8e569c,0);
    }
    void world(uint32_t key) {
        if (!key && read32(0x69be14)) return;
        std::memmove(ptr(0x8e5e80,64),ptr(key ? key : 0x8e5e40,64),64);
        write32(0x69be14,!key);
        write32(0x8e5df4,1);
    }
};
}
static bool submitNativeGroup(const fo2scene::Frame& frame,uint32_t q,bool twoPass,bool& started) {
    if (!directStateEnabled() || effectEvalMode()!=1 || !nfsD3dShortcutsEnabled()) return false;
    static thread_local PackedGroup group;
    const auto reason=group.prepare(frame);
    auto* audit=fo2guest::sceneAudit();
    if (reason) {
        if (audit && audit->active) ++audit->submissions[{audit->slot,reason}];
        return false;
    }
    auto write=[](uint32_t a,uint32_t v){write32(a,v);};
    started=true;
    const bool submitted=twoPass
        ? fo2guest::visitMaterialGroup<true>(frame,q,readSceneGuest,write,group)
        : fo2guest::visitMaterialGroup<false>(frame,q,readSceneGuest,write,group);
    if (audit && audit->active) ++audit->submissions[{audit->slot,submitted ? "native" : "group"}];
    started=submitted;
    return submitted;
}
