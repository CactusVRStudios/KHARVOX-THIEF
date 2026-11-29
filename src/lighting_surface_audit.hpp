#pragma once
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include <safetyhook.hpp>
#include <wrl/client.h>
#include <array>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <filesystem>
#include <cstdio>
#include <vector>
#include "lighting_buffer_readback.hpp"

namespace thief {
// Opt-in, one paired readback AFTER deferred lighting consumed its inputs.
// Uses the native list's state tracker and completion fence; no CPU/GPU wait.
class LightingSurfaceAudit {
 template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
 struct Shot {
  Ptr<ID3D12Resource> source,readback;
  Ptr<ID3D12GraphicsCommandList> list;
  Ptr<ID3D12Fence> fence;
  std::array<D3D12_PLACED_SUBRESOURCE_FOOTPRINT,32> footprints{};unsigned layers{};
  D3D12_RESOURCE_DESC desc{};UINT64 bytes{};
  uint64_t frame{};unsigned eye{},kind{},state{};bool recorded{},submitted{},saved{};
 };
 static constexpr std::array<unsigned,25> offsets{0x3f8,0x400,0x408,0x410,0x428,0x430,0x470,0x3d8,0,0x440,0x3d0,0x508,0,0,0x468,0x458,0x460,0,0x78,0x98,0xb8,0x438,0x418,0x3f0,0};
 static constexpr const char* names[]{"ambient-base","ambient-direction","ambient-shadow","ambient-specular","ssao","ssr","sun-shadow","gbuffer1","sun-atlas","depth","gbuffer0","deferred-result","early-color","graded-color","cloud-shadow","spot-atlas","omni-atlas","ssao-downsample-depth","gpu-lights","gpu-light-counts","gpu-light-indices","bounce-light","ambient-brdf","stencil","gpu-light-snapshot"};
 inline static std::array<Shot,offsets.size()*2>* shots{};
 inline static std::mutex mutex;
 inline static std::atomic<bool> installed{},complete{};
 inline static uint64_t first{},pairFrame{};
 inline static unsigned done{};
 inline static bool compact{};
 inline static bool bounceOnly{};
 // Lean diagnostics always reserve five images per eye before the pair.
 // Switching groups via the rearm file avoids another executable restart.
 inline static std::array<unsigned,5> captureKinds{7,9,10,11,21};
 inline static bool columnAudit{};
 inline static bool windowAudit{};
 inline static std::atomic<bool> identicalEyes{},samePose{};
 inline static std::atomic<bool> serialAudit{};
 // Choose the pair BEFORE its recording starts. SSAO, deferred lighting and
 // shadow preparation can visit their callbacks in different orders; letting
 // the first completed worker choose its current frame loses earlier passes.
 // All callers hold mutex. The native frame number is shared by both eyes.
 static bool captureFrame(uint64_t frame){
  if(!first)first=frame;
  if(!pairFrame&&frame>=first+600){pairFrame=frame+2;logf("lighting audit scheduled paired frame=%llu from=%llu",pairFrame,frame);}
  if(windowAudit&&pairFrame&&frame>pairFrame)complete=true;
  return pairFrame&&frame==pairFrame;
 }
 struct Sun {uint64_t frame{};std::array<unsigned char,0x560> constants{};};
 inline static std::array<Sun,2> sun{};
 static void sunConstants(safetyhook::Context& c){
  if(complete.load(std::memory_order_relaxed))return;
  NativeTemporalSample sample{};if(!nativeEyeTemporalSample(c.r14,sample)||sample.eye>1)return;
  std::lock_guard lock(mutex);auto& s=sun[sample.eye];
  if(readField(c.rbx,s.constants))s.frame=sample.frame;
 }

 static bool owned(uintptr_t p){
  uintptr_t vt{};HMODULE m{};
  return readField(p,vt)&&GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(vt),&m)&&
   (m==GetModuleHandleW(L"D3D12Core.dll")||m==GetModuleHandleW(L"d3d12.dll")||m==GetModuleHandleW(L"D3D12SDKLayers.dll"));
 }
 static bool tracked(uintptr_t context,uintptr_t resource,D3D12_RESOURCE_STATES& state){
  const auto t=context+0xa8;uint32_t n{},states{};
  if(!readField(t+0x2000,n)||!readField(t+0xc008,states)||n>1024||n!=states)return false;
  for(unsigned i=0;i<n;++i){uintptr_t p{};uint32_t s{};
   if(!readField(t+i*8,p))return false;
   if(p!=resource)continue;
   if(!readField(t+0x2008+i*40,s)||(s&0xffe00000)||!(s&(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_UNORDERED_ACCESS)))return false;
   state=D3D12_RESOURCE_STATES(s);return true;
  }return false;
 }
 static D3D12_RESOURCE_BARRIER barrier(ID3D12Resource* r,D3D12_RESOURCE_STATES a,D3D12_RESOURCE_STATES b){
  D3D12_RESOURCE_BARRIER v{};v.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  v.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,a,b};return v;
 }
 static bool sameShape(const D3D12_RESOURCE_DESC& a,const D3D12_RESOURCE_DESC& b){
  return a.Dimension==b.Dimension&&a.Width==b.Width&&a.Height==b.Height&&
   a.DepthOrArraySize==b.DepthOrArraySize&&a.MipLevels==b.MipLevels&&a.Format==b.Format&&
   a.SampleDesc.Count==b.SampleDesc.Count;
 }
 static bool warmResource(unsigned kind,uintptr_t resource,const NativeTemporalSample& sample){
   auto& s=(*shots)[sample.eye*offsets.size()+kind];if(s.recorded||!owned(resource))return false;
   auto* source=reinterpret_cast<ID3D12Resource*>(resource);auto desc=source->GetDesc();
   if(s.readback&&sameShape(s.desc,desc))return false;
   if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||desc.DepthOrArraySize!=1||desc.MipLevels!=1||desc.SampleDesc.Count!=1)return false;
   s.readback.Reset();s.fence.Reset();s.desc=desc;s.layers=1;
   Ptr<ID3D12Device> device;if(FAILED(source->GetDevice(IID_PPV_ARGS(&device))))return false;
   device->GetCopyableFootprints(&desc,0,1,0,s.footprints.data(),nullptr,nullptr,&s.bytes);
   if(!s.bytes||s.bytes>64ull*1024*1024)return false;
   D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=s.bytes;buffer.Height=1;
   buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
   if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&s.readback)))||
      FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&s.fence)))){s.readback.Reset();s.fence.Reset();return false;}
   logf("lighting audit preallocated eye=%u kind=%s bytes=%llu",sample.eye,names[kind],s.bytes);return true;
 }
 static void warmBounce(uintptr_t data,const NativeTemporalSample& sample){
  // Reserve at most one readback per call before the selected pair. Color
  // outputs are warmed at their own producer, never from an unrelated field.
  for(auto kind:captureKinds){
   if(kind==12||kind==13)continue;
   uintptr_t surface{},resource{};
   if(!readField(data+offsets[kind],surface))continue;
   if(kind==11)resource=surface;else if(!readField(surface+8,resource))continue;
   if(warmResource(kind,resource,sample))return;
  }
 }
 static void record(unsigned kind,uintptr_t surface,uintptr_t context,uintptr_t list,const NativeTemporalSample& sample,bool raw=false,D3D12_RESOURCE_STATES known=D3D12_RESOURCE_STATE_COMMON){
   auto& s=(*shots)[sample.eye*offsets.size()+kind];if(s.recorded)return;
   uintptr_t resource=raw?surface:0;D3D12_RESOURCE_STATES state=known;
   if((!raw&&!readField(surface+8,resource))||!owned(resource)||(context&&!tracked(context,resource,state))||(!context&&known==D3D12_RESOURCE_STATE_COMMON)){
    logf("lighting audit declined eye=%u kind=%s surface=%p resource=%p",sample.eye,names[kind],(void*)surface,(void*)resource);return;
   }
   auto* source=reinterpret_cast<ID3D12Resource*>(resource);auto desc=source->GetDesc();
   if(bounceOnly&&(!s.readback||!s.fence||!sameShape(s.desc,desc))){
    logf("lighting audit capture declined: preallocation changed eye=%u kind=%s",sample.eye,names[kind]);return;
   }
   const bool bufferSource=desc.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER;
   if((!bufferSource&&desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D)||desc.SampleDesc.Count!=1||desc.DepthOrArraySize>s.footprints.size())return;
   Ptr<ID3D12Device> device;if(FAILED(source->GetDevice(IID_PPV_ARGS(&device))))return;
   s.layers=desc.DepthOrArraySize;
   if(desc.MipLevels!=1&&s.layers>1)return;
   if(bufferSource){s.bytes=desc.Width;s.layers=1;s.footprints[0].Footprint={DXGI_FORMAT_UNKNOWN,UINT(desc.Width),1,1,UINT(desc.Width)};}
   else device->GetCopyableFootprints(&desc,0,s.layers,0,s.footprints.data(),nullptr,nullptr,&s.bytes);
   if(!s.bytes||s.bytes>256ull*1024*1024)return;
   D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=s.bytes;buffer.Height=1;
   buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
   if(!bounceOnly&&(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&s.readback)))||
      FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&s.fence)))))return;
   s.source=source;s.list=reinterpret_cast<ID3D12GraphicsCommandList*>(list);s.desc=desc;s.eye=sample.eye;s.frame=sample.frame;s.kind=kind;s.state=state;
   auto before=barrier(source,state,D3D12_RESOURCE_STATE_COPY_SOURCE);s.list->ResourceBarrier(1,&before);
   if(bufferSource)s.list->CopyBufferRegion(s.readback.Get(),0,source,0,s.bytes);
   else for(unsigned layer=0;layer<s.layers;++layer){D3D12_TEXTURE_COPY_LOCATION dst{},src{};dst.pResource=s.readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=s.footprints[layer];
   src.pResource=source;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;src.SubresourceIndex=layer;
   s.list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);}
   auto after=barrier(source,D3D12_RESOURCE_STATE_COPY_SOURCE,state);s.list->ResourceBarrier(1,&after);s.recorded=true;
   logf("lighting audit recorded frame=%llu eye=%u kind=%s size=%llux%u format=%u",s.frame,s.eye,names[kind],desc.Width,desc.Height,desc.Format);
 }
 static void sunCapture(safetyhook::Context& c){
  if(complete.load(std::memory_order_relaxed))return;
  NativeTemporalSample sample{};if(!nativeEyeTemporalSample(c.r13,sample)||sample.eye>1)return;
  std::unique_lock lock(mutex,std::try_to_lock);if(!lock||observeScene().kind!=NativeScene::GameplayCandidate)return;
  if(!captureFrame(sample.frame))return;
  uintptr_t context{},list{},surface{};
  if(!readField(c.r15+0x120,context)||!readField(context+8,list)||!owned(list)||!readField(c.rsp+0xc0,surface))return;
  record(8,surface,context,list,sample);
  // Record native cascade cameras and the exact prepass reconstruction data.
  wchar_t logPath[32768]{};GetEnvironmentVariableW(L"THIEF_LOG",logPath,32768);
  auto p=std::filesystem::path(logPath);p.replace_extension();
  p+=L".lighting-"+std::to_wstring(sample.frame)+L"-eye"+std::to_wstring(sample.eye)+L".sun.bin";
  std::array<uintptr_t,8> cameras{};const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  if(!readField(base+0x6515450,cameras))return;
  FILE* f{};_wfopen_s(&f,p.c_str(),L"wb");if(!f)return;
  for(auto camera:cameras){std::array<unsigned char,0x400> bytes{};readField(camera,bytes);fwrite(bytes.data(),1,bytes.size(),f);}
  std::array<unsigned char,0x10> prepass{};readField(c.rsp+0x210,prepass);fwrite(prepass.data(),1,prepass.size(),f);fclose(f);
 }
 static void ssaoCapture(safetyhook::Context& c){
  if(complete.load(std::memory_order_relaxed))return;
  NativeTemporalSample sample{};if(!nativeEyeTemporalSample(c.r12,sample)||sample.eye>1)return;
  std::unique_lock lock(mutex,std::try_to_lock);if(!lock||observeScene().kind!=NativeScene::GameplayCandidate)return;
  if(!captureFrame(sample.frame))return;
  // 18bdd74: SSAO and its two native blur draws are finished. The texture
  // bundle allocated by 18bc7d0 remains at rsp+68; +8 is the exact t1
  // downsample-depth input, not an assumed global alias. Read its tracked
  // state from this recorder and restore it after the bounded copy.
  uintptr_t bundle{},surface{},context{},list{};
  if(!readField(c.rsp+0x68,bundle)||!readField(bundle+8,surface)||
     !readField(c.r14+0x120,context)||!readField(context+8,list)||!owned(list))return;
  record(17,surface,context,list,sample);
 }
 static void capture(safetyhook::Context& c){
  if(complete.load(std::memory_order_relaxed))return;
  uintptr_t params{};NativeTemporalSample sample{};
  if(!readField(c.rbp-0x60,params)||!nativeEyeTemporalSample(params,sample)||sample.eye>1)return;
  // A one-shot audit cannot skip the only selected frame because a sibling
  // recorder is saving another input. This lock is diagnostic-only.
  std::lock_guard lock(mutex);
  if(observeScene().kind!=NativeScene::GameplayCandidate)return;
  const bool selected=captureFrame(sample.frame);
  if((!selected&&!bounceOnly)||(done&(1u<<sample.eye)))return;
  if(observeScene().kind!=NativeScene::GameplayCandidate)return;
  uintptr_t prepared{},data{},context{},list{},camera{};
  if(!readField(c.rbp-0x68,prepared)||!readField(prepared,data)||
     !readField(c.r14+0x120,context)||!readField(context+8,list)||!owned(list)||!readField(params+0x108b0,camera))return;
  if(!selected){if(!pairFrame)warmBounce(data,sample);return;}
  wchar_t logPath[32768]{};GetEnvironmentVariableW(L"THIEF_LOG",logPath,32768);
  auto prefix=std::filesystem::path(logPath);prefix.replace_extension();
  prefix+=L".lighting-"+std::to_wstring(sample.frame)+L"-eye"+std::to_wstring(sample.eye);
  std::array<unsigned char,0x400> cam{};std::array<unsigned char,0x630> constants{};
  if(readField(camera,cam)&&readField(data,constants)){
   FILE* f{};auto p=prefix;p+=L".cpu.bin";_wfopen_s(&f,p.c_str(),L"wb");
   if(f){fwrite(cam.data(),1,cam.size(),f);fwrite(constants.data(),1,constants.size(),f);
    if(sun[sample.eye].frame==sample.frame)fwrite(sun[sample.eye].constants.data(),1,0x560,f);
    fclose(f);}
  }
  // Preserve the source records beside the actual GPU contents. CPU packing
  // alone cannot establish which data a later deferred dispatch consumed.
  uint32_t lightCount{};uintptr_t lightData{};
  if(readField(prepared+0x3e0,lightCount)&&lightCount<=192&&readField(prepared+0xd8,lightData)){
   // Native render jobs have small fiber stacks; keep the packed light data
   // off their stack, even in this one-shot diagnostic.
   std::vector<unsigned char> packed(lightCount*332);std::array<unsigned char,96> descriptors{};
   if(readMemory(lightData,packed.data(),lightCount*332)&&readMemory(prepared+0x78,descriptors.data(),descriptors.size())){
    FILE* f{};auto p=prefix;p+=L".lights.bin";_wfopen_s(&f,p.c_str(),L"wb");
    if(f){fwrite(&lightCount,1,4,f);fwrite(descriptors.data(),1,descriptors.size(),f);fwrite(packed.data(),1,lightCount*332,f);fclose(f);}
   }
  }
  for(unsigned kind=0;kind<offsets.size();++kind){
   if(kind==8||kind==12||kind==13||kind==17||kind==24)continue;
   if(bounceOnly&&std::find(captureKinds.begin(),captureKinds.end(),kind)==captureKinds.end())continue;
   if(compact&&kind!=9&&kind!=11&&kind!=15&&kind!=16)continue;
   // 508 is a TextureView whose first field is the D3D12 resource itself;
   // the normal input fields hold native texture wrappers instead.
   const bool lightBuffer=kind>=18&&kind<=20;
   uintptr_t surface{};if(readField((lightBuffer?prepared:data)+offsets[kind],surface))record(kind,surface,context,list,sample,kind==11||lightBuffer);
  }
  Ptr<ID3D12Resource> snapshot;std::array<unsigned,4> sizes{};
  if(!bounceOnly&&LightingBufferReadback::record(c,prepared,reinterpret_cast<ID3D12GraphicsCommandList*>(list),snapshot,sizes)){
   record(24,reinterpret_cast<uintptr_t>(snapshot.Get()),0,list,sample,true,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   FILE* f{};auto p=prefix;p+=L".gpu-layout.json";_wfopen_s(&f,p.c_str(),L"wb");
   if(f){fprintf(f,"{\"wordCounts\":[%u,%u,%u,%u],\"serial\":%s}",sizes[0],sizes[1],sizes[2],sizes[3],serialAudit.load()?"true":"false");fclose(f);}
  }else if(!bounceOnly)logf("lighting audit shader snapshot declined eye=%u",sample.eye);
  done|=1u<<sample.eye;
  if((compact||bounceOnly)&&!windowAudit&&done==3)complete=true;
 }
public:
 static bool windowConstantsSelected(const NativeTemporalSample& sample){
  if(!installed.load(std::memory_order_relaxed)||!windowAudit||complete.load(std::memory_order_relaxed))return false;
  std::lock_guard lock(mutex);return pairFrame&&sample.frame==pairFrame;
 }
 static bool useIdenticalEyes(){return installed.load(std::memory_order_relaxed)&&!complete.load()&&identicalEyes.load();}
 // Projection-invariance test: identical viewpoint, but keep each runtime
 // frustum. Unlike identicalEyes, this exposes missing off-axis reconstruction
 // without confusing real specular parallax with an inter-eye bug.
 static bool useSamePose(){return installed.load(std::memory_order_relaxed)&&!complete.load()&&samePose.load();}
 static bool forceSerial(){return installed.load(std::memory_order_relaxed)&&!complete.load(std::memory_order_relaxed)&&serialAudit.load(std::memory_order_relaxed);}
 static void color(uintptr_t params,uintptr_t list,uintptr_t resource,D3D12_RESOURCE_STATES state,bool graded){
  if(!installed.load(std::memory_order_relaxed)||complete.load(std::memory_order_relaxed))return;
  if(compact||(bounceOnly&&!windowAudit))return;
  NativeTemporalSample sample{};if(!nativeEyeTemporalSample(params,sample)||sample.eye>1)return;
  std::lock_guard lock(mutex);
  if(windowAudit&&!pairFrame){warmResource(graded?13:12,resource,sample);return;}
  if(!pairFrame||sample.frame!=pairFrame)return;
  record(graded?13:12,resource,0,list,sample,true,state);
  if((*shots)[13].recorded&&(*shots)[offsets.size()+13].recorded)complete=true;
 }
 static void submitted(ID3D12CommandQueue* queue,UINT n,ID3D12CommandList* const* lists){
  if(!installed.load(std::memory_order_relaxed))return;
  std::lock_guard lock(mutex);
  for(auto& s:*shots)if(s.recorded&&!s.submitted)for(unsigned i=0;i<n;++i)if(lists[i]==s.list.Get()){
   s.submitted=SUCCEEDED(queue->Signal(s.fence.Get(),1));break;
  }
 }
 static void poll(){
  if(!installed.load(std::memory_order_relaxed))return;
  std::unique_lock lock(mutex,std::try_to_lock);if(!lock)return;
  for(auto& s:*shots){if(!s.submitted||s.saved)continue;const auto v=s.fence->GetCompletedValue();if(!v||v==UINT64_MAX)continue;
   s.saved=true;void* pixels{};D3D12_RANGE r{0,SIZE_T(s.bytes)};if(FAILED(s.readback->Map(0,&r,&pixels)))continue;
   wchar_t path[32768]{};GetEnvironmentVariableW(L"THIEF_LOG",path,32768);auto p=std::filesystem::path(path);p.replace_extension();
   p+=L".lighting-"+std::to_wstring(s.frame)+L"-eye"+std::to_wstring(s.eye)+L"-"+std::to_wstring(s.kind);
   FILE* f{};auto bin=p;bin+=L".bin";_wfopen_s(&f,bin.c_str(),L"wb");bool ok=false;
   if(f){ok=fwrite(pixels,1,s.bytes,f)==s.bytes;fclose(f);}
   auto meta=p;meta+=L".json";_wfopen_s(&f,meta.c_str(),L"wb");if(f){fprintf(f,"{\"frame\":%llu,\"eye\":%u,\"kind\":\"%s\",\"format\":%u,\"width\":%u,\"height\":%u,\"pitch\":%u}",s.frame,s.eye,names[s.kind],s.desc.Format,s.footprints[0].Footprint.Width,s.footprints[0].Footprint.Height,s.footprints[0].Footprint.RowPitch);fclose(f);}
   auto layers=p;layers+=L".layers.json";_wfopen_s(&f,layers.c_str(),L"wb");if(f){fprintf(f,"[");for(unsigned i=0;i<s.layers;++i){const auto& fp=s.footprints[i];fprintf(f,"%s{\"offset\":%llu,\"width\":%u,\"height\":%u,\"pitch\":%u}",i?",":"",fp.Offset,fp.Footprint.Width,fp.Footprint.Height,fp.Footprint.RowPitch);}fprintf(f,"]");fclose(f);}
   D3D12_RANGE none{};s.readback->Unmap(0,&none);logf("lighting audit saved=%d frame=%llu eye=%u kind=%s",ok,s.frame,s.eye,names[s.kind]);
   s.source.Reset();s.readback.Reset();s.list.Reset();s.fence.Reset();
  }
  // Opt-in diagnostic rearm avoids repeatedly restarting/loading this scene.
  // A request named <run-log>.lighting-rearm contains 'serial' or 'overlap'.
  // Reuse storage only after every recorded readback fence has completed.
  static uint64_t checked{};const auto now=GetTickCount64();
  if(complete.load()&&now-checked>=1000){checked=now;bool ready=true;for(const auto& s:*shots)if(s.recorded&&!s.saved)ready=false;
   if(ready){wchar_t path[32768]{};GetEnvironmentVariableW(L"THIEF_LOG",path,32768);auto request=std::filesystem::path(path);request.replace_extension(L".lighting-rearm");
    FILE* f{};_wfopen_s(&f,request.c_str(),L"rb");if(f){char mode[64]{};fread(mode,1,63,f);fclose(f);std::error_code ec;std::filesystem::remove(request,ec);
     if(!ec){for(auto& s:*shots)s=Shot{};first=pairFrame=0;done=0;serialAudit=strncmp(mode,"serial",6)==0;
      if(columnAudit){
       if(strstr(mode,"same-pose")){samePose=true;identicalEyes=false;}
       else if(strstr(mode,"identical")){samePose=false;identicalEyes=true;}
       else if(strstr(mode,"stereo")){samePose=false;identicalEyes=false;}
       if(strstr(mode,"reflection"))captureKinds={3,5,7,9,11};
       else if(strstr(mode,"base"))captureKinds={0,1,7,9,11};
       else if(strstr(mode,"bounce"))captureKinds={7,9,10,11,21};
       else captureKinds={2,4,7,9,11};
      }
      complete=false;logf("lighting audit rearmed serial=%d identical=%d samePose=%d kinds=%u,%u,%u,%u,%u",serialAudit.load(),identicalEyes.load(),samePose.load(),captureKinds[0],captureKinds[1],captureKinds[2],captureKinds[3],captureKinds[4]);}
    }
   }
  }
 }
 static void install(uintptr_t base){
  wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_LIGHTING_SURFACE_AUDIT",flag,2);if(flag[0]!=L'1')return;
  wchar_t compactFlag[2]{};GetEnvironmentVariableW(L"THIEF_LIGHTING_AUDIT_COMPACT",compactFlag,2);compact=compactFlag[0]==L'1';
  wchar_t bounceFlag[2]{};GetEnvironmentVariableW(L"THIEF_LIGHTING_AUDIT_BOUNCE",bounceFlag,2);bounceOnly=bounceFlag[0]==L'1';
  wchar_t columnFlag[2]{};GetEnvironmentVariableW(L"THIEF_LIGHTING_AUDIT_COLUMN",columnFlag,2);columnAudit=columnFlag[0]==L'1';
  if(columnAudit){bounceOnly=true;captureKinds={2,4,7,9,11};}
  wchar_t windowFlag[2]{};GetEnvironmentVariableW(L"THIEF_LIGHTING_AUDIT_WINDOW",windowFlag,2);windowAudit=windowFlag[0]==L'1';
  if(windowAudit){bounceOnly=true;columnAudit=false;captureKinds={7,9,11,12,13};}
  if(bounceOnly){compact=false;serialAudit=true;}
  wchar_t identicalFlag[2]{};GetEnvironmentVariableW(L"THIEF_LIGHTING_AUDIT_IDENTICAL_EYES",identicalFlag,2);identicalEyes=identicalFlag[0]==L'1';
  wchar_t poseFlag[2]{};GetEnvironmentVariableW(L"THIEF_LIGHTING_AUDIT_SAME_POSE",poseFlag,2);samePose=poseFlag[0]==L'1';
  if(samePose){identicalEyes=false;if(columnAudit)captureKinds={3,5,7,9,11};}
  wchar_t reflectionFlag[2]{};GetEnvironmentVariableW(L"THIEF_LIGHTING_AUDIT_REFLECTION",reflectionFlag,2);
  if(columnAudit&&reflectionFlag[0]==L'1')captureKinds={3,5,7,9,11};
  const std::array<unsigned char,7> expected{0x48,0x8b,0x8d,0x70,0x09,0,0};std::array<unsigned char,7> actual{};
  if(!readField(base+0x18e69e6,actual)||actual!=expected){logf("lighting audit refused: deferred epilogue signature");return;}
  const std::array<unsigned char,3> sunExpected{0x48,0x8b,0xc3};std::array<unsigned char,3> sunActual{};
  if(!readField(base+0x163e066,sunActual)||sunActual!=sunExpected)return;
  auto* sunHook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x163e066),sunConstants));if(!*sunHook)return;
  const std::array<unsigned char,9> endExpected{0xc5,0x78,0x28,0xb4,0x24,0xc0,0x05,0,0};std::array<unsigned char,9> endActual{};
  if(!readField(base+0x1640f39,endActual)||endActual!=endExpected)return;
  const std::array<unsigned char,7> aoExpected{0x48,0x8b,0x8d,0xe0,0x02,0,0};std::array<unsigned char,7> aoActual{};
  if(!readField(base+0x18bdd74,aoActual)||aoActual!=aoExpected)return;
  shots=new std::array<Shot,offsets.size()*2>;
  // Atlas equality was established by the previous audit. Do not select a
  // capture frame from the independently scheduled sun job: it can finish
  // after the deferred recorder has already passed the same frame.
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x18e69e6),capture));
  auto* aoHook=new safetyhook::MidHook;
  if(!compact&&!bounceOnly)*aoHook=safetyhook::create_mid(reinterpret_cast<void*>(base+0x18bdd74),ssaoCapture);
  installed=bool(*hook)&&(compact||bounceOnly||bool(*aoHook));
  if(!installed){hook->reset();aoHook->reset();sunHook->reset();}
  logf("lighting surface audit installed=%d compact=%d identicalEyes=%d samePose=%d bounceOnly=%d column=%d; lean mode preallocates five images per eye, no GPU snapshot shader or atlas copies",installed.load(),compact,identicalEyes.load(),samePose.load(),bounceOnly,columnAudit);
 }
};
}
