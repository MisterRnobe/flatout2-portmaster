#include "../runtime/guest/pass_audit.h"
#include <cassert>

int main() {
    fo2render::GroupPacket packet;
    auto& m=packet.materials.emplace_back();
    packet.objects.emplace_back(); // A trailing state update is not a draw.
    auto& item=packet.objects.emplace_back();
    item.range.triangles=1;
    item.range.indexed=true;
    fo2guest::PassAudit audit;
    audit.groups.add(packet);
    const auto& a=audit.groups;
    assert(a.draws==1 && a.geometry==2 && a.textures==16 && !a.clears);
    assert(a.programs==2 && a.layout==1 && a.raster==9 && a.sampling==44 && a.noSlices==1);

    fo2render::MaterialSampling local;
    item.sampling=&local;
    local.textures[0].emplace();
    local.textures[1].emplace();
    m.textures[0]=nullptr; // An override must not count this twice.
    m.textures[15]=nullptr;
    m.pipeline.depthWrite=false;
    local.pipeline.depthWrite=true;
    local.pipeline.sampling[1].bias=0.f;
    m.pipeline.sampling[1].srgb=false;
    m.pixel=nullptr;
    item.geometry.indices=nullptr;
    audit.singles.add(packet);
    const auto& b=audit.singles;
    assert(b.draws==1 && b.textures==13 && b.clears==3);
    assert(b.programs==1 && b.geometry==1 && b.unbinds==2);
    assert(b.raster==8 && b.sampling==42);

    fo2guest::FrameMemory memory;
    memory.add(packet);
    assert(memory.objects==2 && memory.packets==1);
    assert(memory.packetBytes==sizeof(packet)+sizeof(m)+2*sizeof(item));
    memory.sample(90,30);
    memory.sample(30,110);
    assert(memory.peak==90 && memory.pairPeak==140);
    memory.report(1,160,1,1);
    assert(!memory.peak && !memory.pairPeak && !memory.packetBytes && !memory.objects);

    fo2scene::PostGate gate;
    gate.raceVisible=gate.scheduled=true;
    assert(gate.claim(true));
    audit.complete(gate,118);
    assert(audit.claims==1 && !audit.seeds && audit.misses==1);
    audit.submitted(120);
    assert(!a.draws && !b.draws && audit.misses==1);
    gate.seeded=true;
    audit.complete(gate,119);
    assert(audit.seeds==1 && audit.claims==2 && audit.misses==1);
    audit.complete({},120);
    assert(!audit.misses && !audit.seeds && !audit.claims);
}
