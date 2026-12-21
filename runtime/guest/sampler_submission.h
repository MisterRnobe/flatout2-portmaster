#pragma once
#include <stdint.h>

// Values are left intact for material overrides, state queries and capture.
// The lifted caller supplies no device pointer or dispatch table.
typedef enum {
    FO2_SAMPLER_ADDRESS_U, FO2_SAMPLER_ADDRESS_V, FO2_SAMPLER_ADDRESS_W,
    FO2_SAMPLER_MAG, FO2_SAMPLER_MIN, FO2_SAMPLER_MIP, FO2_SAMPLER_MAX_ANISOTROPY
} Fo2SamplerProperty;
#ifdef __cplusplus
extern "C" {
#endif
void fo2_reset_texture_stages(void);
void fo2_set_sampler(uint32_t slot, Fo2SamplerProperty property, uint32_t value);
#ifdef __cplusplus
}

namespace fo2render {
void resetTextureStages();
void submitSampler(uint32_t slot, Fo2SamplerProperty property, uint32_t value);
}
#endif
