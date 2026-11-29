#pragma once
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include <safetyhook.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace thief {
// 163ce30 builds the screen-space sun-shadow constants from each cascade's
// relative VP (+1c0) and the raster camera's relative world matrix (+180).
// Cascades are shared/prepared once, while raster origins change per eye.
// Supply private cascade records with VP relative to this eye. The native
// builder then produces BOTH forward and inverse transforms consistently.
struct SunShadowViews {
 struct alignas(64) Camera {std::array<unsigned char,0x200> bytes{};};
 struct Scratch {std::array<Camera,8> cameras;std::array<uintptr_t,8> pointers;};
 inline static uintptr_t imageBase{};
 static void buildMatrices(safetyhook::Context& c){
  static std::atomic<unsigned> visits{};
  const auto visit=++visits;
  if(visit<=2)logf("sun shadow builder reached params=%p camera=%p sources=%p zero=%llu",(void*)c.r14,(void*)c.r15,(void*)c.r12,c.r13);
  NativeTemporalSample sample{};
  if(!nativeEyeTemporalSample(c.r14,sample))return;
  uintptr_t camera{};unsigned char eyeFlag{};std::array<float,3> origin{};
  if(c.r12!=imageBase+gameRva(0x6515450,0x66c0ba0)||c.r13!=0||
     !readField(c.r14+gameRva(0x108b0,0x10910),camera)||camera!=c.r15||
     !readField(camera+0x3e3,eyeFlag)||eyeFlag!=1||
     !readField(camera+0x240,origin)){
   static std::atomic<unsigned> rejects{};if(++rejects<=4)
    logf("sun shadow eye matrices identity declined frame=%llu eye=%u camera=%p expected=%p flag=%u sources=%p zero=%llu",sample.frame,sample.eye,(void*)c.r15,(void*)camera,eyeFlag,(void*)c.r12,c.r13);
   return;
  }
  for(float v:origin)if(!std::isfinite(v))return;
  // Native code reads the table synchronously, does not retain the pointers,
  // and restores R12 on return. Each worker owns its own scratch storage.
  thread_local Scratch scratch{};
  std::array<uintptr_t,8> original{};
  if(!readField(c.r12,original))return;
  unsigned changed{};std::array<float,8> translationChange{};
  for(unsigned cascade=0;cascade<8;++cascade){
   auto& bytes=scratch.cameras[cascade].bytes;
   if(!readMemory(original[cascade],bytes.data(),bytes.size()))return;
   scratch.pointers[cascade]=reinterpret_cast<uintptr_t>(bytes.data());
   std::array<float,16> full{},relative{};
   memcpy(full.data(),bytes.data()+0xc0,64);
   memcpy(relative.data(),bytes.data()+0x1c0,64);
   bool valid=true;
   for(unsigned i=0;i<16;++i)valid&=std::isfinite(full[i])&&std::isfinite(relative[i]);
   // Inactive slots may be empty; preserve them. Active sun cameras are
   // affine/orthographic. Only translation is allowed to differ by origin.
   for(unsigned i=0;i<12;++i)valid&=std::abs(full[i]-relative[i])<1e-5f;
   valid&=std::abs(full[3])<1e-6f&&std::abs(full[7])<1e-6f&&
          std::abs(full[11])<1e-6f&&std::abs(full[15]-1)<1e-5f&&
          std::abs(relative[15]-1)<1e-5f;
   if(!valid)continue;
   // Native row-vector notation: relativeVP = Translation(eyeOrigin)*fullVP.
   // Use full VP, not +240: native shadow-camera +240 is zero even when its
   // relative VP retains an older origin (confirmed in the live audit).
   for(unsigned column=0;column<3;++column){
    double value=full[12+column];
    for(unsigned axis=0;axis<3;++axis)value+=double(origin[axis])*full[axis*4+column];
    const float corrected=float(value);
    if(!std::isfinite(corrected))return;
    translationChange[cascade]=std::max(translationChange[cascade],std::abs(corrected-relative[12+column]));
    relative[12+column]=corrected;
   }
   memcpy(bytes.data()+0x1c0,relative.data(),64);++changed;
  }
  if(!changed)return;
  c.r12=reinterpret_cast<uintptr_t>(scratch.pointers.data());
  static std::array<std::atomic<unsigned>,2> reports{};
  if(sample.eye<2){const auto n=++reports[sample.eye];if(n<=3||n%1800==0)
   logf("sun shadow eye matrices frame=%llu eye=%u cascades=%u origin=(%.5f %.5f %.5f) translationDelta=(%.7f %.7f %.7f %.7f); private sources before native forward/inverse construction",
    sample.frame,sample.eye,changed,origin[0],origin[1],origin[2],
    translationChange[0],translationChange[1],translationChange[2],translationChange[3]);}
 }
 static void install(uintptr_t base){
  const std::array<unsigned char,14> expected{0x4d,0x8b,0xcd,0x4c,0x8d,0x83,0x50,0x01,0,0,0x4b,0x8b,0x04,0xcc};
  std::array<unsigned char,14> code{};
  if(!readField(base+gameRva(0x163d77a,0x173140a),code)||code!=expected){logf("sun shadow eye matrices hook refused: native signature mismatch");return;}
  imageBase=base;
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x163d77a,0x173140a)),buildMatrices));
  logf("sun shadow eye matrices hook installed=%d; native resolve only, shared cascades and atlas unchanged",bool(*hook));
 }
};
}
