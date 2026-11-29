#pragma once
#include "native_color_capture.hpp"
#include "scene_state.hpp"
#include <safetyhook.hpp>
#include <array>
#include <mutex>

namespace thief {
// Suppress the directional fog color in immersive VR, separately from surface
// lighting, shadows, bloom and the remaining volumetric-light contributions.
// 18ffcfa packs XMM10 RGB into this call's private GPU constant allocation.
struct SunGlareSuppression {
 static void constants(safetyhook::Context& c){
  NativeTemporalSample sample{};
  if(!nativeEyeTemporalSample(c.r14,sample)||sample.eye>1||sample.cinema||sample.baseline)return;
  for(unsigned i=0;i<3;++i)c.xmm10.f32[i]=0;
 }
 static void install(uintptr_t base){
  static std::once_flag once;std::call_once(once,[=]{
   const std::array<unsigned char,6> expected{0xc4,0xc1,0x28,0xc6,0xd2,0x00};
   std::array<unsigned char,6> actual{};
   if(!readField(base+gameRva(0x18ffcfa,0x19f9bea),actual)||actual!=expected){logf("sun glare suppression refused: signature");return;}
   auto hook=safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x18ffcfa,0x19f9bea)),constants);
   if(!hook){logf("sun glare suppression refused: hook creation");return;}
   new safetyhook::MidHook(std::move(hook));
   logf("sun glare suppression installed; Full VR only, cinema/mono/baseline unchanged");
  });
 }
};
}
