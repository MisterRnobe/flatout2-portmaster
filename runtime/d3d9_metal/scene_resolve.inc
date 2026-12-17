// Included in Renderer::Impl. A layer spans consecutive native draws sharing
// the same output and projection. Zero alpha preserves earlier guest draws.
uint64_t hdrResolves=0;
id<MTLTexture> hdrLayer=nil, hdrOutput=nil;
id<MTLRenderPipelineState> hdrPipeline=nil;
MTLPixelFormat hdrFormat=MTLPixelFormatInvalid;
fo2scene::Matrix hdrProjection{};

bool prepareLayer(id<MTLTexture> output,id<MTLTexture> depth,const fo2scene::Matrix& projection) {
    if (hdrOutput && (hdrOutput!=output || passDepth!=sceneDepth(depth) || hdrProjection!=projection))
        endPass();
    if (!hdrPipeline || hdrFormat!=output.pixelFormat) {
        auto desc=[MTLRenderPipelineDescriptor new];
        desc.vertexFunction=[nativeLibrary newFunctionWithName:@"resolveVS"];
        desc.fragmentFunction=[nativeLibrary newFunctionWithName:@"resolveFS"];
        desc.colorAttachments[0].pixelFormat=output.pixelFormat;
        NSError* err=nil;
        hdrPipeline=[device newRenderPipelineStateWithDescriptor:desc error:&err];
        if (!hdrPipeline) {
            NSLog(@"Scene resolve unavailable: %@",err);
            return false;
        }
        hdrFormat=output.pixelFormat;
    }
    if (fxActive) return true;
    if (!hdrLayer || hdrLayer.width!=output.width || hdrLayer.height!=output.height) {
        auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
                      width:output.width height:output.height mipmapped:NO];
        desc.storageMode=MTLStorageModePrivate;
        desc.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
        meterTime={};
        discardFrameStorage();
        hdrLayer=output.width==width && output.height==height ? frameTexture(desc,"hdr",true) : nil;
        if (!hdrLayer) hdrLayer=[device newTextureWithDescriptor:desc];
        hdrLayer.label=@"Native linear scene";
    }
    hdrProjection=projection;
    return hdrLayer!=nil;
}

PostGraphCache postGraphs;
void resolveLayer() {
    const bool show=motionActive && motionMode()==2;
    const bool temporal=temporalActive && motionActive;
    const auto motion=planMotion();
    const bool hasMotion=motionDone || motion!=PostGraph::Velocity::None;
    temporalActive=false;
    const bool preview=show && hasMotion;
    const bool taa=temporal && hasMotion;
    static const float overrideExposure=[] {
        auto s=std::getenv("FO2_SCENE_EXPOSURE");
        float value=s ? std::strtof(s,nullptr) : 0;
        return value>=.05f && value<=8.f ? value : 0.f;
    }();
    const float exposure=overrideExposure>0 ? overrideExposure : (unifiedActive ? 1.12f : .78f);
    static const bool ao=[] {
        auto s=std::getenv("FO2_SCENE_AO");
        return !s || std::strcmp(s,"0");
    }();
    static const bool bounce=[] {
        auto s=std::getenv("FO2_SCENE_BOUNCE");
        return s ? !std::strcmp(s,"1") : ao;
    }();
    static const bool adapt=[] {
        auto s=std::getenv("FO2_SCENE_AUTO_EXPOSURE");
        return !s || std::strcmp(s,"0");
    }();
    static const bool bloom=[] {
        auto s=std::getenv("FO2_SCENE_BLOOM");
        return !s || std::strcmp(s,"0");
    }();
    const bool grade=!preview && unifiedActive && atmosphereDepth==passDepth && atmosphereDepth && !atmosphereDone;
    static const bool enabled=[] {
        auto flag=std::getenv("FO2_SCENE_SMAA");
        return !flag || std::strcmp(flag,"0");
    }();
    bool aa=!preview && !fxActive && !taa && enabled && unifiedActive && !aaDone && prepareAA(hdrOutput);
    const bool metered=grade && adapt && !overrideExposure && prepareMeter();
    bool glow=grade && bloom && prepareBloom();
    using R=PostGraph::Route;
    using P=PostGraph::Step;
    auto selectGraph=[&]() -> const PostGraph& {
        const auto route=preview ? R::Preview : fxActive ? (hasMotion ? R::Scale : R::Restore) :
                         taa ? R::Temporal : aa ? R::Spatial : R::Direct;
        return postGraphs.get(metered,glow,route,fxActive && fxFullMaterial && fxFullVehicle,motion);
    };
    const auto& requested=selectGraph();
    preparePostImages(requested,glow ? hdrLayer : nil,aa ? hdrOutput : nil,reusePostImages);
    const bool missing=(glow && (!highlights || !blurTemp)) || (aa && !aaEdges);
    if (missing) {
        if (!highlights || !blurTemp) glow=false;
        if (!aaEdges) aa=false;
    }
    const auto& graph=missing ? selectGraph() : requested;
    auto target=fxActive ? fxInput : taa ? temporalInput : aa ? aaInput : hdrOutput;

    // Freeze the slot mapping before exposure and temporal history rotate.
    PassInventory::PostImages slots{};
    slots[PostGraph::Scene]=hdrLayer;
    slots[PostGraph::Depth]=passDepth;
    slots[PostGraph::Output]=hdrOutput;
    slots[PostGraph::Motion]=velocity;
    slots[PostGraph::ExposureIn]=exposureHistory;
    slots[PostGraph::ExposureOut]=exposureNext;
    slots[PostGraph::Highlights]=highlights;
    slots[PostGraph::Scratch]=blurTemp;
    slots[PostGraph::Resolved]=target;
    slots[PostGraph::EdgeMap]=aaEdges;
    slots[PostGraph::WeightMap]=aaWeights;
    slots[PostGraph::HistoryIn]=temporalRead;
    slots[PostGraph::HistoryOut]=temporalWrite;
    slots[PostGraph::Scaled]=fxOutput;
    slots[PostGraph::FullDepth]=fxFullDepth;
    slots[PostGraph::Material]=fxMaterial;
    slots[PostGraph::Vehicle]=fxVehicle;
    slots[PostGraph::FullMaterial]=fxFullMaterial;
    slots[PostGraph::FullVehicle]=fxFullVehicle;
    auto encodeResolve=[&] {
        if (grade) {
            atmosphereDone=true;
            atmosphereDepth=nil;
            ++atmospherePasses;
        }
        auto p=[MTLRenderPassDescriptor renderPassDescriptor];
        p.colorAttachments[0].texture=target;
        p.colorAttachments[0].loadAction=(fxActive || aa || taa) ? MTLLoadActionDontCare : MTLLoadActionLoad;
        p.colorAttachments[0].storeAction=MTLStoreActionStore;
        if (inventory.enabled) {
            if (fxActive || taa || aa) inventory.key(target,PassInventory::Life::Transient);
            inventory.declare("resolve",{hdrLayer,passDepth,metered ? exposureHistory : nil,glow ? highlights : nil},
                              {target},{(fxActive || taa || aa) ? nil : hdrOutput});
        }
        auto e=[command renderCommandEncoderWithDescriptor:p];
        e.label=@"Native scene exposure and contact shadows";
        inventory.render("resolve",p);
        inventory.sample(hdrLayer);
        inventory.sample(passDepth);
        inventory.sample(metered ? exposureHistory : nil);
        inventory.sample(glow ? highlights : nil);
        [e setRenderPipelineState:hdrPipeline];
        [e setFragmentTexture:hdrLayer atIndex:0];
        [e setFragmentTexture:passDepth atIndex:1];
        [e setFragmentTexture:(metered ? exposureHistory : hdrLayer) atIndex:2];
        [e setFragmentTexture:(glow ? highlights : hdrLayer) atIndex:3];
        inventory.constants();
        [e setFragmentBytes:&atmosphereView length:sizeof(atmosphereView) atIndex:1];
        auto& m=hdrProjection;
        const float params[]={m[10],m[11],m[14],m[5],exposure,float(ao),m[0],m[8],m[9],float(bounce),
                              float(grade),float(metered),float(glow)};
        inventory.constants();
        [e setFragmentBytes:params length:sizeof(params) atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [e endEncoding];
        ++passes;
        ++hdrResolves;
    };
    std::vector<FramePlan::Id> motionInputs;
    if (motion==PostGraph::Velocity::Objects) {
        for (const auto& draw:moving)
            if (draw.old.buffer) frameUploads.bind(liveFrame,bufferKey(draw.old.buffer),draw.old.offset);
        replayInputs(moving,motionInputs);
    }
    liveFrame.execute(graph,[&](FramePlan::Id slot,const FramePlan::Resource& resource) {
        return frameImage(slots.at(slot),resource.lifetime);
    },[&](P step,const FramePlan::Pass& pass) {
        switch (step) {
        case P::CameraMotion: case P::ObjectMotion: encodeMotion(step,motion); break;
        case P::Preview:
            postDraw(@"Motion vector preview",showMotion,hdrOutput,velocity,0,0);
            atmosphereDepth=nil;
            atmosphereDone=true;
            ++hdrResolves;
            break;
        case P::Meter: meterScene(); break;
        case P::Extract:
            postDraw(@"HDR highlights",extractState,highlights,hdrLayer,float(highlights.width),float(highlights.height));
            break;
        case P::BlurX: postDraw(@"HDR bloom X",blurState,blurTemp,highlights,1,0); break;
        case P::BlurY:
            postDraw(@"HDR bloom Y",blurState,highlights,blurTemp,0,1);
            ++bloomPasses;
            break;
        case P::Resolve: encodeResolve(); break;
        case P::Edges: detectEdges(aaInput); break;
        case P::Weights: computeWeights(); break;
        case P::Blend: blendAA(aaInput,hdrOutput); break;
        case P::Temporal: applyTemporal(hdrOutput); break;
        case P::Scale: scaleFX(); break;
        case P::Restore: restoreFX(); break;
        }
        if (inventory.enabled) inventory.verifyPost(pass,slots);
    },[&](P step,auto& inputs) {
        if (step==P::ObjectMotion) inputs.insert(inputs.end(),motionInputs.begin(),motionInputs.end());
    });
    jitterX=jitterY=0;
    hdrOutput=nil;
}
