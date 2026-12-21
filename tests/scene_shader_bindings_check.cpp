#include "../runtime/guest/graphics_state.h"
#include "../runtime/guest/material_parameters.h"
#include <cassert>

int main() {
    using namespace fo2render;
    using Kind=fo2scene::LitMaterial;
    using State=fo2guest::gfx::GraphicsState;
    StateRecorder<State> context;
    assert(context.begin());
    auto& state=context.target();
    const float values[]={1,2,3,4,5,6,7,8};
    auto write=[&](unsigned first,unsigned n,const float* data) {
        return context.applyValue({StateField::VertexFloat,first,0,n,nullptr,data});
    };
    assert(write(254,2,values));
    assert(!write(255,2,values) && !write(0,UINT32_MAX,values));
    assert(!write(UINT32_MAX,1,values) && !write(0,1,nullptr));
    auto& touched=context.recordMask.vf;
    assert(touched.count()==2 && touched[254] && touched[255]);
    assert(state.properties.bones.back()==8 && state.properties.bones[872]==5);
    assert(state.unmapped.vs.empty() && state.unmapped.ps.empty());
    assert(!state.readFloats(true,255,&state.fvf,2));
    // Exercise every row, all overlapping interpretations and a high pixel
    // register outside the range emitted by the packed game programs.
    for (bool vertex:{true,false}) {
        std::array<float,1024> input{};
        for (unsigned i=0;i<input.size();++i) input[i]=float(i+1);
        State data;
        for (unsigned first=0;first<256;first+=11)
            data.updateProperties(vertex,first,input.data()+first*4,std::min(11u,256-first));
        assert(data.floatRows<256>(vertex)==input);
        if (vertex) {
            assert(data.unmapped.vs.size()==16);
            assert(data.properties.waves[0]==input[64*4] && data.properties.bones[(64-37)*4]==input[64*4]);
            assert(data.properties.tint[0]==input[32*4] && data.properties.taps[0]==input[32*4]);
        } else {
            assert(data.unmapped.ps.size()==249);
            assert(data.properties.post.scaleOrCutoff[0]==input[12]);
            assert(data.properties.post.gain[2]==input[18]);
            assert(data.properties.post.luminance[3]==input[23]);
        }
        data.updateProperties(vertex,6,values,2);
        std::copy_n(values,8,input.begin()+24);
        assert(data.floatRows<256>(vertex)==input);
    }

    // Supply only the rows actually present in each program.
    float clip[16]={};
    clip[15]=1;
    auto sprite=fo2guest::spriteParameters(clip,false);
    assert(sprite.clip[3][3]==1 && sprite.tint[3]==1);
    float diffuse[20*4]={};
    diffuse[4*4]=9;
    diffuse[19*4+3]=3;
    auto lit=fo2guest::litVertexParameters(diffuse,Kind::Diffuse);
    assert(lit.world[0][0]==9 && lit.ambient[2][3]==3 && lit.specularCutoff==0);
    float vs[33*4]={};
    vs[32*4+3]=0.5f;
    vs[8*4]=2;
    vs[22*4+2]=7;
    auto spec=fo2guest::litVertexParameters(vs,Kind::Specular);
    auto scaled=fo2guest::litVertexParameters(vs,Kind::Scaled);
    auto tinted=fo2guest::spriteParameters(vs,true);
    assert(spec.specularCutoff==0.5f && spec.eye[0]==2 && spec.highlight[2]==7);
    assert(scaled.verticalFactor==0.5f && scaled.specularCutoff==0 && tinted.tint[3]==0.5f);
    float ps[12]={};
    ps[7]=3;
    ps[8]=4;
    auto pixel=fo2guest::litPixelParameters(ps);
    assert(pixel.modulation[3]==3 && pixel.sunlight[0]==4);
    using Surface=fo2guest::VehicleSurface;
    vs[32*4]=2;
    auto window=fo2guest::vehicleParameters(vs,Surface::Window);
    assert(window.fresnel[0]==2 && window.transmission==0);
    float car[36*4]={};
    car[32*4+3]=0.4f;
    car[33*4]=0.9f;
    car[35*4+1]=0.25f;
    auto glass=fo2guest::vehicleParameters(car,Surface::Glass);
    assert(glass.transmission==0.4f && glass.fresnel[0]==0.9f);
    auto shadow=fo2guest::shadowProjectionParameters(car);
    assert(shadow.taps[1][0]==0.9f && shadow.taps[3][1]==0.25f);
    float pose[256*4]={};
    pose[33*4]=1;
    pose[95*4]=0.7f;
    pose[255*4+3]=17;
    auto driver=fo2guest::driverParameters(pose);
    assert(driver.clip[0][0]==1 && driver.bones[218][3]==17);
    assert(fo2guest::driverShadowIntensity(pose)[0]==0.7f);
    using O=fo2scene::Overlay;
    float visibility[4]={0,0,0,.25f};
    auto visible=fo2guest::MaterialReader{clip,visibility}.overlay(O::AlphaVisibility);
    assert(visible.clip[15]==1 && visible.visibility[3]==.25f && visible.filterWeight[3]==0);
    auto color=fo2guest::MaterialReader{clip,nullptr}.overlay(O::Color);
    assert(color.clip[15]==1 && color.visibility[3]==0);
    float weights[32]={};
    weights[31]=.75f;
    auto filter=fo2guest::MaterialReader{nullptr,weights}.overlay(O::Filter);
    assert(filter.filterWeight[3]==.75f && filter.clip[15]==0);
    fo2guest::MaterialReader reader{pose,ps};
    assert(reader.clip(true)[0]==driver.clip[0][0] && reader.clip()[0]==0);
    auto snapshot=reader.modulation();
    ps[4]=42;
    assert(snapshot.modulation[0]==0 && reader.modulation().modulation[0]==42);
    ps[4]=0;
    Bytes bytes;
    storeParameters(bytes,pixel);
    assert(bytes.size()==32 && !std::memcmp(bytes.data(),ps+4,32));
}
