#include "../runtime/render/live_frame_graph.h"
#include "../runtime/render/frame_uploads.h"
#include "../runtime/render/effect_graph.h"
#include "../runtime/render/geometry_graph.h"
#include "../runtime/render/shadow_graph.h"
#include "../runtime/render/post_graph.h"
#include "../runtime/render/presentation_graph.h"
#include <cassert>
#include <vector>

static void checkGeometry() {
    using namespace fo2render;
    using G=GeometryGraph;
    using Sun=G::Sun;
    using Step=G::Step;
    GeometryGraphCache cache;
    for (auto sun:{Sun::Off,Sun::Reuse,Sun::Refresh}) for (unsigned flags=0;flags<8;++flags) {
        G::Layout layout{sun,bool(flags&4),bool(flags&2),bool(flags&1)};
        const auto& graph=cache.get(layout);
        assert(&graph==&cache.get(layout));
        std::vector<Step> order;
        bool ok=graph.run([&](Step step,const FramePlan::Pass& pass) {
            order.push_back(step);
            if (step!=Step::Raster) return true;
            auto reads=[&](G::Slot slot,unsigned version,bool sample) {
                for (auto r:pass.reads)
                    if (r.version.resource==slot && r.version.number==version &&
                        r.sampled==sample && r.loaded!=sample) return true;
                return false;
            };
            auto writes=[&](G::Slot slot) {
                for (auto w:pass.writes) if (w.resource==slot) return true;
                return false;
            };
            assert(reads(G::Mesh,1,true) && reads(G::Color,0,false) && writes(G::Color));
            assert(reads(G::Atlas,sun==Sun::Refresh,true)==(sun!=Sun::Off));
            assert(reads(G::Probe,0,true)==layout.probe);
            assert(reads(G::Depth,0,layout.water) && writes(G::Depth)!=layout.water);
            assert(writes(G::Material)==layout.masks && writes(G::Vehicle)==layout.masks);
            return true;
        });
        std::vector<Step> expected;
        if (sun==Sun::Refresh) expected.push_back(Step::Shadows);
        expected.push_back(Step::Prepare);
        expected.push_back(Step::Raster);
        assert(ok && order==expected);
        for (auto fail:expected) {
            size_t count=0;
            ok=graph.run([&](Step step,const FramePlan::Pass&){++count;return step!=fail;});
            assert(!ok && expected.at(count-1)==fail);
        }
    }
    using T=G::Transition;
    G::Targets<int> scene{1,2,0,0,true,false};
    auto water=scene;
    water.sampleDepth=true;
    auto masked=scene;
    masked.material=3;
    masked.vehicle=4;
    assert(scene.transition(scene,false,true)==T::Continue);
    assert(scene.transition(scene,true,true)==T::Restart);
    assert(scene.transition(water,false,true)==T::Resume);
    assert(water.transition(scene,false,true)==T::Resume);
    assert(scene.transition(masked,false,true)==T::Resume);
    assert(scene.transition(masked,false,false)==T::Restart);
    masked.depth=5;
    assert(scene.transition(masked,false,true)==T::Restart);
}

static void checkLiveFrame() {
    using namespace fo2render;
    using P=PostGraph;
    using D=PresentationGraph;
    using Op=FramePlan::Operation;
    LiveFrameGraph frame;
    auto hdr=frame.image(),depth=frame.image(),output=frame.image(),atlas=frame.image();
    auto cube=frame.image(FramePlan::Lifetime::History);
    frame.issue({"sun",Op::Render,false,{},{},{atlas}},[]{});
    frame.issue({"hdr",Op::Render,false,{atlas,cube},{depth},{hdr,depth}},[]{});
    frame.issue({"water-depth",Op::Render,false,{depth},{hdr},{hdr}},[]{});
    auto bind=[&](FramePlan::Id slot,const FramePlan::Resource&)->FramePlan::Id {
        if (slot==P::Scene) return hdr;
        if (slot==P::Depth) return depth;
        if (slot==P::Output) return output;
        return 0;
    };
    P post(false,true,P::Route::Spatial,false,P::Velocity::Objects);
    std::vector<std::string> executed;
    frame.execute(post,bind,[&](P::Step,const auto& pass){executed.push_back(pass.name);});
    assert(executed.size()==post.description().passes().size());
    assert(executed.front()=="camera-motion" && executed.back()=="SMAA neighbourhood blend");
    frame.issue({"hud",Op::Render,false,{},{output},{output}},[]{});
    auto& show=D::get(D::Route::Base,true,true);
    frame.execute(show,[&](FramePlan::Id slot,const FramePlan::Resource&)->FramePlan::Id {
        if (slot==D::Base) return output;
        if (slot==D::CubeHistory) return cube;
        return 0;
    },[&](D::Step,const auto& pass){executed.push_back(pass.name);});
    frame.verify();
    auto& plan=frame.description();
    auto has=[&](const char* from,const char* to,FramePlan::Hazard kind=FramePlan::Hazard::RAW) {
        for (auto e:plan.edges()) if (e.source!=FramePlan::external && e.hazard==kind &&
            plan.passes()[e.source].name==from && plan.passes()[e.destination].name==to) return true;
        return false;
    };
    assert(has("sun","hdr") && has("hdr","camera-motion") && has("water-depth","resolve"));
    assert(has("SMAA neighbourhood blend","hud") && has("hud","overlay"));
    assert(has("hdr","cube-face",FramePlan::Hazard::WAR));
    assert(has("overlay","screenshot") && has("overlay","display"));
    assert(executed.back()=="display");
    assert(FrameSchedule::build(plan).waves==frame.schedule().waves);
    bool rejected=false;
    try {
        LiveFrameGraph invalid;
        invalid.execute(show,[](auto,auto){return 0u;},[](auto,auto){assert(false);});
    } catch (const std::logic_error&) { rejected=true; }
    assert(rejected);
}

static void checkFrameStorage() {
    using namespace fo2render;
    using Op=FramePlan::Operation;
    using P=PostGraph;
    using D=PresentationGraph;
    LiveFrameGraph frame;
    auto hdr=frame.sharedImage(1),weights=frame.sharedImage(1),scratch=frame.sharedImage(1);
    auto reflection=frame.sharedImage(1),color=frame.image(),depth=frame.image();
    frame.issue({"seed",Op::Render,false,{color},{},{hdr}},[]{});
    frame.issue({"hdr",Op::Render,false,{},{hdr},{hdr}},[]{});
    frame.execute(P(false,true,P::Route::Spatial,false),[&](auto slot,auto) {
        return slot==P::Scene ? hdr : slot==P::Depth ? depth : slot==P::Output ? color :
               slot==P::WeightMap ? weights : 0u;
    },[](auto,auto&){});
    assert(frame.storageTransfers()==1);
    frame.issue({"copy",Op::Copy,false,{color},{},{scratch}},[]{});
    frame.issue({"lighting",Op::Render,false,{scratch,depth},{},{color}},[]{});
    frame.execute(D::get(D::Route::Reflections,true),[&](auto slot,auto) {
        return slot==D::Reflected ? reflection : slot==D::Depth ? depth : slot==D::View ? 0u : color;
    },[](auto,auto&){});
    assert(frame.storageTransfers()==3);
    frame.verify();
    // A previous owner may start again with a complete overwrite only.
    for (bool load:{false,true}) {
        auto stale=frame;
        try {
            if (load) stale.issue({"load",Op::Render,false,{},{hdr},{hdr}},[]{});
            else stale.issue({"sample",Op::Render,false,{weights}},[]{});
            assert(false);
        } catch (const std::logic_error&) {}
    }
    frame.issue({"clear",Op::Render,false,{},{},{hdr}},[]{});
    assert(frame.storageTransfers()==4);
    frame.verify();
    // Two independent writes in a single ready wave cannot share storage.
    LiveFrameGraph bad;
    auto a=bad.sharedImage(2),b=bad.sharedImage(2);
    try {
        bad.execute(P(false,true,P::Route::Spatial,false,P::Velocity::Camera),[&](auto slot,auto) {
            return slot==P::Motion ? a : slot==P::Highlights ? b : bad.image();
        },[](auto,auto&){assert(false);});
        assert(false);
    } catch (const std::logic_error&) {}
}

static void checkEffects() {
    using namespace fo2render;
    using E=EffectGraph;
    using S=E::Step;
    for (auto kind:{E::Kind::Transparent,E::Kind::Sprite,E::Kind::Water,E::Kind::Screen,E::Kind::Frontend})
        for (auto depth:{E::Depth::Off,E::Depth::Test,E::Depth::Write}) {
            const auto& graph=E::get(kind,depth);
            bool prepared=false,bound=false,program=false,drawn=false;
            bool ok=graph.run([&](S step,const FramePlan::Pass& pass) {
                if (step==S::PrepareSprite) prepared=true;
                if (step==S::Geometry) {
                    assert(prepared==(kind==E::Kind::Sprite));
                    assert(pass.reads.front().version.resource==(prepared ? E::SpriteStream : E::Source));
                    bound=true;
                }
                if (step==S::Program) {
                    if (kind==E::Kind::Frontend) assert(bound);
                    program=true;
                }
                if (step==S::Raster) {
                    assert(program && bound && !drawn);
                    assert(pass.reads.front().loaded && pass.reads.front().version.resource==E::Color);
                    const bool pool=kind==E::Kind::Water;
                    assert(pass.reads.size()==(depth==E::Depth::Off ? 3 : 4)+(pool ? 4 : 0));
                    unsigned images=0;
                    for (auto read:pass.reads) if (read.version.resource>=E::WaveA) {
                        assert(read.sampled && !read.loaded && read.version.number==0);
                        images|=1u<<(read.version.resource-E::WaveA);
                    }
                    assert(images==(pool ? 15u : 0u));
                    assert(pass.writes.size()==(depth==E::Depth::Write ? 2 : 1));
                    drawn=true;
                }
                return true;
            });
            assert(ok && drawn);
            ok=graph.run([](S step,const auto&){assert(step!=S::Raster); return step!=S::Geometry;});
            assert(!ok);
        }
    using H=HudBoundaryGraph;
    for (bool atmosphere:{false,true}) for (bool capture:{false,true}) {
        std::vector<H::Step> expected,actual;
        if (atmosphere) expected={H::Step::CopyScene,H::Step::Atmosphere};
        if (capture) {
            expected.push_back(H::Step::SelectDepth);
            expected.push_back(H::Step::Snapshot);
        }
        H::get(atmosphere,capture).run([&](H::Step step,const FramePlan::Pass& pass) {
            actual.push_back(step);
            if (step==H::Step::Snapshot) {
                assert(pass.reads.front().version.resource==H::Color);
                assert(pass.reads.front().version.number==unsigned(atmosphere));
                assert(pass.writes.front().resource==H::Scene);
            }
        });
        assert(actual==expected);
    }
    using W=WaterCaptureGraph;
    for (bool fresh:{false,true}) for (bool legacy:{false,true}) for (bool pool:{false,true}) {
        std::vector<W::Step> steps;
        W::get(fresh,legacy,pool).run([&](W::Step step,const FramePlan::Pass& pass) {
            steps.push_back(step);
            if (step==W::Step::Surface) {
                assert(pass.writes.size()==(legacy ? 3 : 2));
                unsigned waves=0;
                for (auto read:pass.reads) {
                    if (read.sampled) {
                        assert(!read.loaded && read.version.number==0);
                        assert(read.version.resource==W::WaveA || read.version.resource==W::WaveB);
                        waves|=1u<<(read.version.resource-W::WaveA);
                    } else assert(read.loaded && read.version.number==unsigned(fresh));
                }
                assert(waves==(pool ? 3u : 0u));
            }
        });
        assert(steps.size()==(fresh ? 4 : 2));
        if (fresh) assert(steps[0]==W::Step::Clear && steps[1]==W::Step::CopyDepth);
        assert(steps[steps.size()-2]==W::Step::Surface && steps.back()==W::Step::CopyColor);
    }
    using D=PresentationGraph;
    for (auto water:{D::Water::Surface,D::Water::Replacement}) {
        const auto& graph=D::get(D::Route::Reflections,true,true,water);
        graph.run([&](D::Step step,const FramePlan::Pass& pass) {
            if (step==D::Step::Trace) assert(pass.reads.size()==4);
            if (step==D::Step::Composite) assert(pass.reads.size()==(water==D::Water::Surface ? 7 : 8));
        });
    }
}

static void checkPlacement() {
    using namespace fo2render;
    using G=PostGraph;
    for (auto v:{G::Velocity::None,G::Velocity::Camera,G::Velocity::Objects}) {
        G graph(true,true,G::Route::Spatial,false,v);
        auto images=graph.transientImages();
        auto shared=images.place({{G::Highlights,33,16},{G::Scratch,32,16},{G::EdgeMap,128,64}});
        assert(shared.separate==193 && shared.bytes==128);
        assert(shared.offsets.at(G::EdgeMap)==0);
        assert(shared.offsets.at(G::Highlights)==0 && shared.offsets.at(G::Scratch)==48);
        // Resolve reads the final version of Highlights while writing Resolved.
        auto overlap=images.place({{G::Highlights,64,16},{G::Resolved,128,64}});
        assert(overlap.bytes==192);
        for (auto id:{G::HistoryIn,G::ExposureOut,G::Depth,G::Output,G::Scaled}) {
            try { images.place({{id,8,1}}); assert(false); }
            catch (const std::invalid_argument&) {}
        }
        try { images.place({{G::Highlights,8,1},{G::Highlights,8,1}}); assert(false); }
        catch (const std::invalid_argument&) {}
        try { images.place({{G::Scratch,SIZE_MAX,1},{G::Highlights,1,1}}); assert(false); }
        catch (const std::overflow_error&) {}
    }
    FramePlan plan;
    using L=FramePlan::Lifetime;
    using K=FramePlan::Kind;
    using O=FramePlan::Operation;
    auto a=plan.resource(K::Image,L::Transient),b=plan.resource(K::Image,L::Transient);
    auto c=plan.resource(K::Image,L::Transient),d=plan.resource(K::Buffer,L::Transient);
    plan.append({"a",O::Render,false,{},{},{a}});
    plan.append({"b",O::Render,false,{},{},{b,d}});
    plan.append({"c",O::Render,false,{b},{},{c}});
    plan.append({"load",O::Render,false,{c},{a},{a}});
    TransientImages images(plan,FrameSchedule::build(plan));
    auto all=images.place({{a,8,1},{b,8,1},{c,8,1}});
    assert(all.bytes==24); // a and b start in one wave, a stays live until load.
    try { images.place({{d,8,1}}); assert(false); }
    catch (const std::invalid_argument&) {}
}

static void checkDispatch() {
    using namespace fo2render;
    using Op=FramePlan::Operation;
    using Life=FramePlan::Lifetime;
    LiveFrameGraph graph;
    auto color=graph.image(Life::Transient),texture=graph.image(Life::Transient);
    FramePlan::Description pass{"geometry",Op::Render,false,{},{},{color}};
    auto rejected=[](auto run) {
        try { run();assert(false); } catch (const std::logic_error&) {}
    };
    rejected([&]{graph.endRender([]{assert(false);});});
    assert(!graph.beginRender(pass,[]{return false;}));
    assert(graph.description().passes().empty());
    rejected([&]{graph.beginRender({"invalid",Op::Render,false,{},{color},{color}},[]{assert(false);return true;});});
    assert(graph.beginRender(pass,[]{return true;}));
    rejected([&]{graph.verify();});
    rejected([&]{graph.beginRender(pass,[]{assert(false);return true;});});
    rejected([&]{graph.issue({"wait",Op::Wait},[]{assert(false);});});
    rejected([&]{graph.issue({"upload",Op::Upload,false,{},{},{color}},[]{assert(false);});});
    bool ready=false,closed=false;
    graph.deferTexture(texture,[&]{ready=true;});
    graph.renderInputs().push_back(texture);
    graph.endRender([&]{assert(ready);closed=true;});
    graph.issue({"read",Op::Readback,false,{color}},[&]{assert(closed);});
    using D=PresentationGraph;
    graph.execute(D::get(D::Route::Base,false),[&](auto,auto){return color;},
        [&](auto,const auto&) {
            assert(graph.inPresentation());
            rejected([&]{graph.issue({"extra",Op::Submit},[]{assert(false);});});
        });
    assert(!graph.inPresentation() && graph.streamedPasses()==1 && graph.directPasses()==1);
    assert(graph.segmentPasses()==2 && graph.completedUploads()==1);
    graph.verify();

    LiveFrameGraph lazy;
    unsigned encoded=0;
    lazy.execute(D::get(D::Route::Base,false),[&](auto,auto) {
        auto slot=lazy.image(Life::Transient);
        lazy.issue({"texture-upload",Op::Upload,false,{},{},{slot}},[&]{++encoded;});
        return slot;
    },[&](D::Step step,const auto&) {
        assert(encoded==(step==D::Step::Overlay ? 1u : 2u));
        ++encoded;
    });
    assert(encoded==3 && lazy.directPasses()==1 && lazy.segmentPasses()==2);
    lazy.verify();
}

static void checkWholeFrame() {
    using namespace fo2render;
    using P=PostGraph;
    using Op=FramePlan::Operation;
    using Life=FramePlan::Lifetime;
    LiveFrameGraph frame;
    auto color=frame.image(Life::Transient),depth=frame.image(),output=frame.image();
    bool ready=false;
    frame.deferTexture(color,[&]{assert(!ready);ready=true;});
    frame.issue({"depth clear",Op::Render,false,{},{},{depth}},[]{});
    frame.issue({"depth draw",Op::Render,false,{},{depth},{depth}},[]{});
    assert(!ready);
    try { frame.deferTexture(color,[]{}); assert(false); }
    catch (const std::invalid_argument&) {}
    // Local scheduling ties camera motion and highlights. In the complete
    // graph the depth chain is longer, so bloom can begin first.
    P post(false,true,P::Route::Spatial,false,P::Velocity::Camera);
    std::vector<P::Step> steps;
    frame.execute(post,[&](auto slot,auto) {
        return slot==P::Scene ? color : slot==P::Depth ? depth : slot==P::Output ? output : 0u;
    },[&](P::Step step,const auto&) {assert(ready);steps.push_back(step);});
    assert(steps.front()==P::Step::Extract && frame.completedUploads()==1);
    assert(frame.schedule().waves.front().size()==2);
    frame.verify();

    LiveFrameGraph heap;
    auto a=heap.sharedImage(1),b=heap.sharedImage(1),other=heap.image();
    heap.issue({"init",Op::Render,false,{},{},{a}},[]{});
    heap.issue({"dependency",Op::Render,false,{a},{},{other}},[]{});
    heap.issue({"long reader",Op::Render,false,{a,other}},[]{});
    heap.issue({"short reader",Op::Render,false,{a}},[]{});
    heap.issue({"reuse",Op::Render,false,{},{},{b}},[]{});
    assert(heap.schedule().waves.size()==4 && heap.schedule().waves.back().front()==4);
    heap.verify();

    for (auto op:{Op::Wait,Op::Submit,Op::Readback,Op::Present,Op::Render}) {
        LiveFrameGraph queue;
        auto texture=queue.image(Life::Transient);
        unsigned runs=0;
        queue.deferTexture(texture,[&]{++runs;});
        FramePlan::Description stop{"stop",op};
        if (op==Op::Render) stop.samples.push_back(texture);
        queue.issue(stop,[]{});
        assert(runs==1);
        queue.flushUploads();
        assert(runs==1);
        queue.verify();
    }
}

static void checkUploads() {
    using namespace fo2render;
    using Op=FramePlan::Operation;
    LiveFrameGraph graph;
    FrameUploads uploads;
    uploads.checkout(1);
    uploads.append(1,0,64,512);
    uploads.append(1,256,64,512);
    const auto first=uploads.bind(graph,1,16,48);
    assert(first==uploads.bind(graph,1,0));
    try { uploads.bind(graph,1,63,2); assert(false); }
    catch (const std::out_of_range&) {}
    uploads.copied(2);
    const auto resident=uploads.bind(graph,2,0);
    const auto imported=uploads.bind(graph,3,0);
    FramePlan::Description draw{"draw"};
    uploads.publish(graph,draw.samples);
    assert(draw.samples.size()==3);
    graph.issue(draw,[]{});
    assert(graph.description().passes()[0].writes.size()==2);
    assert(graph.description().resources()[imported-1].lifetime==FramePlan::Lifetime::Imported);

    const auto second=uploads.bind(graph,1,256,64);
    assert(second!=first && first==uploads.bind(graph,1,12));
    assert(resident==uploads.bind(graph,2,4));
    FramePlan::Description replay{"replay"};
    uploads.publish(graph,replay.samples);
    graph.issue(replay,[]{});
    assert(graph.description().passes()[2].writes.size()==1);
    graph.issue({"wait",Op::Wait},[]{});
    uploads.checkout(1);
    uploads.append(1,0,32,512);
    assert(first!=uploads.bind(graph,1,0));
    uploads.copied(2);
    assert(resident!=uploads.bind(graph,2,0));
    FramePlan::Description next{"next"};
    uploads.publish(graph,next.samples);
    graph.issue(next,[]{});

    auto texture=graph.image(FramePlan::Lifetime::Transient),target=graph.image();
    graph.issue({"texture-upload",Op::Upload,false,{},{},{texture}},[]{});
    graph.issue({"surface-copy",Op::Render,false,{texture},{target},{target}},[]{});
    graph.issue({"readback",Op::Readback,false,{target}},[]{});
    graph.verify();
    const auto& passes=graph.description().passes();
    assert(passes.back().sideEffect && passes.back().reads.front().version.number==1);
    assert(passes[passes.size()-2].reads.front().version.number==1);
}

int main() {
    checkDispatch();
    checkWholeFrame();
    checkUploads();
    checkFrameStorage();
    checkEffects();
    checkPlacement();
    checkLiveFrame();
    checkGeometry();
    using namespace fo2render;
    using G=PostGraph;
    using R=G::Route;
    using S=G::Step;
    PostGraphCache cache;
    for (auto route:{R::Direct,R::Spatial,R::Temporal,R::Scale,R::Restore}) {
        for (int flags=0;flags<8;++flags) {
            bool meter=flags&1,bloom=flags&2,masks=flags&4;
            const auto& graph=cache.get(meter,bloom,route,masks);
            std::vector<S> expected,actual;
            if (meter) expected.push_back(S::Meter);
            if (bloom) expected.insert(expected.end(),{S::Extract,S::BlurX,S::BlurY});
            expected.push_back(S::Resolve);
            if (route==R::Spatial) expected.insert(expected.end(),{S::Edges,S::Weights,S::Blend});
            if (route==R::Temporal) expected.push_back(S::Temporal);
            if (route==R::Scale) expected.push_back(S::Scale);
            if (route==R::Scale || route==R::Restore) expected.push_back(S::Restore);
            graph.run([&](S step,const FramePlan::Pass& pass) {
                actual.push_back(step);
                auto reads=[&](G::Slot slot,unsigned version,bool load=false) {
                    for (auto r:pass.reads)
                        if (r.version.resource==slot && r.version.number==version &&
                            r.loaded==load && r.sampled!=load) return true;
                    return false;
                };
                if (step==S::Resolve) {
                    assert(reads(G::Scene,0) && reads(G::Depth,0));
                    assert(reads(G::ExposureOut,1)==meter);
                    assert(reads(G::Highlights,2)==bloom);
                    assert(reads(G::Output,0,true)==(route==R::Direct));
                }
                if (step==S::Meter || step==S::Temporal) assert(pass.sideEffect);
                if (step==S::Blend) assert(reads(G::Resolved,1) && reads(G::WeightMap,1));
                if (step==S::Temporal) assert(reads(G::HistoryIn,0) && reads(G::Motion,0));
                if (step==S::Scale) assert(pass.operation==FramePlan::Operation::Compute);
                if (step==S::Restore) {
                    assert(reads(route==R::Scale ? G::Scaled : G::Resolved,1));
                    assert(reads(G::Vehicle,0)==masks && reads(G::Material,0)==masks);
                    assert(pass.writes.size()==(masks ? 4 : 2));
                }
                if (step==expected.back()) assert(pass.writes.front().resource==G::Output);
            });
            assert(actual==expected);
            assert(&graph==&cache.get(meter,bloom,route,masks));
        }
    }
    for (bool gather:{false,true}) for (bool render:{false,true}) {
        int calls=0;
        bool ok=ShadowGraph::run([&]{++calls;return gather;},[&]{assert(calls==1);++calls;return render;});
        assert(ok==(gather && render) && calls==(gather ? 2 : 1));
    }
    using V=G::Velocity;
    for (auto mode:{V::Camera,V::Objects}) {
        for (auto route:{R::Temporal,R::Scale,R::Preview,R::MotionOnly}) {
            unsigned version=0;
            bool consumed=false;
            cache.get(false,false,route,false,mode).run([&](S step,const FramePlan::Pass& pass) {
                for (auto read:pass.reads) if (read.version.resource==G::Motion) {
                    assert(version && read.version.number==version);
                    if (step==S::ObjectMotion) assert(read.loaded && version==1);
                    else {
                        assert(read.sampled && (step==S::Temporal || step==S::Scale || step==S::Preview));
                        consumed=true;
                    }
                }
                for (auto write:pass.writes) if (write.resource==G::Motion) {
                    assert(step==(version ? S::ObjectMotion : S::CameraMotion));
                    ++version;
                    assert(write.number==version);
                }
            });
            assert(version==(mode==V::Camera ? 1u : 2u));
            assert(consumed==(route!=R::MotionOnly));
        }
    }
    using Display=PresentationGraph;
    using Route=Display::Route;
    using Step=Display::Step;
    for (auto route:{Route::Base,Route::Debug,Route::Reflections}) {
        for (bool capture:{false,true}) for (bool cube:{false,true}) {
            const auto& graph=Display::get(route,capture,cube);
            assert(&graph==&Display::get(route,capture,cube));
            std::vector<Step> order,expected;
            if (route==Route::Debug) expected.push_back(Step::Debug);
            if (route==Route::Reflections) expected.insert(expected.end(),{Step::Trace,Step::Composite});
            expected.push_back(Step::Overlay);
            if (capture) expected.push_back(Step::Capture);
            if (cube) expected.push_back(Step::CubeFace);
            expected.push_back(Step::Present);
            const auto selected=route==Route::Base ? Display::Base : Display::View;
            const auto version=route==Route::Base ? 1u : 2u;
            graph.run([&](Step step,const FramePlan::Pass& pass) {
                order.push_back(step);
                if (step==Step::Composite) {
                    assert(pass.reads.size()==4 && pass.reads.back().version.resource==Display::Reflected);
                    assert(pass.reads.back().version.number==1);
                    assert(pass.writes.front().resource==Display::View);
                }
                if (step==Step::CubeFace) {
                    assert(pass.sideEffect && pass.writes.size()==2);
                    assert(pass.writes.front().resource==Display::CubeHistory);
                    assert(pass.writes.back().resource==Display::CubeDepth);
                }
                if (step==Step::Overlay) {
                    assert(pass.reads.front().loaded && pass.reads.front().version.resource==selected);
                    assert(pass.writes.front().resource==selected && pass.writes.front().number==version);
                }
                if (step==Step::Capture || step==Step::Present) {
                    assert(pass.sideEffect && pass.reads.size()==1 && pass.writes.empty());
                    assert(pass.reads.front().version.resource==selected && pass.reads.front().version.number==version);
                    assert(pass.operation==(step==Step::Capture ? FramePlan::Operation::Readback : FramePlan::Operation::Present));
                }
            });
            assert(order==expected);
        }
    }
}
