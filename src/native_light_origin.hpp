#pragma once
#include "scene_state.hpp"
#include "light_projection_origin.hpp"

namespace thief {
// A perspective mask can have a prepared light camera even when it has no
// shadow-atlas slot. Use its origin only if it owns this exact projector
// matrix and agrees with the independent perspective-center calculation.
inline std::optional<std::array<float,3>> nativeMaskedProjectorOriginDelta(
 uintptr_t light,const std::array<float,16>& matrix,
 const std::array<float,3>& eyeOrigin,const std::array<float,3>& inferredDelta){
 uintptr_t camera{};std::array<float,36> prepared{};
 if(!readField(light+gameRva(0x100,0x108),camera)||!camera||!readField(camera+0x1c0,prepared)||
    memcmp(prepared.data(),matrix.data(),sizeof(matrix)))return {};
 std::array<float,3> delta{};
 for(unsigned axis=0;axis<3;++axis){
  delta[axis]=eyeOrigin[axis]-prepared[32+axis];
  if(!std::isfinite(delta[axis])||!std::isfinite(inferredDelta[axis])||
     std::abs(delta[axis]-inferredDelta[axis])>.002f)return {};
 }
 return delta;
}
inline std::optional<std::array<float,3>> nativeOrthographicOriginDelta(
 uintptr_t light,uint32_t type,const std::array<float,16>& matrix,
 const std::array<float,3>& eyeOrigin){
 uintptr_t preparedCamera{};std::array<float,36> prepared{};
 if(!readField(light+gameRva(0x100,0x108),preparedCamera)||!preparedCamera||
    !readField(preparedCamera+0x1c0,prepared))return {};
 // Read VP, inverse VP and origin in one contiguous snapshot. RuntimeLight's
 // VP must still match it exactly before using any of this camera's metadata.
 std::array<float,16> vp{};std::array<float,3> origin{};
 memcpy(vp.data(),prepared.data(),sizeof(vp));
 memcpy(origin.data(),prepared.data()+32,sizeof(origin));
 return preparedOrthographicOriginDelta(type,matrix,vp,origin,eyeOrigin);
}
}
