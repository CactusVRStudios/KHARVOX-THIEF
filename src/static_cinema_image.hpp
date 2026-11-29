#pragma once
#include "pause_bindings_image.hpp"
#include <openxr/openxr_platform.h>
#include <wrl/client.h>
#include <DirectXPackedVector.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <vector>

inline std::filesystem::path cinemaAssetPath(const wchar_t* name){
 wchar_t path[32768]{};
 const auto length=GetEnvironmentVariableW(name,path,32768);
 return length&&length<32768?std::filesystem::path(path):std::filesystem::path();
}
inline std::filesystem::path loadingScreenPath(){return cinemaAssetPath(L"THIEF_CINEMA_LOADING_IMAGE");}

// Both eyes use the same immutable image on the physical screen plane.
// Decode and upload only on the first request in this XR session.
template<class Api> class StaticCinemaImage {
 Api& xr;XrSession session;XrSpace local;ID3D12Device* device;ID3D12CommandQueue* queue;
 XrSwapchain swap{};std::vector<XrSwapchainImageD3D12KHR> images;
 Microsoft::WRL::ComPtr<ID3D12Resource> upload;Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
 Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list;Microsoft::WRL::ComPtr<ID3D12Fence> fence;
 DXGI_FORMAT format{DXGI_FORMAT_UNKNOWN};UINT width{},height{},index{};
 D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
 bool attempted{},failed{},acquired{},pending{},ready{};
 bool fail(const char* why){failed=true;logf("static cinema image unavailable: %s",why);return false;}
 bool initialize(const std::filesystem::path& path){
  if(format==DXGI_FORMAT_UNKNOWN)return fail("SDR swapchain format");
  thief::BindingsImage pixels;
  try{pixels=thief::loadBindingsImage(path.c_str());}catch(const std::exception& e){return fail(e.what());}
  width=pixels.width;height=pixels.height;
  XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};sc.createFlags=XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT;
  sc.usageFlags=XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT|XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
  sc.format=format;sc.width=width;sc.height=height;sc.sampleCount=sc.faceCount=sc.arraySize=sc.mipCount=1;
  if(XR_FAILED(xr.xrCreateSwapchain(session,&sc,&swap)))return fail("create swapchain");
  uint32_t count{};if(XR_FAILED(xr.xrEnumerateSwapchainImages(swap,0,&count,nullptr))||!count)return fail("image count");
  images.assign(count,{XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR});
  if(XR_FAILED(xr.xrEnumerateSwapchainImages(swap,count,&count,reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data()))))return fail("images");
  const auto desc=images[0].texture->GetDesc();UINT rows{};UINT64 rowBytes{},bytes{};
  device->GetCopyableFootprints(&desc,0,1,0,&footprint,&rows,&rowBytes,&bytes);
  const bool linear=format==DXGI_FORMAT_R16G16B16A16_FLOAT;
  if(desc.Width!=width||desc.Height!=height||rows!=height||rowBytes!=uint64_t(width)*(linear?8:4))return fail("texture layout");
  D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
  D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=1;
  buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload)))||
     FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)))||
     FAILED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)))||
     FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))))return fail("upload resources");
  excludeDrawList(list.Get());
  unsigned char* mapped{};D3D12_RANGE noRead{};
  if(FAILED(upload->Map(0,&noRead,reinterpret_cast<void**>(&mapped))))return fail("map");
  const bool bgr=format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
  std::array<uint16_t,256> lut{};
  if(linear)for(unsigned i=0;i<lut.size();++i){
   const float s=i/255.f;
   lut[i]=DirectX::PackedVector::XMConvertFloatToHalf(s<=.04045f?s/12.92f:std::pow((s+.055f)/1.055f,2.4f));
  }
  for(UINT y=0;y<height;++y){auto* row=mapped+footprint.Offset+size_t(y)*footprint.Footprint.RowPitch;
   auto* source=pixels.rgba.data()+size_t(y)*width*4;
   if(linear){
    auto* out=reinterpret_cast<uint16_t*>(row);
    for(size_t i=0;i<size_t(width)*4;++i)out[i]=lut[source[i]]; // decoder supplies opaque alpha
   }else{
    memcpy(row,source,size_t(width)*4);
    if(bgr)for(UINT x=0;x<width;++x)std::swap(row[x*4],row[x*4+2]);
   }
  }
  upload->Unmap(0,nullptr);
  logf("static cinema image decoded=%ls size=%ux%u",path.c_str(),width,height);return true;
 }
 bool uploadImage(){
  if(!acquired){XrSwapchainImageAcquireInfo info{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
   if(XR_FAILED(xr.xrAcquireSwapchainImage(swap,&info,&index)))return fail("acquire");acquired=true;
  }
  XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};wait.timeout=0;
  const auto result=xr.xrWaitSwapchainImage(swap,&wait);
  if(result==XR_TIMEOUT_EXPIRED)return true;
  if(result!=XR_SUCCESS||index>=images.size())return fail("wait/index");
  D3D12_RESOURCE_BARRIER transition{};transition.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  transition.Transition={images[index].texture,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST};list->ResourceBarrier(1,&transition);
  D3D12_TEXTURE_COPY_LOCATION dst{images[index].texture,D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
  D3D12_TEXTURE_COPY_LOCATION src{upload.Get(),D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};src.PlacedFootprint=footprint;
  list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
  std::swap(transition.Transition.StateBefore,transition.Transition.StateAfter);list->ResourceBarrier(1,&transition);
  if(FAILED(list->Close()))return fail("close");
  ID3D12CommandList* commands[]{list.Get()};pending=true;queue->ExecuteCommandLists(1,commands);
  if(FAILED(queue->Signal(fence.Get(),1)))return fail("signal");return true;
 }
 bool finishUpload(){
  if(!pending)return true;const auto done=fence->GetCompletedValue();
  if(done==UINT64_MAX)return fail("device removed");
  if(done<1)return true;
  pending=false;XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
  if(XR_FAILED(xr.xrReleaseSwapchainImage(swap,&release)))return fail("release");
  acquired=false;ready=true;upload.Reset();list.Reset();allocator.Reset();fence.Reset();
  return true;
 }
public:
 StaticCinemaImage(Api& a,XrSession s,XrSpace l,ID3D12Device* d,ID3D12CommandQueue* q,const std::vector<int64_t>& formats):xr(a),session(s),local(l),device(d),queue(q){
  for(auto f:{DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,DXGI_FORMAT_R16G16B16A16_FLOAT})
   if(std::find(formats.begin(),formats.end(),int64_t(f))!=formats.end()){format=f;break;}
 }
 bool unavailable()const{return failed;}
 template<class Path> bool fill(XrCompositionLayerQuad& quad,bool visible,const XrCompositionLayerQuad& screen,Path assetPath){
  if(failed||!finishUpload())return false;
  if(!visible)return false;
  if(!attempted){attempted=true;if(!initialize(assetPath()))return false;}
  if(!ready&&!pending&&!uploadImage())return false;
  if(!ready||!std::isfinite(screen.size.width)||screen.size.width<=0||!std::isfinite(screen.size.height)||screen.size.height<=0)return false;
  quad={XR_TYPE_COMPOSITION_LAYER_QUAD};quad.space=local;quad.eyeVisibility=XR_EYE_VISIBILITY_BOTH;
  quad.subImage.swapchain=swap;quad.subImage.imageRect.extent={int32_t(width),int32_t(height)};
  quad.pose=screen.pose;quad.size=screen.size;return true;
 }
 bool destroy(){
  if(pending){const auto done=fence->GetCompletedValue();if(done==UINT64_MAX||done<1){upload.Detach();allocator.Detach();list.Detach();fence.Detach();return false;}}
  if(swap)xr.xrDestroySwapchain(swap);swap={};return true;
 }
};

