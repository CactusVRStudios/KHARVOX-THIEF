// Headset-free check of the actual WIC decoder, D3D12 upload and layer lifetime.
// Fake XR owns one real GPU image; it intentionally times out the first wait.
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <wrl/client.h>
#include "common/pose.hpp"
#include <algorithm>
#include <vector>
#include <stdexcept>
#include <cstring>
#include <cmath>
#include <cstdio>
#include <cstdarg>
#include <string>
using Microsoft::WRL::ComPtr;
void logf(const char* format,...){va_list args;va_start(args,format);vprintf(format,args);puts("");va_end(args);}
void excludeDrawList(ID3D12GraphicsCommandList*){}
static D3D12_RESOURCE_BARRIER barrier(ID3D12Resource* r,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to){
 D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};return b;
}
#include "pause_bindings_layer.hpp"
void require(bool condition,const char* what){if(!condition)throw std::runtime_error(what);}
struct FakeXr {
 ID3D12Device* device;
 struct Image {ComPtr<ID3D12Resource> texture;unsigned acquires{},waits{},releases{};};
 std::array<Image,3> images{};unsigned creates{},destroys{};
 Image& image(XrSwapchain swap){const auto i=reinterpret_cast<uintptr_t>(swap);require(i>0&&i<=creates,"valid independent image handle");return images[i-1];}
 XrResult xrCreateSwapchain(XrSession,const XrSwapchainCreateInfo* info,XrSwapchain* out){
  require(info->createFlags==XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT&&creates<3,"three static swapchains");
  D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
  D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  desc.Width=info->width;desc.Height=info->height;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
  desc.Format=DXGI_FORMAT(info->format);desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
  require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&images[creates].texture))),"GPU target creation");
  *out=reinterpret_cast<XrSwapchain>(uintptr_t(++creates));return XR_SUCCESS;
 }
 XrResult xrEnumerateSwapchainImages(XrSwapchain swap,uint32_t capacity,uint32_t* count,XrSwapchainImageBaseHeader* out){
  *count=1;if(capacity)reinterpret_cast<XrSwapchainImageD3D12KHR*>(out)->texture=image(swap).texture.Get();return XR_SUCCESS;
 }
 XrResult xrAcquireSwapchainImage(XrSwapchain swap,const XrSwapchainImageAcquireInfo*,uint32_t* index){
  require(++image(swap).acquires==1,"each static image acquired only once");*index=0;return XR_SUCCESS;
 }
 XrResult xrWaitSwapchainImage(XrSwapchain swap,const XrSwapchainImageWaitInfo* info){
  require(info->timeout==0,"swapchain wait must not stall rendering");return ++image(swap).waits==1?XR_TIMEOUT_EXPIRED:XR_SUCCESS;
 }
 XrResult xrReleaseSwapchainImage(XrSwapchain swap,const XrSwapchainImageReleaseInfo*){++image(swap).releases;return XR_SUCCESS;}
 XrResult xrDestroySwapchain(XrSwapchain swap){++destroys;image(swap).texture.Reset();return XR_SUCCESS;}
};
void checkLayout(const std::array<XrCompositionLayerQuad,3>& quads,const XrCompositionLayerQuad& screen){
 using namespace circlevr;
 const Pose anchor{{screen.pose.orientation.x,screen.pose.orientation.y,screen.pose.orientation.z,screen.pose.orientation.w},
  {screen.pose.position.x,screen.pose.position.y,screen.pose.position.z}};
 for(unsigned i=0;i<3;++i){const auto& q=quads[i];
  require(q.eyeVisibility==XR_EYE_VISIBILITY_BOTH,"both eyes share each guide");
  require(q.subImage.imageRect.extent.width==1540&&q.subImage.imageRect.extent.height==(i<2?1000:1080),"whole original image displayed");
  const float assetAspect=i<2?1540.f/1000.f:1540.f/1080.f;
  require(std::abs(q.size.width/q.size.height-assetAspect)<.0001f,"original asset aspect");
  const Pose plane{{q.pose.orientation.x,q.pose.orientation.y,q.pose.orientation.z,q.pose.orientation.w},{q.pose.position.x,q.pose.position.y,q.pose.position.z}};
  const auto local=compose(inverse(anchor),plane);
  const auto normal=rotate(local.orientation,{0,0,1});
  require(normal.z>.9f&&(i==0?normal.x>.4f:i==1?normal.x<-.4f:normal.y>.3f),"panels angle toward viewer");
  for(float x:{-.5f,.5f})for(float y:{-.5f,.5f}){
   const auto v=local.position+rotate(local.orientation,{q.size.width*x,q.size.height*y,0});
   require(i==0?v.x<=-screen.size.width*.5f-.059f:i==1?v.x>=screen.size.width*.5f+.059f:v.y<=-screen.size.height*.5f-.059f,"all panel corners outside menu; no loading-row obstruction");
   require(v.z>=-.0001f,"outer edge folds toward player, never away");
  }
 }
}
int wmain(int argc,wchar_t** argv){try{
 require(argc==2,"expected controller-panels directory");
 const wchar_t* names[]{L"left-controller.png",L"right-controller.png",L"controls-notes.png"};
 const wchar_t* env[]{L"THIEF_CONTROLLER_LEFT_IMAGE",L"THIEF_CONTROLLER_RIGHT_IMAGE",L"THIEF_CONTROLLER_NOTES_IMAGE"};
 for(unsigned i=0;i<3;++i){const auto path=std::wstring(argv[1])+L"/"+names[i];auto decoded=thief::loadBindingsImage(path.c_str());
  require(decoded.width==1540&&decoded.height==(i<2?1000u:1080u),"current three full-resolution assets");
  for(size_t p=3;p<decoded.rgba.size();p+=4)require(decoded.rgba[p]==255,"legible opaque backing");
  SetEnvironmentVariableW(env[i],path.c_str());
 }
 ComPtr<ID3D12Device> device;require(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"D3D12 device");
 D3D12_COMMAND_QUEUE_DESC desc{};ComPtr<ID3D12CommandQueue> queue;
 require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"D3D12 queue");
 for(auto format:{DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,DXGI_FORMAT_R16G16B16A16_FLOAT}){
  FakeXr xr{device.Get()};PauseBindingsLayer<FakeXr> layer(xr,{}, {},device.Get(),queue.Get(),{format});
  XrCompositionLayerQuad screen{XR_TYPE_COMPOSITION_LAYER_QUAD};std::array<XrCompositionLayerQuad,3> out{};
  screen.pose.orientation.w=1;screen.pose.position={1,1.6f,-2.4f};screen.size={3.2f,1.8f};
  require(!layer.fill(out,false,screen)&&xr.creates==0,"no resources while hidden");
  require(!layer.fill(out,true,screen)&&xr.creates==3,"all three assets initialize without blocking timeout");
  const auto start=GetTickCount64();unsigned ready{};
  do{Sleep(1);ready=layer.fill(out,true,screen);}while(ready<3&&GetTickCount64()-start<5000);
  require(ready==3,"all three static images ready");
  for(const auto& image:xr.images)require(image.releases==1&&image.acquires==1&&image.waits==2,"exactly one upload released after fence per panel");
  checkLayout(out,screen);
  require(!layer.fill(out,false,screen),"hidden during gameplay/cinema");
  const auto turned=circlevr::Quat::fromAxisAngle({0,1,0},1.5f)*circlevr::Quat::fromAxisAngle({1,0,0},.25f);
  screen.pose.position={4,2.1f,3};screen.pose.orientation={turned.x,turned.y,turned.z,turned.w};
  require(layer.fill(out,true,screen)==3&&xr.creates==3,"pause/loading reuses immutable images after recenter");checkLayout(out,screen);
  require(layer.destroy()&&xr.destroys==3,"safe cleanup of all static swapchains");
 }
 SetEnvironmentVariableW(env[1],L"Z:/does-not-exist/controller.png");
 FakeXr xr{device.Get()};PauseBindingsLayer<FakeXr> missing(xr,{},{},device.Get(),queue.Get(),{DXGI_FORMAT_R8G8B8A8_UNORM_SRGB});
 std::array<XrCompositionLayerQuad,3> out{};XrCompositionLayerQuad screen{XR_TYPE_COMPOSITION_LAYER_QUAD};
 screen.pose.orientation.w=1;screen.size={3.2f,1.8f};const auto start=GetTickCount64();unsigned count{};
 do{Sleep(1);count=missing.fill(out,true,screen);}while(count<2&&GetTickCount64()-start<5000);
 require(count==2&&xr.creates==2&&missing.destroy(),"missing right image does not disable left/notes or screen");
 puts("Controller guides: three original PNGs, RGBA/BGRA GPU uploads, timeout retry, 25/20-degree hinges, screen clearance, recenter, hide/reopen and cleanup passed.");return 0;
 }catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
