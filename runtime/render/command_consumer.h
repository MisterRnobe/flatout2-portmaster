#pragma once
#include "command_queue.h"
#include "group_packet.h"
#include "dxt_shadow.h"
#include "../scene/post_gate.h"
#include "../scene/submission.h"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace fo2render::fifo {
struct SceneGroup {
    fo2scene::Submission submission;
    fo2scene::PostGate* post;
    fo2render::RasterPassRef pass;
    mutable bool firstSeed=false; // consumer writes, audit reads after Present
};

// A decoder may borrow the level until finish(). The render thread takes
// queued jobs itself and waits only when another thread has started one.
struct DecodeJob {
    uint32_t mode,width,height;const uint8_t* raw;size_t size;  // raw: the level's bytes in the frame arena
    std::vector<uint8_t> pixels;   // RGBA8
    fo2render::PixelTarget target;
    bool done=false;bool started=false;  // under DecodePool::mutex
    // Keep the original blocks alive independently of the source handle.
    std::shared_ptr<CompressedTexture> shadow;
    bool submitted=false;
    std::exception_ptr error;
};
class DecodePool {
    std::mutex mutex;std::condition_variable workAvailable,jobFinished;
    std::deque<DecodeJob*> queued;std::vector<std::thread> workers;
    bool stopping=false;
    static void decode(DecodeJob&);
    void work();
public:
    ~DecodePool() { stop(); }
    void stop();
    bool idle();
    bool enabled();
    void submit(DecodeJob*);
    void finish(DecodeJob*);
};

struct BlockUpload {
    std::shared_ptr<fo2render::PixelStorage> target;
    std::shared_ptr<CompressedTexture> shadow;
    std::vector<std::vector<uint8_t>> levels,astc;
};

// The producer allocates the ring and keeps command payloads alive until
// retirement. Only the consumer executes packets and publishes completion.
struct Consumer {
    const uint32_t queueSize;
    const bool auditPasses;
    Consumer(uint32_t capacity,bool audit) : queueSize(capacity),auditPasses(audit) {}
    Cmd* queue=nullptr;
    std::atomic<uint32_t> head{0},tail{0};
    std::atomic<bool> running{false},sleeping{false};
    std::mutex wakeMutex;std::condition_variable wakeCv;     // producer -> render thread
    std::mutex doneMutex;std::condition_variable doneCv;     // render thread -> producer (sync results, Present)
    std::atomic<uint64_t> presentsDone{0};
    DecodePool decodePool;
    void run(void (*onFailure)(const char*));
    void exec(const Cmd&,const fo2scene::PreparedGeometry* prepared=nullptr);
private:
    MaterialChecks materialChecks{};
    unsigned meshChecks=0;
    void finishPresent();
};
}
