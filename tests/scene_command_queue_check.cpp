// Compiles with only the C++ standard library and the compatibility and render headers.
#include "../runtime/compat/command_queue.h"
#include "../runtime/compat/group_packet.h"
#include <cassert>

int main() {
    using namespace fo2render;
    using namespace fo2render::fifo;
    static_assert(std::is_same_v<decltype(Cmd::context),CommandContext*>);
    static_assert(std::is_same_v<decltype(Cmd::snapshot),StateSnapshot*>);
    static_assert(sizeof(Viewport)==24 && sizeof(Scissor)==16);
    static_assert(sizeof(TransformMatrix)==64 && sizeof(SurfaceMaterial)==68);
    static_assert(sizeof(StateUpdate)<=sizeof(Cmd::a));
    Cmd command{};
    CommandContext context;
    command.op=OpStateUpdate;
    command.context=&context;
    Viewport view{3,5,320,240,0.25f,0.75f};
    unsigned char arena[sizeof view+1];
    std::memcpy(arena+1,&view,sizeof view);
    command.store(StateUpdate{StateField::Viewport,0,0,0,nullptr,arena+1});
    auto copy=command;
    command={};
    auto update=copy.load<StateUpdate>();
    auto decoded=readPayload<Viewport>(update.data);
    assert(copy.context==&context && update.field==StateField::Viewport);
    assert(decoded.width==320 && decoded.y==5 && decoded.maxDepth==0.75f);
    StateSnapshot snapshot;
    command.op=OpStateBlock;
    command.snapshot=&snapshot;
    command.detail=uint16_t(BlockAction::Capture);
    assert(command.snapshot==&snapshot && BlockAction(command.detail)==BlockAction::Capture);

    fo2scene::MaterialBatch batch{1,1,7,9,-2,3,14,fo2scene::GroupProgram::Glass};
    command.op=OpScene;
    command.detail=ObjectScene;
    GroupPacket group;
    group.objects.emplace_back();
    group.objects.back().range=batch;
    command.p0=&group;
    auto material=static_cast<const GroupPacket*>(command.p0)->objects.front().range;
    assert(material.program==batch.program && material.minimum==3 && material.vertices==14);
    auto range=materialRange(material);
    command.op=OpDraw;
    assert(range.primitive==Primitive::TriangleStrip && range.indexed && range.count==11);
    assert(!range.stride && range.base==-2 && range.start==7);
    command.store(DrawPacket(range));
    assert(command.load<DrawPacket>().route==DrawPacket::Route::Bound);
    range.stride=24;
    range.vertexBytes=336;
    range.indexBytes=22;
    command.store(DrawPacket(range));
    auto packet=command.load<DrawPacket>();
    assert(packet.route==DrawPacket::Route::Inline && packet.geometry().stride==24);
    assert(packet.geometry().vertexBytes==336 && packet.geometry().indexBytes==22);
}
