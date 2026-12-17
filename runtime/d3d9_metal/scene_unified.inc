// The pre-existing sky is display encoded. Seed linear color once before
// switching the first full-size scene pass to RGBA16Float.
ScenePost scenePost;
id<MTLRenderPipelineState> seedPipeline=nil;
bool unifiedActive=false;
uint64_t seeds=0,linearDraws=0,replacedPost=0;
bool unifiedEnabled() const {
    static const bool enabled=[] {
        auto flag=std::getenv("FO2_SCENE_UNIFIED");
        return !flag || std::strcmp(flag,"0");
    }();
    return enabled && reflectionMode()!=ReflectionMode::RT;
}
bool seedScene(id<MTLTexture> output) {
    if (!seedPipeline) {
        auto desc=[MTLRenderPipelineDescriptor new];
        desc.vertexFunction=[nativeLibrary newFunctionWithName:@"resolveVS"];
        desc.fragmentFunction=[nativeLibrary newFunctionWithName:@"seedFS"];
        desc.colorAttachments[0].pixelFormat=MTLPixelFormatRGBA16Float;
        NSError* err=nil;
        seedPipeline=[device newRenderPipelineStateWithDescriptor:desc error:&err];
        if (!seedPipeline) {
            NSLog(@"Scene HDR seed unavailable: %@",err);
            return false;
        }
    }
    endPass();
    begin();
    auto p=[MTLRenderPassDescriptor renderPassDescriptor];
    p.colorAttachments[0].texture=hdrLayer;
    p.colorAttachments[0].loadAction=MTLLoadActionDontCare;
    p.colorAttachments[0].storeAction=MTLStoreActionStore;
    liveFrame.issue({"background",FramePlan::Operation::Render,false,{frameImage(output)},{},{frameImage(hdrLayer)}},[&] {
        if (inventory.enabled) inventory.declare("background",{output},{hdrLayer});
        auto e=[command renderCommandEncoderWithDescriptor:p];
        e.label=@"Decode scene background";
        inventory.render("background",p);
        inventory.sample(output);
        [e setRenderPipelineState:seedPipeline];
        [e setFragmentTexture:output atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [e endEncoding];
    });
    ++passes;
    ++seeds;
    return true;
}
bool canJoinScene(const Draw& d) {
    if (!unifiedActive || !hdrOutput || !d.depth || d.color!=scenePost.scene || d.hudBoundary ||
        !d.raster.depthOn || d.colorSrgb || d.waterBasisValid || d.physicalWaterAsset ||
        d.materialTarget || sceneDepth(image(d.depth))!=passDepth) return false;
    auto& r=d.raster;
    if (r.blendOn && (r.src==Blend::DstAlpha || r.src==Blend::InvDstAlpha || r.src==Blend::SrcAlphaSat ||
        r.dst==Blend::DstAlpha || r.dst==Blend::InvDstAlpha)) return false;
    for (auto& t:d.textures) if (t && (t==d.color || t->parent==d.color)) return false;
    return true;
}
// Decode only after fog and alpha testing. Keep source alpha for fixed
// function blending. The HDR target's alpha belongs to the AO resolve.
std::shared_ptr<Shader> linearVariant(const std::shared_ptr<Shader>& original) {
    auto& cached=materialShaders["linear:"+pipelineShaderIdentity(*original)];
    if (cached) return cached;
    auto s=std::make_shared<Shader>(*original);
    auto& code=s->source;
    auto pos=code.rfind("return output;");
    std::string name="output.oC0";
    if (pos==std::string::npos || code.find("output.oC0")==std::string::npos) {
        pos=code.rfind("return cur;");
        if (pos==std::string::npos) pos=code.rfind("return Fo2MaterialOutput{cur,");
        if (pos==std::string::npos) return {};
        name="cur";
    }
    code.insert(pos,"{float3 rgb=max("+name+".rgb,0.f);"+name+
        ".rgb=select(pow((rgb+.055f)/1.055f,float3(2.4f)),rgb/12.92f,rgb<=.04045f);}\n");
    s->gpu.reset();
    s->materialVariant.reset();
    s->hash=shaderHash(code.data(),code.size());
    cached=s;
    return s;
}
