#pragma once
// Force-included after arm64_guest.h in the macOS inventory build only.
// The compiler expands these at the lifted call, including fallback calls
// nested in a hook macro. Evaluate each argument and result exactly once.
extern void fo2_graphics_site(const char* unit, unsigned line, uint32_t value);
#define FO2_TRACE_RESULT(expr) __extension__ ({ \
    __auto_type fo2_site_value = (expr); \
    fo2_graphics_site(__FILE_NAME__, __LINE__, fo2_site_value != 0); \
    fo2_site_value; \
})
#define fo2_open_adapter(...) FO2_TRACE_RESULT(fo2_open_adapter(__VA_ARGS__))
#define fo2_scene_boundary(...) FO2_TRACE_RESULT(fo2_scene_boundary(__VA_ARGS__))
#define fo2_clear_frame(...) FO2_TRACE_RESULT(fo2_clear_frame(__VA_ARGS__))
#define fo2_present_frame(...) FO2_TRACE_RESULT(fo2_present_frame(__VA_ARGS__))
#define fo2_bind_buffer(...) FO2_TRACE_RESULT(fo2_bind_buffer(__VA_ARGS__))
#define fo2_draw_range(...) FO2_TRACE_RESULT(fo2_draw_range(__VA_ARGS__))
#define fo2_setup_call(...) FO2_TRACE_RESULT(fo2_setup_call(__VA_ARGS__))
#define fo2_surface_call(...) FO2_TRACE_RESULT(fo2_surface_call(__VA_ARGS__))
#define fo2_resource_call(...) FO2_TRACE_RESULT(fo2_resource_call(__VA_ARGS__))
#define fo2_resource_ref(...) FO2_TRACE_RESULT(fo2_resource_ref(__VA_ARGS__))
#define fo2_submit_device(...) FO2_TRACE_RESULT(fo2_submit_device(__VA_ARGS__))
#define fo2_submit_state(...) FO2_TRACE_RESULT(fo2_submit_state(__VA_ARGS__))

// A cache miss reads the guest table. A hit still returns its address.
#undef FO2_DEVICE_LOAD
#define FO2_DEVICE_LOAD(handle) __extension__ ({ \
    uint32_t fo2_site_handle = (handle); \
    uint32_t fo2_site_table = FO2_TRACE_RESULT(fo2_cached_device_table(fo2_site_handle)); \
    fo2_site_table ? fo2_site_table : MEM32(fo2_site_handle); \
})
#undef NFS_ICALL_RECORD
#define NFS_ICALL_RECORD(va) do { \
    if ((va) >= 0x7e001000u && (va) < 0x7e010000u && !((va) & 15u)) \
        fo2_graphics_site(__FILE_NAME__, __LINE__, (va)); \
} while (0)
