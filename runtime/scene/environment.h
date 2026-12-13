#pragma once
#include <string_view>

namespace fo2scene {
enum class Environment { Unknown, Asphalt, Soil, Mud, Concrete, Metal, Leaf, Bark };
struct Finish {
    float roughness,metallic,height,transmission;
};
// Estimates for legacy diffuse maps. Height is in world units.
constexpr Finish finish(Environment e) {
    switch (e) {
        case Environment::Asphalt: return {.59f,0,.009f,0};
        case Environment::Soil: return {.92f,0,.033f,0};
        case Environment::Mud: return {.69f,0,.026f,0};
        case Environment::Concrete: return {.84f,0,.013f,0};
        case Environment::Metal: return {.44f,.56f,.003f,0};
        case Environment::Leaf: return {.85f,0,0,.28f};
        case Environment::Bark: return {.92f,0,.021f,0};
        default: return {};
    }
}
inline Environment classifyEnvironment(std::string_view name,bool tiled) {
    auto has=[&](std::string_view word) {
        for (auto rest=name; !rest.empty();) {
            auto end=rest.find('_');
            if (rest.substr(0,end)==word) return true;
            if (end==rest.npos) break;
            rest.remove_prefix(end+1);
        }
        return false;
    };
    if (has("concrete")) return Environment::Concrete;
    if (!tiled) return has("metal") ? Environment::Metal : Environment::Unknown;
    if (has("tarmac") || has("asphalt")) return Environment::Asphalt;
    if (has("mud")) return Environment::Mud;
    if (has("gravel") || has("dirt") || has("grass") ||
        (has("forest") && (has("terrain") || has("side")))) return Environment::Soil;
    return Environment::Unknown;
}
}
