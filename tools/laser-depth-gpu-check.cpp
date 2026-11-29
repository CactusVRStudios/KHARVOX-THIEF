#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_4.h>
void logf(const char*,...);
#include "laser_projection.hpp"
#include <cstdio>
#include <cstdarg>
#include <vector>
#include <stdexcept>
using Microsoft::WRL::ComPtr;
void logf(const char* text,...){va_list args;va_start(args,text);vprintf(text,args);puts("");va_end(args);}
static void check(bool pass,const char* why){if(!pass)throw std::runtime_error(why);}
static void ok(HRESULT hr){if(FAILED(hr))throw std::runtime_error("D3D12 fixture failure");}
int main(){try{
 ComPtr<ID3D12Debug> debug;if(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))debug->EnableDebugLayer();
 ComPtr<IDXGIFactory4> factory;ok(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));ComPtr<IDXGIAdapter> warp;ok(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)));
 ComPtr<ID3D12Device> device;ok(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)));
 ComPtr<ID3D12InfoQueue> info;device.As(&info);
 D3D12_COMMAND_QUEUE_DESC qd{};ComPtr<ID3D12CommandQueue> queue;ok(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue)));
 ComPtr<ID3D12CommandAllocator> allocator;ok(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)));
 ComPtr<ID3D12GraphicsCommandList> list;ok(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)));
 ComPtr<ID3D12Fence> fence;ok(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
 auto buffer=[&](UINT64 size,D3D12_HEAP_TYPE type,D3D12_RESOURCE_STATES state){D3D12_HEAP_PROPERTIES hp{};hp.Type=type;D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=size;d.Height=1;d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;ComPtr<ID3D12Resource> r;ok(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,state,nullptr,IID_PPV_ARGS(&r)));return r;};
 auto texture=[&](unsigned size,DXGI_FORMAT format,D3D12_RESOURCE_FLAGS flags,D3D12_RESOURCE_STATES state){D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=d.Height=size;d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Format=format;d.Flags=flags;ComPtr<ID3D12Resource> r;ok(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,state,nullptr,IID_PPV_ARGS(&r)));return r;};
 auto transition=[&](ID3D12Resource* r,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};list->ResourceBarrier(1,&b);};
 constexpr unsigned size=256,guideSize=64;
 ComPtr<ID3D12Resource> targets[2],sources[2],motion,uploads[2],readbacks[2];thief::StereoEye eyes[2];
 motion=texture(guideSize,DXGI_FORMAT_R16G16_FLOAT,D3D12_RESOURCE_FLAG_NONE,D3D12_RESOURCE_STATE_COMMON);
 D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=2;ComPtr<ID3D12DescriptorHeap> heap;ok(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)));const auto step=device->GetDescriptorHandleIncrementSize(hd.Type);
 for(unsigned i=0;i<2;++i){
  targets[i]=texture(size,DXGI_FORMAT_R8G8B8A8_UNORM,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET|D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_RENDER_TARGET);
  sources[i]=texture(guideSize,DXGI_FORMAT_R32_FLOAT,D3D12_RESOURCE_FLAG_NONE,D3D12_RESOURCE_STATE_COMMON);
  uploads[i]=buffer(guideSize*256,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);readbacks[i]=buffer(size*size*4,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
  auto rtv=heap->GetCPUDescriptorHandleForHeapStart();rtv.ptr+=i*step;device->CreateRenderTargetView(targets[i].Get(),nullptr,rtv);
  auto& eye=eyes[i];eye.rig.views[i].fov={-.785398f,.785398f,.785398f,-.785398f};eye.rig.views[i].pose.orientation.w=1;eye.rig.views[i].pose.position.x=i?.032f:-.032f;
  eye.depthPose=eye.rig.views[i].pose;eye.rig.head.orientation.w=1;
  eye.laser.from={-.12f,.04f,-.4f};eye.laser.to={.3f,.04f,-2.f};eye.laser.valid=true;eye.laser.hit=true;
 }
 LaserProjection renderer[2];renderer[0].initialize(device.Get(),DXGI_FORMAT_R8G8B8A8_UNORM);renderer[1].initialize(device.Get(),DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
 unsigned baseline[2][2]{};
 // Clear/occluded/partly covered, both eyes, forward/reversed depth, cropped
 // view over a larger native raster and the sRGB FrameGen input target.
 for(unsigned test=0;test<110;++test){
  if(test){ok(allocator->Reset());ok(list->Reset(allocator.Get(),nullptr));}
  const bool shot=test>=72;
  const bool moving=test>=80;
  const bool npc=test>=85&&test<103;
  unsigned pattern=npc?(test>=97?test-97:test<=89?test-85:0):moving?0:shot?test%4:test%6;
  if(test==102)pattern=0;
  if(test>=105)pattern=test==109?0:test-105;
  bool reversed=(test/6)%2;unsigned format=(test/12)%2;unsigned count[2]{};
  for(unsigned i=0;i<2;++i){auto& eye=eyes[i];eye.rig.cinema=!shot&&test>=24;eye.laser.pointOnly=!shot&&test>=48;eye.laser.hit=!(eye.laser.pointOnly&&pattern==0);
   const bool cropped=pattern==5;eye.rig.views[i].fov={cropped?-.6f:-.785398f,cropped?.6f:.785398f,cropped?.6f:.785398f,cropped?-.6f:-.785398f};
   // Cinema uses asymmetric screen frusta, not the headset's square FOV.
   if(eye.rig.cinema){const float x=cropped?.68f:1.f,y=x*9.f/16.f,offset=i?-.02f:.02f;eye.rig.views[i].fov={std::atan(-x+offset),std::atan(x+offset),std::atan(y),std::atan(-y)};}
   circlevr::Mat4 p;p.set(0,0,-1);p.set(1,1,1);p.set(3,2,1);p.set(2,2,reversed?-.1f/9.9f:10.f/9.9f);p.set(2,3,reversed?1.f/9.9f:-1.f/9.9f);
   std::array<unsigned char,0x400> camera{};memcpy(camera.data()+0x250,p.m.data(),64);
   float* data{};ok(uploads[i]->Map(0,nullptr,(void**)&data));
   for(unsigned y=0;y<guideSize;++y)for(unsigned x=0;x<guideSize;++x){
    bool block=pattern==1||(pattern==2&&i==0)||(pattern==3&&i==1)||(pattern>=4&&x>=guideSize/2);
    data[y*guideSize+x]=block?(reversed?1.f:0.f):(reversed?0.f:1.f);
   }uploads[i]->Unmap(0,nullptr);
   transition(sources[i].Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
   D3D12_TEXTURE_COPY_LOCATION src{uploads[i].Get(),D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT},dst{sources[i].Get(),D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};src.PlacedFootprint.Footprint={DXGI_FORMAT_R32_FLOAT,guideSize,guideSize,1,256};list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);transition(sources[i].Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
   const bool depthOnly=pattern%2==0;auto previous=eye.frameGeneration;
   eye.frameGeneration=thief::captureFrameGenerationInput(list.Get(),sources[i].Get(),depthOnly?nullptr:motion.Get(),camera,guideSize,guideSize,cropped?.25f:0,cropped?-.25f:0,64,64,reversed?8:0,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COMMON,depthOnly);
   check(bool(eye.frameGeneration),"immutable eye guides capture");check(bool(eye.frameGeneration->motion)==!depthOnly,"depth-only capture avoids motion copy");
   if(previous)check(previous->depth.Get()!=eye.frameGeneration->depth.Get(),"in-flight guide lease not reused");
   auto rtv=heap->GetCPUDescriptorHandleForHeapStart();rtv.ptr+=i*step;const float black[4]{};list->ClearRenderTargetView(rtv,black,0,nullptr);
   eye.laser.sampledAt=GetTickCount64();
   if(npc){
    eye.laser={};eye.shotVisual={};eye.npcLasers={};
    eye.npcLasers.beams[0]={{2.f,.6f,-6.f},{-.16f,-.04f,-.6f},GetTickCount64()};
    eye.npcLasers.count=1;
    if(test==90)eye.npcLasers.beams[0].to.z=.1f;
    if(test==91)eye.npcLasers.beams[0]={{0,0,.2f},{0,0,.8f},GetTickCount64()};
    if(test==92){eye.npcLasers.beams[1]={{-2.f,.6f,-6.f},{.16f,-.04f,-.6f},GetTickCount64()};++eye.npcLasers.count;}
    if(test==93)eye.npcLasers.count=0;
    if(test==94)eye.rig.cinema=true;
    if(test==95)eye.npcLasers.beams[0]={{eye.rig.views[i].pose.position.x,0,-6.f},{eye.rig.views[i].pose.position.x,0,-1.f},GetTickCount64()};
    if(test==96)eye.frameGeneration.reset();
    if(test>=97)eye.npcLasers.beams[0].tracer=true;
   }else if(shot){
    eye.shotVisual=eye.laser;eye.shotVisual.valid=true;eye.laser.valid=false;
    eye.shotVisual.sampledAt-=test>=76&&!moving?50:0;eye.rig.locatedAt=eye.laser.sampledAt;
    eye.shotVisual.flashAttached=test!=82;eye.shotVisual.flashAt=eye.shotVisual.from;
    if(moving&&test<=82){
     eye.shotVisual.flashAt.x=test==80?.16f:-.16f;
     eye.shotVisual.to=(test==82?eye.shotVisual.from:eye.shotVisual.flashAt)+circlevr::Vec3{0,0,-.005f};
    }else if(test>=105){
     eye.npcLasers={};eye.shotVisual.mounted=true;eye.shotVisual.flashAttached=false;
     const float eyeX=eye.rig.views[i].pose.position.x;
     eye.shotVisual.from={eyeX,0,-1};eye.shotVisual.to={eyeX,0,-40};
     if(test==109){
      eye.shotVisual.from={-.34f,0,-.65f};eye.shotVisual.to={12.f,0,-38.f};
      eye.shotVisual.sampledAt=eye.rig.locatedAt-20;eye.shotVisual.firstPairAt=eye.rig.locatedAt;
     }
    }else if(test>=103){
     eye.npcLasers={};eye.shotVisual.flashAttached=true;
     eye.shotVisual.from=eye.shotVisual.flashAt={-.24f,0,-.5f};
     eye.shotVisual.to={test==103?4.f:8.f,0,-8.f};
    }else if(test>=83){
     eye.shotVisual.flashAttached=false;eye.shotVisual.sampledAt-=60;
     eye.shotVisual.firstPairAt=eye.rig.locatedAt-(test==84?29:0);
     eye.shotVisual.from={-.35f,0,-.7f};eye.shotVisual.to={12.f,1.6f,-14.f};
    }
   }
   const bool pastContact=test>=76&&test<80;
   const unsigned expected=npc?(test==91||test==93||test==94||test==96?0:test==92?2:1):test>=105?1:test>=103?2:test==82||pastContact?0:test>=80||eye.laser.pointOnly?1:2;
   check(renderer[format].record(device.Get(),list.Get(),targets[i].Get(),format?DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:DXGI_FORMAT_R8G8B8A8_UNORM,size,size,eye,i)==expected,"expected visible primitives recorded");
   transition(targets[i].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);D3D12_TEXTURE_COPY_LOCATION rb{readbacks[i].Get(),D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT},image{targets[i].Get(),D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};rb.PlacedFootprint.Footprint={DXGI_FORMAT_R8G8B8A8_UNORM,size,size,1,size*4};list->CopyTextureRegion(&rb,0,0,0,&image,nullptr);transition(targets[i].Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
  }
  ok(list->Close());ID3D12CommandList* lists[]{list.Get()};queue->ExecuteCommandLists(1,lists);ok(queue->Signal(fence.Get(),test+1));ok(fence->SetEventOnCompletion(test+1,event));check(WaitForSingleObject(event,10000)==WAIT_OBJECT_0,"GPU fixture completes");
  for(unsigned i=0;i<2;++i){unsigned char* data{};ok(readbacks[i]->Map(0,nullptr,(void**)&data));unsigned rightPixels{};
   unsigned warmPixels{},impactPixels{};
   for(unsigned y=0;y<size;++y)for(unsigned x=0;x<size;++x)if(data[(y*size+x)*4]){
    ++count[i];if(x>=size/2+(eyes[i].rig.cinema?6:2))++rightPixels;
    if(data[(y*size+x)*4+1]>.45f*data[(y*size+x)*4])++warmPixels;
    if(x>size*2/3)++impactPixels;
   }
   readbacks[i]->Unmap(0,nullptr);const bool pointOnly=eyes[i].laser.pointOnly,blocked=pattern==1||(pattern==2&&i==0)||(pattern==3&&i==1)||(pointOnly&&pattern>=4);
   if(pattern==0)baseline[format][i]=count[i];
   check(blocked||test==82||(test>=76&&test<80)||test==91||test==93||test==94||test==96?count[i]==0:count[i]>(pointOnly||shot?0:10),"expected independent eye occlusion");
   if(test==83)check(count[i]>rightPixels,"first visible tracer touches the muzzle after a delayed pair");
   if(test==84)check(count[i]==rightPixels,"later tracer travels away from the muzzle");
   if(test==80)check(count[i]==rightPixels,"flash follows the muzzle to the right of its emission point");
   if(test==81)check(rightPixels==0,"flash follows the muzzle to the left");
   if(test>=97&&test<103&&count[i])check(warmPixels>0,"incoming tracer has a distinct warm core");
   if(test==103||test==104)check(count[i]>0&&impactPixels==0,"changing the distant impact cannot place the muzzle flash on the target");
   if(test>=105&&!blocked)check(warmPixels>0,"outgoing mounted tracer remains visible head-on");
   if(test==109)check(count[i]==rightPixels,"convoy tracer advances before first presented pair");
   if(pattern==4)check(count[i]<baseline[format][i]&&rightPixels==0,"foreground silhouette clips only covered beam pixels");
  }
  printf("case %u reversed=%u sRGB=%u pattern=%u pixels=%u/%u\n",test,reversed,format,pattern,count[0],count[1]);
 }
 if(info)for(UINT64 i=0;i<info->GetNumStoredMessages();++i){SIZE_T size{};info->GetMessage(i,nullptr,&size);std::vector<unsigned char> data(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());info->GetMessage(i,message,&size);if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR){fprintf(stderr,"D3D12: %s\n",message->pDescription);throw std::runtime_error("debug layer error");}}
 CloseHandle(event);puts("Laser and shot effect GPU: 110 stereo cases including moving convoy, outgoing tracers and per-eye occlusion passed.");return 0;
 }catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
