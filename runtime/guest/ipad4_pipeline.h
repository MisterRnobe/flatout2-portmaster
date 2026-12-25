#pragma once
// Forced after arm64_guest.h on four iPad guest units only. The local
// window's optional declaration slot is empty outside validation builds.
#ifndef NFS_LW_CHECK
#ifndef NFS_LW_VA_DECL
#error Expected the local x87 window header first
#endif
extern unsigned fo2PipelineEnter(unsigned);
extern void fo2PipelineLeave(unsigned);
static inline void fo2PipelinePop(unsigned* saved) {
    if (*saved) fo2PipelineLeave(*saved);
}
#undef NFS_LW_VA_DECL
#define NFS_LW_VA_DECL(va) \
    unsigned fo2SavedPhase __attribute__((cleanup(fo2PipelinePop))) = \
        ((va)==0x00478fc0u || (va)==0x00479200u || (va)==0x00477ec0u || \
         (va)==0x004c9dc0u || (va)==0x0056c850u || (va)==0x005692b0u || \
         (va)==0x0058eff0u || (va)==0x00595000u) ? fo2PipelineEnter(va) : 0;
#endif
