// Dedicated renderer in --metal-check. Exercise the real depth and velocity passes.
void Renderer::checkSceneMotion() {
  @autoreleasepool {
    constexpr unsigned size=32,row=256;
    resize(size,size);
    auto color=std::make_shared<Image>(),depth=std::make_shared<Image>();
    color->width=color->height=depth->width=depth->height=size;
    depth->depth=true;
    float black[4]{};
    clear(color,depth,3,black,1,0);
    fo2scene::Packet input{};
    auto& p=input.projection;
    p=fo2scene::identity;
    p[11]=1;p[14]=-1;p[15]=0;
    float xyz[]={-1,-1,2, 1,-1,2, 0,1,2};
    fo2scene::Mesh mesh{};
    mesh.world=fo2scene::identity;
    mesh.vertices=3;mesh.triangles=1;mesh.stride=12;
    mesh.updatedVertices.resize(sizeof xyz);
    std::memcpy(mesh.updatedVertices.data(),xyz,sizeof xyz);
    mesh.updatedIndices={0,0,1,0,2,0};
    if (!input.add(std::move(mesh))) throw error("Invalid motion fixture");
    auto resolved=fo2scene::Submission::resolve(std::move(input),fo2scene::resources);
    if (!resolved) throw error("Motion test submission");
    auto& packet=*resolved;
    if (!drawScene(packet,color,depth))
        throw error("Motion test geometry");
    impl->endPass();
    impl->passDepth=impl->image(depth);
    impl->hdrOutput=impl->image(color);
    auto oldCamera=packet.camera;
    oldCamera[12]=-.125f;
    impl->history.begin({oldCamera,p,size,size,1});
    impl->history.begin({packet.camera,p,size,size,2});
    impl->motionActive=true;
    auto vb=impl->uniforms(xyz,sizeof xyz);
    auto ib=impl->uniforms(packet.items.front().indices().data(),6);
    xyz[6]=.25f; // Deform just the top vertex.
    auto old=impl->uniforms(xyz,sizeof xyz);
    auto world=fo2scene::identity;
    auto previous=world;
    previous[13]=.125f;
    impl->history.now.emplace(1,fo2scene::MotionPose{});
    Impl::SceneParams params{world,packet.camera,p,3,0,0,1};
    // Same geometry, distinct pose. The visible triangle must read instance 1.
    auto hidden=params;
    hidden.world[14]=1;
    hidden.attributes=0;
    impl->moving.push_back({hidden,world,vb,ib,old,2,3,false});
    impl->moving.push_back({params,previous,vb,ib,old,1,3,false});
    params.world[14]=1; // Hidden triangle must not overwrite the visible one.
    params.attributes=0;
    impl->moving.push_back({params,world,vb,ib,vb,2,3,false});
    const auto calls=impl->batches.motionCalls;
    const auto motion=impl->planMotion();
    impl->postGraphs.get(false,false,PostGraph::Route::MotionOnly,false,motion).run(
        [&](PostGraph::Step step,const FramePlan::Pass&){impl->encodeMotion(step,motion);});
    impl->hdrOutput=nil;
    if (impl->batches.motionCalls-calls!=(impl->batchEnabled ? 2 : 3)) throw error("Motion batching");
    if (!impl->motionDone) throw error("Motion pipeline");
    auto output=[impl->device newBufferWithLength:row*size options:MTLResourceStorageModeShared];
    auto blit=[impl->command blitCommandEncoder];
    [blit copyFromTexture:impl->velocity sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
        sourceSize:MTLSizeMake(size,size,1) toBuffer:output destinationOffset:0
        destinationBytesPerRow:row destinationBytesPerImage:row*size];
    [blit endEncoding];
    impl->submit(true);
    auto samples=static_cast<const __fp16*>(output.contents);
    // Pixel (16,16) has top vertex weight 15/32. At z=2, one unit is 1/4 UV.
    auto center=samples+16*(row/2)+32;
    if (std::abs(float(center[0])-(.125f+.25f*15/32)/4)>.0001f ||
        std::abs(float(center[1])+.125f/4)>.0001f || samples[0]!=0 || samples[1]!=0)
        throw error("Motion vector mismatch");
    std::puts("[Metal check] Motion: camera, sky, translation, deformation and occlusion passed");

    // Reuse the measured velocity. The center came from x=18.4375 in
    // the previous image. Sampling the same pixel would return black.
    auto sample=[&](bool seed,bool valid,float nearPlane) {
        auto src=std::make_shared<Image>();
        src->width=src->height=size;
        src->rgba.emplace_back(size*size*4,83);
        for (unsigned y=0;y<size;y++) for (unsigned x=0;x<size;x++) {
            auto pixel=src->rgba[0].data()+4*(y*size+x);
            pixel[0]=pixel[1]=pixel[2]=seed ? (x==18 || x==19 ? 128 : 0) : ((x+y)%2 ? 255 : 0);
        }
        impl->begin();
        auto target=impl->image(color);
        if (!impl->prepareTemporal(target)) throw error("TAA pipeline");
        impl->temporalInput=impl->image(src);
        impl->passDepth=impl->image(depth);
        impl->history.valid=valid;
        impl->history.current.projection[14]=-nearPlane;
        impl->applyTemporal(target);
        auto pixels=read(color);
        auto i=4*(16*size+16);
        if (pixels[i+3]!=83) throw error("TAA changed alpha");
        return pixels[i];
    };
    if (sample(true,true,1)!=0) throw error("TAA first frame");
    auto blended=sample(false,true,1);
    if (blended<100 || blended>118) throw error("TAA reprojection");
    sample(true,false,1);
    if (sample(false,true,2)!=0) throw error("TAA disocclusion");
    sample(true,false,1);
    if (sample(false,false,1)!=0) throw error("TAA camera cut");
    std::puts("[Metal check] TAA: reprojection, depth rejection, camera cuts and alpha passed");
#if defined(FO2_HAS_METALFX)
    if ([MTLFXTemporalScalerDescriptor supportsDevice:impl->device]) {
        // Use the real scaler and a private output, then transfer to the
        // guest backbuffer. A reset must discard the previous solid color.
        for (unsigned w:{256u,320u}) {
            resize(w,256);
            auto dst=std::make_shared<Image>(),z=std::make_shared<Image>();
            dst->width=z->width=w;
            dst->height=z->height=256;
            z->depth=true;
            if (!impl->configureFX(impl->image(z),w/2,128)) throw error("MetalFX setup");
            for (unsigned channel:{0u,1u}) {
                clear(dst,z,3,black,1,0);
                impl->endPass();
                impl->begin();
                impl->fxFullDepth=impl->image(z);
                impl->hdrOutput=impl->image(dst);
                std::swap(impl->hdrLayer,impl->fxLayer);
                impl->transferFX(true,impl->hdrOutput,impl->hdrLayer);
                for (auto texture:{impl->fxInput,impl->velocity}) {
                    auto pass=[MTLRenderPassDescriptor renderPassDescriptor];
                    auto a=pass.colorAttachments[0];
                    a.texture=texture;
                    a.loadAction=MTLLoadActionClear;
                    a.storeAction=MTLStoreActionStore;
                    if (texture==impl->fxInput) a.clearColor=MTLClearColorMake(channel==0,channel==1,0,1);
                    [[impl->command renderCommandEncoderWithDescriptor:pass] endEncoding];
                }
                impl->history.valid=false;
                impl->fxActive=impl->motionDone=true;
                impl->scaleFX();
                impl->restoreFX();
                impl->hdrOutput=nil;
                auto result=read(dst);
                auto i=4*(128*w+w/2);
                if (result[i+channel]<200 || result[i+1-channel]>50 || result[i+3]!=255)
                    throw error("MetalFX output mismatch");
            }
        }
        std::puts("[Metal check] MetalFX: upscale, reset, resize and backbuffer transfer passed");
    }
#endif
  }
}
