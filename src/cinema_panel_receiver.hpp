#pragma once
#include "cinema_channel.hpp"
#include "cinema_room.hpp"
#include <map>
#include <vector>
#include <wrl/client.h>
namespace thief {
template<class Api> class CinemaPanelReceiver {
 using Resource=Microsoft::WRL::ComPtr<ID3D12Resource>;
 struct Target {Resource source;XrSwapchain swap{};std::vector<XrSwapchainImageD3D12KHR> images;};
 Api& xr;XrSession session;XrSpace space,view;ID3D12Device* device;ID3D12CommandQueue* queue;
 Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
 Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list;
 Microsoft::WRL::ComPtr<ID3D12Fence> fence;
 uint64_t value{};DWORD owner{};
 std::map<unsigned,Target> targets;
 std::vector<XrCompositionLayerQuad> layers;
 static void hr(HRESULT result){if(FAILED(result))throw std::runtime_error("Cinema panel D3D transfer failed");}
 static void result(XrResult r){if(XR_FAILED(r))throw std::runtime_error("Cinema panel swapchain failed");}
 void clear(){layers.clear();for(auto& item:targets)if(item.second.swap)xr.xrDestroySwapchain(item.second.swap);targets.clear();}
 Target& prepare(CinemaChannel& link,unsigned id){
  auto& t=targets[id];if(t.swap)return t;
  HANDLE handle{};hr(device->OpenSharedHandleByName(link.surface(owner,id).c_str(),GENERIC_ALL,&handle));
  auto status=device->OpenSharedHandle(handle,IID_PPV_ARGS(&t.source));CloseHandle(handle);hr(status);
  auto desc=t.source->GetDesc();XrSwapchainCreateInfo ci{XR_TYPE_SWAPCHAIN_CREATE_INFO};ci.format=desc.Format;
  ci.width=UINT(desc.Width);ci.height=desc.Height;ci.arraySize=ci.sampleCount=ci.faceCount=ci.mipCount=1;
  ci.usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT|XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
  result(xr.xrCreateSwapchain(session,&ci,&t.swap));uint32_t count{};
  result(xr.xrEnumerateSwapchainImages(t.swap,0,&count,nullptr));t.images.assign(count,{XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR});
  result(xr.xrEnumerateSwapchainImages(t.swap,count,&count,reinterpret_cast<XrSwapchainImageBaseHeader*>(t.images.data())));return t;
 }
public:
 CinemaPanelReceiver(Api& api,XrSession s,XrSpace local,XrSpace head,ID3D12Device* d,ID3D12CommandQueue* q):xr(api),session(s),space(local),view(head),device(d),queue(q){
  hr(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)));
  hr(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)));hr(list->Close());
  hr(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
 }
 ~CinemaPanelReceiver(){clear();}
 void update(CinemaChannel& link,const CinemaTracking& tracking,const XrPosef& screen,CinemaRoom* room){
  // Never wait for a game process to publish. The host always drives its own frames.
  auto g=link.lock();if(!g)return;
  auto& frame=*link.data;frame.tracking=tracking;
  if(owner!=frame.producer){clear();owner=frame.producer;}
  if(!owner||GetTickCount64()-frame.published>750){layers.clear();}
  if(frame.serial==frame.ack)return;
  try{
   layers.clear();bool sampled=false;
   for(unsigned i=0;i<frame.count&&i<std::size(frame.panels);++i){
    const auto& panel=frame.panels[i];auto& t=prepare(link,panel.surface);
    uint32_t index{};XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};result(xr.xrAcquireSwapchainImage(t.swap,&ai,&index));
    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};wi.timeout=XR_INFINITE_DURATION;result(xr.xrWaitSwapchainImage(t.swap,&wi));
    hr(allocator->Reset());hr(list->Reset(allocator.Get(),nullptr));auto* dst=t.images.at(index).texture;
    D3D12_RESOURCE_BARRIER barriers[2]{};
    for(auto& b:barriers){b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;b.Transition.StateBefore=D3D12_RESOURCE_STATE_RENDER_TARGET;}
    barriers[0].Transition.pResource=t.source.Get();barriers[0].Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE;
    barriers[1].Transition.pResource=dst;barriers[1].Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_DEST;
    list->ResourceBarrier(2,barriers);list->CopyResource(dst,t.source.Get());
    for(auto& b:barriers)std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(2,barriers);
    if(i==0&&room){room->recordMonoSample(list.Get(),{t.source.Get(),false,true,panel.rect,D3D12_RESOURCE_STATE_RENDER_TARGET,DXGI_FORMAT(t.source->GetDesc().Format)});sampled=true;}
    hr(list->Close());ID3D12CommandList* lists[]{list.Get()};queue->ExecuteCommandLists(1,lists);
    hr(queue->Signal(fence.Get(),++value));hr(fence->SetEventOnCompletion(value,nullptr));
    if(sampled&&i==0)room->monoSampleCompleted();
    XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};result(xr.xrReleaseSwapchainImage(t.swap,&ri));
    XrCompositionLayerQuad q{XR_TYPE_COMPOSITION_LAYER_QUAD};q.layerFlags=panel.flags;q.space=panel.viewSpace?view:space;q.eyeVisibility=panel.eye;q.subImage={t.swap,panel.rect,0};
    q.pose=!panel.viewSpace&&(i==0||panel.eye!=XR_EYE_VISIBILITY_BOTH)?screen:panel.pose;q.size=panel.size;layers.push_back(q);
   }
   // Reclaim replaced game surfaces after their final transfer.
   for(auto it=targets.begin();it!=targets.end();){
    bool used=false;for(auto& q:layers)used|=q.subImage.swapchain==it->second.swap;
    if(used){++it;continue;}xr.xrDestroySwapchain(it->second.swap);it=targets.erase(it);
   }
  }catch(const std::exception& e){logf("Cinema panel skipped: %s",e.what());clear();}
  frame.ack=frame.serial;
 }
 bool visible()const{return !layers.empty();}
 unsigned append(const XrCompositionLayerBaseHeader** out)const{for(auto& q:layers)*out++=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&q);return unsigned(layers.size());}
};
}
