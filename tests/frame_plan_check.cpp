#include "../runtime/render/upload_page_ranges.h"
#include "../runtime/render/frame_schedule.h"
#include "../runtime/render/pass_declarations.h"
#include <cassert>

using Plan=fo2render::FramePlan;
using Kind=Plan::Kind;
using Life=Plan::Lifetime;
using Op=Plan::Operation;
using H=Plan::Hazard;

int main() {
    Plan graph;
    auto color=graph.resource(Kind::Image,Life::Imported);
    auto depth=graph.resource(Kind::Image,Life::Transient);
    auto velocity=graph.resource(Kind::Image,Life::Transient);
    auto previous=graph.resource(Kind::Image,Life::History);
    auto next=graph.resource(Kind::Image,Life::History);
    auto vertices=graph.resource(Kind::Buffer,Life::Imported);

    auto reject=[&](Plan::Description pass) {
        const auto size=graph.passes().size(),links=graph.edges().size();
        try { graph.append(pass); assert(false); }
        catch (const std::invalid_argument&) {}
        assert(size==graph.passes().size() && links==graph.edges().size());
    };
    reject({"invalid",Op::Render,false,{0}});
    reject({"invalid",Op::Render,false,{vertices+1}});
    reject({"uninitialized",Op::Render,false,{}, {depth}, {depth}});
    reject({"invalid attachment",Op::Render,false,{}, {vertices}});
    reject({"future dependency",Op::Render,false,{}, {}, {}, {0}});

    auto first=graph.append({"hdr",Op::Render,false,{vertices}, {color}, {color,depth}});
    auto water=graph.append({"water",Op::Render,false,{depth}, {color}, {color}});
    auto resumed=graph.append({"hdr",Op::Render,false,{vertices}, {color,depth}, {color,depth}});
    auto motion=graph.append({"motion",Op::Compute,false,{depth}, {}, {velocity}});
    auto taa=graph.append({"taa",Op::Render,false,{previous,velocity,color,color}, {color}, {color,color,next}});
    auto wait=graph.append({"wait",Op::Wait,false,{}, {}, {}, {taa}});
    auto capture=graph.append({"capture",Op::Readback,false,{color}, {}, {}, {wait}});
    auto present=graph.append({"present",Op::Present,false,{color}, {}, {}, {capture}});
    auto submit=graph.append({"submit",Op::Submit,false,{}, {}, {}, {present}});
    auto upload=graph.append({"upload",Op::Copy,false,{}, {}, {vertices}});

    auto has=[&](H kind,Plan::Id src,Plan::Id dst,Plan::Id id,Plan::Id version) {
        for (auto& edge:graph.edges())
            if (edge.hazard==kind && edge.source==src && edge.destination==dst &&
                edge.before.resource==id && edge.before.number==version) return true;
        return false;
    };
    for (auto& edge:graph.edges())
        assert(edge.source==Plan::external || edge.source<edge.destination);
    assert(has(H::RAW,Plan::external,first,color,0));
    assert(has(H::RAW,first,water,depth,1));
    assert(has(H::WAW,first,resumed,depth,1));
    assert(has(H::WAR,water,resumed,depth,1));
    assert(has(H::RAW,resumed,motion,depth,2));
    assert(has(H::RAW,motion,taa,velocity,1));
    assert(has(H::RAW,Plan::external,taa,previous,0));
    assert(has(H::RAW,taa,present,color,4));
    assert(has(H::Order,capture,present,0,0));
    assert(has(H::Order,present,submit,0,0));
    assert(has(H::WAR,first,upload,vertices,0) && has(H::WAR,resumed,upload,vertices,0));
    const auto& pass=graph.passes()[taa];
    assert(pass.reads.size()==3 && pass.writes.size()==2);
    assert(pass.reads[0].loaded && pass.reads[0].sampled && pass.reads[0].version.number==3);
    assert(pass.writes[0].number==4 && pass.writes[1].number==1);
    assert(!graph.passes()[first].sideEffect);
    for (auto id:{taa,wait,capture,present,submit}) assert(graph.passes()[id].sideEffect);

    // Repeated encoder names and resource counts exceed the old segment bit mask.
    Plan repeated;
    auto mask=repeated.resource(Kind::Image,Life::Imported);
    for (int i=0;i<38;++i) {
        auto image=repeated.resource(Kind::Image,Life::Imported);
        repeated.append({"hdr",Op::Render,false,{image},{mask},{mask}});
    }
    assert(repeated.passes().size()==38 && repeated.resources().size()==39);
    assert(repeated.passes().back().writes.front().number==38);
    assert(repeated.edges().size()==3*38-1);

    using Declarations=fo2render::PassDeclarations;
    Declarations recording;
    auto src=recording.image(Life::Imported);
    auto dst=recording.image(Life::Transient);
    auto history=recording.image(Life::History);
    recording.begin({"cancelled",Op::Render,false,{},{},{dst}},true);
    recording.input(history);
    recording.cancelStream();
    recording.begin({"copy",Op::Copy,false,{src},{},{dst}});
    try { recording.input(src); assert(false); }
    catch (const std::logic_error&) {}
    recording.begin({"draw",Op::Render,false,{},{dst},{dst}},true);
    recording.input(src);
    recording.input(src);
    recording.output(history);
    recording.begin({"present",Op::Present,false,{dst}});
    const auto& recorded=recording.seal().passes();
    assert(recorded.size()==3 && recorded[1].sideEffect);
    assert(Declarations::matches(recorded[1],"draw",Op::Render,{src},{dst},{history,dst}));
    assert(!Declarations::matches(recorded[1],"draw",Op::Render,{dst},{src},{history,dst}));
    assert(!Declarations::matches(recorded[1],"draw",Op::Render,{src,history},{dst},{history,dst}));
    assert(!Declarations::matches(recorded[1],"draw",Op::Render,{},{dst},{history,dst}));
    assert(!Declarations::matches(recorded[1],"draw",Op::Render,{src},{dst},{dst}));
    assert(!Declarations::matches(recorded[1],"draw",Op::Copy,{src},{dst},{history,dst}));
    assert(recorded[2].reads.front().version.number==2);
    recording={};
    assert(recording.image(Life::Imported)==1);
    recording.begin({"last"},true);
    recording.input(1);
    assert(recording.seal().passes().size()==1 && recording.seal().passes().size()==1);

    using Schedule=fo2render::FrameSchedule;
    assert(Schedule::build(Plan{}).waves.empty());
    Schedule::build(graph).verify(graph);
    Schedule::build(repeated).verify(repeated);
    Plan independent;
    auto buffer=independent.resource(Kind::Buffer,Life::Imported);
    auto target=independent.resource(Kind::Image,Life::Transient);
    auto past=independent.resource(Kind::Image,Life::History);
    independent.append({"start",Op::Copy,false,{buffer},{},{target}});
    independent.append({"update",Op::Render,false,{},{target},{target}});
    independent.append({"reader",Op::Compute,false,{buffer}});
    independent.append({"overwrite",Op::Copy,false,{},{},{buffer}});
    independent.append({"ordered",Op::Render,false,{},{},{},{1,3}});
    independent.append({"history",Op::Render,false,{},{},{past}});
    independent.append({"unrelated"});
    independent.append({"external",Op::Compute,true});
    independent.append({"wait",Op::Wait});
    independent.append({"after"});
    auto schedule=Schedule::build(independent);
    schedule.verify(independent);
    Schedule expected{{{0,2},{1,3},{4},{5},{6},{7},{8},{9}}};
    assert(schedule.waves==expected.waves);
    auto invalid=[&](Schedule bad) {
        try { bad.verify(independent); assert(false); }
        catch (const std::logic_error&) {}
    };
    invalid({{{0,2},{1,3,4},{5},{6},{7},{8},{9}}}); // order edge inside wave
    invalid({{{0,2,3},{1},{4},{5},{6},{7},{8},{9}}}); // WAR
    invalid({{{1,2},{0,3},{4},{5},{6},{7},{8},{9}}}); // stale load
    invalid({{{0,2},{1,3},{6},{5},{4},{7},{8},{9}}}); // history crossed in both directions
    invalid({{{0,2},{1,3},{4},{5},{6},{7,8},{9}}});
    invalid({{{0,2},{1,3},{4},{5},{6},{7},{8}}});
    invalid({{{0,2},{1,3},{4},{5},{6},{7},{8},{9,9}}});
    invalid({{{0,2},{1,3},{4},{5},{6},{7},{8},{10}}});
    Plan wide;
    for (int i=0;i<80;++i) wide.append({"independent"});
    assert(Schedule::build(wide).waves.front().size()==80);

    Declarations uploads;
    auto page=uploads.buffer(Life::Transient);
    auto resident=uploads.buffer(Life::Imported);
    try { uploads.upload({page}); assert(false); }
    catch (const std::logic_error&) {}
    uploads.begin({"mesh"},true);
    uploads.input(page);
    uploads.input(resident);
    uploads.upload({page});
    uploads.begin({"motion"},true);
    uploads.input(page);
    uploads.begin({"overlay"},true);
    uploads.input(page);
    uploads.upload({page});
    const auto& streamed=uploads.seal();
    assert(streamed.resources()[page-1].kind==Kind::Buffer);
    assert(streamed.passes()[0].operation==Op::Upload);
    assert(streamed.passes()[1].reads[0].version.number==1);
    assert(streamed.passes()[1].reads[1].version.number==0);
    assert(streamed.passes()[4].reads[0].version.number==2);
    auto uploadSchedule=Schedule::build(streamed);
    uploadSchedule.verify(streamed);
    Schedule uploadOrder{{{0},{1,2},{3},{4}}};
    assert(uploadSchedule.waves==uploadOrder.waves);

    // Disjoint uploads on one page can both run before either draw.
    fo2render::UploadPageRanges blocks;
    blocks.append(0,128,1024);
    blocks.append(256,256,1024);
    blocks.append(512,32,1024);
    Declarations split;
    auto left=split.buffer(Life::Transient);
    auto right=split.buffer(Life::Transient);
    blocks.lookup(0,128)=left;
    blocks.lookup(256)=right;
    assert(blocks.lookup(64,64)==left && blocks.lookup(511)==right);
    assert(blocks.lookup(512)==0);
    split.begin({"geometry"},true);
    split.input(blocks.lookup(0));
    split.upload({left});
    split.begin({"constants"},true);
    split.input(blocks.lookup(256));
    split.upload({right});
    split.begin({"motion"},true);
    split.input(blocks.lookup(32,64));
    const auto& disjoint=split.seal();
    Schedule splitOrder{{{0,2},{1,3,4}}};
    assert(Schedule::build(disjoint).waves==splitOrder.waves);
    splitOrder.verify(disjoint);
    assert(disjoint.edges().size()==3);
    auto invalidBinding=[&](size_t offset,size_t length) {
        try { blocks.lookup(offset,length); assert(false); }
        catch (const std::out_of_range&) {}
    };
    invalidBinding(128,1);
    invalidBinding(511,2);
    invalidBinding(512,0);
    invalidBinding(512,size_t(-1));
    try { blocks.append(513,5,1024); assert(false); }
    catch (const std::logic_error&) {}
    try { blocks.append(768,size_t(-1),1024); assert(false); }
    catch (const std::invalid_argument&) {}
    blocks={};
    invalidBinding(0,1);
    blocks.append(0,128,1024);
    assert(blocks.lookup(0)==0);
}
