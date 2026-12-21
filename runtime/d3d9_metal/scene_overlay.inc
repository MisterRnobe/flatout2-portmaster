template<fo2scene::Overlay pass>
static void bindOverlay(Draw& d,const OverlayParameters& parameters) {
    overlay::bind<pass>(d,parameters);
    if (d.vs->inputs.empty()) {
        d.vs->inputs={{0,pass==fo2scene::Overlay::Filter ? unsigned(VertexSemantic::ScreenPosition) : unsigned(VertexSemantic::Position),0}};
        if (pass==fo2scene::Overlay::Color || pass==fo2scene::Overlay::Flare)
            d.vs->inputs.push_back({2,unsigned(VertexSemantic::Color),0});
    }
}
