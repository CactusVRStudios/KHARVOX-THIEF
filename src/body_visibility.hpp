#pragma once
#include <cstdint>
namespace thief {
void prepareBodyVisibility(uintptr_t player,uintptr_t handle,uint32_t generation,uintptr_t mesh);
void clearBodyVisibility();
bool hasPreparedHands(uintptr_t mesh,uintptr_t drawable);
void installBodyVisibility();
}
