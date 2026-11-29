#pragma once
// Synthetic two-eye NGX production-adapter check. No game or XR session.
#include <array>
#include <cstdlib>
#include <cfloat>
#include <string>
inline void fgCheck(bool success,const char* name){if(!success){fprintf(stderr,"FG GPU check failed: %s\n",name);std::exit(20);}}
inline void framegenGpuFixture(ID3D12Device* device){
 using Microsoft::WRL::ComPtr;
 ComPtr<ID3D12CommandQueue> queue;ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> list;ComPtr<ID3D12Fence> fence;
 D3D12_COMMAND_QUEUE_DESC q{};fgCheck(SUCCEEDED(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue))),"queue");
 fgCheck(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))),"allocator");
 fgCheck(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list))),"list");
 fgCheck(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"fence");
 HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);fgCheck(event!=nullptr,"event");uint64_t serial{};
 auto execute=[&]{fgCheck(SUCCEEDED(list->Close()),"close");ID3D12CommandList* lists[]{list.Get()};queue->ExecuteCommandLists(1,lists);fgCheck(SUCCEEDED(queue->Signal(fence.Get(),++serial)),"signal");fgCheck(SUCCEEDED(fence->SetEventOnCompletion(serial,event)),"completion");fgCheck(WaitForSingleObject(event,10000)==WAIT_OBJECT_0,"GPU completion");fgCheck(SUCCEEDED(device->GetDeviceRemovedReason()),"device health");};
 auto reset=[&]{fgCheck(SUCCEEDED(allocator->Reset()),"allocator reset");fgCheck(SUCCEEDED(list->Reset(allocator.Get(),nullptr)),"list reset");};
 constexpr unsigned width=640,height=480;
 auto texture=[&](DXGI_FORMAT format,D3D12_RESOURCE_FLAGS flags){
  ComPtr<ID3D12Resource> resource;D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
  D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=width;desc.Height=height;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Format=format;desc.Flags=flags;
  fgCheck(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&resource))),"texture");return resource;
 };
 auto barrier=[&](ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};list->ResourceBarrier(1,&b);};
 struct Eye{ComPtr<ID3D12Resource> color,depth,motion,output;circle::fg::FeaturePtr feature;circle::fg::Camera camera;};
 std::array<Eye,2> eyes;
 ComPtr<ID3D12DescriptorHeap> rtv;D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=6;
 fgCheck(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv))),"RTVs");const auto stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
 auto handle=[&](unsigned i){auto value=rtv->GetCPUDescriptorHandleForHeapStart();value.ptr+=i*stride;return value;};
 std::string reason;
 for(unsigned i=0;i<2;++i){auto& e=eyes[i];
  e.color=texture(DXGI_FORMAT_R8G8B8A8_UNORM,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
  e.depth=texture(DXGI_FORMAT_R32_FLOAT,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
  e.motion=texture(DXGI_FORMAT_R32G32_FLOAT,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
  e.output=texture(DXGI_FORMAT_R8G8B8A8_UNORM,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
  device->CreateRenderTargetView(e.color.Get(),nullptr,handle(i*3));device->CreateRenderTargetView(e.depth.Get(),nullptr,handle(i*3+1));device->CreateRenderTargetView(e.motion.Get(),nullptr,handle(i*3+2));
  e.feature=circle::fg::create(list.Get(),width,height,width,height,DXGI_FORMAT_R8G8B8A8_UNORM,reason);fgCheck(bool(e.feature),reason.c_str());
  auto& c=e.camera;for(auto* matrix:{&c.viewToClip,&c.clipToView,&c.lens,&c.clipToPrev,&c.prevToClip})for(unsigned j=0;j<4;++j)(*matrix)[j*5]=1;
  c.motionScale={1,1};c.up={0,1,0};c.right={1,0,0};c.forward={0,0,1};c.nearPlane=.1f;c.farPlane=100;c.fov=1.57f;c.aspect=float(width)/height;c.cameraMotion=1;c.invalidMotion=FLT_MAX;
 }execute();
 for(unsigned frame=0;frame<4;++frame){reset();
  for(unsigned i=0;i<2;++i){auto& e=eyes[i];
   const float color[]{i?.1f:.7f,i?.7f:.1f,.2f,1},depth[]{.5f,0,0,0},motion[]{0,0,0,0},white[]{.95f,.95f,.95f,1};
   const std::array<ID3D12Resource*,3> resources{e.color.Get(),e.depth.Get(),e.motion.Get()};
   const float* values[]{color,depth,motion};
   for(unsigned k=0;k<3;++k){barrier(resources[k],D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_RENDER_TARGET);list->ClearRenderTargetView(handle(i*3+k),values[k],0,nullptr);}
   D3D12_RECT block{LONG(100+frame*8),120,LONG(180+frame*8),360};list->ClearRenderTargetView(handle(i*3),white,1,&block);
   const float movement[]{-8.f/width,0,0,0};list->ClearRenderTargetView(handle(i*3+2),movement,1,&block);
   for(auto* resource:resources)barrier(resource,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COMMON);
   circle::fg::Evaluation input{e.color.Get(),e.depth.Get(),e.motion.Get(),e.output.Get(),e.camera,frame==0,1,1};
   const bool evaluated=circle::fg::evaluate(*e.feature,list.Get(),input,reason);
   fgCheck(evaluated,reason.c_str());
  }execute();
 }
 for(unsigned i=0;i<2;++i){auto& e=eyes[i];auto desc=e.output->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 bytes{};device->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
  ComPtr<ID3D12Resource> readback;D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
  D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  fgCheck(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback))),"readback");
  reset();barrier(e.output.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE);
  D3D12_TEXTURE_COPY_LOCATION dst{},src{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=footprint;src.pResource=e.output.Get();list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);execute();
  unsigned char* pixels{};D3D12_RANGE range{0,size_t(bytes)};fgCheck(SUCCEEDED(readback->Map(0,&range,reinterpret_cast<void**>(&pixels))),"map");
  const auto* sample=pixels+400*footprint.Footprint.RowPitch+500*4;
  printf("Generated eye %u RGBA=%u,%u,%u,%u\n",i,sample[0],sample[1],sample[2],sample[3]);
  fgCheck(i?sample[1]>sample[0]+60:sample[0]>sample[1]+60,"independent generated eyes contain expected pixels");readback->Unmap(0,nullptr);
 }CloseHandle(event);puts("PASS: two production NGX features, 4 GPU evaluations per eye, completed fences and generated-image readback. No headset/RTX50 hardware validation claimed.");
}
