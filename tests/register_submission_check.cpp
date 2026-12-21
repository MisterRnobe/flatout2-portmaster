#include "../runtime/guest/register_queue.h"
#include "../runtime/guest/driver_palette.h"
#include "../runtime/guest/effect_registers.h"
#include "../runtime/guest/material_registers.h"
#include "../runtime/guest/frame_submission.h"
#include <cassert>
#include <stdexcept>
#include <vector>

using namespace fo2guest;
uint32_t fo2SubmitRegisters(const EffectRegisters&,RegisterCheck);
uint32_t fo2SubmitMaterialRegisters(const MaterialRegisters&,RegisterCheck);
bool fo2QueueDriverPalette(GroupContext,const DriverPalette&);
extern "C" void fo2_verify_effect_registers(uint32_t,uint32_t,uint32_t,uint32_t);

namespace {
std::vector<uint8_t> guest(MaterialRegisters::pixelAddress+16,0x55);
struct Write { bool vertex; unsigned first; std::vector<float> data; };
std::vector<Write> writes;
unsigned poseRows;
}
namespace fo2guest {
namespace session { void* guestBase=guest.data(); }
bool RegisterQueue::ready() {
    return true;
}
bool RegisterQueue::scene() {
    return true;
}
bool RegisterQueue::current(GroupContext group) {
    return group.generation==5 && group.presentation==2;
}
void RegisterQueue::pose(unsigned count) {
    poseRows=count;
}
bool RegisterQueue::submit(bool vertex,uint32_t first,uint32_t count,const void* source) {
    std::vector<float> copy(4*count);
    std::memcpy(copy.data(),source,count*16);
    writes.push_back({vertex,first,std::move(copy)});
    return true;
}
}

int main() {
    MaterialRegisters bank{};
    bank.vertex.fill(1);
    bank.pixel.fill(2);
    bank.tint=bank.sendPixel=true;
    assert(fo2SubmitMaterialRegisters(bank,RegisterCheck::None)==2);
    assert(writes.size()==2 && !writes[0].vertex && writes[0].first==2);
    assert(writes[1].vertex && writes[1].first==16 && writes[1].data.size()==28);
    assert(guest[bank.vertexAddress+16]==0x55);
    assert(!std::memcmp(guest.data()+bank.vertexAddress+80,bank.vertex.data()+20,32));
    assert(!std::memcmp(guest.data()+bank.pixelAddress,bank.pixel.data(),16));
    EffectRegisters effect{};
    effect.address=17;
    effect.first=80;
    effect.count=1;
    effect.data[0]=42;
    assert(fo2SubmitRegisters(effect,RegisterCheck::Group)==2);
    assert(!std::memcmp(guest.data()+17,effect.data.data(),16));
    assert(fo2SubmitRegisters(effect,RegisterCheck::Lifted)==1);
    assert(!fo2SubmitMaterialRegisters(bank,RegisterCheck::None));
    fo2render::submitFloatConstants(FO2_CONSTANT_VERTEX,80,1,guest.data()+17);
    fo2_verify_effect_registers(0,effect.dx,0,effect.address);
    assert(writes.size()==4 && writes.back().data.front()==42);
    try {
        fo2render::submitFloatConstants(FO2_CONSTANT_PIXEL,31,2,bank.vertex.data());
        assert(false);
    } catch (const std::runtime_error&) {}
    DriverPalette pose{};
    pose.count=9;
    assert(!fo2QueueDriverPalette({5,1},pose));
    pose.count=10;
    assert(!fo2QueueDriverPalette({5,2},pose) && !poseRows);
    pose.count=9;
    assert(fo2QueueDriverPalette({5,2},pose) && poseRows==9);
    assert(writes.size()==5 && writes.back().first==32);
    reportRegisters();
}
