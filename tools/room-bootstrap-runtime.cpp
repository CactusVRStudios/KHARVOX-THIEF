// Offline OpenXR fixture for the real bootstrap executable. Uses WARP only;
// never loads a headset runtime or changes the user's OpenXR registration.
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <cstring>
#include <cmath>
#include <atomic>
#include <string>
#include <map>
#include <vector>
using Microsoft::WRL::ComPtr;
namespace {
ID3D12Device* device{};ID3D12CommandQueue* queue{};int eventIndex{};bool running{},frameOpen{};uint64_t frames{};
struct Status {LONG frames,violations,sessionClosed,instanceClosed,button,sampleRequest,sampleDone,bluePixels[2];};Status* status{};HANDLE mapping{};
void violation(){if(status)InterlockedIncrement(&status->violations);}
struct Swap {ComPtr<ID3D12Resource> image;bool acquired{};};
XrResult XRAPI_PTR createInstance(const XrInstanceCreateInfo*,XrInstance* out){
 wchar_t name[256]{};GetEnvironmentVariableW(L"THIEF_BOOTSTRAP_QA_STATE",name,256);
 mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);if(mapping)status=static_cast<Status*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Status)));
 if(!status)return XR_ERROR_INITIALIZATION_FAILED;*out=reinterpret_cast<XrInstance>(1);return XR_SUCCESS;
}
XrResult XRAPI_PTR destroyInstance(XrInstance){if(!status->sessionClosed)violation();InterlockedExchange(&status->instanceClosed,1);UnmapViewOfFile(status);status=nullptr;CloseHandle(mapping);return XR_SUCCESS;}
XrResult XRAPI_PTR getSystem(XrInstance,const XrSystemGetInfo*,XrSystemId* out){*out=1;return XR_SUCCESS;}
XrResult XRAPI_PTR enumerateViews(XrInstance,XrSystemId,XrViewConfigurationType,uint32_t cap,uint32_t* n,XrViewConfigurationView* out){*n=2;if(cap<2)return XR_ERROR_SIZE_INSUFFICIENT;for(int i=0;i<2;++i){out[i].recommendedImageRectWidth=128;out[i].recommendedImageRectHeight=128;out[i].maxImageRectWidth=out[i].maxImageRectHeight=2048;out[i].recommendedSwapchainSampleCount=out[i].maxSwapchainSampleCount=1;}return XR_SUCCESS;}
XrResult XRAPI_PTR requirements(XrInstance,XrSystemId,XrGraphicsRequirementsD3D12KHR* out){
 auto library=LoadLibraryExW(L"dxgi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);auto fn=reinterpret_cast<HRESULT(WINAPI*)(REFIID,void**)>(GetProcAddress(library,"CreateDXGIFactory1"));
 ComPtr<IDXGIFactory4> factory;ComPtr<IDXGIAdapter1> warp;DXGI_ADAPTER_DESC1 desc{};
 if(!fn||FAILED(fn(IID_PPV_ARGS(&factory)))||FAILED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))||FAILED(warp->GetDesc1(&desc)))return XR_ERROR_GRAPHICS_DEVICE_INVALID;
 out->adapterLuid=desc.AdapterLuid;out->minFeatureLevel=D3D_FEATURE_LEVEL_11_0;return XR_SUCCESS;
}
XrResult XRAPI_PTR createSession(XrInstance,const XrSessionCreateInfo* ci,XrSession* out){auto* binding=static_cast<const XrGraphicsBindingD3D12KHR*>(ci->next);if(!binding||!binding->device||!binding->queue)return XR_ERROR_GRAPHICS_DEVICE_INVALID;device=binding->device;queue=binding->queue;*out=reinterpret_cast<XrSession>(2);return XR_SUCCESS;}
XrResult XRAPI_PTR destroySession(XrSession){if(running||frameOpen)violation();InterlockedExchange(&status->sessionClosed,1);return XR_SUCCESS;}
XrResult XRAPI_PTR createSpace(XrSession,const XrReferenceSpaceCreateInfo*,XrSpace* out){*out=reinterpret_cast<XrSpace>(3);return XR_SUCCESS;}
XrResult XRAPI_PTR destroySpace(XrSpace){return XR_SUCCESS;}
XrResult XRAPI_PTR formats(XrSession,uint32_t cap,uint32_t* n,int64_t* out){*n=1;if(cap)out[0]=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;return XR_SUCCESS;}
XrResult XRAPI_PTR createSwap(XrSession,const XrSwapchainCreateInfo* ci,XrSwapchain* out){auto* s=new Swap;D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=ci->width;d.Height=ci->height;d.DepthOrArraySize=d.MipLevels=1;d.Format=DXGI_FORMAT(ci->format);d.SampleDesc.Count=1;d.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;D3D12_HEAP_PROPERTIES h{};h.Type=D3D12_HEAP_TYPE_DEFAULT;if(FAILED(device->CreateCommittedResource(&h,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&s->image)))){delete s;return XR_ERROR_OUT_OF_MEMORY;}*out=reinterpret_cast<XrSwapchain>(s);return XR_SUCCESS;}
XrResult XRAPI_PTR enumerateImages(XrSwapchain h,uint32_t cap,uint32_t* n,XrSwapchainImageBaseHeader* images){*n=1;if(cap)reinterpret_cast<XrSwapchainImageD3D12KHR*>(images)->texture=reinterpret_cast<Swap*>(h)->image.Get();return XR_SUCCESS;}
XrResult XRAPI_PTR acquire(XrSwapchain h,const XrSwapchainImageAcquireInfo*,uint32_t* index){auto& s=*reinterpret_cast<Swap*>(h);if(s.acquired)violation();s.acquired=true;*index=0;return XR_SUCCESS;}
XrResult XRAPI_PTR waitImage(XrSwapchain h,const XrSwapchainImageWaitInfo*){if(!reinterpret_cast<Swap*>(h)->acquired)violation();return XR_SUCCESS;}
XrResult XRAPI_PTR release(XrSwapchain h,const XrSwapchainImageReleaseInfo*){auto& s=*reinterpret_cast<Swap*>(h);if(!s.acquired)violation();s.acquired=false;return XR_SUCCESS;}
XrResult XRAPI_PTR destroySwap(XrSwapchain h){auto* s=reinterpret_cast<Swap*>(h);if(s->acquired)violation();delete s;return XR_SUCCESS;}
XrResult XRAPI_PTR poll(XrInstance,XrEventDataBuffer* out){if(eventIndex==0||eventIndex==1||eventIndex==3){auto* e=reinterpret_cast<XrEventDataSessionStateChanged*>(out);*e={XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED};e->session=reinterpret_cast<XrSession>(2);e->state=eventIndex==0?XR_SESSION_STATE_READY:eventIndex==1?XR_SESSION_STATE_FOCUSED:XR_SESSION_STATE_STOPPING;++eventIndex;return XR_SUCCESS;}return XR_EVENT_UNAVAILABLE;}
XrResult XRAPI_PTR beginSession(XrSession,const XrSessionBeginInfo*){running=true;return XR_SUCCESS;}
XrResult XRAPI_PTR endSession(XrSession){running=false;return XR_SUCCESS;}
XrResult XRAPI_PTR requestExit(XrSession){eventIndex=3;return XR_SUCCESS;}
XrResult XRAPI_PTR waitFrame(XrSession,const XrFrameWaitInfo*,XrFrameState* out){if(frameOpen)violation();Sleep(11);out->shouldRender=XR_TRUE;out->predictedDisplayTime=XrTime(++frames*11111111);out->predictedDisplayPeriod=11111111;return XR_SUCCESS;}
XrResult XRAPI_PTR beginFrame(XrSession,const XrFrameBeginInfo*){if(frameOpen)violation();frameOpen=true;return XR_SUCCESS;}
// Read the submitted eye, including the real room geometry, screen UVs and texture.
// Count the distinctive navy canvas within the center of the virtual screen.
LONG screenPixels(XrSwapchain handle,bool loading=false){
 auto* image=reinterpret_cast<Swap*>(handle)->image.Get();const auto desc=image->GetDesc();
 UINT64 bytes{};D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
 device->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
 D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
 buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;
 buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
 ComPtr<ID3D12Resource> readback;ComPtr<ID3D12CommandAllocator> allocator;
 ComPtr<ID3D12GraphicsCommandList> list;ComPtr<ID3D12Fence> fence;
 if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)))||
    FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)))||
    FAILED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)))||
    FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))))return -1;
 D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
 b.Transition={image,0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
 D3D12_TEXTURE_COPY_LOCATION dest{readback.Get(),D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
 dest.PlacedFootprint=footprint;D3D12_TEXTURE_COPY_LOCATION src{image,D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
 list->CopyTextureRegion(&dest,0,0,0,&src,nullptr);
 std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);
 if(FAILED(list->Close()))return -1;
 ID3D12CommandList* submitted[]{list.Get()};queue->ExecuteCommandLists(1,submitted);
 if(FAILED(queue->Signal(fence.Get(),1))||FAILED(fence->SetEventOnCompletion(1,nullptr)))return -1;
 unsigned char* data{};if(FAILED(readback->Map(0,nullptr,reinterpret_cast<void**>(&data))))return -1;
 LONG count=0;
 if(loading&&desc.Width==64&&desc.Height==36){if(data[0]==255&&data[1]==0)count=-2-XR_EYE_VISIBILITY_LEFT;else if(data[1]==255&&data[0]==0)count=-2-XR_EYE_VISIBILITY_RIGHT;}
 for(unsigned y=loading?0:42;y<(loading?desc.Height:64);++y)for(unsigned x=loading?0:48;x<(loading?desc.Width:80);++x){
  const auto* pixel=data+y*footprint.Footprint.RowPitch+x*4;
  if(loading){if(y>desc.Height/10&&y<desc.Height/2&&pixel[0]==115&&pixel[1]==115&&pixel[2]==255)++count;continue;}
  if(pixel[0]<=2&&pixel[1]<=2&&pixel[2]>=30&&pixel[2]<=36)++count;
 }
 D3D12_RANGE none{};readback->Unmap(0,&none);return count;
}
XrResult XRAPI_PTR endFrame(XrSession,const XrFrameEndInfo* info){
 if(!frameOpen)violation();frameOpen=false;
 const XrCompositionLayerProjection* room=nullptr;const XrCompositionLayerQuad* card=nullptr;
 for(unsigned i=0;i<info->layerCount;++i){
  if(info->layers[i]->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION){
   room=reinterpret_cast<const XrCompositionLayerProjection*>(info->layers[i]);if(room->viewCount!=2||i!=0)violation();
  }else if(info->layers[i]->type==XR_TYPE_COMPOSITION_LAYER_QUAD){
   card=reinterpret_cast<const XrCompositionLayerQuad*>(info->layers[i]);
   if(card->eyeVisibility!=XR_EYE_VISIBILITY_BOTH){
    if(!room||card->subImage.imageRect.extent.width!=64||card->subImage.imageRect.extent.height!=36)violation();
    else {auto pixels=screenPixels(card->subImage.swapchain,true);if(pixels!=-2-static_cast<LONG>(card->eyeVisibility))violation();else InterlockedIncrement(&status->bluePixels[card->eyeVisibility==XR_EYE_VISIBILITY_RIGHT]);}
   }else if(card->subImage.imageRect.extent.width!=864||card->subImage.imageRect.extent.height!=486||
      card->size.width<=0||std::abs(card->size.width/card->size.height-16.f/9)>.001f||card->pose.position.z>=0)violation();
  }else violation();
 }
 if(room||card)InterlockedIncrement(&status->frames);
 const LONG request=InterlockedCompareExchange(&status->sampleRequest,0,0);
 if(request!=status->sampleDone){
  if(request==2&&!card)return XR_SUCCESS;
  if(card){const auto pixels=screenPixels(card->subImage.swapchain,true);status->bluePixels[0]=status->bluePixels[1]=pixels;}
  else if(room){for(unsigned eye=0;eye<2;++eye)status->bluePixels[eye]=screenPixels(room->views[eye].subImage.swapchain);}
  else return XR_SUCCESS;
  InterlockedExchange(&status->sampleDone,request);
 }
 return XR_SUCCESS;
}
std::map<std::string,XrPath> paths;
uintptr_t nextAction=1;XrAction testedAction{};
XrResult XRAPI_PTR stringToPath(XrInstance,const char* text,XrPath* out){
 auto [it,inserted]=paths.emplace(text,paths.size()+1);*out=it->second;return XR_SUCCESS;
}
XrResult XRAPI_PTR createSet(XrInstance,const XrActionSetCreateInfo*,XrActionSet* out){*out=reinterpret_cast<XrActionSet>(1);return XR_SUCCESS;}
XrResult XRAPI_PTR destroySet(XrActionSet){return XR_SUCCESS;}
XrResult XRAPI_PTR createAction(XrActionSet,const XrActionCreateInfo*,XrAction* out){*out=reinterpret_cast<XrAction>(nextAction++);return XR_SUCCESS;}
XrResult XRAPI_PTR suggest(XrInstance,const XrInteractionProfileSuggestedBinding* info){
 if(info->interactionProfile==paths["/interaction_profiles/oculus/touch_controller"]){
  for(uint32_t i=0;i<info->countSuggestedBindings;++i)
   if(info->suggestedBindings[i].binding==paths["/user/hand/right/input/b/click"])testedAction=info->suggestedBindings[i].action;
 }
 return XR_SUCCESS;
}
XrResult XRAPI_PTR attachSets(XrSession,const XrSessionActionSetsAttachInfo*){return XR_SUCCESS;}
XrResult XRAPI_PTR syncActions(XrSession,const XrActionsSyncInfo*){return XR_SUCCESS;}
XrResult XRAPI_PTR readButton(XrSession,const XrActionStateGetInfo* query,XrActionStateBoolean* value){
 value->isActive=query->action==testedAction;value->currentState=value->isActive&&InterlockedCompareExchange(&status->button,0,0);
 return XR_SUCCESS;
}
XrResult XRAPI_PTR locate(XrSession,const XrViewLocateInfo*,XrViewState* state,uint32_t cap,uint32_t* n,XrView* out){if(cap<2)return XR_ERROR_SIZE_INSUFFICIENT;*n=2;state->viewStateFlags=XR_VIEW_STATE_ORIENTATION_VALID_BIT|XR_VIEW_STATE_POSITION_VALID_BIT;for(int i=0;i<2;++i){out[i].pose.orientation={0,0,0,1};out[i].pose.position={i?.032f:-.032f,1.6f,float(frames%10)*.001f};out[i].fov={-.9f,.9f,.8f,-.8f};}return XR_SUCCESS;}
}
extern "C" __declspec(dllexport) XrResult XRAPI_PTR xrGetInstanceProcAddr(XrInstance,const char* name,PFN_xrVoidFunction* out){
#define FN(n,f) if(!strcmp(name,#n)){*out=reinterpret_cast<PFN_xrVoidFunction>(f);return XR_SUCCESS;}
 FN(xrStringToPath,stringToPath) FN(xrCreateActionSet,createSet) FN(xrCreateAction,createAction) FN(xrDestroyActionSet,destroySet)
 FN(xrSuggestInteractionProfileBindings,suggest) FN(xrAttachSessionActionSets,attachSets) FN(xrSyncActions,syncActions) FN(xrGetActionStateBoolean,readButton)
 FN(xrCreateInstance,createInstance) FN(xrDestroyInstance,destroyInstance) FN(xrGetSystem,getSystem) FN(xrEnumerateViewConfigurationViews,enumerateViews)
 FN(xrGetD3D12GraphicsRequirementsKHR,requirements) FN(xrCreateSession,createSession) FN(xrDestroySession,destroySession) FN(xrCreateReferenceSpace,createSpace) FN(xrDestroySpace,destroySpace)
 FN(xrEnumerateSwapchainFormats,formats) FN(xrCreateSwapchain,createSwap) FN(xrEnumerateSwapchainImages,enumerateImages) FN(xrAcquireSwapchainImage,acquire) FN(xrWaitSwapchainImage,waitImage) FN(xrReleaseSwapchainImage,release) FN(xrDestroySwapchain,destroySwap)
 FN(xrPollEvent,poll) FN(xrBeginSession,beginSession) FN(xrEndSession,endSession) FN(xrRequestExitSession,requestExit) FN(xrWaitFrame,waitFrame) FN(xrBeginFrame,beginFrame) FN(xrEndFrame,endFrame) FN(xrLocateViews,locate)
#undef FN
 *out=nullptr;return XR_ERROR_FUNCTION_UNSUPPORTED;
}
