#pragma once
#include <cstdint>
#include <string_view>

namespace fo2guest {
// These shipped single-pass sources have the same T0 parameter interface
// as the scene catalog, but no unique scene program classification.
inline bool knownEffectLayout(std::string_view digest) {
    constexpr std::string_view extra[]={
        // Base data.bfs variants, normally replaced by zoom_platform.bfs.
        "02614ecce90a21364bea0639fcba8be50db7c69307de1e02258b53d313f6e8b9", // pro_car_window.sha
        "ee199b71f0e408f20032d6629e7fe797a960b301b3f417f16e00f68aaedc56c9", // pro_car_body.sha
        "18339cb6c05e23575dacac815e054e985ea08c07f3b1827e6f28251ac0dbf4fa", // pro_lightmapped.sha
        "1f1c1a85b74100f02bebce6523f96f2069a9bb33588787385ccbec34bd4066cd", // post_luminance_to_alpha.sha
        "2752cb67a1b29ca30a4e175397298d0cc499e1cc6e1548dcdcd5c4eafd8b4720", // pro_clouds.sha
        "2c30a35185ac2f05c13c94a8655750828d61486cbf647561b969b456d8df3f60", // pro_static_nonlit.sha
        "453d6093d85e6d6f11961f5615183210aca139fe7681bc81bfee025e3edf81af", // pro_water.sha
        "545e6f027b789d7012f0cc518afc9aa3ebd026653c5d1dc4b872086415c94487", // highpass4.fx
        "7321847aa421620e8b7cfa4ca118661533cb2a017e50abe996b9d7b02eaefe8b", // combine2.fx
        "7cf7d8829f756ca33cd44bb28c1fe34eec116f3df5850903544e576946f66c09", // highpass_luminance.fx
        "9467b048c9aa39ea95f66f60932858c8c10548cd374bc5a1e19d6c369de51389", // pro_car_tire.sha
        "9753e0e0f1b2bfb8f6879b80fa140589e4dd0ef5ac1fdc6cc83cf48871bc8673", // pro_vertexcolor.sha
        "97ad787ee0bdab7ca84a71942738d87d439cd31f65bf7b08dd60f812808bfd1e", // mask.sha
        "afcae7fd844071bb6ee9ec8ac68a4ac2eaf457d36851d62b84973e3fac2d79ed", // post_colorremap_by_alpha.sha
        "b2ee09b6605b6e9cfa01de4e294e3f31c31617eab956f6d9b9e22b888b25d4a7", // pro_lightmapped_spec.sha
        "e88e5dd3f7e0a12dae365bae9a3807fee08b8aa373a7af7019cdeae11a17f70e", // copy.fx
        "f25a035a4145a1f7a36a7622213d4ae86fbf5898ec389502f5ee29420e209183", // pro_window_dynamic.sha
        "f7e7602f3ceba7886acdfd21f86e52f19b735a5ec4917e26d87169ec0d9773d9", // pro_car_body.sha
    };
    for (auto key:extra) if (key==digest) return true;
    return false;
}

struct MaterialLayout {
    // Box filtering uses a different technique and sampler expressions.
    static constexpr std::string_view postProcess=
        "17ba5ef9d5b6e06189f49c5e619c16f644243d032bd2ed3b30a1426d235f017b";
    static constexpr uint32_t firstTexture=0x67d960,formatName=0x67d91c;
    static constexpr unsigned formatCapacity=32;
    static constexpr uint32_t parameterName(unsigned i) { return firstTexture-8*i; }

    static bool hasTexture(uint8_t mask,uint32_t name) {
        const auto delta=firstTexture-name;
        return delta<32 && !(delta%8) && (mask&(1u<<(delta/8)));
    }
    static std::string_view streamFormat(std::string_view source) {
        constexpr std::string_view prefix="const string inputStreamFormat = \"";
        const auto pos=source.find(prefix);
        if (pos==source.npos) return {};
        source.remove_prefix(pos+prefix.size());
        const auto end=source.find('"');
        if (!end || end>=formatCapacity || source.find('\0')<end) return {};
        return source.substr(0,end);
    }
};
}
