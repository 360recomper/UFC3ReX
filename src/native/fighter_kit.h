#pragma once
#include <cstdint>
namespace bd::gpu::kit {
void Loaded(uint8_t* mem, uint32_t loader, uint32_t slot, uint32_t model, uint32_t real);
bool NativeLids(uint32_t physical);
}
