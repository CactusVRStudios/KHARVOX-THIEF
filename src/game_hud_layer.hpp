#pragma once
// Circle HUD capture integration, MIT licenses/CIRCLE-MIT.txt. Native Flash capture
// and the fenced D3D12 transfer are THIEF-specific. No generated HUD images.
#include "game_hud.hpp"
#include "cinema_canvas.hpp"
#include "hud_follow.hpp"
#include "stereo_timing.hpp"
template<class Api> class GameHudLayer {
 Api& xr;XrSession session;XrSpace local;ID3D12Device* device;ID3D12CommandQueue* queue;
 XrSwapchain swap{};std::vector<XrSwapchainImageD3D12KHR> images;
 ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> list;ComPtr<ID3D12Fence> fence;
 ColorTransfer transfer;PresentReadback readback;std::shared_ptr<const thief::GameHudImage> source;
 static constexpr UINT width=2048,height=1152;
 DXGI_FORMAT format{DXGI_FORMAT_UNKNOWN};UINT index{};uint64_t value{},consumed{},captured{};
 bool pending{},acquired{},ready{},failed{},shownCinema{},shownMenu{};UINT nativeWidth{},nativeHeight{};thief::HudFollow follow;
 bool fail(const char* reason){failed=true;logf("game HUD layer disabled: %s",reason);return false;}
 bool initialize(){
  if(format==DXGI_FORMAT_UNKNOWN)return fail("sRGB format unavailable");
  XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};sc.usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;sc.format=format;
  sc.sampleCount=sc.faceCount=sc.arraySize=sc.mipCount=1;sc.width=width;sc.height=height;
  if(XR_FAILED(xr.xrCreateSwapchain(session,&sc,&swap)))return fail("swapchain");
  uint32_t count{};if(XR_FAILED(xr.xrEnumerateSwapchainImages(swap,0,&count,nullptr))||!count)return fail("image count");
  images.assign(count,{XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR});
  if(XR_FAILED(xr.xrEnumerateSwapchainImages(swap,count,&count,reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data()))))return fail("images");
  if(FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)))||
     FAILED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)))||
     FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))))return fail("commands");
  excludeDrawList(list.Get());if(FAILED(list->Close()))return fail("close");
  try{transfer.initialize(device,format,false,false,false,false,true);}catch(...){return fail("alpha transfer pipeline");}
  logf("game HUD layer ready: continuous yaw/pitch 160ms, position 75ms, QPC clock, no roll, both eyes, outside FrameGen");return true;
 }
public:
 GameHudLayer(Api& a,XrSession s,XrSpace l,ID3D12Device* d,ID3D12CommandQueue* q,const std::vector<int64_t>& formats):xr(a),session(s),local(l),device(d),queue(q){
  for(auto f:{DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB})if(std::find(formats.begin(),formats.end(),int64_t(f))!=formats.end()){format=f;break;}
  readback.requestSuffix=L".hud-request";readback.outputSuffix=L".hud-";
 }
 UINT inputWidth()const{return nativeWidth;}
 UINT inputHeight()const{return nativeHeight;}
 XrRect2Di inputRect()const{
  const auto r=thief::cinemaCanvasRect(nativeWidth,nativeHeight);
  return {{int32_t(r.x),int32_t(r.y)},{int32_t(r.width),int32_t(r.height)}};
 }
 bool fill(XrCompositionLayerQuad& quad,bool projection,const XrPosef& head,uint64_t recenterSerial,const XrCompositionLayerQuad* cinemaPanel=nullptr,bool mainMenu=false){
  if(failed)return false;
  if(pending){const auto done=fence->GetCompletedValue();if(done==UINT64_MAX)return fail("device removed");
   if(done>=value){readback.poll(fence.Get());XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    if(XR_FAILED(xr.xrReleaseSwapchainImage(swap,&release)))return fail("release");
    captured=source->capturedAt;consumed=source->serial;shownCinema=source->cinema;shownMenu=source->mainMenu;
    nativeWidth=source->width;nativeHeight=source->height;source.reset();pending=acquired=false;ready=true;
    static unsigned reports{};if(reports++<3)logf("game HUD layer GPU complete and released serial=%llu",consumed);
   }
  }
  if(!projection){follow.reset();return false;}
  auto next=thief::completedGameHud();
  if(next&&next->cinema==bool(cinemaPanel)&&next->mainMenu==mainMenu&&GetTickCount64()-next->capturedAt<500&&next->serial>consumed&&!pending){
   if(!swap&&!initialize())return false;
   if(!acquired){XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};if(XR_FAILED(xr.xrAcquireSwapchainImage(swap,&acquire,&index)))return fail("acquire");acquired=true;}
   XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};wait.timeout=0;const auto result=xr.xrWaitSwapchainImage(swap,&wait);
   if(XR_FAILED(result))return fail("wait");
   if(result==XR_SUCCESS){
    if(index>=images.size()||FAILED(allocator->Reset())||FAILED(list->Reset(allocator.Get(),nullptr)))return fail("reset");
    source=std::move(next);
    auto b=barrier(source->color.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);list->ResourceBarrier(1,&b);
    // The native Flash stage is aspect-fitted in the middle of the eye-shaped
    // game target. Preserve its 16:9 authoring rectangle on a level HUD plane.
    const auto crop=thief::cinemaCanvasRect(source->width,source->height);
    transfer.record(device,list.Get(),source->color.Get(),images[index].texture,format,width,height,
     float(crop.width)/source->width,float(crop.height)/source->height,
     float(crop.x)/source->width,float(crop.y)/source->height);
    std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);
    readback.record(device,list.Get(),images[index].texture,value+1,D3D12_RESOURCE_STATE_RENDER_TARGET);
    if(FAILED(list->Close()))return fail("close");
    ID3D12CommandList* lists[]{list.Get()};pending=true;queue->ExecuteCommandLists(1,lists);
    if(FAILED(queue->Signal(fence.Get(),++value)))return fail("signal");
   }
  }
  if(!ready||shownCinema!=bool(cinemaPanel)||shownMenu!=mainMenu||GetTickCount64()-captured>1000){follow.reset();return false;}
  if(cinemaPanel){
   quad=*cinemaPanel;quad.eyeVisibility=XR_EYE_VISIBILITY_BOTH;
   quad.layerFlags=XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
   quad.subImage={};quad.subImage.swapchain=swap;quad.subImage.imageRect.extent={width,height};
   follow.reset();return true;
  }
  const double now=thief::performanceMs(thief::performanceTick())*.001;
  const auto placed=follow.update({{head.orientation.x,head.orientation.y,head.orientation.z,head.orientation.w},
   {head.position.x,head.position.y,head.position.z}},now,recenterSerial);
  quad={XR_TYPE_COMPOSITION_LAYER_QUAD};quad.space=local;quad.eyeVisibility=XR_EYE_VISIBILITY_BOTH;
  quad.layerFlags=XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
  quad.subImage.swapchain=swap;quad.subImage.imageRect.extent={width,height};quad.size={2.6f,2.6f*9.f/16.f};
  quad.pose={{placed.orientation.x,placed.orientation.y,placed.orientation.z,placed.orientation.w},{placed.position.x,placed.position.y,placed.position.z}};return true;
 }
 bool destroy(){
  if(pending&&fence->GetCompletedValue()<value){HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
   if(event){const bool registered=SUCCEEDED(fence->SetEventOnCompletion(value,event));if(registered)WaitForSingleObject(event,2000);if(!registered||fence->GetCompletedValue()>=value)CloseHandle(event);}
  }
  if(pending&&(fence->GetCompletedValue()<value||fence->GetCompletedValue()==UINT64_MAX)){
   allocator.Detach();list.Detach();fence.Detach();transfer.retainInFlight();readback.buffer.Detach();
   new std::shared_ptr<const thief::GameHudImage>(std::move(source));logf("game HUD retaining GPU resources after timeout");return false;
  }
  source.reset();if(swap)xr.xrDestroySwapchain(swap);swap={};return true;
 }
};
