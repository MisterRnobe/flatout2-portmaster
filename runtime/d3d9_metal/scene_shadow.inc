// Called after the native library and depth state exist. All resources are
// encoded on the same command queue as the subsequent color pass.
auto refreshSun=[&]()->bool {
    struct Geometry { Slice vb,ib; };
    std::vector<Geometry> geometry;
    id<MTLTexture> alphaMaps[2]={nil,nil};
    auto prepareSun=[&]()->bool {
        if (!impl->sunPipeline) {
            NSError* error=nil;
            auto desc=[MTLRenderPipelineDescriptor new];
            desc.vertexFunction=[impl->nativeLibrary newFunctionWithName:@"sunVS"];
            desc.depthAttachmentPixelFormat=MTLPixelFormatDepth32Float;
            impl->sunPipeline=[impl->device newRenderPipelineStateWithDescriptor:desc error:&error];
            if (!impl->sunPipeline) {
                NSLog(@"Sun pipeline unavailable: %@",error);
                return false;
            }
            auto map=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float
                 width:2*fo2scene::shadowSize height:fo2scene::shadowSize mipmapped:NO];
            map.storageMode=MTLStorageModePrivate;
            map.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
            impl->sunMap=[impl->device newTextureWithDescriptor:map];
            if (!impl->sunMap) return false;
        }
        if (packet.shadow->foliage) {
            if (!impl->leafPipeline) {
                NSError* error=nil;
                auto desc=[MTLRenderPipelineDescriptor new];
                desc.vertexFunction=[impl->nativeLibrary newFunctionWithName:@"leafVS"];
                desc.fragmentFunction=[impl->nativeLibrary newFunctionWithName:@"leafDepthFS"];
                desc.depthAttachmentPixelFormat=MTLPixelFormatDepth32Float;
                impl->leafPipeline=[impl->device newRenderPipelineStateWithDescriptor:desc error:&error];
                if (!impl->leafPipeline) {
                    NSLog(@"Leaf depth pipeline unavailable: %@",error);
                    return false;
                }
            }
            for (unsigned i=0;i<2;++i) alphaMaps[i]=impl->image(packet.shadow->leafTextures[i]);
        }
        // Upload streamed/deformed geometry only once even when both tiles use it.
        geometry.reserve(packet.shadow->items.size());
        for (auto& item:packet.shadow->items) {
            auto& m=item.mesh;
            if (impl->measureBuffers) ++impl->culling.casters;
            if (impl->cullEnabled && !impl->visibility.caster(item,packet.shadow->projections[0])) {
                if (impl->measureBuffers) ++impl->culling.unused;
                geometry.push_back({});
                continue;
            }
            auto vb=bind(item.vertex,item.vertices(),size_t(item.first())*m.stride,size_t(m.vertices)*m.stride);
            auto ib=bind(item.index,item.indices(),size_t(m.start)*2,size_t(item.count())*2);
            if (!vb.buffer || !ib.buffer) return false;
            geometry.push_back({vb,ib});
        }
        return true;
    };
    auto renderSun=[&]()->bool {
        impl->endPass();
        impl->begin();
        auto pass=[MTLRenderPassDescriptor renderPassDescriptor];
        pass.depthAttachment.texture=impl->sunMap;
        pass.depthAttachment.loadAction=MTLLoadActionClear;
        pass.depthAttachment.clearDepth=1;
        pass.depthAttachment.storeAction=MTLStoreActionStore;
        if (impl->inventory.enabled) impl->inventory.declare("sun",{},{impl->sunMap},{},FramePlan::Operation::Render,true);
        id<MTLRenderCommandEncoder> shadowEncoder=nil;
        if (!impl->liveFrame.beginRender(impl->attachments("sun",pass),[&] {
            shadowEncoder=[impl->command renderCommandEncoderWithDescriptor:pass];
            return shadowEncoder!=nil;
        })) {
            if (impl->inventory.enabled) impl->inventory.declarations.cancelStream();
            return false;
        }
        shadowEncoder.label=@"Native sun shadows";
        impl->inventory.render("sun",pass);
        impl->inventory.tag("graph-stream");
        [shadowEncoder setRenderPipelineState:impl->sunPipeline];
        [shadowEncoder setDepthStencilState:impl->nativeDepth];
        [shadowEncoder setDepthBias:1 slopeScale:1.25f clamp:0];
        static const bool leavesOnly=[] {
            auto mode=std::getenv("FO2_SCENE_SHADOWS");
            return mode && !std::strcmp(mode,"foliage");
        }();
        constexpr unsigned size=fo2scene::shadowSize;
        for (unsigned tile=0;tile<2;++tile) {
            [shadowEncoder setViewport:MTLViewport{double(tile*size),0,size,size,0,1}];
            [shadowEncoder setScissorRect:MTLScissorRect{tile*size,0,size,size}];
            impl->inventory.constants();
            [shadowEncoder setVertexBytes:packet.shadow->projections[tile].data() length:64 atIndex:2];
            int current=-1;
            // Depth-only less-equal writes commute. Keep each alpha map
            // separate and filter skipped casters before looking ahead.
            auto keyFor=[&](size_t i) {
                return Impl::geometryKey(geometry[i],packet.shadow->items[i],packet.shadow->cutouts[i]);
            };
            std::vector<size_t> order;
            order.reserve(packet.shadow->draws[tile].size());
            for (size_t i:packet.shadow->draws[tile]) {
                unsigned leaf=packet.shadow->cutouts[i];
                if (leavesOnly && !leaf) continue;
                if (leaf>2 || (leaf && !alphaMaps[leaf-1])) continue;
                if (!geometry[i].vb.buffer) {
                    if (impl->measureBuffers) {
                        ++impl->culling.tiles;
                        impl->culling.shadowTriangles+=packet.shadow->items[i].mesh.triangles;
                    }
                    continue;
                }
                order.push_back(i);
            }
            if (impl->batchEnabled)
                std::sort(order.begin(),order.end(),[&](size_t a,size_t b){return keyFor(a)<keyFor(b);});
            struct alignas(16) SunParams {
                fo2scene::Matrix world;
                uint32_t stride,minimum,pad[2];
            };
            static_assert(sizeof(SunParams)==80);
            InstanceBatch<SunParams> batch;
            for (size_t j=0;j<order.size();++j) {
                size_t i=order[j];
                const auto key=keyFor(i);
                unsigned leaf=key.cutout;
                if (current!=int(leaf)) {
                    [shadowEncoder setRenderPipelineState:(leaf ? impl->leafPipeline : impl->sunPipeline)];
                    if (leaf) impl->inventory.input(alphaMaps[leaf-1]);
                    if (leaf) [shadowEncoder setFragmentTexture:alphaMaps[leaf-1] atIndex:0];
                    if (leaf) {
                        impl->sampleGeometry(alphaMaps[leaf-1]);
                        impl->inventory.sample(alphaMaps[leaf-1]);
                    }
                    current=int(leaf);
                }
                auto& item=packet.shadow->items[i];
                auto& m=item.mesh;
                SunParams params{m.world,m.stride/4,m.minimum,{}};
                const bool more=j+1<order.size();
                const auto next=more ? keyFor(order[j+1]) : InstanceGeometry{};
                if (!batch.append(params,impl->batchEnabled,key,more ? &next : nullptr))
                    impl->drawBatch(shadowEncoder,geometry[i],key,batch,true);
            }
        }
        impl->frameUploads.publish(impl->liveFrame,impl->liveFrame.renderInputs());
        impl->liveFrame.endRender([&]{[shadowEncoder endEncoding];});
        if (impl->inventory.enabled) impl->inventory.composition("graph-sun",{},impl->sunMap);
        return true;
    };
    if (ShadowGraph::run(prepareSun,renderSun)) {
        impl->sunView=packet.shadow;
        impl->sunVisibility=impl->visibility;
        return true;
    }
    else {
        impl->sunFailed=true;
        NSLog(@"Sun shadows disabled, continuing with direct lighting");
        return false;
    }
};
