#if defined(FO2_IOS) && !defined(FO2_NO_CAR_PROBE)
void queueCarProbeCamera(const fo2render::CarProbeCamera& camera) {
    if (!rt::enabled) {
        fo2render::setCarProbeCamera(camera);
        return;
    }
    rt::Cmd command{};
    command.op = rt::OpCarProbeCamera;
    command.p0 = rt::copyData(&camera, sizeof(camera));
    rt::push(command);
}
#endif
extern "C" int fo2_skip_guest_post() {
    static const bool enabled=fo2scene::directLDR() || fo2scene::postEnabled(std::getenv("FO2_SCENE_DIRECT_POST"),
        std::getenv("FO2_SCENE_HDR"),std::getenv("FO2_SCENE_UNIFIED"),std::getenv("FO2_SCENE_SHADOWS"));
    if (!enabled || !rt::enabled || !fo2scene::live() ||
        rt::recordingBlock || fo2scene::unavailable.load()) return 0;
    const bool bypass=rt::postGates[rt::arenaIndex].claim(!rt::postFailed);
    if (fo2scene::coverage::enabled()) {
        static unsigned attempts=0,skipped=0;
        skipped+=bypass;
        if (++attempts==120) {
            std::fprintf(stderr,"[FO2 POST] calls=%u bypassed=%u retained=%u\n",attempts,skipped,attempts-skipped);
            attempts=skipped=0;
        }
    }
    return bypass;
}

bool fo2QueueScene(fo2scene::Packet&& packet) {
    if (!rt::enabled || !rt::commandContext ||
        fo2scene::unavailable.load() || packet.items.empty()) return false;
    if (!hostSession.context && rt::deviceHandleEpoch!=handlesRetiredEpoch.load(std::memory_order_acquire)) {
        auto device=rt::cachedObject(rt::deviceHandle);
        if (!device || device->kind!=Kind::Device || device->context!=rt::commandContext || device->serial!=rt::deviceSerial) return false;
    }
    auto submission=fo2scene::Submission::resolve(std::move(packet),fo2scene::resources);
    if (!submission) return false;
    auto pass=rt::captureMeshPass();
    if (!pass) return false;
    auto& groups=rt::sceneGroups[rt::arenaIndex];
    // Race capture can submit the entire first frame between two host
    // input polls. Publish visibility before the first scene packet so
    // the producer and consumer agree on the native post pass.
    auto& gate=rt::postGates[rt::arenaIndex];
    if (groups.empty()) {
        gate.raceVisible=fo2RaceSceneVisible();
        fo2render::publishRaceVisibility(gate.raceVisible);
    }
    submission->raceVisible=gate.raceVisible;
    if (submission->images.base && submission->lighting.valid) gate.scheduled=true;
#ifdef FO2_GLES2
    if (fo2host::repeat::enabled()) {
        auto& profile=fo2host::repeat::game();
        ++profile.packets;
        profile.items+=submission->items.size();
    }
#endif
    groups.push_back({std::move(*submission),&gate,std::move(pass)});
    rt::Cmd command{};
    command.op=rt::OpScene;
    command.detail=rt::MeshScene;
    command.context=rt::commandContext;
    command.p0=&groups.back();
    rt::push(command);
    return true;
}
