#include "../runtime/guest/material_binding.h"
#include "../runtime/guest/material_source.h"
#include <cassert>
#include <string>

int main() {
    using namespace fo2scene;
    using P=GroupProgram;
#define FO2_MATERIAL(sha,program,label) assert(materialProgram(sha)==P::program);
#include "../config/material_programs.inc"
#undef FO2_MATERIAL
    assert(materialProgram("")==P::Unknown);
    assert(materialProgram(std::string(64,'0'))==P::Unknown);
    auto parse=[](P program,const std::string& assignments) {
        MaterialPass pass;
        pass.program=program;
        assert(fo2guest::materialSource("// Technique\n; texcoord #1\n Technique T0 { pass P0 {"+assignments+"} }",pass));
        assert(pass.program==program);
        return pass;
    };
    MaterialInstance specular{parse(P::Specular,
        "VertexShaderConstantF[32] = float4(5.0f,0.0f,-0.00390625f,1.0f);"
        "PixelShaderConstantF[7]=float4(.5f, 0.3f, 0.15f, 1);")};
    const auto& pass=specular.pass;
    assert(pass.constantCount==2 && !pass.constant(false,32));
    assert(pass.constant(true,32)->at(2)==-0.00390625f);
    assert(pass.constant(false,7)->at(2)==0.15f);
    MaterialPass::Vector row{},current=*pass.constant(true,32);
    bool changed=true;
    assert(specular.resolveConstant(true,32,current.data(),row,changed) && !changed && row==current);
    current[0]=1.f;
    assert(specular.resolveConstant(true,32,current.data(),row,changed) && changed && row[0]==1.f);
    assert(pass.constant(true,32)->at(0)==5.f);
    assert(!specular.resolveConstant(false,32,current.data(),row,changed));
    assert(!specular.resolveConstant(true,32,nullptr,row,changed));
    for (auto bad:{"PixelShaderConstantF[32]=float4(1,2,3,4);",
                  "VertexShaderConstantF[256]=float4(1,2,3,4);",
                  "VertexShaderConstantF[0]=float4(1,2,3);",
                  "VertexShaderConstantF[0]=float4(1,2,3,4,5);",
                  "VertexShaderConstantF[0]=float4(1,2,3,4)*2;",
                  "PixelShaderConstantF[1]=float4(1,2,3,4);PixelShaderConstantF[1]=float4(0,0,0,0);",
                  "PixelShaderConstantF[2]=<variable>;"}) {
        assert(!fo2guest::materialSource(std::string("technique T0{pass P0{")+bad+"}}",specular.pass));
        assert(pass.constantCount==2 && pass.constant(true,32)->at(0)==5.f);
    }
    MaterialInstance car{parse(P::Glass,"Texture[0]=<Tex0>;Texture[1]=<Tex1>;Texture[2]=<Tex2>;"
        "AddressU[1]=CLAMP;AddressV[1]=Clamp;"),{101,0,103,104}};
    assert(car.pass.parameters==7);
    for (auto bad:{"Texture[4]=<Tex0>;", "Texture[0]=<Tex4>;", "Texture[0]=<Tex0>;Texture[0]=<Tex1>;",
                  "AddressU[0]=Wrap;", "MagFilter[0]=Point;}Pass P1{", "Texture[0]=<Tex2>"}) {
        assert(!fo2guest::materialSource(std::string("technique T0{pass P0{")+bad+"}}",car.pass));
        assert(car.pass.parameters==7);
    }
    uint32_t data[8]{};
    auto read=[&](uint32_t address,void* out,size_t n) {
        if (address!=128 || n!=sizeof data) return false;
        std::memcpy(out,data,n);
        return true;
    };
    auto bind=[&](const MaterialInstance& m,uint32_t slot,uint32_t code=0x09000000) {
        data[2]=code;
        data[4]=code==0x09000000?0x02810001:0x01810001;
        data[5]=slot;
        return fo2guest::materialBinding(m,7,128,0xffff,read);
    };
    assert(!bind(car,0).method);
    const uint32_t binding=0x12456789;
    std::memcpy(reinterpret_cast<uint8_t*>(data)+26,&binding,4);
    auto field=bind(car,2);
    assert(field.method==65 && field.args[0]==7 && field.args[2]==103 && field.binding==binding);
    assert(bind(car,1).method==65 && bind(car,1).args[2]==0);
    assert(!bind(car,3).method && !bind(car,4).method);
    assert(bind(car,1,0x03000001).args[3]==3);
    assert(!bind(car,0,0x03000001).method && !bind(car,1,0x03000005).method);
    auto shadow=car;
    std::string assignments;
    for (unsigned i=0;i<4;i++) {
        const auto slot="["+std::to_string(i)+"]=";
        assignments+="Texture"+slot+"<Tex0>;MinFilter"+slot+"Linear;";
    }
    shadow.pass=parse(P::ShadowProjection,assignments);
    assert(shadow.pass.parameters==1);
    for (unsigned i=0;i<4;i++) {
        assert(bind(shadow,i).args[2]==101);
        assert(bind(shadow,i,0x03000006).args[3]==2);
    }
    car.textures[0]=201;
    assert(bind(car,0).args[2]==201 && bind(shadow,0).args[2]==101);
    car.pass=parse(P::Flare,"MagFilter[1]=Point;AddressW[1]=Clamp;");
    assert(!bind(car,1,0x03000006).method);
    assert(bind(car,1,0x03000003).args[3]==3);
    assert(bind(car,1,0x03000005).args[3]==1);
    assert(!bind(car,1,0x03000008).method);
    data[4]=0;
    assert(!fo2guest::materialBinding(car,7,128,0xffff,read).method);
    assert(!fo2guest::materialBinding(car,7,UINT32_MAX,0xffff,read).method);
    assert(!fo2guest::materialBinding(car,7,128,1,read).method);
}
