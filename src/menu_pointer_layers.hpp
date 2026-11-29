#pragma once
// Circle's beam/dot quads and images, with a THIEF D3D12 static-image uploader.
// No Vulkan presenter or Motor input hooks are used here.
#include "menu_pointer.hpp"
#include "features/menu/reticle_image.hpp"
#include <array>

template<class Api> class MenuPointerLayers {
 Api& xr;XrSession session;XrSpace local;
 XrSwapchain image{};DXGI_FORMAT format{DXGI_FORMAT_UNKNOWN};bool ready{},safe{true};
 ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> list;
 ComPtr<ID3D12Resource> upload;ComPtr<ID3D12Fence> fence;
 std::array<XrCompositionLayerQuad,2> quads{};
public:
 MenuPointerLayers(Api& api,XrSession s,XrSpace space,const std::vector<int64_t>& formats):xr(api),session(s),local(space){
  for(auto f:{DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB})if(std::find(formats.begin(),formats.end(),int64_t(f))!=formats.end()){format=f;break;}
 }
 bool initialize(ID3D12Device* device,ID3D12CommandQueue* queue){
  if(format==DXGI_FORMAT_UNKNOWN)return false;
  XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};sc.createFlags=XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT;
  sc.usageFlags=XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT|XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
  sc.format=format;sc.width=80;sc.height=64;sc.arraySize=sc.faceCount=sc.mipCount=sc.sampleCount=1;
  xrcheck(xr.xrCreateSwapchain(session,&sc,&image),"menu atlas create");
  uint32_t count{};xrcheck(xr.xrEnumerateSwapchainImages(image,0,&count,nullptr),"menu atlas image count");
  std::vector<XrSwapchainImageD3D12KHR> images(count,{XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR});
  xrcheck(xr.xrEnumerateSwapchainImages(image,count,&count,reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data())),"menu atlas images");
  uint32_t index{};XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};xrcheck(xr.xrAcquireSwapchainImage(image,&acquire,&index),"menu atlas acquire");
  XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};wait.timeout=XR_INFINITE_DURATION;xrcheck(xr.xrWaitSwapchainImage(image,&wait),"menu atlas wait");
  const auto beam=circlevr::menu::beamImage(16,64),dot=circlevr::ui_layer::reticleImage(64);
  const auto desc=images.at(index).texture->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT rows{};UINT64 rowBytes{},bytes{};
  device->GetCopyableFootprints(&desc,0,1,0,&footprint,&rows,&rowBytes,&bytes);
  if(desc.Width!=80||desc.Height!=64||rows!=64||rowBytes!=320)throw std::runtime_error("unexpected menu atlas layout");
  D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
  D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload)),"menu atlas upload");
  unsigned char* mapped{};D3D12_RANGE empty{};check(upload->Map(0,&empty,reinterpret_cast<void**>(&mapped)),"menu atlas map");
  for(unsigned y=0;y<64;++y){auto row=mapped+footprint.Offset+y*footprint.Footprint.RowPitch;memcpy(row,beam.data()+y*16*4,16*4);memcpy(row+16*4,dot.data()+y*64*4,64*4);
   if(format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)for(unsigned x=0;x<80;++x)for(unsigned c=0;c<3;++c){float v=row[x*4+c]/255.f;row[x*4+c]=uint8_t(std::lround((v<=.0031308f?v*12.92f:1.055f*std::pow(v,1/2.4f)-.055f)*255));}
  }upload->Unmap(0,nullptr);
  check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"menu allocator");
  check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)),"menu commands");excludeDrawList(list.Get());
  auto transition=barrier(images[index].texture,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST);list->ResourceBarrier(1,&transition);
  D3D12_TEXTURE_COPY_LOCATION src{upload.Get(),D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};src.PlacedFootprint=footprint;
  D3D12_TEXTURE_COPY_LOCATION dst{images[index].texture,D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
  std::swap(transition.Transition.StateBefore,transition.Transition.StateAfter);list->ResourceBarrier(1,&transition);check(list->Close(),"menu commands close");
  check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"menu fence");
  ID3D12CommandList* commands[]{list.Get()};safe=false;queue->ExecuteCommandLists(1,commands);check(queue->Signal(fence.Get(),1),"menu signal");
  const auto start=GetTickCount64();while(fence->GetCompletedValue()<1&&GetTickCount64()-start<2000)Sleep(1);
  if(fence->GetCompletedValue()!=1)throw std::runtime_error("menu atlas GPU completion failed");safe=true;
  XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};xrcheck(xr.xrReleaseSwapchainImage(image,&release),"menu atlas release");
  upload.Reset();list.Reset();allocator.Reset();fence.Reset();ready=true;logf("ALPHA menu beam/dot D3D12 static atlas ready");return true;
 }
 unsigned layers(const thief::MenuPointerVisual& pointer,const XrCompositionLayerBaseHeader** out){
  if(!ready||!pointer.visible)return 0;unsigned count{};
  auto fill=[&](const circlevr::Pose& pose,float w,float h,XrRect2Di rect){auto& q=quads[count];q={XR_TYPE_COMPOSITION_LAYER_QUAD};q.layerFlags=XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;q.space=local;q.eyeVisibility=XR_EYE_VISIBILITY_BOTH;
   q.pose={{pose.orientation.x,pose.orientation.y,pose.orientation.z,pose.orientation.w},{pose.position.x,pose.position.y,pose.position.z}};q.size={w,h};q.subImage.swapchain=image;q.subImage.imageRect=rect;out[count++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&q);};
  if(auto beam=circlevr::menu::beamQuad(pointer.from,pointer.to,pointer.eye,.003f))fill(beam->pose,beam->width,beam->length,{{0,0},{16,64}});
  if(pointer.hit)fill(pointer.dot,.012f,.012f,{{16,0},{64,64}});return count;
 }
 bool gpuSafe()const{return safe;}
 void destroy(){if(safe){if(image)xr.xrDestroySwapchain(image);image={};}else{allocator.Detach();list.Detach();upload.Detach();fence.Detach();}ready=false;}
};
