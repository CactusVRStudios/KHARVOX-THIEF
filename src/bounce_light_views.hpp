#pragma once
#include "bounce_light_policy.hpp"
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include <safetyhook.hpp>
#include <mutex>
#include <atomic>

namespace thief {
class BounceLightViews {
 inline static BouncePairSeeds seeds;
 inline static std::mutex seedMutex;
 static bool sample(NativeTemporalSample& out,uintptr_t& params,uintptr_t& camera){
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  params=reinterpret_cast<uintptr_t(*)()>(base+gameRva(0x1520fc0,0x160c120))();
  return nativeEyeTemporalSample(params,out)&&out.eye<2&&readField(params+gameRva(0x108b0,0x10910),camera)&&camera;
 }
 static void reconstruction(uintptr_t data,uintptr_t suppliedCamera,bool low){
  NativeTemporalSample s{};uintptr_t params{},camera{};
  if(!sample(s,params,camera)||(suppliedCamera&&suppliedCamera!=camera))return;
  std::array<float,16> p{},world{};std::array<float,4> screen{};std::array<float,12> rows{};
  const auto offset=low?0x40u:0x30u;
  if(!readField(camera,world)||!readField(camera+0x80,p)||!readField(data+0x10,screen)||!readField(data+offset,rows))return;
  if(!correctBounceReconstruction(rows.data(),screen,p,world))return;
  // This is the native job's fresh CPU allocation/stack, before its GPU upload.
  // Never change a camera, shared viewport or normal transform.
  for(unsigned r=0;r<3;++r)memcpy(reinterpret_cast<void*>(data+offset+8+r*16),&rows[r*4+2],4);
  static std::atomic<unsigned> counts[2][2]{};auto n=++counts[low][s.eye];
  if(n<=2||n%7200==0)logf("bounce eye reconstruction frame=%llu eye=%u low=%d count=%u shift=(%.6f %.6f)",s.frame,s.eye,low,n,p[8],p[9]);
 }
 static void high(safetyhook::Context& c){reconstruction(c.rax,c.rbx,false);}
 static void low(safetyhook::Context& c){reconstruction(c.rsp+0x290,0,true);}
 static void vpl(safetyhook::Context& c){
  NativeTemporalSample s{};uintptr_t params{},camera{};
  if(!sample(s,params,camera))return;
  std::array<unsigned char,224> data{};if(!readField(c.rax,data))return;
  uint32_t before{},after{};memcpy(&before,data.data()+0xc8,4);
  {std::lock_guard lock(seedMutex);if(!seeds.apply(s.frame,s.epoch,params,s.eye,data))return;}
  memcpy(&after,data.data()+0xc8,4);memcpy(reinterpret_cast<void*>(c.rax+0xc8),&after,4);
  static std::atomic<unsigned> counts[2]{};auto n=++counts[s.eye];
  if(n<=2||n%7200==0)logf("bounce paired VPL sampling frame=%llu eye=%u nativeSeed=%08x pairedSeed=%08x count=%u",s.frame,s.eye,before,after,n);
 }
public:
 static bool install(uintptr_t base){
  struct Site{uintptr_t rva;std::array<unsigned char,7> signature;void(*callback)(safetyhook::Context&);};
  const Site u4Sites[]{
   {0x18954c0,{0x48,0x8b,0x15,0x29,0x3a,0xd9,0x04},high},
   {0x1894d9d,{0xc5,0xfc,0x10,0x84,0x24,0x90,0x02},low},
   {0x1895f13,{0x45,0x33,0xed,0x4c,0x8b,0xe0,0x4c},vpl}};
  const Site tllSites[]{
   {0x1991e70,{0x48,0x8b,0x15,0xf9,0xb1,0xe4,0x4},high},
   {0x199174d,{0xc5,0xfc,0x10,0x84,0x24,0x90,0x2},low},
   {0x19928c3,{0x45,0x33,0xed,0x4c,0x8b,0xe0,0x4c},vpl}};
  const auto& sites=lostLegacy()?tllSites:u4Sites;
  for(const auto& site:sites){std::array<unsigned char,7> bytes{};if(!readField(base+site.rva,bytes)||bytes!=site.signature){logf("bounce eye hooks refused: signature rva=%llx",site.rva);return false;}}
  auto* hooks=new std::array<safetyhook::MidHook,3>;
  for(unsigned i=0;i<hooks->size();++i){(*hooks)[i]=safetyhook::create_mid(reinterpret_cast<void*>(base+sites[i].rva),sites[i].callback);
   if(!(*hooks)[i]){for(auto& h:*hooks)h.reset();delete hooks;return false;}}
  logf("bounce eye hooks installed=1; off-axis reconstruction and pair-coherent VPL samples, native lighting retained");return true;
 }
};
}
