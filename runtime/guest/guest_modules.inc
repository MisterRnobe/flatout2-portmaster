// The Mac player binds all three game imports to host implementations.
// Headless compilation, explicit reference checks and iOS use the lifted DLL.
// Lifted code bakes absolute addresses, so each DLL is lifted (run_lift.py
// --prefix) from a copy relocated to a fixed guest base (prepare_module.py) and
// mapped here at that same base: the original file from the game folder, with
// its base relocations applied for that base. The layout check below ties the
// file to the generated code.
struct GuestModuleSpec {const char* name;uint32_t base,preferredBase,imageSize;};
constexpr GuestModuleSpec guestModuleSpecs[]={
    {"d3dx9_30.dll",0x00a00000u,0x00400000u,0x260000u},  // between FlatOut2.exe (ends 0x941000) and the first heap arena
};
bool isGuestModuleName(const std::string& name){
    for(auto& spec:guestModuleSpecs)if(name==spec.name)return true;
    return false;
}
struct GuestModule {
    const GuestModuleSpec* spec;uint32_t entry=0,references=0;
    std::map<std::string,uint32_t> exports;  // name or "#ordinal" -> VA
};
std::map<uint32_t,GuestModule> guestModules;  // by base (the HMODULE)

GuestModule* findGuestModule(uint32_t handle){auto found=guestModules.find(handle);return found==guestModules.end()?nullptr:&found->second;}
GuestModule* findGuestModule(const std::string& name){
    for(auto& [base,module]:guestModules)if(module.spec->name==name)return &module;
    return nullptr;
}
bool isGuestModule(uint32_t handle){return findGuestModule(handle)!=nullptr;}
uint32_t guestModuleHandle(const std::string& name){auto* module=findGuestModule(name);return module?module->spec->base:0;}
bool guestModuleExport(uint32_t handle,const std::string& name,uint32_t& va){
    auto* module=findGuestModule(handle);if(!module)return false;
    auto found=module->exports.find(name);if(found==module->exports.end())return false;
    va=found->second;return true;
}
void applyRelocations(uint32_t base,uint32_t size,uint32_t rva,uint32_t bytes,int64_t delta){
    moduleRange(size,rva,bytes);
    for(uint32_t offset=0;offset+8<=bytes;){
        uint32_t page=read32(base+rva+offset),blockSize=read32(base+rva+offset+4);
        if(blockSize<8||offset+blockSize>bytes)throw GuestStop("Bad base relocation block");
        for(uint32_t entry=8;entry+2<=blockSize;entry+=2){
            uint16_t value;std::memcpy(&value,ptr(base+rva+offset+entry,2),2);
            uint32_t type=value>>12,target=page+(value&0xfff);
            if(type==0)continue;  // IMAGE_REL_BASED_ABSOLUTE padding
            if(type!=3)throw GuestStop("Unsupported base relocation type "+std::to_string(type));
            moduleRange(size,target,4);write32(base+target,uint32_t(int64_t(read32(base+target))+delta));
        }
        offset+=blockSize;
    }
}
// Maps, relocates and binds the DLL, then runs DllMain(PROCESS_ATTACH). Returns the HMODULE or 0.
uint32_t loadGuestModule(const std::string& name){
    if(auto* loaded=findGuestModule(name)){++loaded->references;return loaded->spec->base;}
    const GuestModuleSpec* spec=nullptr;
    for(auto& candidate:guestModuleSpecs)if(name==candidate.name)spec=&candidate;
    if(!spec)return 0;
#ifndef FO2_D3DX_LIFTED
    NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","%s: this build has no lifted code for it",name.c_str());
    return 0;
#endif
    std::ifstream stream(gamePath(std::string("C:\\nfsu2\\")+name),std::ios::binary);
    if(!stream){NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","%s is missing from the game folder",name.c_str());return 0;}
    std::vector<unsigned char> file((std::istreambuf_iterator<char>(stream)),{});
#if defined(FO2_METAL) && defined(__APPLE__)
    if(name=="d3dx9_30.dll")startupSurfaceModuleDigest=startupSurfaceDigest(file.data(),file.size());
#endif
    auto dos=fileStruct<pe_dos_header>(file,0);
    if(dos.e_magic!=0x5a4d||dos.e_lfanew<0)throw GuestStop(name+": invalid DOS header");
    auto nt=fileStruct<pe_nt_headers32>(file,dos.e_lfanew);auto opt=nt.OptionalHeader;
    if(nt.Signature!=0x4550||nt.FileHeader.Machine!=0x14c||opt.Magic!=0x10b||!(nt.FileHeader.Characteristics&0x2000))
        throw GuestStop(name+": expected an x86 PE32 DLL");
    uint32_t base=spec->base,size=opt.SizeOfImage,entry=base+opt.AddressOfEntryPoint;
    if(opt.ImageBase!=spec->preferredBase||size!=spec->imageSize||!recomp_lookup(entry))
        throw GuestStop(name+": file layout does not match the lifted code (base "+hex(opt.ImageBase)+", size "+hex(size)+")");
    memory->commit(base,size);
    std::memset(ptr(base,size),0,size);
    if(opt.SizeOfHeaders>file.size()||opt.SizeOfHeaders>size)throw GuestStop(name+": truncated PE headers");
    std::memcpy(ptr(base,opt.SizeOfHeaders),file.data(),opt.SizeOfHeaders);
    uint64_t sections=uint64_t(dos.e_lfanew)+24+nt.FileHeader.SizeOfOptionalHeader;
    for(uint32_t i=0;i<nt.FileHeader.NumberOfSections;++i){
        auto section=fileStruct<pe_section_header>(file,sections+i*sizeof(pe_section_header));
        moduleRange(size,section.VirtualAddress,std::max(section.VirtualSize,section.SizeOfRawData));
        if(uint64_t(section.PointerToRawData)+section.SizeOfRawData>file.size())throw GuestStop(name+": truncated PE section");
        std::memcpy(ptr(base+section.VirtualAddress,section.SizeOfRawData),file.data()+section.PointerToRawData,section.SizeOfRawData);
    }
    auto relocations=opt.DataDirectory[PE_DIR_BASERELOC];
    if(!relocations.Size)throw GuestStop(name+": no base relocations to move it to "+hex(base));
    applyRelocations(base,size,relocations.VirtualAddress,relocations.Size,int64_t(base)-int64_t(opt.ImageBase));
    bindImports(base,size,opt.DataDirectory[PE_DIR_IMPORT].VirtualAddress,opt.DataDirectory[PE_DIR_IMPORT].Size);
    GuestModule module{spec,entry,1,{}};
    auto exports=opt.DataDirectory[0];
    if(exports.Size){
        moduleRange(size,exports.VirtualAddress,40);uint32_t directory=base+exports.VirtualAddress;
        uint32_t ordinalBase=read32(directory+16),functions=read32(directory+20),names=read32(directory+24);
        uint32_t addressTable=read32(directory+28),nameTable=read32(directory+32),ordinalTable=read32(directory+36);
        moduleRange(size,addressTable,uint64_t(functions)*4);moduleRange(size,nameTable,uint64_t(names)*4);moduleRange(size,ordinalTable,uint64_t(names)*2);
        for(uint32_t i=0;i<functions;++i)if(uint32_t rva=read32(base+addressTable+i*4))module.exports["#"+std::to_string(ordinalBase+i)]=base+rva;
        for(uint32_t i=0;i<names;++i){
            uint16_t index;std::memcpy(&index,ptr(base+ordinalTable+i*2,2),2);
            if(index<functions)module.exports[moduleString(base,size,read32(base+nameTable+i*4))]=base+read32(base+addressTable+index*4u);
        }
    }
    guestModules[base]=module;
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","%s mapped at %08x (preferred %08x), %zu exports; running DllMain",name.c_str(),base,opt.ImageBase,module.exports.size());
    if(!callGuest(entry,{base,1,0})){  // DLL_PROCESS_ATTACH
        guestModules.erase(base);
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","%s: DllMain refused PROCESS_ATTACH",name.c_str());
        return 0;
    }
    return base;
}
// FreeLibrary: the last reference runs DllMain(PROCESS_DETACH); the next load maps a fresh copy.
bool freeGuestModule(uint32_t handle){
    auto* module=findGuestModule(handle);if(!module)return false;
    if(--module->references)return true;
    uint32_t entry=module->entry;
    callGuest(entry,{handle,0,0});  // DLL_PROCESS_DETACH
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","%s unloaded",module->spec->name);
    guestModules.erase(handle);
    return true;
}
#if defined(FO2_METAL) && defined(__APPLE__) && !defined(FO2_IOS)
#include "effect_cache.inc"
#endif
// The exe's static imports from a lifted DLL (recorded by bindImports): mapped and DllMain'd once the guest stack
// exists, then each IAT slot gets the export's own VA, so calls go straight into the lifted code.
void bindGuestModuleImports(){
    for(auto& pending:pendingModuleImports){
#if defined(FO2_METAL) && defined(NFS_R36S)
        if (pending.dll=="d3dx9_30.dll" && pending.name=="D3DXSaveSurfaceToFileA") {
            write32(pending.slot,importBase+uint32_t(imports.size())*16);
            imports.push_back({pending.dll+"!"+pending.name,saveSurfaceBitmap});
            continue;
        }
#endif
#if defined(FO2_METAL) && defined(__APPLE__)
        if (pending.dll=="d3dx9_30.dll" && pending.name=="D3DXLoadSurfaceFromMemory") {
            write32(pending.slot,importBase+uint32_t(imports.size())*16);
            imports.push_back({pending.dll+"!"+pending.name,loadGameSurface});
            continue;
        }
#endif
#if defined(FO2_METAL) && defined(__APPLE__) && !defined(FO2_IOS)
        if (pending.dll=="d3dx9_30.dll" && pending.name=="D3DXCreateEffect") {
            // The game import now creates a prepared material directly.
            write32(pending.slot,importBase+uint32_t(imports.size())*16);
            imports.push_back({pending.dll+"!"+pending.name,createGameEffect});
            installMaterialMethods();
            continue;
        }
#endif
        uint32_t handle=guestModuleHandle(pending.dll);
        if(!handle&&!(handle=loadGuestModule(pending.dll))){
            // A build without the DLL's lifted code: the import stops with its name only if it is called.
            write32(pending.slot,importBase+uint32_t(imports.size())*16);imports.push_back({pending.dll+"!"+pending.name,unsupported});
            continue;
        }
        uint32_t va;
        if(!guestModuleExport(handle,pending.name,va))throw GuestStop(pending.dll+" has no export "+pending.name);
        write32(pending.slot,va);
    }
    if(!pendingModuleImports.empty())
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","%zu guest module imports resolved",pendingModuleImports.size());
    pendingModuleImports.clear();
}

// Headless shader compilation exercises the lifted D3DX parser/code generator,
// not merely DllMain. No SDL window or D3D device is needed.
void testLiftedD3DXCompiler(){
#ifdef FO2_D3DX_LIFTED
    uint32_t compile=0;
    if(!guestModuleExport(guestModuleHandle("d3dx9_30.dll"),"D3DXCompileShader",compile))
        throw GuestStop("D3DXCompileShader export missing");
    const uint32_t outputs=allocate(16);
    auto bufferPointer=[](uint32_t buffer){return callGuest(read32(read32(buffer)+12),{buffer});};
    auto release=[](uint32_t buffer){if(buffer)callGuest(read32(read32(buffer)+8),{buffer});};
    std::vector<std::pair<const char*,const char*>> cases{
        {"vs_2_0","float4 main(float4 p : POSITION) : POSITION { return p; }"},
        {"ps_2_0","float4 main() : COLOR0 { return float4(1,0.25,0.5,1); }"}};
    if(std::getenv("FO2_SHADER_CAPTURE")){
        cases.push_back({"vs_2_0","float4x4 world : register(c0); struct O {float4 p:POSITION;float2 uv:TEXCOORD0;float4 c:COLOR0;}; O main(float4 p:POSITION,float2 uv:TEXCOORD0,float4 c:COLOR0){O o;o.p=mul(p,world);o.uv=uv;o.c=c;return o;}"});
        cases.push_back({"vs_2_0","float4 values[32]:register(c0);float4 main(float4 p:POSITION,float4 index:BLENDINDICES):POSITION{return p+values[(int)index.x];}"});
        cases.push_back({"ps_2_0","sampler2D image:register(s0);float4 tint:register(c3);float4 main(float2 uv:TEXCOORD0,float4 color:COLOR0):COLOR0{return tex2D(image,uv)*color*tint;}"});
        cases.push_back({"ps_2_0","samplerCUBE sky:register(s0);float4 main(float3 v:TEXCOORD0):COLOR0{return texCUBE(sky,v);}"});
        cases.push_back({"ps_2_0","sampler2D image:register(s0);float4 main(float2 uv:TEXCOORD0):COLOR0{float4 c=tex2D(image,uv);clip(c.a-0.25);return c;}"});
        cases.push_back({"ps_2_0","float4 tint:register(c5);float4 fog:register(c8);float4 main(float4 color:COLOR0,float f:TEXCOORD0):COLOR0{return lerp(tint*color,fog,saturate(f));}"});
    }
    for(const auto& test:cases){
        uint32_t source=fo2::guestDup(test.second),profile=fo2::guestDup(test.first),entryName=fo2::guestDup("main");
        for(unsigned i=0;i<12;i+=4)write32(outputs+i,0);
        write32(outputs+12,0xfeedc0de);
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","D3DX compiling headless %s shader",test.first);
        uint32_t result=callGuest(compile,{source,uint32_t(std::strlen(test.second)),0,0,entryName,profile,0,outputs,outputs+4,outputs+8});
        uint32_t shader=read32(outputs),errors=read32(outputs+4),constants=read32(outputs+8);
        std::string error=errors?guestString(bufferPointer(errors)):"no compiler diagnostic";
        if(int32_t(result)<0||!shader)throw GuestStop("D3DX shader compile failed: "+hex(result)+" "+error);
        uint32_t bytes=callGuest(read32(read32(shader)+16),{shader});
        uint32_t version=read32(bufferPointer(shader));
        const uint32_t expected=test.first[0]=='v'?0xfffe0200u:0xffff0200u;
        if(bytes<8||version!=expected||read32(outputs+12)!=0xfeedc0de)
            throw GuestStop("D3DX shader buffer or output guard failed");
        fo2render::captureShader(ptr(bufferPointer(shader),bytes),bytes);
        release(shader);release(errors);release(constants);
        for(uint32_t allocation:{source,profile,entryName})heaps->free(GuestHeaps::process,allocation);
    }
    heaps->free(GuestHeaps::process,outputs);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Lifted D3DX vertex/pixel shader compilation passed (bytecode, guards, COM buffers and stack cleanup)");
#endif
}
