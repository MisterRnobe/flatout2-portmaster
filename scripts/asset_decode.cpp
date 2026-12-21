// Use the renderer's exact color interpolation for the offline RGBA8 pack.
#include "../runtime/guest/surface_blocks.h"
#include <cstdio>
int main() {
    uint32_t h[4];
    while (std::fread(h,1,sizeof h,stdin)==sizeof h) {
        // Mode zero resizes one square BC3 font atlas using the startup filter.
        if (!h[0]) {
            if (h[1]>8192 || h[2]!=2048 || h[3]!=h[1]*h[1]) return 1;
            std::vector<uint8_t> source(h[3]),result;
            if (std::fread(source.data(),1,source.size(),stdin)!=source.size() ||
                !fo2guest::blocks::convert(source.data(),source.size(),h[1],h[2],true,
                                            fo2guest::blocks::bc3,result) ||
                std::fwrite(result.data(),1,result.size(),stdout)!=result.size() ||
                std::fflush(stdout)) return 1;
            continue;
        }
        if (!h[3] || h[3]>(4u<<20) || h[1]>2048 || h[2]>2048) return 1;
        std::vector<uint8_t> blocks(h[3]);
        if (std::fread(blocks.data(),1,h[3],stdin)!=h[3]) return 1;
        auto rgba=decodeDXT(h[0],h[1],h[2],blocks.data(),blocks.size());
        if (std::fwrite(rgba.data(),1,rgba.size(),stdout)!=rgba.size() || std::fflush(stdout)) return 1;
    }
    return std::ferror(stdin) ? 1 : 0;
}
