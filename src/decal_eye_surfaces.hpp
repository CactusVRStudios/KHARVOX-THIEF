#pragma once
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include "decal_surface_copy.hpp"
#include "decal_shader_identity.hpp"
#include <safetyhook.hpp>
#include <wrl/client.h>
#include <array>
#include <atomic>

namespace thief {
// Verified against the city-tower rough dirt shader. Keep other decal passes,
// native mono rendering and baseline captures outside this compatibility fix.
// EyeBinding retains this scope until the native recording jobs have retired.
class DecalEyeSurfaces {
 inline static std::atomic<DecalEyeSurfaces*> active{};
 inline static bool installed{};
 uintptr_t params{};
 unsigned eye{};
 bool bound{};
 std::atomic<uintptr_t> source{},destination{};
 std::atomic<uint64_t> preparedFrame{UINT64_MAX};

 static uintptr_t pointer(uintptr_t address){uintptr_t value{};readField(address,value);return value;}
 static bool nativeObject(uintptr_t address){
  const auto vtable=pointer(address);HMODULE owner{};
  return vtable&&GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
   reinterpret_cast<LPCWSTR>(vtable),&owner)&&
   (owner==GetModuleHandleW(L"D3D12Core.dll")||owner==GetModuleHandleW(L"d3d12.dll"));
 }
 static void prepare(safetyhook::Context& c){
  auto* self=active.load(std::memory_order_acquire);if(!self)return;
  const auto p=pointer(c.r15+8);NativeTemporalSample sample{};
  if(p!=self->params||!nativeEyeTemporalSample(p,sample)||sample.eye!=self->eye||sample.baseline)return;
  // MainDrawCore's stack-local RuntimeTextureTable, provider #5. Logical
  // GBuffer0 and GBuffer0Copy are texture slots21/25, wrappers contain +8 COM.
  const auto provider=pointer(c.r8+5*8);
  self->source.store(pointer(pointer(provider+21*8)+8),std::memory_order_relaxed);
  self->destination.store(pointer(pointer(provider+25*8)+8),std::memory_order_relaxed);
  self->preparedFrame.store(sample.frame,std::memory_order_release);
 }
 static bool trackedStates(uintptr_t tracker,uintptr_t source,uintptr_t destination,
  unsigned& sourceState,unsigned& destinationState){
  uint32_t count{},states{};
  if(!readField(tracker+0x2000,count)||!count||count>1024||
     !readField(tracker+0xc008,states)||states!=count)return false;
  std::array<uintptr_t,1024> resources{};
  if(!readMemory(tracker,resources.data(),count*sizeof(uintptr_t)))return false;
  bool a{},b{};
  for(unsigned i=0;i<count;++i){
   if(resources[i]==source)a=readField(tracker+0x2008+i*40,sourceState);
   if(resources[i]==destination)b=readField(tracker+0x2008+i*40,destinationState);
  }
  return a&&b;
 }
 static void declined(const char* reason,unsigned eye){
  static std::atomic<unsigned> reports{};
  if(++reports<=6)logf("decal surface refresh declined eye=%u: %s; native draw retained",eye,reason);
 }
 static void draw(safetyhook::Context& c){
  auto* self=active.load(std::memory_order_acquire);if(!self)return;
  // DXBC magic plus container checksum, not a material-name substring. The
  // same material also has a depth prepass that must never receive this copy.
  if(!isRoughDirtDecalShader(c.rsi))return;
  NativeTemporalSample sample{};
  if(!nativeEyeTemporalSample(self->params,sample)||sample.eye!=self->eye||sample.baseline||
     self->preparedFrame.load(std::memory_order_acquire)!=sample.frame)return;
  const auto src=self->source.load(std::memory_order_relaxed),dst=self->destination.load(std::memory_order_relaxed);
  const auto wrapper=pointer(c.r15+0x120),commandList=pointer(wrapper+8);
  unsigned sourceState{},destinationState{};
  if(!src||!dst||src==dst||!trackedStates(wrapper+0xa8,src,dst,sourceState,destinationState)){
   declined("unavailable surfaces or native state tracking",self->eye);return;
  }
  if(!nativeObject(src)||!nativeObject(dst)||!nativeObject(commandList)){
   declined("unrecognized D3D12 object",self->eye);return;
  }
  // Native wrappers are untyped. Verify COM interfaces before any typed call;
  // a heap/resource pointer mix-up would otherwise invoke the wrong vtable.
  Microsoft::WRL::ComPtr<ID3D12Resource> a,b;
  Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list;
  if(FAILED(reinterpret_cast<IUnknown*>(src)->QueryInterface(IID_PPV_ARGS(&a)))||
     FAILED(reinterpret_cast<IUnknown*>(dst)->QueryInterface(IID_PPV_ARGS(&b)))||
     FAILED(reinterpret_cast<IUnknown*>(commandList)->QueryInterface(IID_PPV_ARGS(&list)))){
   declined("D3D12 interface mismatch",self->eye);return;
  }
  if(!refreshDecalSurfaceCopy(list.Get(),a.Get(),b.Get(),D3D12_RESOURCE_STATES(sourceState),D3D12_RESOURCE_STATES(destinationState))){
   declined("surface description or resource state mismatch",self->eye);return;
  }
  static std::array<std::atomic<unsigned>,2> reports{};const auto n=++reports[self->eye];
  if(n<=2||n%14400==0)logf("decal surface refreshed frame=%llu eye=%u copies=%u; current GBuffer0, native states restored",sample.frame,self->eye,n);
 }
public:
 bool apply(uintptr_t p,unsigned e){
  if(!installed)return true;
  if(!p||e>=2)return false;
  params=p;eye=e;source=0;destination=0;preparedFrame=UINT64_MAX;
  DecalEyeSurfaces* empty=nullptr;
  bound=active.compare_exchange_strong(empty,this,std::memory_order_release);return bound;
 }
 bool restore(){
  if(!bound)return true;
  auto* expected=this;const bool ok=active.compare_exchange_strong(expected,nullptr,std::memory_order_acq_rel);
  bound=false;return ok;
 }
 ~DecalEyeSurfaces(){restore();}
 static void install(uintptr_t base){
  const auto prepareExpected=lostLegacy()?std::array<unsigned char,5>{0xe8,0x2,0xb1,0x2,0x0}:std::array<unsigned char,5>{0xe8,0x1c,0xb0,0x02,0};
  const auto drawExpected=lostLegacy()?std::array<unsigned char,11>{0x41,0x8b,0xbc,0x24,0xa4,0x0,0x0,0x0,0x49,0x8b,0x87}:std::array<unsigned char,11>{0x41,0x8b,0x3c,0x24,0x49,0x8b,0x87,0x20,0x01,0,0};
  std::array<unsigned char,5> a{};std::array<unsigned char,11> b{};
  if(!readField(base+gameRva(0x1576b1f,0x16622d9),a)||a!=prepareExpected||!readField(base+gameRva(0x1787e0d,0x187e9ed),b)||b!=drawExpected){
   logf("decal surface hook refused: native call signature");return;
  }
  auto* before=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x1576b1f,0x16622d9)),prepare));
  auto* consumer=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x1787e0d,0x187e9ed)),draw));
  installed=bool(*before)&&bool(*consumer);if(!installed){before->reset();consumer->reset();}
  logf("decal surface hook installed=%d; refresh rough dirt normals after mesh blending for each native eye",installed);
 }
};
}
