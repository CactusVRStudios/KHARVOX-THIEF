#pragma once
#include "shadow_basis.hpp"
#include "sun_cascade_stability.hpp"
#include "scene_state.hpp"
#include <safetyhook.hpp>
#include <array>

namespace thief {
struct RainShadowBasis {
 inline static thread_local uintptr_t eyeCamera{};
 struct Scope {
  uintptr_t previous;
  explicit Scope(uintptr_t camera):previous(eyeCamera){eyeCamera=camera;}
  ~Scope(){eyeCamera=previous;}
 };
 static void repairDirection(safetyhook::Context& ctx){
  // 181dff2, immediately before normalization: rdi=source eye, xmm6=raw
  // rain direction, xmm7=range. Keep the supplied range and native fit.
  if(!eyeCamera||ctx.rdi!=eyeCamera||!ctx.rbx)return;
  float direction[4]{};memcpy(direction,&ctx.xmm6,sizeof(direction));
  if(!repairMissingRainDirection(direction))return;
  memcpy(&ctx.xmm6,direction,sizeof(direction));
  static std::atomic<unsigned> reports{};
  if(reports.fetch_add(1)<8)logf("rain shadow missing direction repaired source=%p target=%p range=%.6f; native downward default before normalization",(void*)eyeCamera,(void*)ctx.rbx,ctx.xmm7.f32[0]);
 }
 static void repairChildDirection(safetyhook::Context& ctx){
  // 173fb81 stores a second copy of override+10 for SceneView::Initialize.
  if(!eyeCamera)return;
  float direction[4];memcpy(direction,&ctx.xmm0,sizeof(direction));
  if(repairMissingRainDirection(direction))memcpy(&ctx.xmm0,direction,sizeof(direction));
 }
 static void repair(safetyhook::Context& ctx){
  SunCascadeStability::chooseUp(ctx);
  // 15a8c01: r9=destination shadow camera, r10=source eye, xmm4=up.
  // Only entered within our synchronous 173fac0 -> 181def0 rain-view rebuild.
  if(!eyeCamera||ctx.r10!=eyeCamera||!ctx.r9)return;
  float normal[4]{},up[4]{};
  if(!readMemory(ctx.r9+0x370,normal,sizeof(normal)))return;
  memcpy(up,&ctx.xmm4,sizeof(up));
  if(!repairParallelShadowUp(up,normal))return;
  memcpy(&ctx.xmm4,up,sizeof(up));
  static std::atomic<unsigned> reports{};
  if(reports.fetch_add(1)<8)logf("rain shadow parallel basis repaired source=%p target=%p direction=(%.6f %.6f %.6f) up=(%.0f %.0f %.0f); native fitting and finite checks retained",(void*)eyeCamera,(void*)ctx.r9,normal[0],normal[1],normal[2],up[0],up[1],up[2]);
 }
 static bool install(uintptr_t base){
  const auto expected=lostLegacy()?std::array<unsigned char,8>{0xc5,0x78,0x10,0x2d,0x17,0x8d,0x55,0x01}:std::array<unsigned char,8>{0xc5,0x78,0x10,0x2d,0xe7,0xb5,0x4e,0x01};
  const std::array<unsigned char,5> directionExpected{0xc6,0x44,0x24,0x78,0x00};
  std::array<unsigned char,8> actual{};
  std::array<unsigned char,5> directionActual{};
  if(!readMemory(base+gameRva(0x15a8c01,0x1694541),actual.data(),actual.size())||actual!=expected)return false;
  if(!readMemory(base+gameRva(0x181dff2,0x1915332),directionActual.data(),directionActual.size())||directionActual!=directionExpected)return false;
  const std::array<unsigned char,6> childStore{0xc5,0xf8,0x11,0x44,0x24,0x60};
  std::array<unsigned char,6> actualStore{};
  if(!readMemory(base+gameRva(0x173fb81,0x1833411),actualStore.data(),actualStore.size())||actualStore!=childStore)return false;
  static auto childHook=safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x173fb81,0x1833411)),repairChildDirection);
  if(!childHook)return false;
  auto* directionHook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x181dff2,0x1915332)),repairDirection));
  if(!*directionHook)return false;
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x15a8c01,0x1694541)),repair));
  return bool(*hook);
 }
};
}
