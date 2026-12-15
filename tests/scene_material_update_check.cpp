#include "../runtime/guest/material_parameters.h"
#include "../runtime/guest/material_update.h"
#include <cassert>
#include <algorithm>

template<class T> void same(const T& a,const T& b) {
    assert(!std::memcmp(&a,&b,sizeof(T)));
}

int main() {
    using namespace fo2scene;
    using Surface=fo2render::VehicleSurface;
    std::array<float,1024> vs{},ps{},values{};
    fo2render::MaterialState material;
    fo2guest::MaterialReader old{vs.data(),ps.data()};
    auto check=[&] {
        for (auto k:{Surface::Glass,Surface::Window,Surface::LitWindow,Surface::FadedPaint})
            same(old.vehicle(k),material.vehicle(k));
        for (unsigned i=1;i<=unsigned(LitMaterial::Directional);++i)
            same(old.lighting(LitMaterial(i)),material.lighting(LitMaterial(i)));
        for (unsigned i=1;i<=unsigned(Overlay::Filter);++i)
            same(old.overlay(Overlay(i)),material.overlay(Overlay(i)));
        for (unsigned i=1;i<=unsigned(Sprite::Modulate);++i)
            same(old.sprite(Sprite(i)),material.sprite(Sprite(i)));
        auto water=material.water();
        assert(!std::memcmp(water.clip,vs.data(),sizeof water.clip));
        assert(!std::memcmp(water.eye,vs.data()+8*4,sizeof water.eye));
        assert(!std::memcmp(water.time,vs.data()+14*4,sizeof water.time));
        assert(!std::memcmp(water.waves,vs.data()+64*4,sizeof water.waves));
        assert(!std::memcmp(water.encoding,vs.data()+66*4,sizeof water.encoding));
        assert(!std::memcmp(water.frustum,vs.data()+80*4,sizeof water.frustum));
        same(old.driver(),material.driver());
        same(old.mask(),material.mask());
        same(old.driverIntensity(),material.driverIntensity());
        same(old.projection(),material.projection());
        same(old.weight(),material.weight());
        same(old.modulation(),material.modulation());
    };
    check();
    for (bool vertex:{false,true}) {
        for (unsigned i=0;i<values.size();++i) values[i]=float(i+1)*(vertex ? 1 : -1);
        for (unsigned first=0;first<256;++first) {
            unsigned count=std::min(256-first,1+first%11);
            fo2guest::updateMaterial(material,vertex,first,values.data(),count);
            std::copy_n(values.data(),count*4,(vertex ? vs : ps).begin()+first*4);
            check();
        }
        fo2guest::updateMaterial(material,vertex,0,values.data(),256);
        (vertex ? vs : ps)=values;
        fo2guest::updateMaterial(material,vertex,255,values.data(),2);
        fo2guest::updateMaterial(material,vertex,0,nullptr,1);
        check();
    }
}
