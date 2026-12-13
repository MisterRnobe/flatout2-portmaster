static fo2scene::Overlay sceneOverlay(const DrawState& state,const float* clip,
                                      const Draw& d,fo2scene::Overlay candidate=fo2scene::Overlay::None) {
    using O=fo2scene::Overlay;
    const auto vs=state.vertexProgram,ps=state.pixelProgram;
    if (!vs || !ps || reflectionRTEnabled() || d.raster.stencilOn) return O::None;
    const bool small=!d.depth && d.color->width==16 && d.color->height==16;
    // The host updates race visibility asynchronously. The offscreen mask
    // is identified by its own target and programs even between physics ticks.
    if (!small && !fo2MetalRaceActive()) return O::None;
    auto kind=candidate!=O::None ?
        fo2scene::validateOverlay(candidate,state.strides[0],clip+12,small) :
        fo2scene::overlayProgram(vs.hash,vs.bytes,ps.hash,ps.bytes,
                                       state.strides[0],clip+12,small);
    if (kind==O::None || (!small && !d.depth)) return O::None;
    if (!state.layout.matches(0,0,kind==O::Filter ? Element::Float4 : Element::Float3,
               kind==O::Filter ? VertexSemantic::ScreenPosition : VertexSemantic::Position))
        return O::None;
    if (kind==O::Visibility) return kind; // Only position is consumed.
    if (kind==O::AlphaVisibility) {
        if (!state.layout.matches(2,state.strides[0]-8,Element::Float2,VertexSemantic::TexCoord)) return O::None;
    } else if (kind==O::Filter) {
        if (!state.layout.matches(1,16,Element::Float2,VertexSemantic::TexCoord)) return O::None;
    } else if (kind==O::Masked) {
        if (!state.layout.matches(1,12,Element::Float2,VertexSemantic::TexCoord) ||
            !state.layout.matches(2,20,Element::Float2,VertexSemantic::TexCoord,1)) return O::None;
    } else {
        if (!state.layout.matches(1,12,Element::Color,VertexSemantic::Color)) return O::None;
        if (kind==O::Color) return kind;
        if (!state.layout.matches(2,16,Element::Float2,VertexSemantic::TexCoord)) return O::None;
    }
    return kind;
}

template<fo2scene::Overlay pass>
static void bindOverlay(Draw& d,const OverlayParameters& parameters) {
    overlay::bind<pass>(d,parameters);
    if (d.vs->inputs.empty()) {
        d.vs->inputs={{0,pass==fo2scene::Overlay::Filter ? unsigned(VertexSemantic::ScreenPosition) : unsigned(VertexSemantic::Position),0}};
        if (pass==fo2scene::Overlay::Color || pass==fo2scene::Overlay::Flare)
            d.vs->inputs.push_back({2,unsigned(VertexSemantic::Color),0});
    }
}
