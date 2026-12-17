// Retain slices only until the current command buffer's HDR resolve. Previous
// frames are represented by owned CPU snapshots, never recycled uniform pages.
struct MotionDraw {
    SceneParams params;
    fo2scene::Matrix previous;
    UniformSlice vb,ib,old;
    uint64_t key;
    uint32_t count;
    bool strip;
};
struct alignas(16) MotionFrame {
    fo2scene::Matrix camera,projection,oldCamera,oldProjection;
    float viewport[4],jitter[4];
};
static_assert(sizeof(MotionFrame)==288);
fo2scene::MotionHistory history;
std::vector<MotionDraw> moving;
id<MTLTexture> velocity=nil;
id<MTLRenderPipelineState> cameraMotion=nil,objectMotion=nil,showMotion=nil;
id<MTLDepthStencilState> equalDepth=nil;
MTLPixelFormat motionDepth=MTLPixelFormatInvalid;
bool motionActive=false,motionDone=false,motionFailed=false;
uint64_t motionFrames=0,motionMatched=0,motionObjects=0,motionBodies=0,motionRims=0,motionChanged=0,driverPoses=0,springPoses=0,motionReplays=0;
static int motionMode() {
    static const int mode=[] {
        auto s=std::getenv("FO2_SCENE_MOTION");
        if (s && !std::strcmp(s,"debug")) return 2;
        return s && !std::strcmp(s,"1") ? 1 : 0;
    }();
    return mode;
}
bool beginMotion(const fo2scene::Submission& packet) {
    if ((!motionMode() && !temporalEnabled() && !fxActive) || motionFailed || motionDone || !unifiedActive || !passDepth) return false;
    if (!motionActive) {
        history.begin({packet.camera,packet.projection,unsigned(passDepth.width),unsigned(passDepth.height),frames});
        beginTemporal();
        motionActive=true;
    }
    return true;
}
bool prepareMotion() {
    auto width=passDepth.width,height=passDepth.height;
    if (!velocity || velocity.width!=width || velocity.height!=height)
        velocity=postImage(width,height,MTLPixelFormatRG16Float);
    if (!velocity) return false;
    if (!cameraMotion) cameraMotion=postState(@"cameraMotionFS",velocity.pixelFormat);
    if (motionMode()==2 && !showMotion) showMotion=postState(@"showMotionFS",hdrOutput.pixelFormat);
    if (!cameraMotion || (motionMode()==2 && !showMotion)) return false;
    if (!objectMotion || motionDepth!=passDepth.pixelFormat) {
        motionDepth=passDepth.pixelFormat;
        auto d=[MTLRenderPipelineDescriptor new];
        d.vertexFunction=[nativeLibrary newFunctionWithName:@"objectMotionVS"];
        d.fragmentFunction=[nativeLibrary newFunctionWithName:@"objectMotionFS"];
        d.colorAttachments[0].pixelFormat=velocity.pixelFormat;
        d.depthAttachmentPixelFormat=motionDepth;
        NSError* err=nil;
        objectMotion=[device newRenderPipelineStateWithDescriptor:d error:&err];
        if (!objectMotion) { NSLog(@"Object motion pipeline: %@",err);return false; }
        auto ds=[MTLDepthStencilDescriptor new];
        ds.depthCompareFunction=MTLCompareFunctionEqual;
        ds.depthWriteEnabled=NO;
        equalDepth=[device newDepthStencilStateWithDescriptor:ds];
    }
    return equalDepth!=nil;
}
PostGraph::Velocity planMotion() {
    using V=PostGraph::Velocity;
    if (!motionActive) return V::None;
    motionActive=false;
    if (!prepareMotion()) {
        motionFailed=true;
        moving.clear();
        NSLog(@"Scene motion vectors disabled");
        return V::None;
    }
    return history.valid && !moving.empty() ? V::Objects : V::Camera;
}
void encodeMotion(PostGraph::Step step,PostGraph::Velocity velocityMode) {
    auto& a=history.current;
    auto width=a.width,height=a.height;
    auto& b=history.valid ? history.previous : a;
    MotionFrame frame{a.camera,a.projection,b.camera,b.projection,{1.f/width,1.f/height,float(history.valid),0},{jitterX,jitterY,0,0}};
    auto p=[MTLRenderPassDescriptor renderPassDescriptor];
    p.colorAttachments[0].texture=velocity;
    p.colorAttachments[0].loadAction=MTLLoadActionDontCare;
    p.colorAttachments[0].storeAction=MTLStoreActionStore;
    if (step==PostGraph::Step::CameraMotion) {
        if (inventory.enabled) {
            inventory.key(velocity,PassInventory::Life::Transient);
            inventory.declare("camera-motion",{passDepth},{velocity});
        }
        auto e=[command renderCommandEncoderWithDescriptor:p];
        e.label=@"Camera and sky motion";
        inventory.render("camera-motion",p);
        inventory.sample(passDepth);
        [e setRenderPipelineState:cameraMotion];
        [e setFragmentTexture:passDepth atIndex:0];
        inventory.constants();
        [e setFragmentBytes:&frame length:sizeof(frame) atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [e endEncoding];
        ++passes;
        if (velocityMode==PostGraph::Velocity::Objects) return;
    } else {
        p.colorAttachments[0].loadAction=MTLLoadActionLoad;
        p.depthAttachment.texture=passDepth;
        p.depthAttachment.loadAction=MTLLoadActionLoad;
        p.depthAttachment.storeAction=MTLStoreActionStore;
        if (inventory.enabled) inventory.declare("object-motion",{},{velocity,passDepth},{velocity,passDepth});
        auto e=[command renderCommandEncoderWithDescriptor:p];
        e.label=@"Visible rigid and deforming object motion";
        inventory.render("object-motion",p);
        [e setViewport:MTLViewport{jitterX,jitterY,double(width),double(height),0,1}];
        [e setDepthStencilState:equalDepth];
        [e setRenderPipelineState:objectMotion];
        inventory.constants();
        [e setVertexBytes:&frame length:sizeof(frame) atIndex:4];
        inventory.constants();
        [e setFragmentBytes:&frame length:sizeof(frame) atIndex:0];
        struct alignas(16) MotionInstance {
            SceneParams params;
            fo2scene::Matrix previous;
        };
        static_assert(sizeof(MotionInstance)==272);
        InstanceBatch<MotionInstance> batch;
        auto geometry=[](const MotionDraw& draw) -> InstanceGeometry {
            return {uintptr_t((__bridge void*)draw.vb.buffer),uintptr_t((__bridge void*)draw.ib.buffer),
                    draw.vb.offset,draw.ib.offset,draw.count,draw.strip,0};
        };
        for (size_t i=0;i<moving.size();++i) {
            auto& draw=moving[i];
            if (draw.params.attributes && history.now.at(draw.key).ambiguous) draw.params.attributes=0;
            // Deformations can share current geometry but reference different old poses.
            const bool more=batchEnabled && i+1<moving.size() && moving[i+1].old.buffer==draw.old.buffer &&
                            moving[i+1].old.offset==draw.old.offset;
            const auto next=more ? geometry(moving[i+1]) : InstanceGeometry{};
            if (batch.append({draw.params,draw.previous},batchEnabled,geometry(draw),more ? &next : nullptr)) continue;
            const auto count=batch.finish();
            batches.motion+=count;
            ++batches.motionCalls;
            inventory.bind(draw.vb.buffer,draw.vb.offset,"vertex");
            inventory.bind(draw.ib.buffer,draw.ib.offset,"index",size_t(draw.count)*2);
            [e setVertexBuffer:draw.vb.buffer offset:draw.vb.offset atIndex:0];
            inventory.constants();
            [e setVertexBytes:batch.data length:sizeof(MotionInstance)*count atIndex:1];
            inventory.bind(draw.old.buffer,draw.old.offset,"previous");
            [e setVertexBuffer:draw.old.buffer offset:draw.old.offset atIndex:2];
            [e drawIndexedPrimitives:draw.strip?MTLPrimitiveTypeTriangleStrip:MTLPrimitiveTypeTriangle
                indexCount:draw.count indexType:MTLIndexTypeUInt16 indexBuffer:draw.ib.buffer indexBufferOffset:draw.ib.offset instanceCount:count];
        }
        [e endEncoding];
        ++passes;
    }
    moving.clear();
    motionDone=true;
    ++motionFrames;
}
