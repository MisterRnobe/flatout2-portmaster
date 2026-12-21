// A scope is opened only after PackedGroup::prepare. Any other FIFO
// operation is a barrier: the consumer must observe the group's prefix
// before synchronous reads, retirement, or recycling the frame arena.
fo2guest::GroupBuilder groupPages[2];
fo2guest::SingleObjects singlePages[2];
fo2guest::MaterialScope materialScope;
fo2guest::GroupScope groupScope;
struct GroupStats {
    unsigned groups=0,packets=0,steps=0,draws=0,uploads=0,materials=0;
    unsigned objects=0,meshes=0,singles=0,inheritedGeometry=0;
} groupStats;
void sealGroup() {
    auto packet=groupPages[arenaIndex].seal(groupScope.traversal());
    if (!packet) return;
    Cmd c{};
    c.op=OpScene;
    c.detail=ObjectScene;
    c.context=groupScope.context();
    c.p0=packet;
    publish(c,false,groupScope.rayOnly());
    ++groupStats.packets;
    groupStats.steps+=packet->inputs;
    if (fo2scene::coverage::inventory())
        for (const auto& object:packet->objects) groupStats.objects+=object.range.triangles!=0;
}
struct MaterialDraw {
    const fo2scene::MaterialBatch& batch;
    const fo2guest::DriverPalette* palette;
};
void addGroupStep(const MaterialDraw& draw) {
    groupPages[arenaIndex].append(draw.batch,materialScope.publish(arenaIndex),draw.palette);
}
template<class T> void addGroupStep(const T& step) {
    auto& pages=groupPages[arenaIndex];
    pages.append(step);
}
bool inGroup(fo2render::CommandContext* context,uint8_t rayOnly) {
    return groupScope.accepts(context,rayOnly,recordingBlock);
}
void flushMaterialWrites(bool barrier=false) {
    auto p=pendingPass;
    auto run=sealMaterialWrites(barrier);
    if (!run.count) return;
    if (inGroup(p.context,p.rayOnly)) {
        addGroupStep(run);
        ++groupStats.materials;
        return;
    }
    if (groupScope) sealGroup();
    Cmd packet{};
    packet.context=p.context;
    packet.op=OpMaterialPass;
    publish(packet,false,p.rayOnly,run);
}
template<class T> bool appendGroup(fo2render::CommandContext* context,const T& step) {
    if (!groupScope || !inGroup(context,uint8_t(fo2OffcameraRayOnlyDraw()))) return false;
    if (pendingPass.pass) flushMaterialWrites(true);
    addGroupStep(step);
    return true;
}
void groupBarrier() {
    if (pendingPass.pass) flushMaterialWrites(true);
    if (groupScope) sealGroup();
}
void beginGroup(fo2render::CommandContext* context) {
    groupScope.begin(context,uint8_t(fo2OffcameraRayOnlyDraw()),[]{flushMaterialWrites(true);});
    ++groupStats.groups;
}
void endGroup() {
    groupScope.end(groupBarrier);
}
