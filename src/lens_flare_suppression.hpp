#pragma once
#include "native_color_capture.hpp"
#include "scene_state.hpp"
#include <safetyhook.hpp>
#include <array>
#include <mutex>

namespace thief {
struct LensFlareSuppression {
 inline static uintptr_t cleanup{};
 static uintptr_t& drawParams(){static thread_local uintptr_t value{};return value;}
 static void enter(safetyhook::Context& c){
  // The effect interface passes frame params in R8 (as in prepare).
  // Capture before the command-context setup call clobbers volatile registers.
  drawParams()=c.r8;
 }
 static void draw(safetyhook::Context& c){
  NativeTemporalSample sample{};
  const auto params=drawParams();drawParams()=0;
  if(!nativeEyeTemporalSample(params,sample)||
     sample.eye>1||sample.baseline||sample.cinema)return;
  // Take the original zero-elements cleanup path. Retain command-context
  // reset, manager cleanup and register restoration. Never zero a shared
  // element count or mutate global game effect settings.
  c.rip=cleanup;
 }
 static void install(uintptr_t base){
  static std::once_flag once;std::call_once(once,[=]{
   const std::array<unsigned char,5> functionEntry{0x40,0x55,0x56,0x41,0x57};
   std::array<unsigned char,5> actualEntry{};
   const std::array<unsigned char,9> entry{0x44,0x39,0xa6,0x30,0x03,0,0,0x76,0x4d};
   const std::array<unsigned char,9> exit{0x48,0x8b,0x7c,0x24,0x58,0x4c,0x89,0x63,0x30};
   std::array<unsigned char,9> actual{};
   if(!readField(base+gameRva(0x1593480,0x167eb00),actualEntry)||actualEntry!=functionEntry||
      !readField(base+gameRva(0x15934c3,0x167eb43),actual)||actual!=entry||
      !readField(base+gameRva(0x1593519,0x167eb99),actual)||actual!=exit){
    logf("lens flare suppression refused: draw/cleanup signature mismatch");return;
   }
   cleanup=base+gameRva(0x1593519,0x167eb99);
   auto entryHook=safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x1593480,0x167eb00)),enter);
   if(!entryHook){logf("lens flare suppression refused: entry hook creation failed");return;}
   auto hook=safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x15934c3,0x167eb43)),draw);
   if(!hook){logf("lens flare suppression refused: hook creation failed");return;}
   new safetyhook::MidHook(std::move(hook));
   new safetyhook::MidHook(std::move(entryHook));
   logf("lens flare suppression installed v2; entry frame params, Full VR eyes only, cinema/mono/baseline unchanged");
  });
 }
};
}
