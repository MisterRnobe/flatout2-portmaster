#include "../runtime/render/vehicle_surface.h"
#include <cassert>
using namespace fo2render;
int main() {
    Draw d;
    d.vs=std::make_shared<Shader>();
    d.ps=std::make_shared<Shader>();
    d.vs->hash=traceCarVS;
    d.ps->hash=traceCarPS;
    d.ps->rtSurface=MaterialCue::CarPaint;
    d.ps->cubeSamplerMask=10;
    d.vsConstants.resize(224);
    d.psConstants.resize(32);
    for (unsigned i=0;i<4;i++) {
        d.textures[i]=std::make_shared<Image>();
        d.textures[i]->faces=i%2 ? 6 : 1;
        d.attributes.push_back({i,0,0,i==3 ? Element::Float2 : i==2 ? Element::Color : Element::Float3});
    }
    assert(vehicleBodyDraw(d));
    d.raster.blendOn=true;
    assert(!vehicleBodyDraw(d));
    d.raster.blendOn=false;
    d.attributes[2].type=Element::Float4;
    assert(!vehicleBodyDraw(d));
    d.attributes[2].type=Element::Color;
    d.textures[1]->faces=1;
    assert(!vehicleBodyDraw(d));
    d.ps->rtSurface=MaterialCue::Glass;
    d.ps->cubeSamplerMask=6;
    assert(!vehicleGlassDraw(d));
    d.textures[1]->faces=6;
    assert(vehicleGlassDraw(d));
    d.effects[0]=1;
    assert(!vehicleGlassDraw(d));
}
