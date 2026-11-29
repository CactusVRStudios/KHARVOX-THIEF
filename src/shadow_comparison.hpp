#pragma once
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include "diagnostic_input.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <array>
#include <cmath>

namespace thief {
// Diagnostic only. Changes fresh per-eye upload data, never shared lights,
// atlas contents, saved graphics settings or the native job dependencies.
struct ShadowComparison {
 inline static std::atomic<unsigned> mode{};
 static bool enabled(){static const bool value=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_SHADOW_COMPARISON",flag,2);return flag[0]==L'1';}();return value;}
 static void poll(){
  if(!enabled())return;
  static bool down{};
  const bool pressed=debugHotkeyDown(VK_F12);
  if(pressed&&!down&&diagnosticGameFocused()){
   const auto next=(mode.load()+1)%3;mode.store(next);
   logf("shadow comparison mode=%u (%s); F12 cycles local-shadow attenuation / ambient occlusion / normal; diagnostic only",
    next,next==1?"local shadows neutralized":next==2?"ambient occluders neutralized":"normal");
  }
  down=pressed;
 }
 static void local(uintptr_t record,const NativeTemporalSample& sample){
  if(mode.load()!=1)return;
  float original{};
  if(!readField(record+0xb0,original)||!std::isfinite(original)||original<0||original>1)return;
  // LightDesc.m_intensityInShadow is the lower bound of both spot and
  // omnidirectional shadow visibility (verified in native shader CS329).
  const float fullyLit=1;
  memcpy(reinterpret_cast<void*>(record+0xb0),&fullyLit,4);
  static std::array<unsigned,2> reports{};
  if(sample.eye<2&&++reports[sample.eye]<=2)
   logf("shadow comparison local applied frame=%llu eye=%u floor=%.3f->1",sample.frame,sample.eye,original);
 }
 static void ambient(safetyhook::Context& c){
  NativeTemporalSample sample{};
  if(!nativeEyeTemporalSample(c.r8,sample))return;
  uintptr_t eye{};unsigned char protectedEye{};
  std::array<uint32_t,3> counts{};
  if(!readField(c.r8+0x108b0,eye)||!readField(eye+0x3e3,protectedEye)||protectedEye!=1||
     !readField(c.r9,counts)||counts[0]>1024||counts[1]>1024||counts[2]>3)return;
  static std::array<unsigned,2> reports{};
  if(sample.eye<2&&++reports[sample.eye]<=3){
   std::array<float,4> sourcePos{},eyePos{};
   readField(c.r13+0x380,sourcePos);readField(eye+0x380,eyePos);
   logf("ambient shadow camera audit frame=%llu eye=%u actual=%p used=%p matches=%d counts=(%u %u) resMode=%u positions=(%.5f %.5f %.5f)/(%.5f %.5f %.5f)",
    sample.frame,sample.eye,(void*)eye,(void*)c.r13,eye==c.r13,counts[0],counts[1],counts[2],
    eyePos[0],eyePos[1],eyePos[2],sourcePos[0],sourcePos[1],sourcePos[2]);
  }
  if(mode.load()==2){
   // Native loops still run/clear their outputs; do not skip dispatches or
   // leave previous-eye textures resident. Counts belong to this new upload.
   const uint64_t none=0;memcpy(reinterpret_cast<void*>(c.r9),&none,8);
   static std::array<unsigned,2> applied{};
   if(sample.eye<2&&++applied[sample.eye]<=2)
    logf("shadow comparison ambient applied frame=%llu eye=%u counts=(%u %u)->0",sample.frame,sample.eye,counts[0],counts[1]);
  }
 }
 static void install(uintptr_t base){
  if(!enabled()){logf("shadow isolation diagnostic disabled; all native shadows enabled");return;}
  const std::array<unsigned char,7> expected{0x4d,0x89,0x8e,0x68,0x02,0,0};
  std::array<unsigned char,7> code{};
  if(!readField(base+0x16572c9,code)||code!=expected){logf("ambient shadow camera audit refused: signature");return;}
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x16572c9),ambient));
  logf("shadow comparison installed=%d; normal default, F12 diagnostic; no graphics settings changed",bool(*hook));
 }
};
}
