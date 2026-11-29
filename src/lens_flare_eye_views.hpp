#pragma once
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include "lens_flare_projection.hpp"
#include <safetyhook.hpp>
#include <atomic>

namespace thief {
class LensFlareEyeViews {
 struct Context {
  uintptr_t manager{},camera{};uint64_t frame{};unsigned eye{},sources{},elements{};
  LensFlareProjection projection{};bool active{},sourceCentered{};
 };
 static Context& local(){static thread_local Context c;return c;}
 static void begin(safetyhook::Context& c){
  auto& state=local();state={};
  // 1593338: manager sizes have just been populated; all subsequent native
  // source/element preparation is synchronous on this worker. No shared
  // manager/camera/history/texture is changed by these hooks.
  NativeTemporalSample sample{};uintptr_t view{},camera{},activeCamera{};
  std::array<float,16> projection{};std::array<unsigned,2> size{};
  if(!nativeEyeTemporalSample(c.rdi,sample)||
     !readField(c.rbp+0x18,view)||!readField(view+0x28,camera)||
     !readField(c.rdi+gameRva(0x108b0,0x10910),activeCamera)||camera!=activeCamera||
     !readField(c.rbx+0x608,size)||!readField(camera+0x250,projection))return;
  // +250 is unjittered: DLSS sample jitter must not move the optical center.
  auto corrected=LensFlareProjection::make(projection,size[0],size[1]);
  if(!corrected)return;
  state.manager=c.rbx;state.camera=camera;state.frame=sample.frame;state.eye=sample.eye;
  state.projection=*corrected;state.active=true;
 }
 static void source(safetyhook::Context& c){
  auto& state=local();state.sourceCentered=false;
  // After the source's full homogeneous projection/divide, BEFORE its native
  // radial falloff and layout. The separate depth/occlusion projection in
  // 1593a80 remains untouched and continues sampling the real eye coordinates.
  if(!state.active||state.manager!=c.r12||state.camera!=c.rdi)return;
  if(state.projection.center(c.xmm4.f32[0],c.xmm4.f32[1])){
   state.sourceCentered=true;++state.sources;
  }
 }
 static void element(safetyhook::Context& c){
  auto& state=local();if(!state.active||!state.sourceCentered||state.manager!=c.rsi)return;
  uintptr_t caller{};const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  // Only the element calls from the corrected source. Other native callers
  // (debug/world-light geometry) must never inherit this correction.
  if(!readField(c.rsp+0x1d8,caller)||caller!=base+gameRva(0x1595c8b,0x168138e))return;
  unsigned short type{};std::array<float,2> center{};
  if(!readField(c.r14+0x58,type)||type>3||!readField(c.rsp+0x30,center))return;
  // Type3 has an explicit viewport position, rather than radial source layout.
  if(type==3)return;
  if(!state.projection.restore(center[0],center[1]))return;
  memcpy(reinterpret_cast<void*>(c.rsp+0x30),center.data(),sizeof(center));++state.elements;
 }
 static void end(safetyhook::Context& c){
  auto& state=local();if(state.active&&state.manager==c.rbx){
   static std::atomic<unsigned> reports[2]{};const auto n=reports[state.eye&1].fetch_add(1);
   if(n<2||n%3600==0)logf("lens flare optical center eye=%u frame=%llu sources=%u elements=%u shift=(%.6f %.6f) pixels=(%.3f %.3f); native eye preparation/occlusion retained",
    state.eye,state.frame,state.sources,state.elements,state.projection.x,state.projection.y,state.projection.pixelX,state.projection.pixelY);
  }
  state={};
 }
public:
 static bool install(uintptr_t base){
  struct Site {uintptr_t rva;const char* bytes;unsigned size;void(*callback)(safetyhook::Context&);};
  const Site u4Sites[]{
   {0x1593338,"\x48\x8b\xb7\x18\x09\x01\x00",7,begin},
   {0x1595a21,"\xc5\xd8\xc6\xcc\x00",5,source},
   {0x1595ed0,"\xc5\xfc\x10\x05\x48\x20\x50\x01",8,element},
   {0x159346d,"\x48\x83\xc4\x30\x41\x5e",6,end}};
  const Site tllSites[]{
   {0x167e9b8,"\x48\x8b\xb7\x78\x09\x01\x00",7,begin},
   {0x16810a5,"\xc5\xd8\xc6\xcc\x00",5,source},
   {0x16815d0,"\xc5\xfc\x10\x05\x08\xfd\x56\x01",8,element},
   {0x167eaed,"\x48\x83\xc4\x30\x41\x5e",6,end}};
  const auto& sites=lostLegacy()?tllSites:u4Sites;
  std::array<unsigned char,8> actual{};
  for(const auto& s:sites)if(!readMemory(base+s.rva,actual.data(),s.size)||memcmp(actual.data(),s.bytes,s.size)){
   logf("lens flare optical-center hook refused: signature rva=%zx",s.rva);return false;
  }
  auto* hooks=new std::array<safetyhook::MidHook,4>;
  for(unsigned i=0;i<hooks->size();++i){
   (*hooks)[i]=safetyhook::create_mid(reinterpret_cast<void*>(base+sites[i].rva),sites[i].callback);
   if(!(*hooks)[i]){for(auto& h:*hooks)h.reset();delete hooks;logf("lens flare optical-center hook creation failed");return false;}
  }
  logf("lens flare optical-center hooks installed=1; private per-worker radial layout, no extra pass/copy/wait");return true;
 }
};
}
