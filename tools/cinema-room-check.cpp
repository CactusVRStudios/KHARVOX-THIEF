#include "cinema_room.hpp"
#include "pause_bindings_image.hpp"
#include "color_transfer.hpp"
#include "shared_image.hpp"
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <vector>
#include <array>
#include <iostream>
#include <fstream>
#include <filesystem>
#include <stdexcept>
#include <cstdarg>
using Microsoft::WRL::ComPtr;
void logf(const char* f,...){va_list a;va_start(a,f);vprintf(f,a);printf("\n");va_end(a);}
void excludeDrawList(ID3D12GraphicsCommandList*){}
namespace {
void need(bool v,const char* m){if(!v)throw std::runtime_error(m);}
void ok(HRESULT h,const char* m){need(SUCCEEDED(h),m);}
ID3D12Device* device{};struct Swap{ComPtr<ID3D12Resource> image;bool acquired{};};std::vector<Swap*> swaps;unsigned destroyed{};
XrResult XRAPI_PTR create(XrSession,const XrSwapchainCreateInfo* ci,XrSwapchain* result){auto* s=new Swap;D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=ci->width;d.Height=ci->height;d.DepthOrArraySize=d.MipLevels=1;d.SampleDesc.Count=1;d.Format=DXGI_FORMAT(ci->format);d.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;D3D12_HEAP_PROPERTIES h{};h.Type=D3D12_HEAP_TYPE_DEFAULT;ok(device->CreateCommittedResource(&h,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&s->image)),"fake XR image");swaps.push_back(s);*result=reinterpret_cast<XrSwapchain>(s);return XR_SUCCESS;}
XrResult XRAPI_PTR enumerate(XrSwapchain handle,uint32_t cap,uint32_t* n,XrSwapchainImageBaseHeader* images){*n=1;if(cap){auto* image=reinterpret_cast<XrSwapchainImageD3D12KHR*>(images);image[0].texture=reinterpret_cast<Swap*>(handle)->image.Get();}return XR_SUCCESS;}
XrResult XRAPI_PTR acquire(XrSwapchain h,const XrSwapchainImageAcquireInfo*,uint32_t* i){auto& s=*reinterpret_cast<Swap*>(h);need(!s.acquired,"double acquire");s.acquired=true;*i=0;return XR_SUCCESS;}
XrResult XRAPI_PTR waitImage(XrSwapchain h,const XrSwapchainImageWaitInfo*){need(reinterpret_cast<Swap*>(h)->acquired,"wait without acquire");return XR_SUCCESS;}
XrResult XRAPI_PTR release(XrSwapchain h,const XrSwapchainImageReleaseInfo*){auto& s=*reinterpret_cast<Swap*>(h);need(s.acquired,"release without acquire");s.acquired=false;return XR_SUCCESS;}
XrResult XRAPI_PTR destroy(XrSwapchain h){auto* s=reinterpret_cast<Swap*>(h);need(!s->acquired,"destroy acquired image");delete s;++destroyed;return XR_SUCCESS;}
XrResult XRAPI_PTR get(XrInstance,const char* n,PFN_xrVoidFunction* f){
#define F(name,func) if(!strcmp(n,#name)){*f=reinterpret_cast<PFN_xrVoidFunction>(func);return XR_SUCCESS;}
 F(xrCreateSwapchain,create) F(xrEnumerateSwapchainImages,enumerate) F(xrAcquireSwapchainImage,acquire) F(xrWaitSwapchainImage,waitImage) F(xrReleaseSwapchainImage,release) F(xrDestroySwapchain,destroy)
#undef F
 return XR_ERROR_FUNCTION_UNSUPPORTED;
}
D3D12_RESOURCE_BARRIER transition(ID3D12Resource* r,D3D12_RESOURCE_STATES a,D3D12_RESOURCE_STATES b){D3D12_RESOURCE_BARRIER v{};v.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;v.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,a,b};return v;}
void policy(){
 auto native=thief::roomExtent(2496,2688,16384,16384);need(native.width==2496&&native.height==2688,"room uses full headset recommendation, not 1280 cap");
 auto bounded=thief::roomExtent(5400,6000,16384,16384);need(bounded.height==4096&&std::abs(double(bounded.width)/bounded.height-.9)<.001,"quality cap preserves aspect");
 auto limited=thief::roomExtent(3000,2000,1500,2000);need(limited.width==1500&&limited.height==1000,"runtime image limit respected uniformly");
 need(thief::roomExtent(0,240,4096,4096).width==0,"invalid recommendation rejected");
 need(!thief::showCinemaRoom(false,true,true,true,true),"off must be void");need(!thief::showCinemaRoom(true,false,true,true,true),"no room in immersive gameplay");need(!thief::showCinemaRoom(true,true,false,true,true),"no unanchored room");need(!thief::showCinemaRoom(true,true,true,false,true),"no invalid poses");need(thief::showCinemaRoom(true,true,true,true,true),"cinema room admitted");
 std::vector<float> finals;for(unsigned hz:{30,60,90,120}){thief::RoomBrightness b;b.sample(.6f);for(unsigned i=0;i<hz*2;++i)b.advance(1./hz);finals.push_back(b.luminance());}for(float v:finals)need(std::abs(v-finals[0])<2e-6f,"frame-rate independent smoothing");
 thief::RoomBrightness b;b.sample(NAN);const auto old=b.luminance();b.advance(0);need(b.luminance()==old,"invalid sample hold");b.sample(1);const auto flash=b.advance(1./90);need(flash.room<thief::roomGains(old).room+.002f,"single flash stays within subtle twilight response");
 thief::RoomAmbilight glow;float zones[96]{};zones[0]=1;zones[21*4+2]=1;glow.sample(zones);glow.advance(1./90);
 need(glow.colors()[0].r>0&&glow.colors()[0].r<.05f&&glow.colors()[1].r==0,"edge response smooth and zones independent");
 for(unsigned i=0;i<100;++i)glow.advance(.1);need(glow.colors()[0].r>.999f&&glow.colors()[21].b>.999f,"edge response settles");
 for(auto& v:zones)v=0;glow.sample(zones);for(unsigned i=0;i<40;++i)glow.advance(.1);need(glow.colors()[0].r<.00001f,"black image extinguishes ambient spill");
 float previous=0;for(int i=0;i<=100;++i){auto g=thief::roomGains(i*.01f);need(g.room>=previous&&g.room>=.14f&&g.room<=.180001f&&g.sky>=.06f&&g.sky<=.075001f&&g.fire>=.22f&&g.fire<=.260001f,"bounded monotonic twilight channels");previous=g.room;}
}
void gpu(const wchar_t* asset,const std::filesystem::path& output){
 // Verify that exactly two coherent flame draws retain their original alpha.
 {std::ifstream f(asset,std::ios::binary);char magic[8];uint32_t draws{},textures{},flames{};f.read(magic,8);f.read(reinterpret_cast<char*>(&draws),4);f.read(reinterpret_cast<char*>(&textures),4);
  for(uint32_t i=0;i<draws;++i){uint32_t h[4];float tint[4];f.read(reinterpret_cast<char*>(h),16);f.read(reinterpret_cast<char*>(tint),16);
   if(h[3]==3){++flames;wchar_t name[32];swprintf_s(name,L"texture_%02u.png",h[2]);auto image=thief::loadBindingsImage((std::filesystem::path(asset).parent_path()/name).c_str(),true);size_t clear{},partial{};for(size_t p=3;p<image.rgba.size();p+=4){clear+=image.rgba[p]==0;partial+=image.rgba[p]>0&&image.rgba[p]<255;}need(clear>image.rgba.size()/16&&partial>100,"flame transparency preserved by production PNG loader");}
   f.seekg(uint64_t(h[0])*20+uint64_t(h[1])*4,std::ios::cur);
  }need(flames==2,"exactly one flame surface per brazier");}
 ComPtr<ID3D12Debug> debug;if(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))debug->EnableDebugLayer();
 ComPtr<IDXGIFactory4> factory;ok(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)),"factory");ComPtr<IDXGIAdapter> warp;ok(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)),"WARP");ComPtr<ID3D12Device> dev;ok(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&dev)),"WARP device");device=dev.Get();ComPtr<ID3D12InfoQueue> info;dev.As(&info);
 ComPtr<ID3D12CommandQueue> q;D3D12_COMMAND_QUEUE_DESC qd{};ok(dev->CreateCommandQueue(&qd,IID_PPV_ARGS(&q)),"queue");ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> list;ok(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"allocator");ok(dev->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)),"list");ok(list->Close(),"close");ComPtr<ID3D12Fence> fence;ok(dev->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"fence");HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);uint64_t serial=0;
 auto begin=[&]{ok(allocator->Reset(),"reset");ok(list->Reset(allocator.Get(),nullptr),"reset list");};auto submit=[&]{ok(list->Close(),"close");ID3D12CommandList* lists[]{list.Get()};q->ExecuteCommandLists(1,lists);ok(q->Signal(fence.Get(),++serial),"signal");ok(fence->SetEventOnCompletion(serial,event),"event");need(WaitForSingleObject(event,10000)==WAIT_OBJECT_0,"fixture GPU wait");};
 ComPtr<ID3D12DescriptorHeap> rtv;D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=1;ok(dev->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv)),"source RTV");D3D12_RESOURCE_DESC sd{};sd.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;sd.Width=64;sd.Height=36;sd.DepthOrArraySize=sd.MipLevels=1;sd.SampleDesc.Count=1;sd.Format=DXGI_FORMAT_R8G8B8A8_UNORM;sd.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET|D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;ComPtr<ID3D12Resource> source;ok(dev->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&sd,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&source)),"source");dev->CreateRenderTargetView(source.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
 auto setSource=[&](float value){begin();auto b=transition(source.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_RENDER_TARGET);list->ResourceBarrier(1,&b);float color[]{value,value,value,1};list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),color,0,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);submit();};
 XrViewConfigurationView rec[2]{};for(auto& r:rec){r.recommendedImageRectWidth=320;r.recommendedImageRectHeight=240;r.maxImageRectWidth=r.maxImageRectHeight=16384;}
 XrView views[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};for(unsigned i=0;i<2;++i){views[i].pose.orientation.w=1;views[i].pose.position.x=i?.032f:-.032f;views[i].fov={-.95f,.95f,.8f,-.8f};}XrPosef screen{};screen.orientation.w=1;screen.position.z=-thief::CinemaRoom::screenDistance;screen.position.y=thief::CinemaRoom::screenLift;
 const auto loadStarted=GetTickCount64();auto pending=thief::loadCinemaRoomAsync(dev.Get(),q.Get(),DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,rec,asset);
 unsigned heartbeats{};while(pending.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready){++heartbeats;Sleep(1);}
 auto loaded=pending.get();need(loaded.error.empty(),"background prepare succeeds");need(heartbeats>0,"caller keeps running during preparation");need(swaps.empty(),"background preparation never calls OpenXR");
 auto& room=*loaded.room;room.attachXr(get,{},{},{});char aa[8]{};GetEnvironmentVariableA("THIEF_ROOM_MSAA",aa,8);need(room.sampleCount()==(aa[0]=='1'?1:4),"WARP exercises requested MSAA or non-MSAA path");
 std::cout<<"Async preparation completed in "<<GetTickCount64()-loadStarted<<" ms with "<<heartbeats<<" caller heartbeats; MSAA="<<room.sampleCount()<<"\n";need(room.gpuSafe(),"asset upload fenced");thief::RoomSample sample{source.Get(),false,false,{{0,0},{64,36}}};
 ComPtr<ID3D12CommandQueue> blockedGameQueue;ComPtr<ID3D12Fence> blockedGameFence;
 ok(dev->CreateCommandQueue(&qd,IID_PPV_ARGS(&blockedGameQueue)),"separate simulated game queue");ok(dev->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&blockedGameFence)),"game stall fence");
 struct ReleaseStall{ID3D12Fence* fence;~ReleaseStall(){fence->Signal(1);}}releaseStall{blockedGameFence.Get()};
 ok(blockedGameQueue->Wait(blockedGameFence.Get(),1),"simulate game GPU startup stall");
 setSource(.5f);thief::RoomBrightness expected;
 room.render(views,screen,&sample,.1);expected.advance(.1);expected.sample(std::pow((128.f/255+.055f)/1.055f,2.4f));room.render(views,screen,&sample,.1);auto wanted=expected.advance(.1);need(std::abs(room.gains().room-wanted.room)<.003,"GPU SDR decode and once-per-frame adaptation");
 auto pixels=[&](const char* name,ID3D12Resource* imageResource=nullptr,D3D12_RESOURCE_STATES imageState=D3D12_RESOURCE_STATE_RENDER_TARGET){auto* target=imageResource?imageResource:swaps[0]->image.Get();auto d=target->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};UINT64 size{};dev->GetCopyableFootprints(&d,0,1,0,&fp,nullptr,nullptr,&size);D3D12_RESOURCE_DESC bd{};bd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;bd.Width=size;bd.Height=1;bd.DepthOrArraySize=bd.MipLevels=1;bd.SampleDesc.Count=1;bd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;D3D12_HEAP_PROPERTIES rh{};rh.Type=D3D12_HEAP_TYPE_READBACK;ComPtr<ID3D12Resource> read;ok(dev->CreateCommittedResource(&rh,D3D12_HEAP_FLAG_NONE,&bd,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&read)),"readback");begin();auto b=transition(target,imageState,D3D12_RESOURCE_STATE_COPY_SOURCE);list->ResourceBarrier(1,&b);D3D12_TEXTURE_COPY_LOCATION src{target,D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX},dst{read.Get(),D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};dst.PlacedFootprint=fp;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);submit();uint8_t* data{};D3D12_RANGE range{0,size_t(size)};ok(read->Map(0,&range,reinterpret_cast<void**>(&data)),"read");std::ofstream image(output/name,std::ios::binary);image<<"P6\n"<<d.Width<<" "<<d.Height<<"\n255\n";double sum=0;for(UINT y=0;y<d.Height;++y)for(UINT x=0;x<d.Width;++x){auto p=data+y*fp.Footprint.RowPitch+x*4;image.write(reinterpret_cast<char*>(p),3);sum+=p[0]+p[1]+p[2];}read->Unmap(0,nullptr);return sum/(double(d.Width)*d.Height*3*255);};
 auto bytes=[&](const char* name){std::ifstream f(output/name,std::ios::binary);return std::string(std::istreambuf_iterator<char>(f),{});};
 // A held immutable image is read by the desktop pixel shader and the room
 // compute shader on different queues, with independent resource transitions.
 // A blocked desktop reader must not prevent the room from using that image.
 {
  ComPtr<ID3D12CommandQueue> mirrorQueue;ok(dev->CreateCommandQueue(&qd,IID_PPV_ARGS(&mirrorQueue)),"mirror queue");
  ComPtr<ID3D12Fence> gate,done;ok(dev->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)),"mirror gate");ok(dev->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&done)),"mirror completion");
  ReleaseStall releaseMirror{gate.Get()};ComPtr<ID3D12CommandAllocator> ma;ComPtr<ID3D12GraphicsCommandList> ml;
  ok(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&ma)),"mirror allocator");ok(dev->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,ma.Get(),nullptr,IID_PPV_ARGS(&ml)),"mirror list");
  ComPtr<ID3D12Resource> target;auto td=sd;td.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
  ok(dev->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&target)),"mirror target");
  ColorTransfer transfer;transfer.initialize(dev.Get(),td.Format,false,false,false,true);
  auto b=transition(source.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);thief::imageBarrier(ml.Get(),b);
  transfer.record(dev.Get(),ml.Get(),source.Get(),target.Get(),td.Format,64,36);
  std::swap(b.Transition.StateBefore,b.Transition.StateAfter);thief::imageBarrier(ml.Get(),b);ok(ml->Close(),"mirror close");
  ID3D12CommandList* work[]{ml.Get()};ok(mirrorQueue->Wait(gate.Get(),1),"hold mirror reader");mirrorQueue->ExecuteCommandLists(1,work);
  room.render(views,screen,&sample,.1);need(gate->GetCompletedValue()==0,"room does not wait for other shared-image reader");ok(gate->Signal(1),"release mirror reader");
  auto finishMirror=[&](uint64_t value){ok(mirrorQueue->Signal(done.Get(),value),"mirror done");ok(done->SetEventOnCompletion(value,event),"mirror done event");need(WaitForSingleObject(event,10000)==WAIT_OBJECT_0,"mirror completes");};
  finishMirror(1);
  for(unsigned i=0;i<12;++i){mirrorQueue->ExecuteCommandLists(1,work);room.render(views,screen,&sample,.1);finishMirror(i+2);}
  pixels("shared-image-input.ppm",source.Get(),D3D12_RESOURCE_STATE_COMMON);pixels("shared-image-mirror.ppm",target.Get());
  need(bytes("shared-image-input.ppm")==bytes("shared-image-mirror.ppm"),"concurrent queue readers preserve identical image pixels");
 }
 // Let both brightness and colored spill settle before testing flame-only motion.
 setSource(1);for(unsigned i=0;i<64;++i)room.render(views,screen,&sample,.1);const auto bright=pixels("3d-room-bright.ppm");need(room.gains().room>.179f&&room.gains().room<=.180001f&&bright>.05,"white game image remains within twilight ceiling");
 room.render(views,screen,&sample,.075);pixels("3d-room-fire-next.ppm");const bool moved=bytes("3d-room-bright.ppm")!=bytes("3d-room-fire-next.ppm");char animated[8]{};GetEnvironmentVariableA("THIEF_ROOM_ANIMATION",animated,8);need(moved==(animated[0]!='0'),"flame animates with time and supports static fallback");
 room.render(views,screen,&sample,0);pixels("3d-room-fire-same-time.ppm");need(bytes("3d-room-fire-next.ppm")==bytes("3d-room-fire-same-time.ppm"),"shared stable animation phase with zero time advance");
 setSource(0);begin();room.recordMonoSample(list.Get(),sample);need(!room.gpuSafe(),"mono resources retained before producer fence");submit();room.monoSampleCompleted();need(room.gpuSafe(),"mono readback after producer fence");
 for(unsigned i=0;i<100;++i)room.render(views,screen,nullptr,.1);const auto dark=pixels("3d-room-dark.ppm");need(room.gains().room>=.14f&&room.gains().room<.14001f&&room.gains().sky>=.06f&&dark<bright&&dark>bright*.72,"actual black/white room output stays in a narrow twilight range");need(swaps[0]->acquired==false&&swaps[1]->acquired==false,"both XR images released");
 // Readback is independent of typed storage: linear metadata bypasses gamma.
 setSource(.5f);sample.linearSdr=true;room.render(views,screen,&sample,.1);room.render(views,screen,&sample,.1);need(room.gains().room>.141f,"linear input accepted within twilight envelope");
 // Actual final-target path: left half red, right half blue. Record while
 // RENDER_TARGET, then prove the observer restored that state for a later clear.
 begin();auto edgeBarrier=transition(source.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_RENDER_TARGET);list->ResourceBarrier(1,&edgeBarrier);
 const float red[]{1,0,0,1},blue[]{0,0,1,1};const D3D12_RECT leftRect{0,0,32,36},rightRect{32,0,64,36};
 list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),red,1,&leftRect);list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),blue,1,&rightRect);
 sample.state=D3D12_RESOURCE_STATE_RENDER_TARGET;sample.linearSdr=true;
 room.recordMonoSample(list.Get(),sample);std::swap(edgeBarrier.Transition.StateBefore,edgeBarrier.Transition.StateAfter);list->ResourceBarrier(1,&edgeBarrier);submit();room.monoSampleCompleted();
 pixels("screen-source-before.ppm",source.Get(),D3D12_RESOURCE_STATE_COMMON);
 for(unsigned i=0;i<40;++i)room.render(views,screen,nullptr,.1);
 pixels("screen-source-after.ppm",source.Get(),D3D12_RESOURCE_STATE_COMMON);
 need(bytes("screen-source-before.ppm")==bytes("screen-source-after.ppm"),"room dimming and Ambilight never modify screen pixels");
 const auto edges=room.edgeColors();need(edges[1].r>.99f&&edges[1].b<.001f&&edges[6].b>.99f&&edges[6].r<.001f,"top zones map to correct displayed pixels");
 need(edges[17].r>.99f&&edges[22].b>.99f,"left/right edge colors not mirrored");pixels("3d-room-ambilight-red-blue.ppm");
 need(blockedGameFence->GetCompletedValue()==0,"room completes renders while game GPU queue remains blocked");
 begin();auto accentBarrier=transition(source.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_RENDER_TARGET);list->ResourceBarrier(1,&accentBarrier);
 const float black[]{0,0,0,1};const D3D12_RECT redStrip{0,0,5,36},blueStrip{59,0,64,36};
 list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),black,0,nullptr);list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),red,1,&redStrip);list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),blue,1,&blueStrip);
 room.recordMonoSample(list.Get(),sample);std::swap(accentBarrier.Transition.StateBefore,accentBarrier.Transition.StateAfter);list->ResourceBarrier(1,&accentBarrier);submit();room.monoSampleCompleted();
 for(unsigned i=0;i<40;++i)room.render(views,screen,nullptr,.1);pixels("3d-room-ambilight-dark-accents.ppm");
 // Standby screen is an opaque black surface; no active screen receives it.
 room.render(views,screen,nullptr,.1,true);pixels("3d-room-standby.ppm");
 // Runtime storage may be UNORM/typeless even with an sRGB XR view.
 // Respect the explicit final-image view format instead of guessing gamma.
 setSource(.5f);sample.state=D3D12_RESOURCE_STATE_COMMON;sample.viewFormat=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
 room.render(views,screen,&sample,.1);for(unsigned i=0;i<40;++i)room.render(views,screen,nullptr,.1);
 need(std::abs(room.edgeColors()[0].r-.21586f)<.002f,"explicit sRGB output view decoded exactly once");
 auto missing=thief::loadCinemaRoomAsync(dev.Get(),q.Get(),DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,rec,L"missing-room-r095.bin").get();
 need(!missing.error.empty()&&missing.room&&missing.room->gpuSafe()&&swaps.size()==2,"failed background load is safe and creates no XR images");
 if(info){for(UINT64 i=0;i<info->GetNumStoredMessages();++i){SIZE_T n=0;info->GetMessage(i,nullptr,&n);std::vector<uint8_t> data(n);auto m=reinterpret_cast<D3D12_MESSAGE*>(data.data());info->GetMessage(i,m,&n);if(m->Severity<=D3D12_MESSAGE_SEVERITY_ERROR){std::cerr<<m->pDescription<<"\n";throw std::runtime_error("D3D12 validation error");}}}
 CloseHandle(event);std::cout<<"WARP rendered production meshes/shaders: bright="<<bright<<" dark="<<dark<<"; both eyes, mono and stereo sampling, no D3D12 errors\n";
}
}
int wmain(int argc,wchar_t** argv){try{need(argc==3||argc==4,"asset and output directory arguments, optional static");SetEnvironmentVariableA("THIEF_ROOM_ANIMATION",argc==4&&!wcscmp(argv[3],L"static")?"0":"1");SetEnvironmentVariableA("THIEF_ROOM_MSAA",argc==4&&!wcscmp(argv[3],L"noaa")?"1":"4");policy();std::filesystem::create_directories(argv[2]);gpu(argv[1],argv[2]);need(destroyed==2,"XR swapchains destroyed after fence");std::cout<<"3D ROOM CHECKS PASSED\n";return 0;}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<"\n";return 1;}}
