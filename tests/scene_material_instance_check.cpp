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
    auto pass=parse(P::Specular,
        "VertexShaderConstantF[32] = float4(5.0f,0.0f,-0.00390625f,1.0f);"
        "PixelShaderConstantF[7]=float4(.5f, 0.3f, 0.15f, 1);");
    assert(pass.constantCount==2 && !pass.constant(false,32));
    assert(pass.constant(true,32)->at(2)==-0.00390625f);
    assert(pass.constant(false,7)->at(2)==0.15f);
    for (auto bad:{"PixelShaderConstantF[32]=float4(1,2,3,4);",
                  "VertexShaderConstantF[256]=float4(1,2,3,4);",
                  "VertexShaderConstantF[0]=float4(1,2,3);",
                  "VertexShaderConstantF[0]=float4(1,2,3,4,5);",
                  "VertexShaderConstantF[0]=float4(1,2,3,4)*2;",
                  "PixelShaderConstantF[1]=float4(1,2,3,4);PixelShaderConstantF[1]=float4(0,0,0,0);",
                  "PixelShaderConstantF[2]=<variable>;"}) {
        assert(!fo2guest::materialSource(std::string("technique T0{pass P0{")+bad+"}}",pass));
        assert(pass.constantCount==2 && pass.constant(true,32)->at(0)==5.f);
    }
    auto car=parse(P::Glass,"Texture[0]=<Tex0>;Texture[1]=<Tex1>;Texture[2]=<Tex2>;"
        "AddressU[1]=CLAMP;AddressV[1]=Clamp;");
    assert(car.parameters==7);
    for (auto bad:{"Texture[4]=<Tex0>;", "Texture[0]=<Tex4>;", "Texture[0]=<Tex0>;Texture[0]=<Tex1>;",
                  "AddressU[0]=Wrap;", "MagFilter[0]=Point;}Pass P1{", "Texture[0]=<Tex2>"}) {
        assert(!fo2guest::materialSource(std::string("technique T0{pass P0{")+bad+"}}",car));
        assert(car.parameters==7);
    }
    for (unsigned i=0;i<3;++i) assert(car.slots[i].parameter==i);
    assert(car.slots[3].parameter==0xff);
    assert(car.slots[1].clampAxes==3 && !car.slots[0].clampAxes);
    std::string assignments;
    for (unsigned i=0;i<4;i++) {
        const auto slot="["+std::to_string(i)+"]=";
        assignments+="Texture"+slot+"<Tex0>;MinFilter"+slot+"Linear;";
    }
    const auto shadow=parse(P::ShadowProjection,assignments);
    assert(shadow.parameters==1);
    for (const auto& slot:shadow.slots)
        assert(slot.parameter==0 && slot.minification==MaterialPass::Filter::Linear);
    const auto flare=parse(P::Flare,"MagFilter[1]=Point;AddressW[1]=Clamp;");
    assert(flare.slots[1].clampAxes==4);
    assert(flare.slots[1].magnification==MaterialPass::Filter::Nearest);
    assert(flare.slots[1].minification==MaterialPass::Filter::Inherit);
}
