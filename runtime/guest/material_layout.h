#pragma once
#include "../scene/material_batch.h"
#include <cstdint>
#include <string_view>

namespace fo2guest {
// Full source identity, including the sampler declarations. The scene
// library slot table does not cover the separately loaded post wrappers.
inline fo2scene::GroupProgram postProgram(std::string_view digest) {
    using G=fo2scene::GroupProgram;
    if (digest=="1f1c1a85b74100f02bebce6523f96f2069a9bb33588787385ccbec34bd4066cd") return G::PostLuma; // post_luminance_to_alpha.sha
    if (digest=="afcae7fd844071bb6ee9ec8ac68a4ac2eaf457d36851d62b84973e3fac2d79ed") return G::PostRemap; // post_colorremap_by_alpha.sha
    if (digest=="e88e5dd3f7e0a12dae365bae9a3807fee08b8aa373a7af7019cdeae11a17f70e") return G::PostCopy; // copy.fx
    if (digest=="7cf7d8829f756ca33cd44bb28c1fe34eec116f3df5850903544e576946f66c09") return G::PostThreshold; // highpass_luminance.fx
    if (digest=="7321847aa421620e8b7cfa4ca118661533cb2a017e50abe996b9d7b02eaefe8b") return G::PostCombine; // combine2.fx
    if (digest=="97ad787ee0bdab7ca84a71942738d87d439cd31f65bf7b08dd60f812808bfd1e") return G::PostMask; // mask.sha
    if (digest=="545e6f027b789d7012f0cc518afc9aa3ebd026653c5d1dc4b872086415c94487") return G::PostHighpass; // highpass4.fx
    return G::Unknown;
}

// These shipped single-pass sources have the same T0 parameter interface
// as the scene catalog, but no unique scene program classification.
inline bool knownEffectLayout(std::string_view digest) {
    if (postProgram(digest)!=fo2scene::GroupProgram::Unknown) return true;
    constexpr std::string_view extra[]={
        // Base data.bfs variants, normally replaced by zoom_platform.bfs.
        "02614ecce90a21364bea0639fcba8be50db7c69307de1e02258b53d313f6e8b9", // pro_car_window.sha
        "ee199b71f0e408f20032d6629e7fe797a960b301b3f417f16e00f68aaedc56c9", // pro_car_body.sha
        "18339cb6c05e23575dacac815e054e985ea08c07f3b1827e6f28251ac0dbf4fa", // pro_lightmapped.sha
        "2752cb67a1b29ca30a4e175397298d0cc499e1cc6e1548dcdcd5c4eafd8b4720", // pro_clouds.sha
        "9467b048c9aa39ea95f66f60932858c8c10548cd374bc5a1e19d6c369de51389", // pro_car_tire.sha
        "9753e0e0f1b2bfb8f6879b80fa140589e4dd0ef5ac1fdc6cc83cf48871bc8673", // pro_vertexcolor.sha
        "b2ee09b6605b6e9cfa01de4e294e3f31c31617eab956f6d9b9e22b888b25d4a7", // pro_lightmapped_spec.sha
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
