// NGX twin/reset lifecycle adapted from KHARVOX CIRCLE vkcore/taa_ngx.cpp.
// Copyright (c) 2026 KHARVOX CIRCLE contributors. MIT: licenses/CIRCLE-MIT.txt.
// D3D12 resource/state validation and Uncharted render scope are THIEF-specific.
#include "native_dlss.hpp"
#include "ngx_runtime_guard.hpp"
#include "cinema_trace.hpp"
#include "stereo_timing.hpp"
#include "native_color_capture.hpp"
#include "native_resolution.hpp"
#include "scene_state.hpp"
#include "renderer_path_probe.hpp"
#include "stereo_seq/stereo_taa.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <map>
#include <mutex>

namespace {
using Result=uint32_t;
using Create=Result(*)(ID3D12GraphicsCommandList*,int,void*,void**);
using SetInt=void(*)(void*,const char*,int);
using SetUInt=void(*)(void*,const char*,unsigned);
using GetInt=Result(*)(void*,const char*,int*);
using GetUInt=Result(*)(void*,const char*,unsigned*);
using GetFloat=Result(*)(void*,const char*,float*);
using GetResource=Result(*)(void*,const char*,ID3D12Resource**);
bool success(Result value){return (value&0xfff00000u)!=0xbad00000u;}
struct Hooks {safetyhook::InlineHook render,create,evaluate,release;};
Hooks& hooks(){static auto* value=new Hooks;return *value;}
SetInt setInt{};SetUInt setUInt{};GetInt getInt{};GetUInt getUInt{};GetFloat getFloat{};GetResource getResource{};
std::atomic<bool> installed{};
thread_local uintptr_t renderParams{};
// The game reuses its NGX parameter object for GetOptimalSettings in menus.
// Width/OutWidth/quality at Evaluate are therefore NOT feature identity.
// Capture the immutable creation contract at the actual CreateFeature call.
struct Creation {
 unsigned width{},height{},outWidth{},outHeight{};int quality{},flags{};bool valid{};
 bool read(void* p){valid=success(getUInt(p,"Width",&width))&&success(getUInt(p,"Height",&height))&&
  success(getUInt(p,"OutWidth",&outWidth))&&success(getUInt(p,"OutHeight",&outHeight))&&
  success(getInt(p,"PerfQualityValue",&quality))&&success(getInt(p,"DLSS.Feature.Create.Flags",&flags));return valid;}
 void write(void* p)const{setUInt(p,"Width",width);setUInt(p,"Height",height);setUInt(p,"OutWidth",outWidth);setUInt(p,"OutHeight",outHeight);setInt(p,"PerfQualityValue",quality);setInt(p,"DLSS.Feature.Create.Flags",flags);}
};
struct Feature {
 Creation creation;
 uint64_t leftFrame{},epoch[2]{},evaluations[2]{},resets[2]{};
 bool stereoTouched{},monoSinceStereo{true};
};
struct Features {
 std::mutex mutex;
 circlevr::stereo_seq::NgxTwins twins;
 std::map<uintptr_t,Feature> entries;
};
Features& features(){static auto* value=new Features;return *value;}

Result create(ID3D12GraphicsCommandList* list,int type,void* params,void** handle){
 thief::NgxRuntimeLock ngx(thief::ngxRuntimeMutex());
 Creation creation;if(type==1&&params)creation.read(params);
 const auto result=hooks().create.call<Result>(list,type,params,handle);
 if(type==1&&success(result)&&handle&&*handle&&creation.valid){
  auto& bank=features();std::lock_guard lock(bank.mutex);
  bank.entries[reinterpret_cast<uintptr_t>(*handle)].creation=creation;
  logf("DLSS native create captured handle=%p input=%ux%u output=%ux%u quality=%d flags=%x",*handle,creation.width,creation.height,creation.outWidth,creation.outHeight,creation.quality,creation.flags);
  requestNativeStereoConfigurationRetry();
 }
 return result;
}

void renderDlss(void* context,void* params){
 thief::NgxRuntimeLock ngx(thief::ngxRuntimeMutex());
 const auto previous=renderParams;
 renderParams=reinterpret_cast<uintptr_t>(params);
 hooks().render.call<void>(context,params);
 renderParams=previous;
}
Result evaluate(ID3D12GraphicsCommandList* list,const void* handle,const void* parameters,void* callback){
 thief::NgxRuntimeLock ngx(thief::ngxRuntimeMutex());
 auto original=[&](const void* selected){return hooks().evaluate.call<Result>(list,selected,parameters,callback);};
 if(!installed.load()||!renderParams||!nativeDlssSelected(renderParams))return original(handle);
 uintptr_t nativeHandle{};
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 if(!thief::readField(base+thief::gameRva(0x3653ad8,0x383dda0),nativeHandle)||nativeHandle!=reinterpret_cast<uintptr_t>(handle))return original(handle);
 NativeTemporalSample sample{};
 const bool stereo=nativeEyeTemporalSample(renderParams,sample);
 auto& bank=features();std::lock_guard lock(bank.mutex);
 auto& feature=bank.entries[nativeHandle];
 auto* params=const_cast<void*>(parameters);
 int gameReset{};
 if(!success(getInt(params,"Reset",&gameReset)))return original(handle);
 if(!stereo){
  // The game's primary feature belongs to eye L during gameplay. On cinema
  // entry discard its eye history once, then let native mono DLSS accumulate.
  const bool reset=feature.stereoTouched;
  if(reset)setInt(params,"Reset",1);
  const auto result=original(handle);
  if(reset)setInt(params,"Reset",gameReset);
  feature.stereoTouched=false;feature.monoSinceStereo=true;
  return result;
 }
 ID3D12Resource *color{},*depth{},*motion{},*output{};
 // A feature created before hook installation can be adopted only when its
 // current creation fields agree with actual resources (validated below).
 Creation contract=feature.creation;if(!contract.valid)contract.read(params);
 const auto width=contract.width,height=contract.height,outWidth=contract.outWidth,outHeight=contract.outHeight;
 const auto quality=contract.quality,flags=contract.flags;
 unsigned renderWidth{},renderHeight{};
 float jitterX{},jitterY{},mvX{},mvY{};
 bool valid=success(getResource(params,"Color",&color))&&success(getResource(params,"Depth",&depth))&&
  success(getResource(params,"MotionVectors",&motion))&&success(getResource(params,"Output",&output))&&
  contract.valid&&
  success(getUInt(params,"DLSS.Render.Subrect.Dimensions.Width",&renderWidth))&&
  success(getUInt(params,"DLSS.Render.Subrect.Dimensions.Height",&renderHeight))&&
  success(getFloat(params,"Jitter.Offset.X",&jitterX))&&success(getFloat(params,"Jitter.Offset.Y",&jitterY))&&
  success(getFloat(params,"MV.Scale.X",&mvX))&&success(getFloat(params,"MV.Scale.Y",&mvY));
 valid=valid&&list&&color&&depth&&motion&&output&&color!=output&&renderWidth&&renderHeight&&
  renderWidth<=width&&renderHeight<=height&&std::isfinite(jitterX)&&std::isfinite(jitterY)&&
  std::abs(jitterX)<=2&&std::abs(jitterY)<=2&&std::isfinite(mvX)&&std::isfinite(mvY)&&mvX!=0&&mvY!=0;
 if(valid){
  const auto c=color->GetDesc(),d=depth->GetDesc(),m=motion->GetDesc(),o=output->GetDesc();
  valid=c.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D&&d.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D&&
   m.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D&&o.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D&&
   c.Width>=renderWidth&&c.Height>=renderHeight&&d.Width>=renderWidth&&d.Height>=renderHeight&&
   m.Width>=renderWidth&&m.Height>=renderHeight&&o.Width==outWidth&&o.Height==outHeight&&
   (o.Flags&D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)&&matchesNativeEyeOutputSize(o.Width,o.Height);
 }
 if(!valid){
  static unsigned reports{};if(reports++<6)logf("DLSS stereo input rejected eye=%u frame=%llu input=%ux%u render=%ux%u output=%ux%u resources=%p/%p/%p/%p; no stereo history claimed",sample.eye,sample.frame,width,height,renderWidth,renderHeight,outWidth,outHeight,color,depth,motion,output);
  return original(handle);
 }
 feature.creation=contract;
 // Circle's same-parameter twin creation: no second SDK initialization,
 // no replacement NGX/DLSS DLL, no engine quality or resolution override.
 // Create lazily on this valid command list; release at the game's release.
 if(!bank.twins.known(nativeHandle)){
  Creation queryFields;if(!queryFields.read(params))return original(handle);
  contract.write(params);
  void* twin{};auto result=hooks().create.call<Result>(list,1,params,&twin);
  queryFields.write(params); // Preserve the game's most recent settings query.
  const bool made=success(result)&&twin&&twin!=handle;
  bank.twins.created(nativeHandle,made?reinterpret_cast<uintptr_t>(twin):0);
  logf("DLSS twin create result=%08x primary=%p right=%p isolated=%d input=%ux%u output=%ux%u quality=%d flags=%x",result,handle,twin,made,width,height,outWidth,outHeight,quality,flags);
 }
 const auto twin=bank.twins.twinOf(nativeHandle);
 if(!twin){
  // Native display remains usable. Never present two eyes using one DLSS history.
  return original(handle);
 }
 const void* selected=sample.eye?reinterpret_cast<void*>(twin):handle;
 unsigned resetReasons=unsigned(gameReset!=0)|(unsigned(!sample.previousViewValid)<<1)|(unsigned(feature.epoch[sample.eye]!=sample.epoch)<<2);
 if(sample.eye){if(bank.twins.resetTwin(nativeHandle,sample.frame,1,2))resetReasons|=8;}
 else{
  if(feature.monoSinceStereo)resetReasons|=16;
  if(!feature.leftFrame||sample.frame<=feature.leftFrame||sample.frame-feature.leftFrame>2)resetReasons|=32;
  feature.leftFrame=sample.frame;feature.monoSinceStereo=false;
 }
 const bool reset=resetReasons!=0;
 if(reset)setInt(params,"Reset",1);
 const auto evaluationStart=thief::performanceTick();
 const auto result=original(selected);
 const auto evaluationMs=thief::performanceMs(thief::performanceTick()-evaluationStart);
 if(reset)setInt(params,"Reset",gameReset);
 feature.stereoTouched=true;feature.epoch[sample.eye]=sample.epoch;
 ++feature.evaluations[sample.eye];feature.resets[sample.eye]+=reset;
 // RenderDlss's native resource tracker declares Output UAV (15df7b3).
 // NGX returns it in that state. Copy restores UAV without touching root/PSO/
 // descriptor state; the native caller restores its heaps immediately afterward.
 bool captured=success(result)&&captureNativeUpscaledColor(renderParams,list,output,reinterpret_cast<uintptr_t>(selected),reset,renderWidth,renderHeight,depth,motion,jitterX,jitterY,mvX,mvY,unsigned(flags));
 if(!success(result)||!captured)feature.epoch[sample.eye]=0;
 thief::CinemaEvent event;event.kind=thief::CinemaEventKind::Dlss;event.frame=sample.frame;event.epoch=sample.epoch;event.object=reinterpret_cast<uintptr_t>(selected);event.related=nativeHandle;event.flags=sample.eye|(unsigned(reset)<<1)|(unsigned(captured)<<2);event.reason=resetReasons;event.value={evaluationMs,double(renderWidth),double(renderHeight),double(outWidth),double(outHeight),double(result)};thief::cinemaTrace(event);
 const auto count=feature.evaluations[sample.eye];
 if(count<=3||count%300==0||!success(result))
  logf("DLSS stereo evaluate eye=%u frame=%llu history=%p result=%08x captured=%d input=%ux%u output=%ux%u jitter=(%.5f %.5f) mvScale=(%.1f %.1f) reset=%d resets=%llu evaluations=%llu",sample.eye,sample.frame,selected,result,captured,renderWidth,renderHeight,outWidth,outHeight,jitterX,jitterY,mvX,mvY,reset,feature.resets[sample.eye],count);
 return result;
}
Result release(void* handle){
 thief::NgxRuntimeLock ngx(thief::ngxRuntimeMutex());
 auto& bank=features();std::lock_guard lock(bank.mutex);
 const auto key=reinterpret_cast<uintptr_t>(handle);
 auto twin=bank.twins.released(key);bank.entries.erase(key);
 if(twin){auto r=hooks().release.call<Result>(reinterpret_cast<void*>(twin));logf("DLSS right history release primary=%p right=%p result=%08x",handle,reinterpret_cast<void*>(twin),r);}
 return hooks().release.call<Result>(handle);
}
void* exported(HMODULE game,const char* name,uintptr_t expected){
 auto* address=GetProcAddress(game,name);
 return reinterpret_cast<uintptr_t>(address)==reinterpret_cast<uintptr_t>(game)+expected?reinterpret_cast<void*>(address):nullptr;
}
}
bool nativeDlssSelected(uintptr_t params){
 // RenderTuaa (15e16a0): mode 1 -> RenderDlss, 2 -> FSR2, 3 -> other.
 uint32_t mode{};return params&&thief::readField(params+thief::gameRva(0x114b4,0x11514),mode)&&mode==1;
}
bool nativeUpscalerSelected(uintptr_t params){
 uint32_t mode{};return params&&thief::readField(params+thief::gameRva(0x114b4,0x11514),mode)&&(mode==1||mode==2);
}
void installNativeDlss(){
 static std::once_flag once;std::call_once(once,[]{
  HMODULE game=GetModuleHandleW(nullptr);auto base=reinterpret_cast<uintptr_t>(game);
  auto* createAddress=exported(game,"NVSDK_NGX_D3D12_CreateFeature",thief::gameRva(0x20d8270,0x2218490));
  setInt=reinterpret_cast<SetInt>(exported(game,"NVSDK_NGX_Parameter_SetI",thief::gameRva(0x20d7900,0x2217b20)));
  setUInt=reinterpret_cast<SetUInt>(exported(game,"NVSDK_NGX_Parameter_SetUI",thief::gameRva(0x20d7960,0x2217b80)));
  getInt=reinterpret_cast<GetInt>(exported(game,"NVSDK_NGX_Parameter_GetI",thief::gameRva(0x20d7620,0x2217840)));
  getUInt=reinterpret_cast<GetUInt>(exported(game,"NVSDK_NGX_Parameter_GetUI",thief::gameRva(0x20d7680,0x22178a0)));
  getFloat=reinterpret_cast<GetFloat>(exported(game,"NVSDK_NGX_Parameter_GetF",thief::gameRva(0x20d75c0,0x22177e0)));
  getResource=reinterpret_cast<GetResource>(exported(game,"NVSDK_NGX_Parameter_GetD3d12Resource",thief::gameRva(0x20d7560,0x2217780)));
  auto* evaluateAddress=exported(game,"NVSDK_NGX_D3D12_EvaluateFeature_C",thief::gameRva(0x20d83b0,0x22185d0));
  auto* releaseAddress=exported(game,"NVSDK_NGX_D3D12_ReleaseFeature",thief::gameRva(0x20d8730,0x2218950));
  const std::array<unsigned char,10> signature{0x48,0x89,0x54,0x24,0x10,0x48,0x89,0x4c,0x24,0x08};
  std::array<unsigned char,10> actual{};
  if(!createAddress||!setInt||!setUInt||!getInt||!getUInt||!getFloat||!getResource||!evaluateAddress||!releaseAddress||
     !thief::readMemory(base+thief::gameRva(0x15dfa80,0x16cb550),actual.data(),actual.size())||actual!=signature){logf("DLSS adapter refused: NGX exports/render signature mismatch");return;}
  auto& h=hooks();
  h.create=safetyhook::create_inline(createAddress,reinterpret_cast<void*>(create));
  h.release=safetyhook::create_inline(releaseAddress,reinterpret_cast<void*>(release));
  h.evaluate=safetyhook::create_inline(evaluateAddress,reinterpret_cast<void*>(evaluate));
  h.render=safetyhook::create_inline(reinterpret_cast<void*>(base+thief::gameRva(0x15dfa80,0x16cb550)),reinterpret_cast<void*>(renderDlss));
  if(!h.create||!h.release||!h.evaluate||!h.render){h.render={};h.evaluate={};h.release={};h.create={};logf("DLSS adapter refused: incomplete hooks");return;}
  installed=true;
  logf("DLSS D3D12 adapter installed: Circle NGX twins; immutable native creation dimensions; per-eye reset and post-DLSS output; frame generation separate");
 });
}
