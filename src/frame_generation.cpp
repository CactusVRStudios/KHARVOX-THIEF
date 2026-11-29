#include "shared_image.hpp"
#include "diagnostic_input.hpp"
// D3D12/OpenXR adapter around Circle's real NGX feature and cadence code.
// Circle source notices: licenses/frame-generation-MIT.txt and CIRCLE-MIT.txt.
#include "frame_generation.hpp"
#include "framegen/dlssg.hpp"
#include "framegen/policy.hpp"
#include "framegen/pacing_policy.hpp"
#include "color_transfer.hpp"
#include "common/mat4.hpp"
#include "draw_probe.hpp"
#include "native_color_capture.hpp"
#include "stereo_timing.hpp"
#include "cinema_trace.hpp"
#include "stall_probe.hpp"
#include "frame_generation_audit.hpp"
#include "frame_generation_prepare.hpp"
#include "frame_generation_startup.hpp"
#include "frame_generation_route.hpp"
#include "laser_projection.hpp"
#include "ammo_projection.hpp"
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <algorithm>
#include <cfloat>
namespace thief {
using Microsoft::WRL::ComPtr;
namespace {
std::atomic<bool> captureEnabled{};
std::atomic<uint64_t> heartbeat{},consumed{};
std::atomic<double> intervalMs{};
std::mutex statusMutex,paceMutex;std::condition_variable paceChanged;
FrameGenerationStatus status;
void state(const char* s){std::lock_guard lock(statusMutex);if(status.state!=s){status.state=s;logf("FG 2x state=%s",s);}}
void require(HRESULT hr,const char* where){if(FAILED(hr)){logf("FG D3D12 %s hr=%08lx",where,hr);throw std::runtime_error(where);}}
D3D12_RESOURCE_BARRIER barrier(ID3D12Resource* r,D3D12_RESOURCE_STATES a,D3D12_RESOURCE_STATES b){D3D12_RESOURCE_BARRIER v{};v.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;v.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,a,b};return v;}
void move(ID3D12GraphicsCommandList* list,ID3D12Resource* r,D3D12_RESOURCE_STATES a,D3D12_RESOURCE_STATES b){auto v=barrier(r,a,b);thief::imageBarrier(list,v);}
ComPtr<ID3D12Resource> texture(ID3D12Device* device,UINT w,UINT h,DXGI_FORMAT format,D3D12_RESOURCE_FLAGS flags){
 D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=w;d.Height=h;d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Format=format;d.Flags=flags;
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;ComPtr<ID3D12Resource> r;
 require(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&r)),"texture");return r;
}
circlevr::Mat4 matrix(const FrameGenerationInput& c,size_t offset){circlevr::Mat4 m;memcpy(m.m.data(),c.camera.data()+offset,64);return m;}
circle::fg::Camera camera(const FrameGenerationInput& c,const FrameGenerationInput* previous){
 using circlevr::inverse;
 auto p=matrix(c,0x250),vp=matrix(c,0x290),w=matrix(c,0x350);
 auto inv=inverse(p),invVP=inverse(vp);if(!inv||!invVP)throw std::runtime_error("FG singular native camera");
 auto clip=previous?matrix(*previous,0x290)**invVP:circlevr::Mat4::identity();auto back=inverse(clip);
 if(!back)throw std::runtime_error("FG singular reprojection");
 circle::fg::Camera o{};
 // Column-major / column-vector native transforms equal transposed row-vector
 // matrices in NGX's contiguous float[4][4] convention. No jitter in matrices.
 o.viewToClip=p.m;o.clipToView=inv->m;o.clipToPrev=clip.m;o.prevToClip=back->m;o.lens=circlevr::Mat4::identity().m;
 o.jitter={c.jitterX,c.jitterY};o.motionScale={c.mvX/c.width,c.mvY/c.height};
 for(unsigned i=0;i<3;++i){o.position[i]=w.m[12+i];o.right[i]=-w.m[i];o.up[i]=w.m[4+i];o.forward[i]=w.m[8+i];}
 memcpy(&o.nearPlane,c.camera.data()+0x39c,4);memcpy(&o.farPlane,c.camera.data()+0x3a4,4);
 o.fov=2*std::atan(1/std::abs(p.m[5]));o.aspect=std::abs(p.m[5]/p.m[0]);o.inverted=(c.flags&8)!=0;o.cameraMotion=1;o.invalidMotion=FLT_MIN;
 return o;
}
XrPosef midpoint(XrPosef a,XrPosef b){
 auto& x=a.orientation;const auto& y=b.orientation;float sign=x.x*y.x+x.y*y.y+x.z*y.z+x.w*y.w<0?-1.f:1.f;
 auto q=circlevr::normalize({x.x+sign*y.x,x.y+sign*y.y,x.z+sign*y.z,x.w+sign*y.w});
 return {{q.x,q.y,q.z,q.w},{(a.position.x+b.position.x)*.5f,(a.position.y+b.position.y)*.5f,(a.position.z+b.position.z)*.5f}};
}
// Circle's cadence is independent of the engine. Map Uncharted's one frame
// token per pair to its two-eye backend sequence; gaps remain detectable.
circle::fg::Identity identity(const StereoPair& p){auto d=p.eyes[0].color->GetDesc();auto f=uint32_t(p.eyes[0].renderFrame);circle::fg::Identity i{};
 i.pair=p.serial;i.epoch=p.eyes[0].rig.epoch;i.eyeSeq={f,f};i.backend={f*2,f*2+1};i.width=UINT(d.Width);i.height=d.Height;i.complete=true;i.gameplay=true;i.reset=p.eyes[0].historyReset||p.eyes[1].historyReset;i.sourceMs=double(p.createdAt);return i;
}
}
bool frameGenerationCaptureEnabled(){return captureEnabled.load();}
FrameGenerationStatus frameGenerationStatus(){std::lock_guard lock(statusMutex);return status;}
void paceFrameGeneration(){
 if(!captureEnabled)return;
 static circle::fg::ProducerClock clock;
 const auto tick=GetTickCount64();bool live=circle::fg::pacingLive(true,true,double(tick),double(heartbeat.load()));
 if(!live){clock={};return;}
 const double now=performanceMs(performanceTick());
 const double interval=intervalMs.load();double deadline=clock.deadline(now,interval,interval,true);
 // Bound both producer lead and the refresh-rate cap. Never hold indefinitely
 // after XR focus loss, a menu, GPU failure or a stopped consumer.
 auto until=std::chrono::steady_clock::now()+std::chrono::milliseconds(50);
 std::unique_lock lock(paceMutex);
 while(std::chrono::steady_clock::now()<until){
  const auto tick=GetTickCount64();if(!captureEnabled||!circle::fg::pacingLive(true,true,double(tick),double(heartbeat.load())))break;
  auto pair=completedStereoPair();bool ahead=pair&&pair->eyes[0].frameGeneration&&pair->serial>consumed.load();
  if(!ahead&&performanceMs(performanceTick())>=deadline)break;
  paceChanged.wait_for(lock,std::chrono::milliseconds(1));
 }
}
struct FrameGenerator::Impl {
 ID3D12Device* device;ID3D12CommandQueue* queue;
 ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> list;ComPtr<ID3D12Fence> fence;
 ComPtr<ID3D12QueryHeap> timestamps;ComPtr<ID3D12Resource> timeReadback;uint64_t timestampFrequency{};bool timed{};
 ComPtr<ID3D12RootSignature> convertRoot;ComPtr<ID3D12PipelineState> convertPso;
 struct Eye {circle::fg::FeaturePtr feature;ColorTransfer transfer;ComPtr<ID3D12DescriptorHeap> descriptors;ComPtr<ID3D12Resource> color,depth,motion;std::shared_ptr<StereoColorStorage> output;};
 std::array<Eye,2> eyes;
 std::shared_ptr<FrameGenerationPrepare> preparing;
 std::shared_ptr<FrameGenerationStartup> startup;
 bool requested{};
 UINT w{},h{},rw{},rh{};uint64_t fenceValue{},evaluatedSerial{},serial{},lastAccepted{},lastWindow{},realCount{},generatedCount{};
 bool enabled{},pending{},safe{true},canInterpolate{},cancelled{},inputHdr{},inputLinear{};
 bool comparisonBypass{},comparisonKeyDown{};
 XrDuration displayPeriod{};
 circle::fg::Cadence cadence;
 FrameGenerationAudit inputAudit;
 LaserProjection laser;bool laserReady{};AmmoProjection rifle;bool rifleReady{};
 std::shared_ptr<const StereoPair> previous,input,real,generated,lastShown;
 explicit Impl(ID3D12Device* d,ID3D12CommandQueue* q,bool external):device(d),queue(q){
  requested=frameGenerationRequested()&&!external;
  {std::lock_guard lock(statusMutex);status.external=external;}
  if(external){state("external OFXR");logf("FG built-in bypass: OFXR owns interpolation; launcherRequested=%d; no THIEF NGX initialization or producer cap",frameGenerationRequested());}
  if(requested){state("waiting for first stereo pair");logf("FG startup deferred until a complete native stereo pair; XR startup does not initialize NGX");}
 }
 bool startReady(const std::shared_ptr<const StereoPair>& pair,bool stereoRoute){
  if(!requested)return false;
  if(!startup){
   const bool complete=pair&&pair->eyes[0].color&&pair->eyes[1].color;
   const bool menu=pair&&frameGenerationInteractiveMenu(pair->eyes[0].rig.cinema,pair->eyes[0].rig.presentation);
   if(!frameGenerationMayStart(requested,stereoRoute,complete,menu))return false;
   wchar_t runtime[32768]{};GetEnvironmentVariableW(L"THIEF_FG_RUNTIME_DIR",runtime,32768);
   ComPtr<ID3D12Device> ownedDevice=device;std::wstring directory=runtime;
   startup=FrameGenerationStartup::begin([ownedDevice,directory]{return circle::fg::initialize(ownedDevice.Get(),directory.c_str());});
   state("initializing / real stereo");logf("FG NGX startup worker launched after native pair=%llu; real stereo continues",pair->serial);return false;
  }
  if(!startup->done.load(std::memory_order_acquire))return false;
  requested=false;const auto& cap=startup->capability;
  logf("FG 2x initialize available=%d result=%08x maxGenerated=%u reason=%s error=%s",cap.available,cap.result,cap.frames,cap.reason.c_str(),startup->error.c_str());
  if(!startup->error.empty()||!cap.available){state("unavailable / real stereo");return false;}
  require(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"allocator");
  require(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)),"list");excludeDrawList(list.Get());require(list->Close(),"initial close");
  require(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"fence");
  D3D12_QUERY_HEAP_DESC qd{};qd.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP;qd.Count=6;
  if(SUCCEEDED(queue->GetTimestampFrequency(&timestampFrequency))&&timestampFrequency&&SUCCEEDED(device->CreateQueryHeap(&qd,IID_PPV_ARGS(&timestamps)))){
   D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=48;d.Height=d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&timeReadback))))timestamps.Reset();
  }
  pipeline();
  try{rifle.initialize(device,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);rifleReady=true;}catch(const std::exception& e){logf("FG rifle visuals disabled: %s",e.what());}
  try{laser.initialize(device,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);laserReady=true;}catch(const std::exception& e){logf("FG depth-tested laser disabled: %s",e.what());}
  enabled=true;captureEnabled=true;state("waiting for render inputs");return true;
 }
 void pipeline(){
  const char* code=R"(
Texture2D<float> dep:register(t0); Texture2D<float2> mot:register(t1);
RWTexture2D<float> outDepth:register(u0); RWTexture2D<float2> outMotion:register(u1);
[numthreads(8,8,1)] void main(uint3 p:SV_DispatchThreadID){uint w,h;outDepth.GetDimensions(w,h);if(p.x<w&&p.y<h){outDepth[p.xy]=dep.Load(int3(p.xy,0));outMotion[p.xy]=mot.Load(int3(p.xy,0));}}
)";
  ComPtr<ID3DBlob> blob,error,shader;require(D3DCompile(code,strlen(code),"THIEF FG native inputs",nullptr,nullptr,"main","cs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&shader,&error),"input shader");
  D3D12_DESCRIPTOR_RANGE ranges[]{{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_UAV,2,0,0,2}};
  D3D12_ROOT_PARAMETER parameter{};parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;parameter.DescriptorTable={2,ranges};
  D3D12_ROOT_SIGNATURE_DESC desc{};desc.NumParameters=1;desc.pParameters=&parameter;
  require(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error),"input root serialize");
  require(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&convertRoot)),"input root");
  D3D12_COMPUTE_PIPELINE_STATE_DESC p{};p.pRootSignature=convertRoot.Get();p.CS={shader->GetBufferPointer(),shader->GetBufferSize()};require(device->CreateComputePipelineState(&p,IID_PPV_ARGS(&convertPso)),"input PSO");
 }
 void resources(const StereoPair& pair){
  auto d=pair.eyes[0].color->GetDesc();const auto& in=*pair.eyes[0].frameGeneration;
  if(w==d.Width&&h==d.Height&&rw==in.width&&rh==in.height&&inputHdr==pair.eyes[0].linearHdr&&inputLinear==pair.eyes[0].tonemappedLinear)return;
  inputHdr=pair.eyes[0].linearHdr;inputLinear=pair.eyes[0].tonemappedLinear;
  w=UINT(d.Width);h=d.Height;rw=in.width;rh=in.height;previous.reset();
  // Reached only after our previous submission completed and its exact real
  // endpoint was accepted. No GPU/user of a generated output can still write.
  for(auto& e:eyes){e=Eye{};e.color=texture(device,w,h,DXGI_FORMAT_R8G8B8A8_UNORM,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET|D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
   e.depth=texture(device,rw,rh,DXGI_FORMAT_R32_FLOAT,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);e.motion=texture(device,rw,rh,DXGI_FORMAT_R32G32_FLOAT,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
   e.output=std::make_shared<StereoColorStorage>();e.output->color=texture(device,w,h,DXGI_FORMAT_R8G8B8A8_UNORM,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
   e.transfer.initialize(device,DXGI_FORMAT_R8G8B8A8_UNORM,inputHdr,inputLinear,true,!inputHdr&&!inputLinear);
   D3D12_DESCRIPTOR_HEAP_DESC heap{};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;heap.NumDescriptors=4;heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;require(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&e.descriptors)),"input descriptors");
  }
  logf("FG 2x resources: two independent NGX features; color=%ux%u depth/MV=%ux%u; no resolution override",w,h,rw,rh);
 }
 bool featuresReady(const StereoPair& pair){
  if(preparing&&!preparing->done.load(std::memory_order_acquire))return false;
  resources(pair);
  if(preparing){
   if(!preparing->error.empty())throw std::runtime_error(preparing->error);
   if(preparing->w==w&&preparing->h==h&&preparing->rw==rw&&preparing->rh==rh)
    for(unsigned i=0;i<2;++i)eyes[i].feature=std::move(preparing->features[i]);
   preparing.reset(); // Completed GPU work; stale dimensions can now be freed.
  }
  if(eyes[0].feature&&eyes[1].feature)return true;
  preparing=FrameGenerationPrepare::begin(device,queue,w,h,rw,rh);
  logf("FG asynchronous initialization started color=%ux%u guides=%ux%u; fresh real stereo remains active",w,h,rw,rh);return false;
 }
 void record(std::shared_ptr<const StereoPair> pair){
  const auto recordStart=performanceTick();
  StallScope stall(StallLane::FrameGen,"allocate-resources");
  resources(*pair);input=pair;real=std::make_shared<StereoPair>(*pair);
  auto actual=std::const_pointer_cast<StereoPair>(real);actual->sourceSerial=pair->serial;actual->serial=(++serial)|(1ull<<63);
  const auto id=identity(*pair);canInterpolate=previous&&previous->eyes[0].dlss==pair->eyes[0].dlss&&circle::fg::consecutive(identity(*previous),id);
  cadence.beginInput(id);
  auto synth=std::make_shared<StereoPair>(*actual);synth->generated=true;synth->serial=(++serial)|(1ull<<63);
  require(allocator->Reset(),"allocator reset");require(list->Reset(allocator.Get(),nullptr),"list reset");
  timed=timestamps&&timeReadback&&(pair->serial%32==0);
  if(timed)list->EndQuery(timestamps.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0);
  std::string reason;
  for(unsigned i=0;i<2;++i){auto& e=eyes[i];const auto& in=*pair->eyes[i].frameGeneration;
   const FrameGenerationInput* prev=canInterpolate?previous->eyes[i].frameGeneration.get():nullptr;
   if(!e.feature)throw std::runtime_error("FG feature not prepared");
   stall.phase(i?"record-right":"record-left");
   move(list.Get(),pair->eyes[i].color.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
   move(list.Get(),e.color.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_RENDER_TARGET);
   e.transfer.record(device,list.Get(),pair->eyes[i].color.Get(),e.color.Get(),DXGI_FORMAT_R8G8B8A8_UNORM,w,h);
   move(list.Get(),pair->eyes[i].color.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON);
   // Bake visibility against this real frame's weapon/scene BEFORE NGX.
   // Generated images have no matching depth buffer of their own. Testing a
   // midpoint laser against a later weapon silhouette would expose it again.
   if(laserReady&&weaponLaserPresentation(pair->eyes[i].rig.cinema,cinemaGame())){auto rasterEye=pair->eyes[i];rasterEye.rig.views[i].fov=rasterEye.renderedFov;
    laser.record(device,list.Get(),e.color.Get(),DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,w,h,rasterEye,i);
   }
   if(rifleReady&&!pair->eyes[i].rig.cinema){auto rasterEye=pair->eyes[i];rasterEye.rig.views[i].fov=rasterEye.renderedFov;
    rifle.record(device,list.Get(),e.color.Get(),DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,w,h,rasterEye,i);
    rifle.record(device,list.Get(),e.color.Get(),DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,w,h,rasterEye,i,true,pair.get());
   }
   move(list.Get(),e.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
   for(auto* r:{in.depth.Get(),in.motion.Get()})move(list.Get(),r,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
   for(auto* r:{e.depth.Get(),e.motion.Get()})move(list.Get(),r,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   auto cpu=e.descriptors->GetCPUDescriptorHandleForHeapStart();auto step=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
   for(unsigned j=0;j<2;++j){D3D12_SHADER_RESOURCE_VIEW_DESC v{};v.Format=j?in.motionView:in.depthView;v.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;v.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;v.Texture2D.MipLevels=1;device->CreateShaderResourceView(j?in.motion.Get():in.depth.Get(),&v,cpu);cpu.ptr+=step;}
   for(unsigned j=0;j<2;++j){D3D12_UNORDERED_ACCESS_VIEW_DESC v{};v.Format=j?DXGI_FORMAT_R32G32_FLOAT:DXGI_FORMAT_R32_FLOAT;v.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;device->CreateUnorderedAccessView(j?e.motion.Get():e.depth.Get(),nullptr,&v,cpu);cpu.ptr+=step;}
   ID3D12DescriptorHeap* heaps[]{e.descriptors.Get()};list->SetDescriptorHeaps(1,heaps);list->SetComputeRootSignature(convertRoot.Get());list->SetComputeRootDescriptorTable(0,e.descriptors->GetGPUDescriptorHandleForHeapStart());list->SetPipelineState(convertPso.Get());list->Dispatch((rw+7)/8,(rh+7)/8,1);
   for(auto* r:{e.depth.Get(),e.motion.Get()})move(list.Get(),r,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
   move(list.Get(),e.output->color.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   const auto fgCamera=camera(in,prev);
   inputAudit.record(device,list.Get(),e.depth.Get(),e.motion.Get(),in,prev,fgCamera,pair->serial,pair->eyes[i].renderFrame,i);
   circle::fg::Evaluation eval{e.color.Get(),e.depth.Get(),e.motion.Get(),e.output->color.Get(),fgCamera,!canInterpolate,1,1};
   if(pair->serial<5||pair->serial%300==0)logf("FG guide contract pair=%llu eye=%u extent=%ux%u nativeSRScale=(%.3f %.3f) ngxNormalizedScale=(%.6f %.6f) depthInverted=%u cameraMotion=%u near=%.6f history=%d",pair->serial,i,in.width,in.height,in.mvX,in.mvY,fgCamera.motionScale[0],fgCamera.motionScale[1],fgCamera.inverted,fgCamera.cameraMotion,fgCamera.nearPlane,bool(prev));
   if(timed)list->EndQuery(timestamps.Get(),D3D12_QUERY_TYPE_TIMESTAMP,1+2*i);
   stall.phase(i?"ngx-evaluate-right":"ngx-evaluate-left");
   if(!circle::fg::evaluate(*e.feature,list.Get(),eval,reason))throw std::runtime_error(reason);
   stall.phase("record-output");
   if(timed)list->EndQuery(timestamps.Get(),D3D12_QUERY_TYPE_TIMESTAMP,2+2*i);
   for(auto* r:{in.depth.Get(),in.motion.Get(),e.depth.Get(),e.motion.Get(),e.color.Get()})move(list.Get(),r,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON);
   move(list.Get(),e.output->color.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COMMON);
   auto& eye=synth->eyes[i];eye.color=e.output->color;eye.storage=e.output;eye.linearHdr=eye.tonemappedLinear=false;eye.colorSpace=DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;eye.fence=fence;eye.readyValue=fenceValue+1;
   // Generated color already contains the depth-tested laser. No second
   // overlay against an unrelated endpoint depth/pose in the presenter.
   eye.laser={};eye.worldLaser={};eye.shotVisual={};eye.ammo={};eye.npcLasers={};
   if(canInterpolate){
    const auto& oldAmmo=previous->eyes[i].ammo;auto& ammo=eye.ammo;
    if(ammo.valid&&oldAmmo.valid&&ammo.serial==oldAmmo.serial){ammo.pose.position=(oldAmmo.pose.position+ammo.pose.position)*.5f;ammo.pose.orientation=reloadMidpoint(oldAmmo.pose.orientation,ammo.pose.orientation);ammo.tick=(ammo.tick+oldAmmo.tick)/2;}else ammo.valid=false;
   }
   if(canInterpolate){const auto& old=previous->eyes[i].rig;auto& rig=eye.rig;for(unsigned j=0;j<2;++j)rig.views[j].pose=midpoint(old.views[j].pose,rig.views[j].pose);rig.head=midpoint(old.head,rig.head);rig.displayTime=(old.displayTime+rig.displayTime)/2;rig.locatedAt=(old.locatedAt+rig.locatedAt)/2;}
  }
  if(timed){list->EndQuery(timestamps.Get(),D3D12_QUERY_TYPE_TIMESTAMP,5);list->ResolveQueryData(timestamps.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,6,timeReadback.Get(),0);}
  stall.phase("submit");
  require(list->Close(),"close");safe=false;ID3D12CommandList* lists[]{list.Get()};queue->ExecuteCommandLists(1,lists);require(queue->Signal(fence.Get(),++fenceValue),"signal");
  pending=true;cancelled=false;generated=canInterpolate?synth:nullptr;evaluatedSerial=pair->serial;consumed=pair->serial;paceChanged.notify_all();
  {std::lock_guard lock(statusMutex);++status.evaluations;if(!canInterpolate)++status.gaps;}
  CinemaEvent event;event.kind=CinemaEventKind::FrameGen;event.frame=pair->eyes[0].renderFrame;event.epoch=pair->eyes[0].rig.epoch;event.object=pair->serial;event.flags=unsigned(canInterpolate);event.value[0]=performanceMs(performanceTick()-recordStart);cinemaTrace(event);
  if(evaluatedSerial<5||evaluatedSerial%300==0)logf("FG 2x evaluation pair=%llu frame=%llu interpolated=%d; independent L/R features, midpoint then real endpoint",pair->serial,pair->eyes[0].renderFrame,canInterpolate);
 }
 bool retire(){if(!pending)return true;auto done=fence->GetCompletedValue();if(done==UINT64_MAX)throw std::runtime_error("FG device removed");if(done<fenceValue)return false;pending=false;safe=true;inputAudit.retire();previous=input;
  if(timed){void* p{};D3D12_RANGE range{0,48};if(SUCCEEDED(timeReadback->Map(0,&range,&p))){uint64_t t[6];memcpy(t,p,48);D3D12_RANGE none{};timeReadback->Unmap(0,&none);bool ordered=true;for(unsigned i=1;i<6;++i)ordered=ordered&&t[i]>=t[i-1];if(ordered){double ms=1000.0/timestampFrequency,total=(t[5]-t[0])*ms,ngx=(t[2]-t[1]+t[4]-t[3])*ms;{std::lock_guard lock(statusMutex);status.gpuMs=total;}logf("FG GPU timestamps pair=%llu total=%.3f ngxL=%.3f ngxR=%.3f conversion=%.3f ms; actual GPU commands, 1/32 pairs",evaluatedSerial,total,(t[2]-t[1])*ms,(t[4]-t[3])*ms,total-ngx);}}timed=false;}
  if(cancelled){input.reset();previous.reset();real.reset();generated.reset();}return true;
 }
 std::shared_ptr<const StereoPair> select(std::shared_ptr<const StereoPair> pair,bool gameplay,XrDuration period){
  if(!enabled&&!startReady(pair,gameplay))return pair;displayPeriod=period;
  const bool key=debugHotkeyDown(VK_F11);
  DWORD foreground{};GetWindowThreadProcessId(GetForegroundWindow(),&foreground);
  if(key&&!comparisonKeyDown&&foreground==GetCurrentProcessId()){
   comparisonBypass=!comparisonBypass;captureEnabled=!comparisonBypass;heartbeat=0;paceChanged.notify_all();
   realCount=generatedCount=0;lastWindow=GetTickCount64();
   {std::lock_guard lock(statusMutex);status.realHz=status.generatedHz=status.gpuMs=0;}
   logf("F11 FG comparison bypass=%d; real stereo unchanged, histories reset, no application repeats",comparisonBypass);
  }
  comparisonKeyDown=key;
  const bool interactiveMenu=pair&&frameGenerationInteractiveMenu(pair->eyes[0].rig.cinema,pair->eyes[0].rig.presentation);
  // Set capture eligibility BEFORE checking guide availability. The first
  // gameplay pair after a menu has no guides; the following pair must be able
  // to acquire them again, without an F11 toggle or a permanent warmup loop.
  if(captureEnabled.exchange(frameGenerationCaptureForRoute(comparisonBypass,interactiveMenu))!=frameGenerationCaptureForRoute(comparisonBypass,interactiveMenu)){
   heartbeat=0;paceChanged.notify_all();
  }
  bool valid=!comparisonBypass&&!interactiveMenu&&gameplay&&pair&&pair->eyes[0].frameGeneration&&pair->eyes[1].frameGeneration&&
   pair->eyes[0].frameGeneration->motion&&pair->eyes[1].frameGeneration->motion&&pair->eyes[0].dlss==pair->eyes[1].dlss;
  if(!valid){heartbeat=0;cancelled=true;cadence.reset();previous.reset();lastShown.reset();if(retire()){real.reset();generated.reset();input.reset();}state(comparisonBypass?"off (F11 comparison)":interactiveMenu?"interactive menu / real stereo":gameplay?"waiting for render inputs":"cinema / suspended");return pair;}
  heartbeat=GetTickCount64();intervalMs=2.0*double(period)/1e6;
  if(input&&input->eyes[0].rig.epoch!=pair->eyes[0].rig.epoch){cancelled=true;cadence.reset();lastShown.reset();previous.reset();if(!pending){real.reset();generated.reset();input.reset();}}
  if(!retire())return lastShown; // hold a complete real endpoint during GPU work
  if(real){if(generated&&!cadence.pending)return generated;return real;}
  if(pair->serial==evaluatedSerial)return lastShown?lastShown:pair;
  const auto& a=*pair->eyes[0].frameGeneration;const auto& b=*pair->eyes[1].frameGeneration;auto da=pair->eyes[0].color->GetDesc(),db=pair->eyes[1].color->GetDesc();
  if(a.width!=b.width||a.height!=b.height||da.Width!=db.Width||da.Height!=db.Height||pair->eyes[0].linearHdr!=pair->eyes[1].linearHdr||pair->eyes[0].tonemappedLinear!=pair->eyes[1].tonemappedLinear)return pair;
  if(!featuresReady(*pair)){
   heartbeat=0;paceChanged.notify_all();previous.reset();cadence.reset();lastShown.reset();
   state("preparing / real stereo");return pair;
  }
  record(pair);state(canInterpolate?"2x active":"warming up");
  // Warmup's real image is already complete. Generated color is never offered
  // until our GPU fence retires; NGX never sees a repeated XR image as input.
  return lastShown;
 }
 void submitted(const std::shared_ptr<const StereoPair>& pair,bool success){
  if(!enabled||!pair||!success)return;
  if(pair->serial!=lastAccepted){lastAccepted=pair->serial;if(pair->generated)++generatedCount;else ++realCount;}
  if(real&&pair->sourceSerial==real->sourceSerial){
   cadence.accept(pair->generated?circle::fg::Output::Generated:circle::fg::Output::Real,pair->sourceSerial,true);
   if(!pair->generated){
    lastShown=real;real.reset();generated.reset();input.reset();
    // Circle prefetch: after the exact endpoint was accepted, begin the next
    // adjacent input BEFORE xrWaitFrame. Otherwise every 2x interval contains
    // a third tick used only to start GPU work, limiting 90Hz to <=30 real FPS.
    auto next=completedStereoPair();
    if(next&&next->serial>evaluatedSerial&&next->eyes[0].rig.epoch==pair->eyes[0].rig.epoch)
     select(std::move(next),true,displayPeriod);
   }
  }else if(!pair->generated)lastShown=pair;
  auto now=GetTickCount64();if(!lastWindow)lastWindow=now;
  if(now-lastWindow>=3000){double dt=(now-lastWindow)*.001;std::lock_guard lock(statusMutex);status.realHz=realCount/dt;status.generatedHz=generatedCount/dt;logf("FG display real=%.2f generated=%.2f total=%.2f /s evaluations=%llu gaps=%llu errors=%llu",status.realHz,status.generatedHz,status.realHz+status.generatedHz,status.evaluations,status.gaps,status.errors);realCount=generatedCount=0;lastWindow=now;}
 }
 void fail(const char* reason){logf("FG 2x disabled: %s; real stereo fallback",reason);requested=false;enabled=false;captureEnabled=false;heartbeat=0;paceChanged.notify_all();state("error / real stereo");std::lock_guard lock(statusMutex);++status.errors;}
};
FrameGenerator::FrameGenerator(ID3D12Device* d,ID3D12CommandQueue* q,bool external){try{impl=std::make_unique<Impl>(d,q,external);}catch(const std::exception& e){logf("FG initialization failed: %s",e.what());captureEnabled=false;state("unavailable");}}
FrameGenerator::~FrameGenerator(){captureEnabled=false;heartbeat=0;paceChanged.notify_all();if(impl&&!impl->safe)impl.release();}
std::shared_ptr<const StereoPair> FrameGenerator::select(std::shared_ptr<const StereoPair> pair,bool gameplay,XrDuration period){if(!impl)return pair;try{return impl->select(pair,gameplay,period);}catch(const std::exception& e){impl->fail(e.what());return pair;}}
void FrameGenerator::submitted(const std::shared_ptr<const StereoPair>& pair,bool success){if(impl)try{impl->submitted(pair,success);}catch(const std::exception& e){impl->fail(e.what());}}
}
