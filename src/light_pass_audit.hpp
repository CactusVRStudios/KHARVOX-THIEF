#pragma once
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <mutex>

namespace thief {
// Short, read-only comparison of the native light paths in the two real eyes.
// No pass is replayed, disabled or redirected by this observer.
class LightPassAudit {
 inline static std::mutex mutex;
 inline static std::atomic<bool> enabled{};
 inline static unsigned samples[2]{};
 struct Eye {uint64_t frame{};std::array<unsigned,8> count{};};
 inline static std::array<Eye,2> eyes{};
 template<unsigned Path> static void visit(safetyhook::Context& c){
  if(!enabled.load(std::memory_order_relaxed))return;
  uint64_t frame{};unsigned eye{};if(!nativeEyeProfilingTag(frame,eye)||eye>1)return;
  std::lock_guard lock(mutex);if(samples[eye]>=64||(samples[eye]>=8&&frame%120))return;
  auto& e=eyes[eye];if(e.frame!=frame){e={};e.frame=frame;}++e.count[Path];
  if(samples[eye]>=2||e.count[Path]>3)return;
  uintptr_t params{},camera{},settings{};uint32_t localLights{},volumeLights{};
  if constexpr(Path==0){
   uintptr_t lighting{},extra{};
   readField(c.rcx+0xa8,params);readField(c.rcx+0x88,lighting);
   readField(lighting+0x680,lighting);readField(lighting+0x70,localLights);
   readField(c.rcx+0xa0,extra);readField(extra+0x458,volumeLights);
  }else if constexpr(Path==1||Path==2)params=c.rdx;
  else if constexpr(Path==3)params=c.r9;
  if(params){readField(params+0x108b0,camera);readField(params+0x108c0,settings);}
  logf("light pass audit frame=%llu eye=%u path=%u call=%u params=%p camera=%p settings=%p lights=(%u %u) args=(%p %p %p %p)",
   frame,eye,Path,e.count[Path],(void*)params,(void*)camera,(void*)settings,localLights,volumeLights,
   (void*)c.rcx,(void*)c.rdx,(void*)c.r8,(void*)c.r9);
 }
public:
 static void install(uintptr_t base){
  wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_LIGHT_PASS_AUDIT",flag,2);if(flag[0]!=L'1')return;
  struct Site {uintptr_t rva;const char* signature;unsigned size;void(*callback)(safetyhook::Context&);};
  const Site sites[]{
   {0x156d090,"\x48\x8b\xc4\x56\x57\x41\x56",7,visit<0>},
   {0x18fce00,"\x40\x56\x41\x56\x48\x81\xec",7,visit<1>},
   {0x18fe290,"\x48\x8b\xc4\x48\x89\x58\x18",7,visit<2>},
   {0x19035e0,"\x40\x53\x56\x57\x41\x54",6,visit<3>},
   {0x1595900,"\x48\x8b\xc4\x53\x55\x56\x57",7,visit<4>},
   {0x1595d10,"\x4c\x8b\xdc",3,visit<5>},
   {0x1594db0,"\x4c\x8b\xdc\x56\x41\x55",6,visit<6>},
   {0x1593480,"\x40\x55\x56\x41\x57",5,visit<7>}};
  std::array<unsigned char,8> code{};
  for(const auto& s:sites)if(!readMemory(base+s.rva,code.data(),s.size)||memcmp(code.data(),s.signature,s.size)){
   logf("light pass audit refused: signature rva=%zx",s.rva);return;
  }
  auto* hooks=new std::array<safetyhook::MidHook,8>;
  for(unsigned i=0;i<hooks->size();++i){
   (*hooks)[i]=safetyhook::create_mid(reinterpret_cast<void*>(base+sites[i].rva),sites[i].callback);
   if(!(*hooks)[i]){for(auto& h:*hooks)h.reset();delete hooks;logf("light pass audit refused: hook creation");return;}
  }
  enabled=true;logf("light pass audit installed; first8 then sparse, max64 eyes each; order worker, volume-clear, fog, volume-lights, flare-source, flare-element, flare-brightness, flare-draw; read-only");
 }
 static void end(uint64_t frame,unsigned eye){
  if(!enabled.load(std::memory_order_relaxed)||eye>1)return;
  std::lock_guard lock(mutex);if(samples[eye]>=64||(samples[eye]>=8&&frame%120))return;
  auto& e=eyes[eye];const std::array<unsigned,8> empty{};const auto& n=e.frame==frame?e.count:empty;
  logf("light pass summary frame=%llu eye=%u sample=%u counts=(%u %u %u %u %u %u %u %u)",frame,eye,++samples[eye],n[0],n[1],n[2],n[3],n[4],n[5],n[6],n[7]);
  if(samples[0]>=64&&samples[1]>=64)enabled=false;
 }
};
}
