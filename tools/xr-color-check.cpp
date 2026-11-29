#include "xr_color_policy.hpp"
#include "color_transfer.hpp"
#include <d3d12sdklayers.h>
#include <array>
#include <vector>
#include <cmath>
#include <cstdio>
void logf(const char*,...){}
using Microsoft::WRL::ComPtr;
namespace {
void need(bool b,const char* msg){if(!b)throw std::runtime_error(msg);}
void ok(HRESULT h,const char* msg){need(SUCCEEDED(h),msg);}
D3D12_RESOURCE_BARRIER barrier(ID3D12Resource* r,D3D12_RESOURCE_STATES a,D3D12_RESOURCE_STATES b){D3D12_RESOURCE_BARRIER x{};x.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;x.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,a,b};return x;}
void policy(){
 const std::array<int64_t,9> steam{29,91,2,10,24,40,55,45,20};
 const std::array<int64_t,2> vdxr{29,10};
 for(auto source:{DXGI_FORMAT_R10G10B10A2_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_B8G8R8A8_UNORM}){
  auto s=thief::xrSdrColorPlan(source,steam),v=thief::xrSdrColorPlan(source,vdxr);
  need(s.target==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB&&s.convert,"SteamVR nonlinear SDR needs transfer despite native format support");
  need(s.target==v.target&&v.convert,"SteamVR and VDXR colorimetry agree");
 }
 auto native=thief::xrSdrColorPlan(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,steam);need(!native.convert&&native.target==29,"already sRGB copy remains valid");
 const std::array<int64_t,2> bgra{24,91};need(thief::xrSdrColorPlan(DXGI_FORMAT_R10G10B10A2_UNORM,bgra).target==91,"BGRA sRGB fallback");
 const std::array<int64_t,2> floating{24,10};need(thief::xrSdrColorPlan(DXGI_FORMAT_R10G10B10A2_UNORM,floating).target==10,"linear floating fallback requires decode");
 const std::array<int64_t,1> wrong{24};need(thief::xrSdrColorPlan(DXGI_FORMAT_R10G10B10A2_UNORM,wrong).target==DXGI_FORMAT_UNKNOWN,"fail rather than silently brighten");
 need(thief::xrSdrColorPlan(DXGI_FORMAT_R16G16B16A16_FLOAT,steam).target==DXGI_FORMAT_UNKNOWN,"do not guess HDR backbuffer encoding");
}
void gpu(){
 ComPtr<ID3D12Debug> debug;if(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))debug->EnableDebugLayer();
 ComPtr<IDXGIFactory4> factory;ok(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)),"factory");ComPtr<IDXGIAdapter> warp;ok(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)),"WARP");
 ComPtr<ID3D12Device> device;ok(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)),"device");
 ComPtr<ID3D12CommandQueue> queue;D3D12_COMMAND_QUEUE_DESC q{};ok(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)),"queue");
 auto resource=[&](D3D12_RESOURCE_DESC desc,D3D12_HEAP_TYPE heapType,D3D12_RESOURCE_STATES state){ComPtr<ID3D12Resource> r;D3D12_HEAP_PROPERTIES heap{};heap.Type=heapType;ok(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&r)),"resource");return r;};
 auto buffer=[&](D3D12_HEAP_TYPE heap,D3D12_RESOURCE_STATES state){D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=256;d.Height=d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;return resource(d,heap,state);};
 for(auto targetFormat:{DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,DXGI_FORMAT_R16G16B16A16_FLOAT})for(int hudAlpha=-1;hudAlpha<=3;++hudAlpha){
  ColorTransfer transfer;transfer.initialize(device.Get(),targetFormat);
  D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=d.Height=d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Format=DXGI_FORMAT_R10G10B10A2_UNORM;
  auto source=resource(d,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST);d.Format=targetFormat;d.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
  auto target=resource(d,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_RENDER_TARGET);
  auto upload=buffer(D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ),readback=buffer(D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
  void* data{};D3D12_RANGE none{};ok(upload->Map(0,&none,&data),"upload map");*static_cast<uint32_t*>(data)=512u|(512u<<10)|(512u<<20)|(3u<<30);upload->Unmap(0,nullptr);
  ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> list;ok(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"allocator");ok(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)),"list");
  D3D12_TEXTURE_COPY_LOCATION from{};from.pResource=upload.Get();from.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;from.PlacedFootprint.Footprint={DXGI_FORMAT_R10G10B10A2_UNORM,1,1,1,256};
  D3D12_TEXTURE_COPY_LOCATION to{};to.pResource=source.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
  auto b=barrier(source.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);list->ResourceBarrier(1,&b);
  transfer.record(device.Get(),list.Get(),source.Get(),target.Get(),targetFormat,1,1);
  ColorTransfer hud;ComPtr<ID3D12Resource> hudSource,hudUpload;
  if(hudAlpha>=0){
   // Native Flash capture uses R10G10B10A2 with premultiplied gamma RGB.
   // Test every representable alpha: transparent, two edges, opaque red.
   hud.initialize(device.Get(),targetFormat,false,false,false,false,true,true);
   hudSource=resource(source->GetDesc(),D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST);
   hudUpload=buffer(D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
   ok(hudUpload->Map(0,&none,&data),"HUD upload map");*static_cast<uint32_t*>(data)=uint32_t(hudAlpha*341)|(uint32_t(hudAlpha)<<30);hudUpload->Unmap(0,nullptr);
   from.pResource=hudUpload.Get();to.pResource=hudSource.Get();list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
   b=barrier(hudSource.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);list->ResourceBarrier(1,&b);
   hud.record(device.Get(),list.Get(),hudSource.Get(),target.Get(),targetFormat,1,1);
  }
  b=barrier(target.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);list->ResourceBarrier(1,&b);
  from={};from.pResource=target.Get();from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;to={};to.pResource=readback.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint.Footprint={targetFormat,1,1,1,256};list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
  ok(list->Close(),"close");ID3D12CommandList* lists[]{list.Get()};queue->ExecuteCommandLists(1,lists);
  ComPtr<ID3D12Fence> fence;ok(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"fence");ok(queue->Signal(fence.Get(),1),"signal");HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);ok(fence->SetEventOnCompletion(1,event),"completion");need(WaitForSingleObject(event,10000)==WAIT_OBJECT_0,"GPU wait");CloseHandle(event);
  D3D12_RANGE read{0,8};ok(readback->Map(0,&read,&data),"readback");
  const double a=hudAlpha<0?0:double(hudAlpha)/3,grey=std::pow((512./1023+.055)/1.055,2.4);
  const std::array<double,4> expected{a+grey*(1-a),grey*(1-a),grey*(1-a),1};
  for(unsigned channel=0;channel<4;++channel){
   if(targetFormat==DXGI_FORMAT_R16G16B16A16_FLOAT){
    const unsigned half=static_cast<uint16_t*>(data)[channel],exponent=(half>>10)&31;
    const double linear=exponent?std::ldexp(1.+double(half&1023)/1024,int(exponent)-15):std::ldexp(double(half&1023),-24);
    need(std::abs(linear-expected[channel])<.002,"linear float cinema HUD blend / opaque target alpha");
   }else{
    const unsigned swizzle=targetFormat==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB&&channel<3?2-channel:channel;
    const auto value=expected[channel];const auto encoded=channel==3?value:value<=.0031308?12.92*value:1.055*std::pow(value,1/2.4)-.055;
    need(std::abs(int(static_cast<unsigned char*>(data)[swizzle])-int(std::lround(encoded*255)))<=2,"sRGB cinema HUD blend / transparent background preservation");
   }
  }
  readback->Unmap(0,&none);
 }
 ComPtr<ID3D12InfoQueue> info;if(SUCCEEDED(device.As(&info)))for(UINT64 i=0;i<info->GetNumStoredMessages();++i){SIZE_T n{};info->GetMessage(i,nullptr,&n);std::vector<unsigned char> bytes(n);auto* m=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());ok(info->GetMessage(i,m,&n),"debug message");if(m->Severity<=D3D12_MESSAGE_SEVERITY_ERROR){std::puts(m->pDescription);need(false,"D3D12 validation error");}}
}
}
int main(){try{policy();gpu();std::puts("PASS XR color: runtime format selection, SDR transfer and cinema HUD blend at all native alpha values into RGBA/BGRA sRGB + linear float (D3D12 WARP)");return 0;}catch(const std::exception& e){std::printf("FAIL %s\n",e.what());return 1;}}
