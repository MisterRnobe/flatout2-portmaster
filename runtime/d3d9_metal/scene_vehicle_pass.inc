// Confirm the complete pass against the render-thread bindings. A target
// change, missing input or unfamiliar pass returns to the ordinary device draw.
static fo2scene::VehiclePass sceneVehiclePass(const DrawState& state,
                                              const fo2scene::MaterialBatch& batch,const Draw& d,
                                              fo2scene::VehiclePass pass=fo2scene::VehiclePass::None) {
    using Pass=fo2scene::VehiclePass;
    static const bool rt=reflectionRTEnabled();
    if (rt || !batch.indexed || d.raster.stencilOn) return Pass::None;
    if (pass==Pass::None) {
        const auto vs=state.vertexProgram,ps=state.pixelProgram;
        pass=fo2scene::vehicleProgram(vs.hash,vs.bytes,ps.hash,ps.bytes,state.strides[0]);
    }
    if (!fo2scene::vehicleStride(pass,state.strides[0])) return Pass::None;
    const auto& routes=fo2scene::materialRoutes();
    const auto& r=d.raster;
    if (!state.layout.matches(0,0,Element::Float3,VertexSemantic::Position)) return Pass::None;
    if (pass==Pass::DriverMask) {
        if (!routes.shadows || d.depth || r.depthOn || r.depthWrite || r.blendOn || d.effects[0] ||
            d.effects[3] || d.color->width!=d.color->height || state.layout.size()!=4 ||
            !state.layout.matches(2,24,Element::Color,VertexSemantic::Color)) return Pass::None;
        return pass;
    }
    if (pass==Pass::FadedPaint) {
        if (!fo2scene::directBodies() || !d.depth || !r.depthOn || r.depthWrite || !r.blendOn ||
            d.effects[0] || state.layout.size()!=4 ||
            !state.layout.matches(1,12,Element::Float3,VertexSemantic::Normal) ||
            !state.layout.matches(2,24,Element::Color,VertexSemantic::Color) ||
            !state.layout.matches(3,28,Element::Float2,VertexSemantic::TexCoord)) return Pass::None;
        return pass;
    }
    if (pass==Pass::Window) {
        const bool sourceOver=r.blend==BlendOp::Add && r.src==Blend::SrcAlpha && r.dst==Blend::InvSrcAlpha;
        if (!routes.glass || !d.depth ||
            !fo2scene::windowState(r.depthOn,r.depthWrite,r.blendOn,state.pipeline.alphaTest(),sourceOver) ||
            state.layout.size()!=4 || !state.layout.matches(1,12,Element::Float3,VertexSemantic::Normal) ||
            !state.layout.matches(2,24,Element::Color,VertexSemantic::Color) ||
            !state.layout.matches(3,28,Element::Float2,VertexSemantic::TexCoord)) return Pass::None;
        return pass;
    }
    if (d.effects[0]) return Pass::None;
    if (pass==Pass::ShadowMask) {
        if (!routes.shadows || state.layout.size()!=1 || d.depth || r.depthOn || r.depthWrite ||
            r.blendOn || d.effects[3] || d.color->width!=d.color->height) return Pass::None;
        return pass;
    }
    if (!d.depth || !r.depthOn || !r.blendOn || r.blend!=BlendOp::Add || state.layout.size()!=3)
        return Pass::None;
    if (pass==Pass::ShadowProjection) {
        if (!routes.shadows || r.depthWrite || d.effects[3] || r.src!=Blend::Zero || r.dst!=Blend::SrcColor ||
            !state.layout.matches(1,12,Element::Color,VertexSemantic::Color) ||
            !state.layout.matches(2,16,Element::Float2,VertexSemantic::TexCoord)) return Pass::None;
        return pass;
    }
    if (!routes.glass || !fo2scene::directBodies() || !fo2MetalRaceActive() ||
        (r.depthWrite && (r.src!=Blend::One || r.dst!=Blend::SrcAlpha)) ||
        !state.layout.matches(1,12,Element::Float3,VertexSemantic::Normal) ||
        !state.layout.matches(2,24,Element::Float2,VertexSemantic::TexCoord)) return Pass::None;
    return pass;
}
