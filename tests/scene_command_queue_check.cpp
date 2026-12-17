// Compiles with only the C++ standard library and the compatibility and render headers.
#include "../runtime/compat/command_queue.h"
#include "../runtime/compat/group_packet.h"
#include "../runtime/compat/geometry_window.h"
#include "../runtime/scene/opaque_order.h"
#include <cassert>
#include <random>

static void checkOpaqueOrder() {
    using namespace fo2scene;
    Submission packets[4]{};
    auto a=std::make_shared<fo2render::Image>();
    auto b=std::make_shared<fo2render::Image>();
    for (unsigned i=0;i<4;++i) {
        auto& p=packets[i];
        p.images.base=i%2 ? b : a;
        p.lighting.valid=true;
        p.projection=identity;
        p.projection[11]=1;
        p.projection[15]=0;
        auto& item=p.items.emplace_back();
        item.bounded=true;
        item.mesh.world=identity;
        item.mesh.stride=20;
        item.mesh.uvOffset=12;
        float x=float(i)-1.5f;
        item.staticBox={{x,-.1f,2},{x+.1f,.1f,2.1f}};
    }
    OpaqueOrder order;
    auto check=[&](bool move,bool prefix=false) {
        OpaqueStats stats;
        order.build(4,[&](unsigned i){return prefix && i==1 ? nullptr : packets+i;},stats);
        assert(order[0]==0 && order[3]==3 && order[1]==(move ? 2u : 1u) && order[2]==(move ? 1u : 2u));
        assert(stats.moves==unsigned(move) && stats.before-stats.after==(move ? 2u : 0u));
    };
    check(true);
    check(false,true);
    auto original=packets[1];
    auto blocked=[&](auto change) {
        change(packets[1]);
        check(false);
        packets[1]=original;
    };
    blocked([&](auto& p){p.items[0].staticBox=packets[2].items[0].staticBox;});
    blocked([](auto& p){p.items[0].staticBox.lo[2]=0;});
    blocked([](auto& p){p.items[0].bounded=false;});
    blocked([](auto& p){p.items[0].motionKey=1;});
    blocked([](auto& p){p.items[0].mesh.world[12]=1;});
    blocked([](auto& p){p.material.puddle=true;});
    blocked([](auto& p){p.material.surface.layered=true;});
    blocked([](auto& p){p.material.cutout=true;});
    blocked([](auto& p){p.material.part=VehiclePart::Windshield;});
    blocked([](auto& p){p.camera[12]=1;});
    blocked([](auto& p){p.shadow=std::make_shared<ShadowView>();});
    check(true);
    blocked([](auto& p){p.items[0].staticBox.lo[0]=NAN;});
    blocked([](auto& p){p.material.tree=true;});
    blocked([](auto& p){p.projection[0]=2;});
    blocked([](auto& p){p.items[0].mesh.uvOffset=19;});
    blocked([&](auto& p){p.items.push_back(packets[2].items.front());});
    // Two surfaces at distinct depths can exchange, while equal depths
    // and near ties must retain the LessEqual winner.
    packets[1].items[0].staticBox=packets[2].items[0].staticBox;
    for (auto& p:packets) p.projection[14]=-1;
    packets[1].items[0].staticBox.lo[2]=2.10001f;
    packets[1].items[0].staticBox.hi[2]=2.2f;
    check(false);
    packets[1].items[0].staticBox.lo[2]=3;
    packets[1].items[0].staticBox.hi[2]=4;
    check(true);
    packets[1]=original;
    for (auto& p:packets) p.projection[14]=0;
    packets[1].images.detail=a;
    packets[2].images.detail=b;
    check(false);
    packets[1].images.detail.reset();
    packets[2].images.detail.reset();
    packets[3].material.surface.layered=true;
    check(true);
    packets[3].material.surface.layered=false;

    // Independently replay changes and check every pair that was inverted.
    std::mt19937 rng(1713);
    std::array<Submission,32> run;
    std::array<ProjectedBounds,32> tiles;
    unsigned moved=0;
    for (unsigned trial=0;trial<500;++trial) {
        const unsigned n=4+rng()%29;
        for (unsigned i=0;i<n;++i) {
            auto& p=run[i];
            p=packets[rng()%4];
            p.material.surface.environment=Environment(rng()%3);
            tiles[i]={};
            assert(tiles[i].add(p.items.front().staticBox,p.camera,p.projection));
        }
        OpaqueStats stats;
        order.build(n,[&](unsigned i){return &run[i];},stats);
        unsigned changes=0;
        std::array<bool,32> used{};
        for (unsigned i=0;i<n;++i) {
            auto idx=order[i];
            assert(idx<n && !used[idx]);
            used[idx]=true;
            for (unsigned j=0;j<i;++j)
                if (order[j]>idx) assert(!tiles[order[j]].intersects(tiles[idx]));
            if (i) {
                auto& prev=run[order[i-1]];
                changes+=(prev.images.base!=run[idx].images.base);
                changes+=(prev.material.surface.environment!=run[idx].material.surface.environment);
            }
        }
        assert(changes==stats.after && changes<=stats.before);
        moved+=stats.moves;
    }
    assert(moved>0);
}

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
    checkOpaqueOrder();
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
