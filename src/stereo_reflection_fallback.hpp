#pragma once
#include "stereo_reflection_policy.hpp"
#include "native_color_capture.hpp"
#include "scene_state.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <mutex>

namespace thief {
// The VR launcher enables the confirmed probe fallback. No user setting or
// runtime comparison key. Apply to world AND cinema stereo; mono/baseline
// keep the original reflection path. Film focus and authored optics stay native.
struct StereoReflectionFallback {
 inline static std::atomic<unsigned> applied[2][2]{},rejected[2]{};
 template<std::size_t N> static void apply(safetyhook::Context& ctx,uintptr_t params){
  NativeTemporalSample sample{};
  if(!nativeEyeTemporalSample(params,sample)||sample.eye>1||sample.baseline||ctx.rax!=ctx.rbx)return;
  std::array<float,N> data{};
  if(!readField(ctx.rbx,data)||!applyStereoReflectionFallback(data,sample.baseline)){
   if(rejected[sample.eye].fetch_add(1)<2)logf("stereo reflection fallback rejected eye=%u frame=%llu; native constants retained",sample.eye,sample.frame);
   return;
  }
  std::memcpy(reinterpret_cast<void*>(ctx.rbx+172),&data[43],4);
  auto count=applied[unsigned(sample.cinema)][sample.eye].fetch_add(1)+1;
  if(count<=2||count%1800==0)logf("stereo reflection fallback applied eye=%u frame=%llu cinema=%d count=%u size=%.0fx%.0f; SSR no-hit, native environment reflections and all shadows retained",sample.eye,sample.frame,sample.cinema,count,data[N-4],data[N-3]);
 }
 static void constants(safetyhook::Context& ctx){
  if(lostLegacy())apply<56>(ctx,ctx.r14);else apply<60>(ctx,ctx.rbp);
 }
 static void install(uintptr_t base){
  static std::once_flag once;std::call_once(once,[=]{
   wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_STEREO_REFLECTION_FALLBACK",flag,2);if(flag[0]!=L'1')return;
   const std::array<unsigned char,16> expected{0xc5,0xfa,0x11,0x8b,static_cast<unsigned char>(lostLegacy()?0xdc:0xec),0,0,0,0x48,0x8b,0x8c,0x24,0x80,0,0,0};
   std::array<unsigned char,16> actual{};
   if(!readField(base+gameRva(0x18ecb96,0x19e8033),actual)||actual!=expected){logf("stereo reflection fallback refused: completed SSR constants signature");return;}
   auto hook=safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x18ecb9e,0x19e803b)),constants);
   if(hook)new safetyhook::MidHook(std::move(hook));else{logf("stereo reflection fallback installation failed");return;}
   logf("stereo reflection fallback installed; gameplay and cinema eyes; mono/baseline native; loses SSR-only reflected objects, preserves shadows and authored film focus");
  });
 }
};
}
