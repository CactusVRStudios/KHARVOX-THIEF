#pragma once
#include <windows.h>
#include "game_binary.hpp"

namespace thief {
// Set by the launcher together with runtime-visible allocation dimensions.
// Old packages retain their centered policy unless explicitly opted in.
inline bool directEyeRenderingRequested(){
 static const bool enabled=[] {wchar_t v[8]{};GetEnvironmentVariableW(L"THIEF_DIRECT_EYE_RENDERING",v,8);return v[0]==L'1';}();
 return enabled;
}
bool installDirectEyeReconstruction();
bool directEyeReconstructionReady();
}
