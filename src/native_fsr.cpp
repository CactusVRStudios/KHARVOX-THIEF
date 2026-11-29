// The shipped game's FSR2 ABI, verified at InitializeFsr2 and RenderFsr2.
// The second context gets its own DX12 backend scratch, descriptors and history.
#include "native_dlss.hpp"
#include "native_color_capture.hpp"
#include "renderer_path_probe.hpp"
#include "scene_state.hpp"
#include <safetyhook.hpp>
#include <array>
#include <mutex>

namespace {
struct DxResource {
 ID3D12Resource* texture;
 std::array<unsigned char,0xb0> backend;
};
struct Dispatch {
 ID3D12GraphicsCommandList* list;
 DxResource color,depth,motion,exposure,reactive,composition,output;
 float jitterX,jitterY,motionX,motionY;
 unsigned width,height;
 std::array<unsigned char,16> sharpeningAndTime;
 bool reset;
 std::array<unsigned char,15> camera;
};
static_assert(sizeof(Dispatch)==0x548 && offsetof(Dispatch,reset)==0x538);
struct alignas(16) Description { std::array<unsigned char,0x90> bytes; };
struct Fsr {
 safetyhook::InlineHook create,destroy,dispatch;
 std::mutex mutex;
 alignas(64) std::array<unsigned char,0x10260> right;
 alignas(64) std::array<unsigned char,0x3e400> scratch;
 bool ready{},touched{};
 uint64_t frames[2]{},epochs[2]{};
 uintptr_t base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 bool primary(void* context)const{return reinterpret_cast<uintptr_t>(context)==base+thief::gameRva(0x3691ee0,0x382db40);}
};
Fsr& bank(){static auto* b=new Fsr;return *b;}
unsigned create(void* context,const Description* description){
 auto& b=bank();std::lock_guard lock(b.mutex);
 const auto result=b.create.unsafe_call<unsigned>(context,description);
 if(result||!b.primary(context)||!description||b.ready)return result;
 Description twin=*description;
 void* device{};memcpy(&device,twin.bytes.data()+0x88,sizeof(device));
 using Backend=unsigned(*)(void*,void*,void*,size_t);
 b.scratch.fill(0);
 auto init=reinterpret_cast<Backend>(b.base+thief::gameRva(0x20e60e0,0x2226300));
 b.ready=device&&init(twin.bytes.data()+0x18,device,b.scratch.data(),b.scratch.size())==0&&
  b.create.unsafe_call<unsigned>(b.right.data(),&twin)==0;
 b.frames[0]=b.frames[1]=0;b.touched=false;
 logf("FSR2 created native context, independent right history=%d",b.ready);
 requestNativeStereoConfigurationRetry();return result;
}
unsigned destroy(void* context){
 auto& b=bank();std::lock_guard lock(b.mutex);
 if(b.primary(context)&&b.ready){
  b.destroy.unsafe_call<unsigned>(b.right.data());b.ready=false;b.touched=false;
 }
 return b.destroy.unsafe_call<unsigned>(context);
}
unsigned dispatch(void* context,const Dispatch* desc){
 auto& b=bank();std::lock_guard lock(b.mutex);
 if(!desc||!b.primary(context))return b.dispatch.unsafe_call<unsigned>(context,desc);
 const auto params=reinterpret_cast<uintptr_t(*)()>(b.base+thief::gameRva(0x1520fc0,0x160c120))();
 NativeTemporalSample sample{};
 if(!nativeEyeTemporalSample(params,sample)||sample.baseline){
  if(!b.touched)return b.dispatch.unsafe_call<unsigned>(context,desc);
  Dispatch mono=*desc;mono.reset=true;b.frames[0]=b.frames[1]=0;b.touched=false;
  return b.dispatch.unsafe_call<unsigned>(context,&mono);
 }
 const auto eye=sample.eye;
 Dispatch view=*desc;
 view.reset=view.reset||!b.ready||!sample.previousViewValid||b.epochs[eye]!=sample.epoch||sample.frame!=b.frames[eye]+1;
 void* selected=eye&&b.ready?static_cast<void*>(b.right.data()):context;
 const auto result=b.dispatch.unsafe_call<unsigned>(selected,&view);
 b.touched=true;
 if(!result){
  b.frames[eye]=sample.frame;b.epochs[eye]=sample.epoch;
  const bool captured=captureNativeUpscaledColor(params,view.list,view.output.texture,reinterpret_cast<uintptr_t>(selected),view.reset,view.width,view.height,view.depth.texture,view.motion.texture,view.jitterX,view.jitterY,view.motionX,view.motionY,0x63,true);
  static unsigned reports[2]{};if(++reports[eye]<=2||reports[eye]%1200==0)
   logf("FSR2 stereo eye=%u frame=%llu history=%p reset=%d capture=%d size=%ux%u",eye,sample.frame,selected,view.reset,captured,view.width,view.height);
 }else b.frames[eye]=0;
 return result;
}
}
void installNativeFsr(){
 auto& b=bank();
 // Verify that the native renderer still invokes this SDK build.
 const auto callMatches=[&](uintptr_t site,uintptr_t target){
  std::array<unsigned char,5> code{};int displacement{};
  if(!thief::readField(b.base+site,code)||code[0]!=0xe8)return false;
  memcpy(&displacement,code.data()+1,4);return site+5+displacement==target;
 };
 if(!callMatches(thief::gameRva(0x15df3e7,0x16caeb7),thief::gameRva(0x20e32d0,0x22234f0))||!callMatches(thief::gameRva(0x15e1779,0x16cd249),thief::gameRva(0x20e3360,0x2223580))||
    !callMatches(thief::gameRva(0x15e09c4,0x16cc494),thief::gameRva(0x20e3490,0x22236b0))||!callMatches(thief::gameRva(0x15df21d,0x16caced),thief::gameRva(0x20e60e0,0x2226300)))return;
 auto disabled=safetyhook::InlineHook::StartDisabled;
 b.create=safetyhook::create_inline(reinterpret_cast<void*>(b.base+thief::gameRva(0x20e32d0,0x22234f0)),reinterpret_cast<void*>(&create),disabled);
 b.destroy=safetyhook::create_inline(reinterpret_cast<void*>(b.base+thief::gameRva(0x20e3360,0x2223580)),reinterpret_cast<void*>(&destroy),disabled);
 b.dispatch=safetyhook::create_inline(reinterpret_cast<void*>(b.base+thief::gameRva(0x20e3490,0x22236b0)),reinterpret_cast<void*>(&dispatch),disabled);
 const bool ok=b.create&&b.destroy&&b.dispatch&&b.destroy.enable()&&b.dispatch.enable()&&b.create.enable();
 logf("FSR2 stereo adapter installed=%d",ok);
}
