#pragma once
#include "framegen/dlssg.hpp"
#include "draw_probe.hpp"
#include "stereo_timing.hpp"
#include <atomic>
#include <array>
#include <stdexcept>
#include <thread>
#include <string>

namespace thief {
// Exclusively owns new NGX features until creation AND its GPU commands finish.
// The XR thread polls done and keeps presenting fresh real pairs meanwhile.
// No simultaneous create/evaluate/release on these feature/parameter objects.
struct FrameGenerationPrepare {
 using ComDevice=Microsoft::WRL::ComPtr<ID3D12Device>;
 ComDevice device;Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
 Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
 Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list;
 Microsoft::WRL::ComPtr<ID3D12Fence> fence;
 std::array<circle::fg::FeaturePtr,2> features;
 UINT w{},h{},rw{},rh{};std::atomic<bool> done{};bool safe{true};std::string error;
 ~FrameGenerationPrepare(){
  // Same lifetime rule as the producer: a failed GPU wait cannot free work
  // still referenced by the driver. Retain only this failed bundle until exit.
  if(!safe){for(auto& f:features)f.release();allocator.Detach();list.Detach();fence.Detach();queue.Detach();device.Detach();}
 }
 void run(){
  const auto started=performanceTick();
  auto check=[](HRESULT hr,const char* what){if(FAILED(hr))throw std::runtime_error(what);};
  try{
   check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"FG prepare allocator");
   check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)),"FG prepare list");excludeDrawList(list.Get());
   check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"FG prepare fence");
   for(auto& f:features){std::string reason;f=circle::fg::create(list.Get(),w,h,rw,rh,DXGI_FORMAT_R8G8B8A8_UNORM,reason);if(!f)throw std::runtime_error(reason);}
   check(list->Close(),"FG prepare close");ID3D12CommandList* lists[]{list.Get()};safe=false;
   queue->ExecuteCommandLists(1,lists);check(queue->Signal(fence.Get(),1),"FG prepare signal");
   HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);if(!event)throw std::runtime_error("FG prepare event");
   auto hr=fence->SetEventOnCompletion(1,event);
   const auto wait=SUCCEEDED(hr)?WaitForSingleObject(event,2000):WAIT_FAILED;
   const auto value=fence->GetCompletedValue();safe=value>=1&&value!=UINT64_MAX;
   if(safe||FAILED(hr))CloseHandle(event); // A pending completion can still signal.
   if(wait!=WAIT_OBJECT_0||!safe)throw std::runtime_error("FG prepare GPU incomplete");
  }catch(const std::exception& e){error=e.what();}
  logf("FG asynchronous initialization completed ms=%.3f color=%ux%u guides=%ux%u success=%d; XR and producer did not wait for feature creation",performanceMs(performanceTick()-started),w,h,rw,rh,error.empty());
  done.store(true,std::memory_order_release);
 }
 static std::shared_ptr<FrameGenerationPrepare> begin(ID3D12Device* d,ID3D12CommandQueue* q,UINT w,UINT h,UINT rw,UINT rh){
  auto p=std::make_shared<FrameGenerationPrepare>();p->device=d;p->queue=q;p->w=w;p->h=h;p->rw=rw;p->rh=rh;
  std::thread([p]{p->run();}).detach();return p;
 }
};
}
