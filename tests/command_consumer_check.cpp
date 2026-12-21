#include "../runtime/render/ray_only_scope.h"
#include "../runtime/render/command_consumer.h"
#include "../runtime/render/group_execution.h"
#include <cassert>
#include <chrono>
#include <stdexcept>
#include <string>

using namespace fo2render;
using namespace fo2render::fifo;

// A CPU backend observes only native packets. No resource registry or window.
extern "C" void nfsWaitAdd(int,uint64_t) {}
static int phase=0;
void backendMaterialPass(CommandContext*,MaterialRun run) {
    assert(phase==0 && RayOnlyScope::active()==2 && run.count==1 && run.fields->value==19);
    ++phase;
}
void backendApplyState(CommandContext*,const StateUpdate& update) {
    assert(phase==1 && RayOnlyScope::active()==2 && update.value==23);
    ++phase;
}
void backendStateBlock(CommandContext*,StateSnapshot* snapshot,BlockAction action,StateScope scope) {
    assert(phase==2 && snapshot && action==BlockAction::Apply && scope==StateScope::Pixel);
    ++phase;
}
void backendClear(CommandContext*,const ClearRegion&,const Scissor*) { std::abort(); }
void backendSubmit(CommandContext*,const DrawPacket&,const void*,const void*,const MaterialSampling*) { std::abort(); }
bool backendTransfer(const SurfaceTransfer&,BackendSurface*,BackendSurface*) { std::abort(); }
bool backendCopyTexture(const BackendTexture*,BackendTexture*) { std::abort(); }
bool fo2DrawScene(CommandContext*,const ScenePacket&) { std::abort(); }
ResolvedObject backendResolveSingle(CommandContext*,const GroupPacket&) { std::abort(); }
MaterialDefaults backendMaterialDefaults(CommandContext*) { std::abort(); }
GroupState fo2render::bindGroupResources(CommandContext*,const ObjectMaterial&,const ObjectGeometry&) { std::abort(); }

struct Context : CommandContext {
    void presentQueuedFrame() override {
        assert(phase==4 && !RayOnlyScope::active());
        ++phase;
        throw std::runtime_error("surface lost");
    }
};

struct ImageTarget : PixelStorage {
    unsigned& uploads;
    explicit ImageTarget(unsigned& count) : uploads(count) {}
    bool uploadLevel(uint32_t,uint32_t,const PixelUpload&) override { std::abort(); }
    bool readLevel(uint32_t,uint32_t,void*,size_t,uint32_t) override { std::abort(); }
    bool uploadRGBA(uint32_t level,uint32_t width,uint32_t height,
                    const uint8_t* pixels,size_t bytes) override {
        assert(level==0 && width==4 && height==4 && bytes==64);
        assert(pixels[0]==255 && pixels[1]==0 && pixels[2]==0 && pixels[3]==255);
        ++uploads;
        return true;
    }
};

static void checkUpload(Consumer& consumer,bool threaded) {
    // Drop the producer's references before dispatch. The packet must keep
    // both the source shadow and the destination alive through decoding.
    const uint8_t red[8]={0,248,0,0,0,0,0,0};
    unsigned uploads=0;
    auto job=std::make_unique<DecodeJob>();
    job->mode=1;
    job->width=job->height=4;
    job->raw=red;
    job->size=sizeof red;
    job->shadow=std::make_shared<CompressedTexture>(0x31545844,4,4,1,1);
    job->target.storage=std::make_shared<ImageTarget>(uploads);
    std::weak_ptr<PixelStorage> target=job->target.storage;
    std::weak_ptr<CompressedTexture> shadow=job->shadow;
    job->submitted=threaded && consumer.decodePool.enabled();
    if (job->submitted) consumer.decodePool.submit(job.get());
    Cmd upload{};
    upload.op=OpTexUpload;
    upload.obj2=job.release();
    consumer.exec(upload);
    assert(uploads==1 && target.expired() && shadow.expired());
}

#ifdef FO2_TEST_PRODUCER
void checkProducer();
#endif
int main() {
#ifdef FO2_TEST_PRODUCER
    checkProducer();
#endif
    Context context;
    StateSnapshot snapshot;
    Consumer consumer(8,false);
    checkUpload(consumer,false);
    checkUpload(consumer,true);
    consumer.decodePool.stop();
    assert(consumer.decodePool.idle());
    Cmd ring[8]{};
    consumer.queue=ring;
    // Start near the end of the ring to cross the wrap after the state block.
    consumer.tail=6;
    StateUpdate material{StateField::Raster,0,0,19};
    auto& update=ring[6];
    update.op=OpStateUpdate;
    update.context=&context;
    update.material=&material;
    update.materialCount=1;
    update.rayOnly=2;
    update.store(StateUpdate{StateField::Raster,0,0,23});
    auto& block=ring[7];
    block.op=OpStateBlock;
    block.context=&context;
    block.snapshot=&snapshot;
    block.detail=uint16_t(BlockAction::Apply);
    block.a[0]=uint32_t(StateScope::Pixel);
    ring[0].op=OpRelease;
    ring[0].obj=&snapshot;
    ring[0].retire=[](void* value) {
        assert(value && phase==3 && !RayOnlyScope::active());
        ++phase;
    };
    ring[1].op=OpPresent;
    ring[1].context=&context;
    SyncSlot query;
    query.fn=[] {
        assert(phase==6);
        ++phase;
        throw std::logic_error("query failed");
    };
    ring[2].op=OpFunction;
    ring[2].sync=&query;
    consumer.head=11;
    consumer.running=true;
    std::thread worker([&] {
        consumer.run([](const char* message) {
            assert(std::string(message)=="surface lost" && phase==5);
            ++phase;
        });
    });
    {
        std::unique_lock<std::mutex> lock(consumer.doneMutex);
        const bool done=consumer.doneCv.wait_for(lock,std::chrono::seconds(5),[&] {
            return query.done.load(std::memory_order_acquire);
        });
        assert(done && phase==7 && query.error && consumer.presentsDone==1);
    }
    consumer.running=false;
    consumer.wakeCv.notify_one();
    worker.join();
    assert(consumer.tail==11);
    try {
        std::rethrow_exception(query.error);
    } catch (const std::logic_error& error) {
        assert(std::string(error.what())=="query failed");
        return 0;
    }
    return 1;
}
