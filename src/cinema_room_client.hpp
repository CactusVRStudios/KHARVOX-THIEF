#pragma once
#include "cinema_channel.hpp"
#include <wrl/client.h>
#include <memory>
#include <algorithm>
namespace thief::roomClient {
using Microsoft::WRL::ComPtr;
inline CinemaChannel channel;
inline CinemaTracking tracking;
inline ID3D12Device* device;
inline ID3D12CommandQueue* queue;
inline ComPtr<ID3D12Fence> fence;
inline uint64_t fenceValue,lastTick;
inline unsigned nextId;
inline bool readySent;
inline XrSessionState state=XR_SESSION_STATE_UNKNOWN;
struct Surface {
 ComPtr<ID3D12Resource> image;
 HANDLE handle{};unsigned id{};
 ~Surface(){if(handle)CloseHandle(handle);}
};
inline XrResult XRAPI_PTR createInstance(const XrInstanceCreateInfo*,XrInstance* out){*out=reinterpret_cast<XrInstance>(&channel);return XR_SUCCESS;}
inline XrResult XRAPI_PTR destroyInstance(XrInstance){return XR_SUCCESS;}
inline XrResult XRAPI_PTR system(XrInstance,const XrSystemGetInfo*,XrSystemId* out){*out=1;return XR_SUCCESS;}
inline XrResult XRAPI_PTR views(XrInstance,XrSystemId,XrViewConfigurationType,uint32_t cap,uint32_t* n,XrViewConfigurationView* out){
 *n=2;if(!cap)return XR_SUCCESS;if(cap<2)return XR_ERROR_SIZE_INSUFFICIENT;std::copy_n(channel.data->recommendations,2,out);return XR_SUCCESS;
}
inline XrResult XRAPI_PTR requirements(XrInstance,XrSystemId,XrGraphicsRequirementsD3D12KHR* out){out->adapterLuid=channel.data->adapter;out->minFeatureLevel=D3D_FEATURE_LEVEL_11_0;return XR_SUCCESS;}
inline XrResult XRAPI_PTR createSession(XrInstance,const XrSessionCreateInfo* info,XrSession* out){
 auto* graphics=static_cast<const XrGraphicsBindingD3D12KHR*>(info->next);device=graphics->device;queue=graphics->queue;
 if(FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))))return XR_ERROR_RUNTIME_FAILURE;
 auto guard=channel.lock(1000);if(!guard)return XR_ERROR_RUNTIME_FAILURE;
 channel.data->producer=GetCurrentProcessId();channel.data->serial=channel.data->ack=channel.data->count=0;
 tracking=channel.data->tracking;*out=reinterpret_cast<XrSession>(&channel);return XR_SUCCESS;
}
inline XrResult XRAPI_PTR destroySession(XrSession){
 auto g=channel.lock(100);if(g&&channel.data->producer==GetCurrentProcessId())channel.data->producer=0;
 return XR_SUCCESS;
}
inline XrResult XRAPI_PTR createSpace(XrSession,const XrReferenceSpaceCreateInfo* info,XrSpace* out){*out=reinterpret_cast<XrSpace>(uintptr_t(info->referenceSpaceType));return XR_SUCCESS;}
inline XrResult XRAPI_PTR destroySpace(XrSpace){return XR_SUCCESS;}
inline XrResult XRAPI_PTR formats(XrSession,uint32_t cap,uint32_t* n,int64_t* out){*n=1;if(cap)*out=channel.data->format;return XR_SUCCESS;}
inline XrResult XRAPI_PTR createSwap(XrSession,const XrSwapchainCreateInfo* info,XrSwapchain* out){
 auto s=std::make_unique<Surface>();s->id=++nextId;
 D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=info->width;d.Height=info->height;d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Format=DXGI_FORMAT(info->format);d.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
 D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;
 if(FAILED(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_SHARED,&d,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&s->image))))return XR_ERROR_OUT_OF_MEMORY;
 if(FAILED(device->CreateSharedHandle(s->image.Get(),nullptr,GENERIC_ALL,channel.surface(GetCurrentProcessId(),s->id).c_str(),&s->handle)))return XR_ERROR_RUNTIME_FAILURE;
 *out=reinterpret_cast<XrSwapchain>(s.release());return XR_SUCCESS;
}
inline XrResult XRAPI_PTR images(XrSwapchain swap,uint32_t cap,uint32_t* n,XrSwapchainImageBaseHeader* out){*n=1;if(cap)reinterpret_cast<XrSwapchainImageD3D12KHR*>(out)->texture=reinterpret_cast<Surface*>(swap)->image.Get();return XR_SUCCESS;}
inline XrResult XRAPI_PTR destroySwap(XrSwapchain swap){delete reinterpret_cast<Surface*>(swap);return XR_SUCCESS;}
inline XrResult XRAPI_PTR acquire(XrSwapchain,const XrSwapchainImageAcquireInfo*,uint32_t* out){*out=0;return XR_SUCCESS;}
inline XrResult XRAPI_PTR waitImage(XrSwapchain,const XrSwapchainImageWaitInfo*){return XR_SUCCESS;}
inline XrResult XRAPI_PTR release(XrSwapchain,const XrSwapchainImageReleaseInfo*){return XR_SUCCESS;}
inline XrResult XRAPI_PTR poll(XrInstance,XrEventDataBuffer* out){
 XrSessionState next=!readySent?XR_SESSION_STATE_READY:tracking.focused?XR_SESSION_STATE_FOCUSED:tracking.visible?XR_SESSION_STATE_VISIBLE:XR_SESSION_STATE_SYNCHRONIZED;
 if(next==state)return XR_EVENT_UNAVAILABLE;
 auto* e=reinterpret_cast<XrEventDataSessionStateChanged*>(out);*e={XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED};e->session=reinterpret_cast<XrSession>(&channel);e->state=state=next;readySent=true;return XR_SUCCESS;
}
inline XrResult XRAPI_PTR beginSession(XrSession,const XrSessionBeginInfo*){return XR_SUCCESS;}
inline XrResult XRAPI_PTR endSession(XrSession){return XR_SUCCESS;}
inline XrResult XRAPI_PTR waitFrame(XrSession,const XrFrameWaitInfo*,XrFrameState* out){
 for(;;){
  {auto g=channel.lock(20);if(g){
   if(channel.data->producer!=GetCurrentProcessId()||GetTickCount64()-channel.data->tracking.tick>30000)return XR_ERROR_SESSION_LOST;
   if(uint64_t(channel.data->tracking.time)!=lastTick&&channel.data->ack==channel.data->serial){
    tracking=channel.data->tracking;lastTick=uint64_t(tracking.time);out->predictedDisplayTime=tracking.time;out->predictedDisplayPeriod=tracking.period;out->shouldRender=tracking.valid;return XR_SUCCESS;
   }
  }}Sleep(1);
 }
}
inline XrResult XRAPI_PTR beginFrame(XrSession,const XrFrameBeginInfo*){return XR_SUCCESS;}
inline XrResult XRAPI_PTR locateViews(XrSession,const XrViewLocateInfo*,XrViewState* st,uint32_t cap,uint32_t* n,XrView* out){
 *n=2;if(cap<2)return XR_ERROR_SIZE_INSUFFICIENT;std::copy_n(tracking.eyes,2,out);st->viewStateFlags=tracking.valid?XR_VIEW_STATE_POSITION_VALID_BIT|XR_VIEW_STATE_ORIENTATION_VALID_BIT:0;return XR_SUCCESS;
}
inline XrResult XRAPI_PTR locateSpace(XrSpace,XrSpace,XrTime,XrSpaceLocation* loc){
 loc->locationFlags=tracking.valid?XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_VALID_BIT:0;loc->pose=tracking.eyes[0].pose;
 const auto& b=tracking.eyes[1].pose.position;auto& a=loc->pose.position;a={(a.x+b.x)*.5f,(a.y+b.y)*.5f,(a.z+b.z)*.5f};return XR_SUCCESS;
}
inline XrResult XRAPI_PTR endFrame(XrSession,const XrFrameEndInfo* frame){
 if(!frame->layerCount)return XR_SUCCESS;
 if(FAILED(queue->Signal(fence.Get(),++fenceValue))||FAILED(fence->SetEventOnCompletion(fenceValue,nullptr)))return XR_ERROR_RUNTIME_FAILURE;
 auto g=channel.lock(50);if(!g)return XR_SUCCESS;
 auto& shared=*channel.data;if(shared.producer!=GetCurrentProcessId())return XR_ERROR_SESSION_LOST;
 shared.count=0;
 for(unsigned i=0;i<frame->layerCount&&shared.count<std::size(shared.panels);++i){
  if(frame->layers[i]->type!=XR_TYPE_COMPOSITION_LAYER_QUAD)continue;
  const auto& q=*reinterpret_cast<const XrCompositionLayerQuad*>(frame->layers[i]);
  shared.panels[shared.count++]={reinterpret_cast<Surface*>(q.subImage.swapchain)->id,q.subImage.imageRect,q.size,q.eyeVisibility,q.layerFlags,q.pose,uintptr_t(q.space)==XR_REFERENCE_SPACE_TYPE_VIEW};
 }
 shared.published=GetTickCount64();++shared.serial;return XR_SUCCESS;
}
// Internal dispatch for the existing Cinema compositor. Only the room host calls OpenXR.
inline XrResult XRAPI_PTR get(XrInstance,const char* name,PFN_xrVoidFunction* out){
#define ENTRY(key,fn) if(!strcmp(name,#key)){*out=reinterpret_cast<PFN_xrVoidFunction>(fn);return XR_SUCCESS;}
 ENTRY(xrCreateInstance,createInstance) ENTRY(xrDestroyInstance,destroyInstance) ENTRY(xrGetSystem,system) ENTRY(xrEnumerateViewConfigurationViews,views)
 ENTRY(xrGetD3D12GraphicsRequirementsKHR,requirements) ENTRY(xrCreateSession,createSession) ENTRY(xrDestroySession,destroySession) ENTRY(xrCreateReferenceSpace,createSpace) ENTRY(xrDestroySpace,destroySpace)
 ENTRY(xrEnumerateSwapchainFormats,formats) ENTRY(xrCreateSwapchain,createSwap) ENTRY(xrEnumerateSwapchainImages,images) ENTRY(xrDestroySwapchain,destroySwap) ENTRY(xrAcquireSwapchainImage,acquire) ENTRY(xrWaitSwapchainImage,waitImage) ENTRY(xrReleaseSwapchainImage,release)
 ENTRY(xrPollEvent,poll) ENTRY(xrBeginSession,beginSession) ENTRY(xrEndSession,endSession) ENTRY(xrWaitFrame,waitFrame) ENTRY(xrBeginFrame,beginFrame) ENTRY(xrEndFrame,endFrame) ENTRY(xrLocateViews,locateViews) ENTRY(xrLocateSpace,locateSpace)
#undef ENTRY
 *out=nullptr;return XR_ERROR_FUNCTION_UNSUPPORTED;
}
}
