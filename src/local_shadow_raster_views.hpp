#pragma once
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <cmath>

namespace thief {
// MeshInstance::Update subtracts FrameParams.primaryCamera.position from
// ObjectToAltWorld for BOTH color and shadow rendering. Shadow SceneViews
// retain their once-prepared relative VP. Rebase the native viewport upload,
// preserving the absolute light camera, atlas, culling and all shadow draws.
class LocalShadowRasterViews {
 struct alignas(64) Constants {std::array<unsigned char,0x430> bytes;};
 struct Pending {uintptr_t job{},source{},replacement{};uint64_t frame{};unsigned eye{};};
 enum class Path : unsigned {Spot,Sun,SunMain,Omni,Rain,Reflective,Count};
 static const char* name(Path p){constexpr const char* names[]{"spot","sun","sun-main","omni","rain","reflective"};return names[unsigned(p)];}
 static constexpr unsigned capacity=512;
 inline static std::array<Constants,capacity>* pools[2]{};
 inline static std::atomic<LocalShadowRasterViews*> active{};
 inline static bool installed{};
 inline static bool extendedInstalled{};
 uintptr_t params{},camera{};unsigned eye{};
 std::atomic<unsigned> count{};
 std::atomic<bool> failed{};
 bool bound{};
 static Pending& pending(){thread_local Pending p;return p;}
 static uintptr_t copyForEye(uintptr_t jobParams,uintptr_t shadowCamera,uintptr_t source,Path path,bool draw,NativeTemporalSample& sample){
  auto* self=active.load(std::memory_order_acquire);if(!self)return 0;
  const auto reject=[&](unsigned reason){static std::array<std::atomic<unsigned>,unsigned(Path::Count)*4> reports{};
   if(++reports[unsigned(path)*4+reason]<=2)logf("shadow raster declined path=%s reason=%u eye=%u camera=%p constants=%p",name(path),reason,self->eye,(void*)shadowCamera,(void*)source);};
  uintptr_t jobCamera{};
  if(jobParams!=self->params||
     !nativeEyeTemporalSample(jobParams,sample)||sample.eye!=self->eye||
     !readField(jobParams+gameRva(0x108b0,0x10910),jobCamera)||jobCamera!=self->camera){reject(0);return 0;}
  std::array<float,16> full{},relative{},packed{};
  std::array<float,3> origin{};
  if(!readField(shadowCamera+0xc0,full)||!readField(shadowCamera+0x1c0,relative)||
     !readField(source+0x200,packed)||!readField(jobCamera+0x380,origin)){reject(1);return 0;}
  for(float f:origin)if(!std::isfinite(f)){reject(2);return 0;}
  for(unsigned r=0;r<4;++r)for(unsigned col=0;col<4;++col){
   const unsigned i=4*r+col;
   if(!std::isfinite(full[i])||!std::isfinite(relative[i])||
      packed[4*col+r]!=relative[i]||(i<12&&std::abs(full[i]-relative[i])>1e-5f)){reject(3);return 0;}
  }
  float change{};
  for(unsigned col=0;col<4;++col){
   double v=full[12+col];
   for(unsigned axis=0;axis<3;++axis)v+=double(origin[axis])*full[axis*4+col];
   if(!std::isfinite(v))return 0;
   change=std::max(change,std::abs(float(v)-relative[12+col]));
   packed[4*col+3]=float(v);
  }
  const auto index=self->count.fetch_add(1);
  if(index>=capacity){self->failed=true;return 0;}
  auto& copy=(*pools[self->eye])[index];
  if(!readMemory(source,copy.bytes.data(),copy.bytes.size())){self->failed=true;return 0;}
  memcpy(copy.bytes.data()+0x200,packed.data(),64);
  const auto result=reinterpret_cast<uintptr_t>(copy.bytes.data());
  static std::array<std::atomic<unsigned>,unsigned(Path::Count)*4> reports{};
  const auto n=++reports[unsigned(path)*4+self->eye*2+unsigned(draw)];if(n<=3||n%7200==0)
   logf("shadow raster origin path=%s stage=%s frame=%llu eye=%u camera=%p constants=%p->%p translationDelta=%.7f; relative VP only, shadows retained",
    name(path),draw?"draw":"upload",sample.frame,sample.eye,(void*)shadowCamera,(void*)source,(void*)result,change);
  return result;
 }
 static void selectUpload(safetyhook::Context& c){
  auto& next=pending();next={};
  if(!active.load(std::memory_order_acquire))return;
  uintptr_t params{},source{};NativeTemporalSample sample{};
  if(!readField(c.r14+0xa8,params)||!readField(c.rsi+0x30,source)||source!=c.rdx)return;
  const auto replacement=copyForEye(params,c.rbp,source,Path::Spot,false,sample);
  if(!replacement)return;
  next={c.r14,source,replacement,sample.frame,sample.eye};c.rdx=replacement;
 }
 static void selectDraw(safetyhook::Context& c){
  const auto p=pending();pending()={};
  auto* self=active.load(std::memory_order_acquire);NativeTemporalSample sample{};
  if(!self||!p.replacement||p.job!=c.r14||p.source!=c.rsi||p.eye!=self->eye||
     !nativeEyeTemporalSample(self->params,sample)||sample.frame!=p.frame||sample.eye!=p.eye)return;
  // Native worker reloads SceneView.constants after compiling its first
  // table. Supply the SAME immutable copy to the subsequent mesh draw too.
  c.rsi=p.replacement;
  static std::array<std::atomic<unsigned>,2> reports{};
  if(++reports[p.eye]<=3)logf("local shadow raster draw matched frame=%llu eye=%u job=%p constants=%p",p.frame,p.eye,(void*)p.job,(void*)p.replacement);
 }
 template<Path path> static void otherUpload(safetyhook::Context& c){
  if(!extendedInstalled||!active.load(std::memory_order_acquire))return;
  uintptr_t job{},shadowCamera{},params{},firstProvider{};
  if constexpr(path==Path::Sun){job=c.r14;shadowCamera=c.rsi;}
  if constexpr(path==Path::Omni){job=c.r14;shadowCamera=c.rbp;}
  if constexpr(path==Path::Rain){job=c.rsi;if(!readField(c.rdi+0x1468,shadowCamera))return;}
  if constexpr(path==Path::Reflective){job=c.rbx;if(!readField(c.rdi+0x28,shadowCamera))return;}
  // Each verified call site constructs its own six-pointer provider array on
  // the worker stack. Replace only its viewport entry, never shared tables.
  if(!readField(job+0xa8,params)||!readField(c.r8,firstProvider)||firstProvider!=c.rdx)return;
  NativeTemporalSample sample{};
  const auto replacement=copyForEye(params,shadowCamera,c.rdx,path,false,sample);
  if(!replacement)return;
  memcpy(reinterpret_cast<void*>(c.r8),&replacement,sizeof(replacement));c.rdx=replacement;
 }
 template<Path path> static void otherDraw(safetyhook::Context& c){
  if(!extendedInstalled||!active.load(std::memory_order_acquire))return;
  // Before CALL1775c20: arguments6/7/11 are shadow camera, viewport, params.
  // Covers the additional main-view caster pass into the same sun cascade.
  uintptr_t params{},shadowCamera{},source{};NativeTemporalSample sample{};
  if(!readField(c.rsp+0x28,shadowCamera)||!readField(c.rsp+0x30,source)||!readField(c.rsp+0x50,params))return;
  const auto replacement=copyForEye(params,shadowCamera,source,path,true,sample);
  if(replacement)memcpy(reinterpret_cast<void*>(c.rsp+0x30),&replacement,sizeof(replacement));
 }
 static void installExtended(uintptr_t base){
  using Handler=void(*)(safetyhook::Context&);
  struct Site {uintptr_t rva,target;Handler handler;};
  const Site sites[]{
   {gameRva(0x156ccba,0x1657eaf),gameRva(0x15a1b40,0x168d3e0),otherUpload<Path::Sun>},{gameRva(0x156ce83,0x1658078),gameRva(0x1775c20,0x186c8a0),otherDraw<Path::Sun>},
   {gameRva(0x156d038,0x1658238),gameRva(0x1775c20,0x186c8a0),otherDraw<Path::SunMain>},
   {gameRva(0x156e4e8,0x16596ed),gameRva(0x15a1b40,0x168d3e0),otherUpload<Path::Omni>},{gameRva(0x156e609,0x165980e),gameRva(0x1775c20,0x186c8a0),otherDraw<Path::Omni>},
   {gameRva(0x156dda6,0x1658fab),gameRva(0x15a1b40,0x168d3e0),otherUpload<Path::Rain>},{gameRva(0x156decd,0x16590d2),gameRva(0x1775c20,0x186c8a0),otherDraw<Path::Rain>},
   {gameRva(0x156d98d,0x1658b92),gameRva(0x15a1b40,0x168d3e0),otherUpload<Path::Reflective>},{gameRva(0x156dac0,0x1658cc5),gameRva(0x1775c20,0x186c8a0),otherDraw<Path::Reflective>}};
  for(const auto& s:sites){
   std::array<unsigned char,5> code{};int32_t displacement{};
   if(!readField(base+s.rva,code)||code[0]!=0xe8){logf("shadow raster family hooks refused: call signature at %llx",s.rva);return;}
   memcpy(&displacement,code.data()+1,4);
   if(int64_t(s.rva)+5+displacement!=int64_t(s.target)){logf("shadow raster family hooks refused: target at %llx",s.rva);return;}
  }
  auto* hooks=new std::array<safetyhook::MidHook,std::size(sites)>;
  for(unsigned i=0;i<hooks->size();++i){
   (*hooks)[i]=safetyhook::create_mid(reinterpret_cast<void*>(base+sites[i].rva),sites[i].handler);
   if(!(*hooks)[i]){for(auto& h:*hooks)h.reset();logf("shadow raster family hooks rolled back at %llx",sites[i].rva);return;}
  }
  extendedInstalled=true;
  logf("shadow raster family hooks installed=1; sun/sun-main/omni/rain/reflective, original scene cameras and shadows retained");
 }
public:
 bool apply(uintptr_t p,uintptr_t cam,unsigned e){
  if(!installed)return true;
  if(e>=2)return false;
  if(!pools[e])pools[e]=new std::array<Constants,capacity>;
  params=p;camera=cam;eye=e;count=0;failed=false;
  LocalShadowRasterViews* empty=nullptr;
  bound=active.compare_exchange_strong(empty,this,std::memory_order_release);return bound;
 }
 bool restore(){
  if(!bound)return true;
  auto* expected=this;const bool ok=active.compare_exchange_strong(expected,nullptr,std::memory_order_acq_rel);
  bound=false;return ok&&!failed.load();
 }
 ~LocalShadowRasterViews(){restore();}
 static void install(uintptr_t base){
  const std::array<unsigned char,8> a{0x48,0x89,0x94,0x24,0xd8,0,0,0};
  const std::array<unsigned char,8> b{0x41,0x0f,0xb6,0x81,0x81,0,0,0};
  std::array<unsigned char,8> x{},y{};
  if(!readField(base+gameRva(0x156e07d,0x165927d),x)||x!=a||!readField(base+gameRva(0x156e12f,0x1659334),y)||y!=b){
   logf("local shadow raster origin hooks refused: worker signature");return;
  }
  auto* upload=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x156e07d,0x165927d)),selectUpload));
  auto* draw=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x156e12f,0x1659334)),selectDraw));
  installed=bool(*upload)&&bool(*draw);
  if(!installed){upload->reset();draw->reset();}
  logf("local shadow raster origin hooks installed=%d; per-eye immutable viewport constants, native shadows enabled",installed);
  if(installed)installExtended(base);
 }
};
}
