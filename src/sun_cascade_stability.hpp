#pragma once
#include "sun_cascade_fit.hpp"
#include "scene_state.hpp"
#include "stereo_bridge.hpp"
#include "native_color_capture.hpp"
#include <safetyhook.hpp>
#include <atomic>

namespace thief {
// Scope both hooks to the ONE native sun preparation before eye jobs. Do not
// freeze completed shadow maps or change only the resolve-side matrices.
struct SunCascadeStability {
 struct Scope {uintptr_t params{},source{},target{};uint64_t frame{};};
 inline static thread_local Scope common{},fit{};
 inline static std::atomic<bool> installed{};
 inline static uintptr_t imageBase{};
 static bool context(safetyhook::Context& c,Scope& out){
  out={};if(!installed.load(std::memory_order_relaxed))return false;
  auto rig=stereoRig();
  if(!rig.valid||rig.cinema||GetTickCount64()-rig.locatedAt>150||
     observeScene().kind!=NativeScene::GameplayCandidate)return false;
  uintptr_t camera{},source{};uint64_t frame{};NativeTemporalSample eye{};
  if(nativeEyeTemporalSample(c.r13,eye)||!readField(c.r13,frame)||
     !readField(c.r13+gameRva(0x108b0,0x10910),camera)||!readField(c.rbp-0x50,source)||camera!=source)return false;
  out={c.r13,source,0,frame};return true;
 }
 static void beginCommon(safetyhook::Context& c){context(c,common);}
 static void endCommon(safetyhook::Context&){common={};}
 // Shared 15a8c01 dispatch is owned by RainShadowBasis. Never stack two
 // detours on that instruction. Rain retains its existing singularity guard.
 static void chooseUp(safetyhook::Context& c){
  if(!common.source||c.r10!=common.source||!c.r9)return;
  std::array<float,4> direction{},up{};
  if(!readField(c.r9+0x370,direction)||!stableSunUp(direction.data(),up))return;
  memcpy(&c.xmm4,up.data(),16);
 }
 static void beginFit(safetyhook::Context& c){
  if(!context(c,fit))return;
  // This exact call creates a cascade in the global sun-camera array.
  uintptr_t expected{};
  if(c.r14>=8||!readField(imageBase+gameRva(0x6515450,0x66c0ba0)+c.r14*8,expected)||expected!=c.rcx||c.rdx!=fit.source){fit={};return;}
  fit.target=c.rcx;
  // Native reuse compares bounds and resolution, but not the light basis.
  // Invalidate its fit cache when adopting the new basis (or changing sun).
  struct Cache {uintptr_t target{};std::array<float,12> basis{};};
  thread_local std::array<Cache,8> caches{};
  uintptr_t basisPtr{},cachePtr{};std::array<float,12> basis{};
  if(!readField(c.rsp+0x50,basisPtr)||!readField(c.rsp+0x78,cachePtr)||
     cachePtr!=imageBase+gameRva(0x65154f0,0x66c0c40)+c.r14*0x70||!readField(basisPtr,basis)){fit={};return;}
  auto& old=caches[c.r14];bool changed=old.target!=c.rcx;
  for(unsigned i=0;i<12;++i){if(!std::isfinite(basis[i])){fit={};return;}changed|=std::abs(old.basis[i]-basis[i])>1e-5f;}
  if(changed){const float invalid[2]{-1,-1};memcpy(reinterpret_cast<void*>(cachePtr+0x54),invalid,sizeof(invalid));old={c.rcx,basis};}
 }
 static void endFit(safetyhook::Context&){fit={};}
 static void fitBounds(safetyhook::Context& c){
  if(!fit.target||fit.target!=c.rbx)return;
  std::array<std::array<float,4>,8> corners{};StableSunFit result{};
  if(!readField(c.rbp+(lostLegacy()?0x20:0),corners)||!stableSunFit(corners,result))return;
  // 1981d21: xmm7/xmm4 = XY half extents, xmm9 = light-space center.
  // Native code still computes Z, caches/snaps XY, creates both VP variants,
  // and transforms the caster-culling volume from these SAME fitted bounds.
  const float beforeX=c.xmm7.f32[0],beforeY=c.xmm4.f32[0];
  for(unsigned i=0;i<4;++i){c.xmm7.f32[i]=result.radius;c.xmm4.f32[i]=result.radius;}
  auto& center=lostLegacy()?c.xmm10:c.xmm9;
  center.f32[0]=result.x;center.f32[1]=result.y;
  static std::atomic<unsigned> reports{};const auto n=++reports;
  if(n<=6||n%5400==0)logf("sun cascade stable fit frame=%llu camera=%p halfExtent=(%.5f %.5f)->%.5f center=(%.5f %.5f); world light basis, native depth/culling/texel snapping",fit.frame,(void*)fit.target,beforeX,beforeY,result.radius,result.x,result.y);
 }
 static bool install(uintptr_t base){
  struct Site{uintptr_t rva;std::initializer_list<unsigned char> bytes;void(*callback)(safetyhook::Context&);};
  const Site u4Sites[]{
   {0x163bd76,{0xe8,0xb5,0xcc,0xf6,0xff},beginCommon},
   {0x163bd7b,{0x65,0x48,0x8b,0x04,0x25,0x58,0,0,0},endCommon},
   {0x163bffc,{0xe8,0x4f,0x5b,0x34,0},beginFit},
   {0x163c001,{0x4c,0x8b,0x5d,0xa0},endFit},
   {0x1981d21,{0xc5,0xd0,0xc6,0xc5,0xaa},fitBounds}};
  const Site tllSites[]{
   {0x172fa06,{0xe8,0x65,0x49,0xf6,0xff},beginCommon},
   {0x172fa0b,{0x65,0x48,0x8b,0x4,0x25,0x58,0x0,0x0,0x0},endCommon},
   {0x172fc8c,{0xe8,0x3f,0xd3,0x34,0x0},beginFit},
   {0x172fc91,{0x4c,0x8b,0x5d,0xa0},endFit},
   {0x1a7d1b0,{0xc5,0xd0,0xc6,0xc5,0xaa},fitBounds}};
  const auto& sites=lostLegacy()?tllSites:u4Sites;
  for(const auto& s:sites){std::array<unsigned char,16> actual{};if(!readMemory(base+s.rva,actual.data(),s.bytes.size())||!std::equal(s.bytes.begin(),s.bytes.end(),actual.begin())){logf("sun cascade stability refused signature=%llx",s.rva);return false;}}
  auto* hooks=new std::array<safetyhook::MidHook,5>;
  for(unsigned i=0;i<5;++i){(*hooks)[i]=safetyhook::create_mid(reinterpret_cast<void*>(base+sites[i].rva),sites[i].callback);if(!(*hooks)[i]){delete hooks;return false;}}
  imageBase=base;installed=true;
  logf("sun cascade stability installed=1; gameplay VR only, shared preparation before both eyes, shadows retained");return true;
 }
};
}
