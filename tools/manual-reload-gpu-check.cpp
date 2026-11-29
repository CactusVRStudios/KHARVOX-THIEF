#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
void logf(const char*,...);
#include "ammo_projection.hpp"
#include <cassert>
#include <cstdio>
#include <cstdarg>
using Microsoft::WRL::ComPtr;
void logf(const char* text,...){va_list args;va_start(args,text);vprintf(text,args);puts("");va_end(args);}
static void ok(HRESULT hr){if(FAILED(hr)){printf("HRESULT %08lx\n",hr);abort();}}
int main(){
 // Simulated locomotion and turn deltas must carry the ocular with the
 // uploaded weapon, independently of the earlier controller/IK transform.
 using namespace circlevr;
 const Pose ik{Quat::fromAxisAngle({1,0,0},.23f),{.15f,1.3f,-.5f}};
 const auto profileCount=std::size(thief::scopeProfiles);
 const thief::ScopeProfile* legacyOptics[]{&thief::legacyFalOptic,&thief::legacyF90Optic,&thief::legacyRpaOptic,&thief::legacyAutomagOptic};
 const auto totalProfiles=profileCount+std::size(legacyOptics);
 const auto profileAt=[&](size_t i)->const thief::ScopeProfile&{
  if(i<profileCount)return thief::scopeProfiles[i];
  return *legacyOptics[i-profileCount];
 };
 assert(thief::scopeProfile(thief::legacyF90Optic.type,true)==&thief::legacyF90Optic);
 assert(!thief::scopeProfile(thief::legacyF90Optic.type,false));
 assert(thief::scopeProfile(thief::legacyRpaOptic.type,true)==&thief::legacyRpaOptic);
 assert(!thief::scopeProfile(thief::legacyRpaOptic.type,false));
 assert(thief::scopeProfile(thief::legacyFalOptic.type,true)==&thief::legacyFalOptic);
 assert(thief::scopeProfile(thief::legacyFalOptic.type,false)->ocular.z>.10f);
 for(size_t i=0;i<totalProfiles;++i){const auto& profile=profileAt(i);
 const Pose ocular{{0,0,0,1},profile.ocular};
 for(unsigned step=0;step<120;++step){
  const float yaw=float(step)*.05235988f;
  const Pose delta{Quat::fromAxisAngle({0,1,0},yaw),{float(step)*.013f,0,-float(step)*.009f}};
  const auto actual=compose(delta,ik);Pose captured;
  assert(thief::scopePoseFromUpload(toMatrix(actual),profile,captured));
  const auto expected=compose(delta,compose(ik,ocular));
  assert(length(captured.position-expected.position)<.00001f);
  for(auto axis:{Vec3{1,0,0},Vec3{0,1,0},Vec3{0,0,1}})assert(length(rotate(captured.orientation,axis)-rotate(expected.orientation,axis))<.00001f);
 }
 Pose rejected;assert(!thief::scopePoseFromUpload(Mat4{},profile,rejected));
 }
 assert(!thief::scopeProfile(0)&&!thief::scopeProfile(0x23c8b0ad));
 puts("Translated/rotated weapon-upload anchors match all ocular profiles; invalid upload and unscoped types rejected.");
 ComPtr<IDXGIFactory4> factory;ok(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));ComPtr<IDXGIAdapter> warp;ok(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)));
 ComPtr<ID3D12Device> device;ok(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)));
 D3D12_COMMAND_QUEUE_DESC qd{};ComPtr<ID3D12CommandQueue> queue;ok(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue)));
 ComPtr<ID3D12CommandAllocator> allocator;ok(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)));
 ComPtr<ID3D12GraphicsCommandList> list;ok(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)));
 ComPtr<ID3D12Fence> fence;ok(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
 auto buffer=[&](UINT64 size,D3D12_HEAP_TYPE type,D3D12_RESOURCE_STATES state){D3D12_HEAP_PROPERTIES hp{};hp.Type=type;D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=size;d.Height=1;d.DepthOrArraySize=1;d.MipLevels=1;d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;ComPtr<ID3D12Resource> r;ok(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,state,nullptr,IID_PPV_ARGS(&r)));return r;};
 auto texture=[&](unsigned size,DXGI_FORMAT format,D3D12_RESOURCE_FLAGS flags,D3D12_RESOURCE_STATES state){D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=d.Height=size;d.DepthOrArraySize=1;d.MipLevels=1;d.SampleDesc.Count=1;d.Format=format;d.Flags=flags;ComPtr<ID3D12Resource> r;ok(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,state,nullptr,IID_PPV_ARGS(&r)));return r;};
 auto transition=[&](ID3D12Resource* r,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};list->ResourceBarrier(1,&b);};
 ComPtr<ID3D12Resource> targets[2],uploads[2],readbacks[2];thief::StereoEye eyes[2];
 D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=4;ComPtr<ID3D12DescriptorHeap> heap;ok(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)));const auto step=device->GetDescriptorHandleIncrementSize(hd.Type);
 for(unsigned i=0;i<2;++i){targets[i]=texture(128,DXGI_FORMAT_R8G8B8A8_UNORM,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,D3D12_RESOURCE_STATE_RENDER_TARGET);uploads[i]=buffer(64*256,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);readbacks[i]=buffer(128*512,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
  auto rtv=heap->GetCPUDescriptorHandleForHeapStart();rtv.ptr+=i*step;device->CreateRenderTargetView(targets[i].Get(),nullptr,rtv);
  auto& eye=eyes[i];eye.frameGeneration=std::make_shared<thief::FrameGenerationInput>();auto& g=*eye.frameGeneration;g.depth=texture(64,DXGI_FORMAT_R32_FLOAT,D3D12_RESOURCE_FLAG_NONE,D3D12_RESOURCE_STATE_COMMON);g.depthView=DXGI_FORMAT_R32_FLOAT;g.width=g.height=64;
  eye.rig.views[i].fov={-.785398f,.785398f,.785398f,-.785398f};eye.rig.views[i].pose.orientation.w=1;eye.rig.views[i].pose.position.x=i?.032f:-.032f;eye.depthPose=eye.rig.views[i].pose;
  eye.renderedFov=eye.rig.views[i].fov;eye.tonemappedLinear=true;eye.renderFrame=42;
  eye.color=texture(128,DXGI_FORMAT_R8G8B8A8_UNORM,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,D3D12_RESOURCE_STATE_COMMON);
  rtv.ptr+=2*step;device->CreateRenderTargetView(eye.color.Get(),nullptr,rtv);
  eye.ammo.pose.position={0,0,-.5f};eye.ammo.valid=true;eye.ammo.serial=1;
 }
 AmmoProjection renderer;renderer.initialize(device.Get(),DXGI_FORMAT_R8G8B8A8_UNORM);
 for(unsigned iteration=0;iteration<22*(totalProfiles);++iteration){
  const unsigned test=iteration%22;const auto& optics=profileAt(iteration/22);
  if(iteration){ok(allocator->Reset());ok(list->Reset(allocator.Get(),nullptr));}
  const bool scoped=test>=6,stereoSource=test>=14,nearSource=test==12||test==13;
  const bool reversed=stereoSource?(test%2)==1:nearSource?test==13:(test%6)>=3;const unsigned pattern=(nearSource||stereoSource)?2:test%3;unsigned count[2]{},red[2]{},green[2]{};double centre[2]{};
  for(unsigned i=0;i<2;++i){auto& eye=eyes[i];auto& g=*eye.frameGeneration;
   auto p=circlevr::Mat4{};p.set(0,0,-1);p.set(1,1,1);p.set(3,2,1);p.set(2,2,reversed?-.1f/9.9f:10.f/9.9f);p.set(2,3,reversed?1.f/9.9f:-1.f/9.9f);memcpy(g.camera.data()+0x250,p.m.data(),64);g.flags=reversed?8:0;
   const bool visible=pattern==2||pattern==i;
   // 14/15: left source contains the rifle beyond the old 60 cm cutoff.
   // 16/17: both sources blocked. 18/19: only right blocked. 20/21: clear.
   const bool rifleHit=stereoSource&&(test<16?i==0:test<18?true:test<20?i==1:false);
   // The lens is 25 cm from the eye. Put the far obstruction just inside
   // this rifle's actual forward extent, even for the short F90 housing.
   const float distance=nearSource?.4f:std::min(.75f,.25f+optics.occluderMax.z-.035f);
   const float depth=(nearSource||rifleHit)?(p.at(2,2)*distance+p.at(2,3))/distance:visible?(reversed?0.f:1.f):(reversed?1.f:0.f);
   float* data{};ok(uploads[i]->Map(0,nullptr,(void**)&data));for(unsigned k=0;k<64*64;++k)data[k]=depth;uploads[i]->Unmap(0,nullptr);
   transition(g.depth.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
   D3D12_TEXTURE_COPY_LOCATION src{uploads[i].Get(),D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT},dst{g.depth.Get(),D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};src.PlacedFootprint.Footprint={DXGI_FORMAT_R32_FLOAT,64,64,1,256};list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);transition(g.depth.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
   auto rtv=heap->GetCPUDescriptorHandleForHeapStart();rtv.ptr+=i*step;const float black[4]{scoped?.25f:0.f,scoped?.5f:0.f,scoped?.75f:0.f,1};list->ClearRenderTargetView(rtv,black,0,nullptr);
   auto sourceRtv=rtv;sourceRtv.ptr+=2*step;
   transition(eye.color.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_RENDER_TARGET);
   // Use a distinct source colour so this readback detects the image inside
   // the lens as well as its thin border on the 128-pixel test target.
   const float sourceColor[4]{stereoSource?(i?.1f:.8f):.42f,stereoSource?(i?.8f:.1f):.5f,stereoSource?.2f:.75f,1};
   list->ClearRenderTargetView(sourceRtv,sourceColor,0,nullptr);transition(eye.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COMMON);
   eye.ammo.tick=eye.ammo.scopeTick=GetTickCount64();eye.ammo.scopeValid=scoped;eye.ammo.scopePose={{0,1,0,0},{0,0,-.25f}};
   eye.ammo.scopeType=optics.type;eye.ammo.legacyScope=iteration/22>=profileCount;
  }
  thief::StereoPair pair;pair.eyes={eyes[0],eyes[1]};
  for(unsigned i=0;i<2;++i){auto& eye=eyes[i];
   assert(renderer.record(device.Get(),list.Get(),targets[i].Get(),DXGI_FORMAT_R8G8B8A8_UNORM,128,128,eye,i,scoped,&pair)==2);
   if(scoped){
    eye.ammo.scopeType=0;assert(renderer.record(device.Get(),list.Get(),targets[i].Get(),DXGI_FORMAT_R8G8B8A8_UNORM,128,128,eye,i,true,&pair)==0);eye.ammo.scopeType=optics.type;
    pair.generated=true;assert(renderer.record(device.Get(),list.Get(),targets[i].Get(),DXGI_FORMAT_R8G8B8A8_UNORM,128,128,eye,i,true,&pair)==0);pair.generated=false;
    pair.eyes[1].renderFrame=41;assert(renderer.record(device.Get(),list.Get(),targets[i].Get(),DXGI_FORMAT_R8G8B8A8_UNORM,128,128,eye,i,true,&pair)==0);pair.eyes[1].renderFrame=42;
   }
   transition(targets[i].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);D3D12_TEXTURE_COPY_LOCATION read{readbacks[i].Get(),D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT},image{targets[i].Get(),D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};read.PlacedFootprint.Footprint={DXGI_FORMAT_R8G8B8A8_UNORM,128,128,1,512};list->CopyTextureRegion(&read,0,0,0,&image,nullptr);transition(targets[i].Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
  }
  ok(list->Close());ID3D12CommandList* lists[]{list.Get()};queue->ExecuteCommandLists(1,lists);ok(queue->Signal(fence.Get(),iteration+1));ok(fence->SetEventOnCompletion(iteration+1,event));assert(WaitForSingleObject(event,10000)==WAIT_OBJECT_0);
  for(unsigned i=0;i<2;++i){unsigned char* data{};ok(readbacks[i]->Map(0,nullptr,(void**)&data));for(unsigned y=0;y<128;++y)for(unsigned x=0;x<128;++x){auto* p=data+y*512+x*4;if(scoped?p[0]!=64:p[0]!=0){++count[i];centre[i]+=x;}if(p[0]>190&&p[1]<40)++red[i];if(p[1]>190&&p[0]<40)++green[i];}readbacks[i]->Unmap(0,nullptr);const unsigned minNearPixels=eyes[i].ammo.legacyScope?unsigned(30.f*optics.radius*optics.radius/(.0133f*.0133f)):30u;const bool visible=pattern==2||pattern==i;printf("case %u eye %u pixels %u red %u green %u\n",test,i,count[i],red[i],green[i]);fflush(stdout);assert(visible?count[i]>=(nearSource?minNearPixels:scoped?4u:10u):count[i]==0);if(count[i])centre[i]/=count[i];
   if(stereoSource){
    // A 9.8 mm Automag ocular covers only ~20 pixels at this resolution.
    // Keep the previous minimum for larger optics, and demand a majority
    // of the actual coloured lens footprint for every recovered source.
    const auto minColour=std::max(unsigned(.6f*count[i]),unsigned(20.f*std::min(1.f,optics.radius*optics.radius/(.0113f*.0113f))));
    if(test<16)assert(green[i]>=minColour&&red[i]==0);
    else if(test<18)assert(red[i]==0&&green[i]==0);
    else assert(red[i]>=minColour&&green[i]==0);
   }
  }
  if(pattern==2)assert(centre[0]>centre[1]+4);
 }
 CloseHandle(event);puts("Production shaders: stereo occlusion, immutable paired sources, rifle rejection beyond 60 cm, other-eye recovery, both-eye blackout and stale/generated-pair rejection passed on WARP.");
}


