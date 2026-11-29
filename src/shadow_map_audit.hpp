#pragma once
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include <safetyhook.hpp>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <mutex>
#include <filesystem>
#include <cstdio>

namespace thief {
// Bounded readback at the actual spotlight-visibility consumer. Record on its
// native list, restore the tracked state, retire only after that list's fence.
// Opt-in diagnostics: no production readback, queue waits or shadow changes.
class ShadowMapAudit {
 using MicrosoftPtr=Microsoft::WRL::ComPtr<ID3D12Resource>;
 struct Shot {
  MicrosoftPtr source,readback;
  Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list;
  Microsoft::WRL::ComPtr<ID3D12Fence> fence;
  std::array<D3D12_PLACED_SUBRESOURCE_FOOTPRINT,16> footprints{};
  D3D12_RESOURCE_DESC desc{};UINT64 bytes{};unsigned layers{},eye{},state{};
  uint64_t frame{};bool recorded{},submitted{},saved{};
  std::array<unsigned char,0x400> camera{};
 };
 inline static std::array<Shot,4>* shots{};
 inline static std::mutex mutex;
 inline static std::atomic<bool> installed{};
 inline static uint64_t initial{},last{},pairFrame{};
 inline static unsigned pair{};
 static bool owned(uintptr_t object){
  uintptr_t vt{};HMODULE module{};
  return readField(object,vt)&&GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(vt),&module)&&
   (module==GetModuleHandleW(L"D3D12Core.dll")||module==GetModuleHandleW(L"d3d12.dll")||module==GetModuleHandleW(L"D3D12SDKLayers.dll"));
 }
 static bool tracked(uintptr_t wrapper,uintptr_t resource,D3D12_RESOURCE_STATES& state){
  const auto tracker=wrapper+0xa8;uint32_t n{},states{};
  if(!readField(tracker+0x2000,n)||!readField(tracker+0xc008,states)||n>1024||n!=states)return false;
  for(unsigned i=0;i<n;++i){uintptr_t item{};uint32_t value{};
   if(!readField(tracker+i*8,item))return false;
   if(item!=resource)continue;
   if(!readField(tracker+0x2008+i*40,value)||(value&0xffe00000))return false;
   state=D3D12_RESOURCE_STATES(value);return (value&D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)!=0;
  }return false;
 }
 static D3D12_RESOURCE_BARRIER barrier(ID3D12Resource* resource,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to){
  D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};return b;
 }
 static void capture(safetyhook::Context& c){
  NativeTemporalSample sample{};if(!nativeEyeTemporalSample(c.r15,sample)||sample.eye>1)return;
  std::unique_lock lock(mutex,std::try_to_lock);if(!lock||pair>=2)return;
  if(!initial)initial=sample.frame;
  if(sample.frame<initial+60||(last&&sample.frame<last+180))return;
  if(!pairFrame||(!(*shots)[pair*2].recorded&&!(*shots)[pair*2+1].recorded))pairFrame=sample.frame;
  // Both shots must belong to one prepared simulation. Retry a missing pair
  // without discarding resources that may still be referenced by the GPU.
  if(sample.frame!=pairFrame)return;
  auto& s=(*shots)[pair*2+sample.eye];if(s.recorded)return;
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  uintptr_t surface{},expected{},resource{},context{},list{},camera{},lights{};uint32_t layers{};
  D3D12_RESOURCE_STATES nativeState{};
  auto reject=[](unsigned reason){static std::array<std::atomic<unsigned>,6> reports{};if(reports[reason].fetch_add(1)<2)logf("shadow map audit declined reason=%u",reason);};
  if(!readField(c.rsp+0x70,surface)||!readField(base+0x64db000,expected)||surface!=expected||
     !readField(surface+8,resource)||!owned(resource)||!readField(c.r12+0x120,context)||
     !readField(context+8,list)||!owned(list)){reject(0);return;}
  if(!tracked(context,resource,nativeState)){reject(1);return;}
  if(!readField(base+0x62cc360,lights)||!readField(lights+0x1384,layers)||!layers||layers>16){reject(2);return;}
  auto* source=reinterpret_cast<ID3D12Resource*>(resource);auto desc=source->GetDesc();
  static bool described{};if(!described){described=true;logf("shadow map audit source=%p size=%llux%u slices=%u mip=%u format=%u nativeLights=%u state=%u",source,desc.Width,desc.Height,desc.DepthOrArraySize,desc.MipLevels,desc.Format,layers,unsigned(nativeState));}
  if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||desc.SampleDesc.Count!=1||desc.MipLevels!=1||layers>desc.DepthOrArraySize||
     (desc.Format!=DXGI_FORMAT_R32_TYPELESS&&desc.Format!=DXGI_FORMAT_R32_FLOAT&&desc.Format!=DXGI_FORMAT_D32_FLOAT)){reject(3);return;}
  Microsoft::WRL::ComPtr<ID3D12Device> device;
  if(FAILED(source->GetDevice(IID_PPV_ARGS(&device))))return;
  device->GetCopyableFootprints(&desc,0,layers,0,s.footprints.data(),nullptr,nullptr,&s.bytes);
  if(!s.bytes||s.bytes>128ull*1024*1024){reject(4);return;}
  D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=s.bytes;buffer.Height=1;
  buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
  if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&s.readback)))||
     FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&s.fence)))){reject(5);return;}
  if(readField(c.r15+0x108b0,camera))readMemory(camera,s.camera.data(),s.camera.size());
  s.source=source;s.list=reinterpret_cast<ID3D12GraphicsCommandList*>(list);s.desc=desc;s.layers=layers;s.frame=sample.frame;s.eye=sample.eye;s.state=nativeState;
  auto before=barrier(source,nativeState,D3D12_RESOURCE_STATE_COPY_SOURCE);s.list->ResourceBarrier(1,&before);
  for(unsigned i=0;i<layers;++i){D3D12_TEXTURE_COPY_LOCATION dst{},src{};
   dst.pResource=s.readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=s.footprints[i];
   src.pResource=source;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;src.SubresourceIndex=i;
   s.list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
  }
  auto after=barrier(source,D3D12_RESOURCE_STATE_COPY_SOURCE,nativeState);s.list->ResourceBarrier(1,&after);s.recorded=true;
  logf("shadow map audit recorded frame=%llu eye=%u source=%p size=%llux%u layers=%u format=%u state=%u bytes=%llu",s.frame,s.eye,source,desc.Width,desc.Height,layers,desc.Format,s.state,s.bytes);
  if((*shots)[pair*2].recorded&&(*shots)[pair*2+1].recorded){last=pairFrame;pairFrame=0;++pair;}
 }
public:
 static void submitted(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList* const* lists){
  if(!installed.load(std::memory_order_relaxed))return;
  std::lock_guard lock(mutex);
  for(auto& s:*shots)if(s.recorded&&!s.submitted)for(unsigned i=0;i<count;++i)if(lists[i]==s.list.Get()){
   s.submitted=SUCCEEDED(queue->Signal(s.fence.Get(),1));break;
  }
 }
 static void poll(){
  if(!installed.load(std::memory_order_relaxed))return;
  std::unique_lock lock(mutex,std::try_to_lock);if(!lock)return;
  for(auto& s:*shots){if(!s.submitted||s.saved)continue;auto value=s.fence->GetCompletedValue();if(!value||value==UINT64_MAX)continue;
   s.saved=true;void* pixels{};D3D12_RANGE range{0,static_cast<SIZE_T>(s.bytes)};
   if(FAILED(s.readback->Map(0,&range,&pixels)))continue;
   wchar_t logPath[32768]{};FILE* file{};bool ok=false;
   if(GetEnvironmentVariableW(L"THIEF_LOG",logPath,32768)){
    auto p=std::filesystem::path(logPath);p.replace_extension();
    p+=L".shadow-"+std::to_wstring(s.frame)+L"-eye"+std::to_wstring(s.eye);
    auto raw=p;raw+=L".bin";_wfopen_s(&file,raw.c_str(),L"wb");
    if(file){ok=fwrite(pixels,1,s.bytes,file)==s.bytes;fclose(file);}
    auto meta=p;meta+=L".json";_wfopen_s(&file,meta.c_str(),L"wb");
    if(file){fprintf(file,"{\"frame\":%llu,\"eye\":%u,\"resource\":\"%p\",\"format\":%u,\"state\":%u,\"layers\":[",s.frame,s.eye,s.source.Get(),s.desc.Format,s.state);
     for(unsigned i=0;i<s.layers;++i){const auto& f=s.footprints[i];fprintf(file,"%s{\"offset\":%llu,\"width\":%u,\"height\":%u,\"pitch\":%u}",i?",":"",f.Offset,f.Footprint.Width,f.Footprint.Height,f.Footprint.RowPitch);}fprintf(file,"]}");fclose(file);
    }
    auto cam=p;cam+=L".camera.bin";_wfopen_s(&file,cam.c_str(),L"wb");if(file){fwrite(s.camera.data(),1,s.camera.size(),file);fclose(file);}
   }
   D3D12_RANGE none{};s.readback->Unmap(0,&none);logf("shadow map audit saved=%d frame=%llu eye=%u; native list fence complete",ok,s.frame,s.eye);
  }
 }
 static void install(uintptr_t base){
  wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_LIGHT_PASS_AUDIT",flag,2);if(flag[0]!=L'1')return;
  const std::array<unsigned char,8> expected{0x48,0x8b,0x8c,0x24,0,2,0,0};std::array<unsigned char,8> actual{};
  if(!readField(base+0x19083e8,actual)||actual!=expected){logf("shadow map audit refused: post-dispatch signature");return;}
  shots=new std::array<Shot,4>;
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x19083e8),capture));
  installed=bool(*hook);logf("shadow map audit installed=%d; two native paired atlases, no effect suppression",installed.load());
 }
};
}
