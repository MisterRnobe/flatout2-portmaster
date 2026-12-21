void fo2SetMaterialTexture(std::shared_ptr<BackendTexture>& current,uint32_t handle) {
    auto* entry=handle ? rt::cachedObject(handle) : nullptr;
    auto* storage=entry ? entry->texture : nullptr;
    if (handle && !storage) throw std::runtime_error("Invalid material texture");
    if (storage==current.get()) return;
    // Already submitted fields borrow the old texture through this arena.
    // A group can already borrow the old texture while the ring is empty.
    if (current && (rt::pendingPass.pass || !rt::groupPages[rt::arenaIndex].empty() ||
                    rt::head.load()!=rt::tail.load()))
        rt::texturePins[rt::arenaIndex].push_back(std::move(current));
    current=pinStorage(storage);
}

fo2guest::GroupContext fo2GroupContext() {
    return {!deviceResetPending && rt::commandContext && sceneDeviceCurrent(rt::deviceHandle)
            ? rt::deviceSerial : 0,presentationEpoch};
}
bool fo2GroupCurrent(fo2guest::GroupContext context) {
    return context && context.presentation==presentationEpoch && context.generation==fo2GroupContext().generation;
}

bool fo2GroupBindings(fo2guest::GroupContext context,uint32_t declaration,uint32_t mask,const uint32_t* textures,
                      const float*& clipW) {
    if (!fo2GroupCurrent(context)) return false;
    using F=fo2render::StateField;
    fo2render::StateUpdate decl{F::Declaration};
    if (!rt::resolveBinding(decl,declaration)) return false;
    for (unsigned i=0;i<4;++i) {
        fo2render::StateUpdate texture{F::Texture,i};
        if ((mask&(1u<<i)) && !rt::resolveBinding(texture,textures[i])) return false;
    }
    clipW=rt::shadow->vscValid[3] ? rt::shadow->vsc[3] : nullptr;
    return true;
}

// PackedGroup already knows the field and has validated the source range.
// Preserve the same producer mirrors as subsequent ungrouped commands.
bool fo2GroupState(fo2guest::GroupContext context,fo2render::StateUpdate u,uint32_t handle) {
    if (!fo2GroupCurrent(context)) return false;
    using F=fo2render::StateField;
    switch (u.field) {
    case F::VertexFloat:
        return rt::queueParameters(true,u.slot,u.value,u.data,rt::commandContext);
    case F::Declaration: case F::Sampler: case F::Raster:
        return rt::submitBinding(u,handle,rt::commandContext,true);
    default: return false;
    }
}

bool fo2BeginGroupPacket(fo2guest::GroupContext context) {
    if (!rt::compactMaterials || !fo2GroupCurrent(context)) return false;
    rt::beginGroup(rt::commandContext);
    return true;
}
void fo2GroupTraversal(fo2scene::MaterialTraversal traversal,uint32_t count) {
    if (!rt::groupScope) return;
    // Publish the reverse draws and their final restore before accumulating
    // the forward depth/material overrides. This is not a worker wait.
    rt::groupScope.traverse(traversal,rt::groupBarrier);
    if (rt::auditPasses) {
        if (traversal==fo2scene::MaterialTraversal::Reverse) rt::passAudit.reverse+=count;
        else rt::passAudit.forward+=count;
    }
}
void fo2EndGroupPacket() {
    rt::endGroup();
}

// The material producer is optional. A declined range still draws from the
// current bindings with the same material prefix and particle policy.
uint32_t fo2BoundDraw(bool indexed,uint32_t topology,uint32_t start,uint32_t primitives,int32_t base) {
    fo2render::DrawRange range;
    if (!fo2_geometry_ready() || !fo2guest::drawRange(topology,start,primitives,base,indexed,range))
        return keys::status::INVALIDCALL;
    rt::queueBoundDraw(rt::commandContext,topology,range);
    return 0;
}

void fo2ReleaseMaterialBindings(fo2render::MaterialBindings* saved) {
    if (!rt::running.load()) return backendDestroyMaterialBindings(saved);
    rt::Cmd c{};
    c.op=rt::OpRelease;
    c.obj=saved;
    c.retire=[](void* p){backendDestroyMaterialBindings(static_cast<fo2render::MaterialBindings*>(p));};
    rt::push(c);
}

template<class Apply>
static void applyMaterialSync(Apply apply) {
    auto* context=rt::commandContext;
    if (!context) throw std::runtime_error("Missing material context");
    rt::runOnRenderThread([&]{apply(context);});
}

void fo2BindPackedMaterial(const fo2guest::PackedPrograms& programs,
                           const fo2render::MaterialTextures& bound,const fo2render::MaterialBindings* bindings) {
    const bool queued=sceneDeviceCurrent(rt::deviceHandle,true);
    auto bind=[&](fo2render::CommandContext* context) {
        programs.emit(bound,backendMaterialPrograms(bindings),[&](const fo2render::StateUpdate& u) {
            using F=fo2render::StateField;
            if (u.field==F::VertexFloat || u.field==F::PixelFloat) {
                if (queued) rt::queueParameters(u.field==F::VertexFloat,u.slot,u.value,u.data,context);
                else backendApplyState(context,u);
            } else if (!rt::submitBinding(u,0,context,queued)) {
                throw std::runtime_error("Invalid packed material resource");
            }
        });
    };
    if (queued) {
        bind(rt::commandContext);
        ++rt::passStats.binds;
    } else applyMaterialSync(bind);
}

void fo2MaterialBindings(fo2render::MaterialBindings* saved,unsigned slots,bool restore) {
    if (restore ? rt::materialScope.active() : sceneDeviceCurrent(rt::deviceHandle)) {
        if (restore) {
            rt::materialScope.end(saved);
            ++rt::passStats.ended;
        } else {
            rt::materialScope.begin(saved,slots);
            ++rt::passStats.local;
        }
        return;
    }
    // A synchronous compatibility device does not submit scene objects.
    if (restore) ++rt::passStats.restores;
    else ++rt::passStats.captures;
    applyMaterialSync([&](auto* context){backendMaterialBindings(context,saved,restore);});
}

unsigned long long fo2AuditUploadSequence() { return rt::uploadSequence; }
uintptr_t fo2AuditColorTarget() {
    return rt::colorBinding.known ? uintptr_t(rt::colorBinding.storage.get()) : 0;
}
bool fo2QueueMaterialBatch(fo2guest::GroupContext context,const fo2scene::MaterialBatch& batch,
                               const fo2guest::DriverPalette* palette) {
    if (!fo2GroupCurrent(context)) return false;
    const auto stride=rt::shadow->buffers.streams[0].stride;
    if (!fo2guest::acceptsRange(batch,stride,rt::shadow->vscValid[3] ? rt::shadow->vsc[3] : nullptr)) return false;
    if (rt::materialScope.active()) ++rt::passStats.localDraws;
    if (rt::appendGroup(rt::commandContext,rt::MaterialDraw{batch,palette})) {
        ++rt::groupStats.draws;
        return true;
    }
    rt::Cmd cmd{};
    cmd.op=rt::OpScene;
    cmd.detail=rt::ObjectScene;
    cmd.context=rt::commandContext;
    const auto* packet=rt::singlePages[rt::arenaIndex].capture(*rt::shadow,batch,rt::materialScope.publish(rt::arenaIndex),palette);
    cmd.p0=packet;
    ++rt::groupStats.singles;
    const auto& geometry=packet->objects.front().geometry;
    if (!geometry.vertices || (batch.indexed && !geometry.indices)) ++rt::groupStats.inheritedGeometry;
    rt::push(cmd);
    return true;
}
