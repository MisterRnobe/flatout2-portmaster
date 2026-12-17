// Compiles with only the C++ standard library and the compatibility and render headers.
#include "../runtime/compat/command_queue.h"
#include "../runtime/compat/group_packet.h"
#include "../runtime/compat/geometry_window.h"
#include <cassert>

static void checkGeometryWindow() {
    using namespace fo2render;
    using namespace fo2render::fifo;
    CommandContext a,b;
    Cmd mesh{};
    mesh.op=OpScene;
    mesh.detail=MeshScene;
    mesh.context=&a;
    Cmd ring[64];
    for (auto& command:ring) command=mesh;
    auto span=[&](uint32_t count) {
        constexpr uint32_t tail=UINT32_MAX-1;
        return GeometryWindow::span(ring,63,tail,tail+count);
    };
    assert(!span(0) && span(1)==1 && span(5)==5 && span(64)==GeometryWindow::capacity);
    for (unsigned op=0;op<OpCount;++op) {
        if (op==OpScene) continue;
        ring[0].op=op;
        assert(span(6)==2);
    }
    ring[0]=mesh;
    ring[0].detail=ObjectScene;
    assert(span(6)==2);
    ring[0]=mesh;
    ring[0].context=&b;
    assert(span(6)==2);
    ring[0]=mesh;
    ring[0].rayOnly=1;
    assert(span(6)==2);

    fo2scene::Submission packets[3]{};
    for (auto& packet:packets) {
        packet.projection=fo2scene::identity;
        packet.projection[11]=1;
        packet.projection[14]=-.1f;
        packet.projection[15]=0;
        auto& m=packet.items.emplace_back().mesh;
        m.vertices=1;
        m.stride=20;
        m.uvOffset=12;
        m.world=fo2scene::identity;
        m.world[14]=-5;
        m.updatedVertices.resize(20);
    }
    packets[1].material.puddle=true;
    packets[1].items.front().mesh.uvOffset=0;
    packets[2].items.front().mesh.world=fo2scene::identity;
    GeometryWindow window;
    unsigned inspected=0;
    auto get=[&](unsigned i)->const fo2scene::Submission& { ++inspected;return packets[i]; };
    unsigned issued=0;
    window.run(3,true,get,[&](unsigned i,const auto& result) {
        assert(inspected==3 && i==issued);
        ++issued;
        assert(result.textured==(i!=1));
        assert(bool(result.hidden.at(0))==(i==0));
    });
    assert(issued==3);
    window.run(1,false,get,[](unsigned,const auto& result){assert(!result.hidden.at(0));});
    GeometrySchedule schedule;
    for (unsigned n=1;n<=GeometrySchedule::capacity;++n) {
        unsigned prepared=0,drawn=0;
        schedule.run(n,[&](unsigned i){assert(!drawn && i==prepared);++prepared;},
                       [&](unsigned i){assert(prepared==n && i==drawn);++drawn;});
        assert(drawn==n);
    }
    bool rejected=false;
    try { window.run(65,true,get,[](auto,auto&){}); } catch (const std::invalid_argument&) {rejected=true;}
    assert(rejected);
}

int main() {
    checkGeometryWindow();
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
