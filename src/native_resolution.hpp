#pragma once
#include <cstdint>
void installNativeResolutionAdapter();
bool matchesNativeEyeOutputSize(uint64_t width,uint32_t height);
// Actual scene extent; legacy mode crops, fullScene preserves both native paths.
bool nativeSceneRenderExtent(uint32_t& width,uint32_t& height);
