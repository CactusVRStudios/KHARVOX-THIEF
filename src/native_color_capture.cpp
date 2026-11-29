#include "manual_reload.hpp"
#include "native_color_capture.hpp"
#include "native_eye_read_state.hpp"
#include "first_person.hpp"
#include "color_capture_policy.hpp"
#include "capture_fence.hpp"
#include "ssr_history_policy.hpp"
#include "gpu_diagnostic.hpp"
#include "scene_state.hpp"
#include "native_resolution.hpp"
#include "native_eye_camera.hpp"
#include "native_dlss.hpp"
#include "frame_generation.hpp"
#include "stereo_timing.hpp"
#include "gpu_performance.hpp"
#include "diagnostic_input.hpp"
#include "spatial_taa_pass.hpp"
#include "shadow_map_audit.hpp"
#include "lighting_surface_audit.hpp"
#include "window_light_audit.hpp"
#include "stereo_seq/stereo_taa.hpp"
#include <safetyhook.hpp>
#include <wrl/client.h>
#include <array>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <atomic>
#include <string>
#include <map>
#include <cstdio>
using Microsoft::WRL::ComPtr;
namespace {
struct DepthSnapshot {
 ComPtr<ID3D12Resource> source,readback;
 D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
 UINT64 bytes{};uint32_t state{},format{};int tag{-1};
};
struct Capture {
 ComPtr<ID3D12Resource> source,color,readback;
 std::shared_ptr<thief::StereoColorStorage> storage;
 std::shared_ptr<thief::FrameGenerationInput> frameGeneration;
 D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
 UINT64 readbackBytes{};
 ComPtr<ID3D12GraphicsCommandList> list;
 ComPtr<ID3D12Fence> fence;
 thief::CaptureFenceValues fenceValues;
 thief::NativeCaptureCompletion completion;
 thief::ColorCaptureKey captureKey;
 bool metadataOnly{};
 ComPtr<ID3D12CommandQueue> queue;
 bool baseline{},recorded{},submitted{},reported{},historyReset{},beforeTemporal{},tonemapped{},diagnostic{},verified{};
 uint32_t restoredState{};
 uint64_t frame{},rig{},historyIdentity{};unsigned eye{};
 bool dlss{},fsr{},nativeSpatialResolved{};unsigned inputWidth{},inputHeight{};
 std::array<unsigned char,0x400> camera{};
 std::array<unsigned char,0x430> constants{};
 std::array<DepthSnapshot,4> depths;
};
// Retain the bounded samples until process exit, including failed submissions.
// Never release a resource just because a GPU wait timed out.
struct TaaImage {ComPtr<ID3D12Resource> color,stencil;bool readable{};};
struct TaaEye {
 std::array<TaaImage,2> images;
 uint32_t sequence{};uint64_t frame{},epoch{};bool valid{},pending{},reset{};
 unsigned write{};uintptr_t list{},output{},stencil{};D3D12_RESOURCE_STATES stencilState{};
};
struct SsrImage {ComPtr<ID3D12Resource> color;bool readable{};};
constexpr auto ssrReadState=D3D12_RESOURCE_STATES(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
struct SsrEye {
 std::array<SsrImage,2> images;
 thief::SsrHistoryStamp committed{},pending{};
 unsigned read{},write{1};
 uint64_t requestedFrame{};
 thief::SsrHistoryKey requested{};
 ComPtr<ID3D12Resource> source;
 bool requestedValid{},copied{};
};
struct State {std::mutex mutex;std::array<Capture,2> samples,graded;std::array<Capture,6> snapshots;uint64_t snapshotFrame{};unsigned used{},eye{};bool baseline{},active{},stream{},verified{},finished{},published{},previousViewValid{};thief::StereoRig pairRig;std::array<thief::LaserSightRay,2> laser,shot;std::array<thief::ManualReloadVisual,2> ammo;uintptr_t params{},camera{};uint64_t frame{},rig{};
 bool nativeHandFocus{};
 thief::NpcLasers npcLasers;
 ComPtr<ID3D12Fence> deferredFence;ComPtr<ID3D12CommandQueue> deferredQueue;uint64_t deferredFrame{},deferredValue{};unsigned deferredEye{};
 std::array<thief::CaptureFenceLane,2> earlyFences,gradedFences;
 std::array<thief::CaptureFenceLane,6> diagnosticFences;
 thief::GradedCapturePolicy capturePolicy;
 std::array<TaaEye,2> taa;circlevr::stereo_seq::TaaResetPlanner taaReset;uint64_t taaPlannedFrame{};bool taaPairReset{};
 std::array<SsrEye,2> ssr;
};
bool diagnostics(){static bool enabled=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_DIAGNOSTICS",flag,2);return flag[0]==L'1';}();return enabled;}
bool depthDiagnostics(){static bool enabled=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_DEPTH_DIAGNOSTICS",flag,2);return flag[0]==L'1';}();return enabled;}
State& state(){static auto* s=new State;return *s;}
thief::NativeEyeReadState eyeReadState;
bool validatedEyeSample(uintptr_t params,thief::NativeEyeReadSample& sample,bool rejectBaseline){
 if(thief::lostLegacy())
  return eyeReadState.validated(params,sample,thief::readBoundEyeWord,rejectBaseline,0x10910);
 return eyeReadState.validated(params,sample,thief::readMemory,rejectBaseline,0x108b0);
}
// Caller holds State::mutex. Resource/fence mutation keeps that original lock;
// frequent read-only effect queries no longer contend with it.
void publishEyeReadState(const State& s){
 eyeReadState.publish({0,s.frame,s.pairRig.epoch,s.params,s.camera,s.eye,s.active,s.baseline,s.stream,s.previousViewValid,s.pairRig.cinema,s.nativeHandFocus});
}
std::condition_variable submittedEye;
// Called only with State::mutex held. Pool ownership alone means the producer,
// bridge, XR presenter and desktop mirror have all retired this texture. Never
// infer reuse from the producer fence alone: consumers retain the lease through
// their own completion fence, including the independent XR queue.
std::shared_ptr<thief::StereoColorStorage> acquireColor(ID3D12Device* device,const D3D12_RESOURCE_DESC& desc){
 struct Entry {ComPtr<ID3D12Device> device;D3D12_RESOURCE_DESC desc{};std::shared_ptr<thief::StereoColorStorage> storage;};
 struct Pool {std::array<Entry,16> entries;uint64_t calls{},created{},reused{},overflow{};int64_t since{};double ms{};};
 static auto* pool=new Pool;auto start=thief::performanceTick();
 Entry* freeEntry=nullptr;std::shared_ptr<thief::StereoColorStorage> result;
 for(auto& entry:pool->entries){
  if(!entry.storage||entry.storage.use_count()==1){
   if(!freeEntry)freeEntry=&entry;
   const auto& d=entry.desc;
   if(entry.storage&&entry.device.Get()==device&&d.Dimension==desc.Dimension&&d.Width==desc.Width&&d.Height==desc.Height&&d.DepthOrArraySize==desc.DepthOrArraySize&&d.MipLevels==desc.MipLevels&&d.Format==desc.Format&&d.SampleDesc.Count==desc.SampleDesc.Count&&d.SampleDesc.Quality==desc.SampleDesc.Quality){result=entry.storage;++pool->reused;break;}
  }
 }
 if(!result){
  result=std::make_shared<thief::StereoColorStorage>();
  D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
  auto hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&result->color));
  if(FAILED(hr)){logf("eye color pool allocation failed hr=%08lx",hr);return {};}
  ++pool->created;
  if(freeEntry){freeEntry->device=device;freeEntry->desc=desc;freeEntry->storage=result;}
  else ++pool->overflow; // Safe unpooled allocation; never overwrite a busy slot.
 }
 auto end=thief::performanceTick();if(!pool->since)pool->since=start;++pool->calls;pool->ms+=thief::performanceMs(end-start);
 if(thief::performanceMs(end-pool->since)>=5000){
  logf("eye color pool calls=%llu reused=%llu allocated=%llu overflow=%llu acquireMs=%.3f; leases retire after all GPU consumers",pool->calls,pool->reused,pool->created,pool->overflow,pool->ms/pool->calls);
  pool->calls=pool->reused=pool->created=pool->overflow=0;pool->ms=0;pool->since=end;
 }
 return result;
}
std::atomic<bool> installed{};
std::atomic<bool> gradingInstalled{};
std::atomic<bool> taaInstalled{};
std::atomic<bool> ssrHistoryInstalled{};
// A/B option restores early copies only; synchronization stays identical.
bool metadataCaptureEnabled(){static const bool enabled=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_EARLY_COLOR_COPIES",flag,2);return flag[0]!=L'1';}();return enabled;}
struct CaptureStats {uint64_t early{},graded{},metadata{},diagnostic{},bytes{},savedBytes{},fenceNew{},fenceReuse{},pairs{},missing{};ULONGLONG since{GetTickCount64()};};
CaptureStats captureStats; // State::mutex protects all access.
bool waitNativeCompletion(ID3D12Fence* fence,uint64_t target,uint64_t timeout,DWORD& waited);
void reportCaptureStats(){
 const auto now=GetTickCount64();auto& p=captureStats;if(now-p.since<5000)return;
 logf("eye capture traffic pairs=%llu earlyCopies=%llu gradedCopies=%llu metadataOnly=%llu diagnosticCopies=%llu colorMiB=%.1f avoidedMiB=%.1f fencesCreated=%llu fencesReused=%llu missingGraded=%llu intervalMs=%llu; depth/motion/history copies unchanged",p.pairs,p.early,p.graded,p.metadata,p.diagnostic,p.bytes/1048576.0,p.savedBytes/1048576.0,p.fenceNew,p.fenceReuse,p.missing,now-p.since);
 p={};p.since=now;
}
std::atomic<uint64_t> visits{},gameplayVisits{};
std::atomic<unsigned> reportedStages{};
std::atomic<uintptr_t> watchedColor{};
std::atomic<uint64_t> watchedFrame{},diagnosticFrame{};
std::atomic<unsigned> watchedEye{},barrierRecords{};
struct SpatialSource {uintptr_t params{},resource{};D3D12_RESOURCE_STATES state{};bool known{};};
thread_local SpatialSource spatialSource;
safetyhook::InlineHook* spatialSourceHook{};
void renderTemporalColor(void* deviceContext,uintptr_t params,uint32_t input,uint32_t output,uint32_t auxiliary,bool flag6,bool flag7){
 // R8D is the native input surface tag in both executables. A nested
 // temporal helper must not replace the outer eye's source when it returns.
 struct Scope {SpatialSource previous;~Scope(){spatialSource=previous;}} scope{spatialSource};
 spatialSource={};
 if(input<1024&&nativeEyeSampleActive(params)&&!nativeUpscalerSelected(params)){
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  uintptr_t surface{},resource{};
  if(thief::readField(base+thief::gameRva(0x64d7770,0x6682d30)+40ull*input,surface)&&surface&&
     thief::readField(surface+8,resource)&&resource)spatialSource={params,resource};
 }
 spatialSourceHook->unsafe_call<void>(deviceContext,params,input,output,auxiliary,flag6,flag7);
}
std::atomic<bool> fastSpatialTaa{};bool fastSpatialTaaAllowed{};
uintptr_t afterTaaDispatch{};
std::mutex barrierMutex;
std::map<ID3D12GraphicsCommandList*,D3D12_RESOURCE_STATES> colorStates;
void rejected(unsigned stage,uintptr_t a=0,uintptr_t b=0){
 if(!(reportedStages.fetch_or(1u<<stage)&(1u<<stage)))logf("native color copy rejected stage=%u a=%p b=%p",stage,(void*)a,(void*)b);
}
bool ownedByD3D12(uintptr_t object){
 uintptr_t vtable{};HMODULE module{};
 return thief::readField(object,vtable)&&GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(vtable),&module)&&
 (module==GetModuleHandleW(L"D3D12Core.dll")||module==GetModuleHandleW(L"d3d12.dll")||module==GetModuleHandleW(L"D3D12SDKLayers.dll")||
  (gpuDiagnosticEnabled()&&module==GetModuleHandleW(L"renderdoc.dll")));
}
D3D12_RESOURCE_BARRIER transition(ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after){
 D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
 b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};return b;
}
void captureDepths(Capture& c,uintptr_t wrapper,ID3D12Device* device){
 // Inspect only resources already tracked by this native TAA command context.
 // Their observed states, list, eye and fence are shared with the color sample.
 uint32_t count{},states{};auto tracker=wrapper+0xa8;
 if(!wrapper||!thief::readField(tracker+0x2000,count)||!thief::readField(tracker+0xc008,states)||count!=states||count>1024)return;
 unsigned used{};auto color=c.source->GetDesc();auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 for(unsigned i=0;i<count&&used<c.depths.size();++i){
  uintptr_t address{};uint32_t stateValue{};
  if(!thief::readField(tracker+i*8,address)||!thief::readField(tracker+0x2008+i*40,stateValue)||
     (stateValue&0xffe00000)||!ownedByD3D12(address))continue;
  auto* resource=reinterpret_cast<ID3D12Resource*>(address);auto desc=resource->GetDesc();
  if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||desc.DepthOrArraySize!=1||desc.SampleDesc.Count!=1||
     desc.Width<color.Width/2||desc.Width>color.Width||desc.Height<color.Height/2||desc.Height>color.Height)continue;
  bool depth=(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)!=0;
  if(!depth&&desc.Format!=DXGI_FORMAT_R32_FLOAT&&desc.Format!=DXGI_FORMAT_R32_TYPELESS)continue;
  auto& d=c.depths[used];d.source=resource;d.state=stateValue;d.format=desc.Format;
  // Preserve original resource format; GetCopyableFootprints supplies plane0's
  // compatible footprint. Copy the full subresource, never a cropped DSV.
  device->GetCopyableFootprints(&desc,0,1,0,&d.footprint,nullptr,nullptr,&d.bytes);
  if(!d.bytes||d.bytes>128ull*1024*1024){d={};continue;}
  D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
  D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=d.bytes;buffer.Height=1;buffer.DepthOrArraySize=1;buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  auto hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&d.readback));
  if(FAILED(hr)){logf("depth diagnostic allocation failed hr=%08lx",hr);d={};continue;}
  for(unsigned tag=0;tag<1024;++tag){uintptr_t surface{},candidate{};
   if(thief::readField(base+thief::gameRva(0x64d7770,0x6682d30)+40ull*tag,surface)&&thief::readField(surface+8,candidate)&&candidate==address){d.tag=static_cast<int>(tag);break;}}
  auto nativeState=static_cast<D3D12_RESOURCE_STATES>(stateValue);
  if(nativeState!=D3D12_RESOURCE_STATE_COPY_SOURCE){auto b=transition(resource,nativeState,D3D12_RESOURCE_STATE_COPY_SOURCE);c.list->ResourceBarrier(1,&b);}
  D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=d.readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=d.footprint;
  D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=resource;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  c.list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
  if(nativeState!=D3D12_RESOURCE_STATE_COPY_SOURCE){auto b=transition(resource,D3D12_RESOURCE_STATE_COPY_SOURCE,nativeState);c.list->ResourceBarrier(1,&b);}
  logf("depth diagnostic copied eye=%u frame=%llu slot=%u tag=%d resource=%p size=%llux%u format=%u footprintFormat=%u state=%u depthFlag=%d",c.eye,c.frame,used,d.tag,resource,desc.Width,desc.Height,desc.Format,d.footprint.Footprint.Format,stateValue,depth);++used;
 }
 logf("depth diagnostic eye=%u trackedResources=%u candidates=%u",c.eye,count,used);
}
void copyColor(uintptr_t params,uintptr_t list,uintptr_t resource,D3D12_RESOURCE_STATES nativeState,bool tonemapped,bool diagnosticOnly=false,bool beforeTemporal=false,uintptr_t wrapper=0,bool gradedOutput=false,bool dlssOutput=false,bool fsrOutput=false){
 if(!diagnosticOnly)thief::LightingSurfaceAudit::color(params,list,resource,nativeState,gradedOutput);
 ++visits;
 auto& s=state();std::unique_lock lock(s.mutex,std::defer_lock);
 // This callback is the sole full-resolution capture opportunity for an eye.
 // Present's retirement/publication poll uses the same mutex. Dropping this
 // callback on contention left TAA writes recorded but no capture/fence, then
 // permanently disabled stereo with "recorded=0". Wait for the bounded poll;
 // optional diagnostic observers may skip, the production capture must not.
 if(!lock.try_lock()){
  lock.lock();static uint64_t waits{};
  if(++waits==1||waits%600==0)logf("native eye capture synchronized with retirement poll waits=%llu; capture preserved",waits);
 }
 // A scene transition may invalidate presentation while this already-started
 // eye still needs its capture/fence to retire GPU resources safely.
 if(!s.active||s.eye>1||(!diagnosticOnly&&(gradedOutput?s.graded[s.eye]:s.samples[s.eye]).recorded))return;
 if(gradedOutput&&(!s.samples[s.eye].recorded||s.baseline))return;
 ++gameplayVisits;
 uintptr_t camera{};uint64_t frame{};
 if(params!=s.params||!thief::readField(params,frame)||frame!=s.frame||
    !thief::readField(params+thief::gameRva(0x108b0,0x10910),camera)||camera!=s.camera){rejected(7,params,s.params);return;}
 if(!ownedByD3D12(list)||!ownedByD3D12(resource)){rejected(2,list,resource);return;}
 if((diagnostics()||depthDiagnostics())&&!s.snapshotFrame&&!diagnosticOnly)s.snapshotFrame=frame;
 bool snapshot=(diagnostics()||depthDiagnostics())&&s.snapshotFrame==frame;
 unsigned snapshotIndex=(s.baseline?4:s.eye*2)+(tonemapped?1:0);
 if(diagnosticOnly&&(!snapshot||s.snapshots[snapshotIndex].recorded))return;
 auto& c=diagnosticOnly?s.snapshots[snapshotIndex]:gradedOutput?s.graded[s.eye]:s.samples[s.eye];
 if(FAILED(reinterpret_cast<IUnknown*>(list)->QueryInterface(IID_PPV_ARGS(&c.list)))||
    FAILED(reinterpret_cast<IUnknown*>(resource)->QueryInterface(IID_PPV_ARGS(&c.source)))){rejected(3,list,resource);return;}
 auto d=c.source->GetDesc();
 // This one-frame diagnostic targets the live-confirmed full-resolution pass.
 // Half-resolution intermediate passes must not consume an eye's capture slot.
 if(!matchesNativeEyeOutputSize(d.Width,d.Height)){rejected(12,d.Width,d.Height);return;}
 if(d.Format!=DXGI_FORMAT_R11G11B10_FLOAT&&d.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT){rejected(6,d.Format);return;}
 if(c.list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT||d.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||
    d.Width<256||d.Width>8192||d.Height<256||d.Height>8192||d.DepthOrArraySize!=1||d.MipLevels!=1||d.SampleDesc.Count!=1){
  if(!(reportedStages.fetch_or(1u<<4)&(1u<<4)))logf("native color copy rejected descriptor: listType=%u dim=%u size=%llux%u array=%u mips=%u samples=%u format=%u",c.list->GetType(),d.Dimension,d.Width,d.Height,d.DepthOrArraySize,d.MipLevels,d.SampleDesc.Count,d.Format);return;}
 ComPtr<ID3D12Device> device,listDevice;
 if(FAILED(c.source->GetDevice(IID_PPV_ARGS(&device)))||FAILED(c.list->GetDevice(IID_PPV_ARGS(&listDevice)))||device.Get()!=listDevice.Get()){rejected(5,(uintptr_t)device.Get(),(uintptr_t)listDevice.Get());return;}
 const auto path=fsrOutput?thief::EarlyColorPath::fsr:dlssOutput?thief::EarlyColorPath::dlss:c.historyIdentity?thief::EarlyColorPath::taa:c.nativeSpatialResolved?thief::EarlyColorPath::spatial:thief::EarlyColorPath::unknown;
 c.captureKey={s.pairRig.epoch,d.Width,d.Height,static_cast<uint32_t>(d.Format),path};
 c.metadataOnly=!gradedOutput&&!diagnosticOnly&&s.stream&&!s.baseline&&
  s.capturePolicy.metadataOnly(s.eye,c.captureKey,gradingInstalled&&metadataCaptureEnabled(),diagnostics()||depthDiagnostics());
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
 HRESULT hr=S_OK;
 if(!c.metadataOnly){
  // Immutable after the producer fence. XR and the desktop mirror/FrameGen
  // may read and transition this copy concurrently on different queues.
  auto privateDesc=d;privateDesc.Flags=D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;privateDesc.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
  c.storage=acquireColor(device.Get(),privateDesc);c.color=c.storage?c.storage->color:nullptr;
  hr=c.color?S_OK:E_OUTOFMEMORY;
 }
 if(SUCCEEDED(hr)&&(!s.stream||snapshot)){
  device->GetCopyableFootprints(&d,0,1,0,&c.footprint,nullptr,nullptr,&c.readbackBytes);
  D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=c.readbackBytes;buffer.Height=1;buffer.DepthOrArraySize=1;buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  heap.Type=D3D12_HEAP_TYPE_READBACK;
  hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&c.readback));
 }
 bool fenceCreated{};
 auto& lane=diagnosticOnly?s.diagnosticFences[snapshotIndex]:gradedOutput?s.gradedFences[s.eye]:s.earlyFences[s.eye];
 if(SUCCEEDED(hr))hr=lane.acquire(device.Get(),!diagnosticOnly&&!gradedOutput,c.fence,c.fenceValues,fenceCreated);
 if(FAILED(hr)){logf("native color capture allocation failed hr=%08lx",hr);s.active=false;publishEyeReadState(s);return;}
 if(!c.metadataOnly){
  D3D12_RESOURCE_BARRIER begin[]{transition(c.source.Get(),nativeState,D3D12_RESOURCE_STATE_COPY_SOURCE),transition(c.color.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST)};
  c.list->ResourceBarrier(2,begin);c.list->CopyResource(c.color.Get(),c.source.Get());
  D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=c.readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=c.footprint;
  D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=c.source.Get();src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  if(c.readback)c.list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
  D3D12_RESOURCE_BARRIER end[]{transition(c.source.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,nativeState),transition(c.color.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON)};
  c.list->ResourceBarrier(2,end);
 }else if(nativeState&D3D12_RESOURCE_STATE_UNORDERED_ACCESS){
  // The removed copy transitions also ordered UAV writes. Preserve that
  // dependency without transferring an entire image or changing its state.
  D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;barrier.UAV.pResource=c.source.Get();
  c.list->ResourceBarrier(1,&barrier);
 }
 // Metadata-only still records the native list and its fence: frame/camera,
 // temporal identity, FG guide copies and full-eye retirement remain intact.
 const auto bytes=d.Width*d.Height*(d.Format==DXGI_FORMAT_R16G16B16A16_FLOAT?8ull:4ull);
 if(c.metadataOnly){++captureStats.metadata;captureStats.savedBytes+=bytes;}
 else {captureStats.bytes+=bytes;if(diagnosticOnly)++captureStats.diagnostic;else if(gradedOutput)++captureStats.graded;else ++captureStats.early;}
 if(fenceCreated)++captureStats.fenceNew;else ++captureStats.fenceReuse;
 // Consume the muzzle captured at THIS eye's actual weapon matrix upload.
 if(s.stream&&s.eye<2&&!snapshot){s.laser[s.eye]=thief::laserSightWorldSnapshot(s.frame,s.eye);
  if(thief::lostLegacy()){if(s.eye==0)s.shot[0]=thief::shotVisualSnapshot(s.frame,0);else s.shot[1]=s.shot[0];}
  if(s.eye==0)s.ammo[0]=thief::manualReloadWorldVisual();else s.ammo[1]=s.ammo[0];
  auto& visual=s.ammo[s.eye];visual.scopeType=0;visual.scopeValid=thief::scopeWorldSnapshot(s.frame,s.eye,visual.scopePose,visual.scopeType);
  visual.legacyScope=thief::lostLegacy();visual.scopeTick=GetTickCount64();}
 c.recorded=true;c.baseline=s.baseline;c.beforeTemporal=beforeTemporal;c.tonemapped=tonemapped;c.frame=s.frame;c.rig=s.rig;c.eye=s.eye;++s.used;
 if(snapshot&&depthDiagnostics()&&beforeTemporal&&wrapper)captureDepths(c,wrapper,device.Get());
 static unsigned postCopies{};if(tonemapped&&postCopies++<2)logf("native post-color copied eye=%u frame=%llu size=%llux%u format=%u restoredState=%u",c.eye,c.frame,d.Width,d.Height,d.Format,nativeState);
 thief::readMemory(s.camera,c.camera.data(),c.camera.size());
 c.restoredState=nativeState;c.diagnostic=diagnosticOnly;
 uintptr_t window{},constants{};auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 if(snapshot&&thief::readField(base+thief::gameRva(0x62cc358,0x64778c8),window)&&thief::readField(window+0x30,constants))thief::readMemory(constants,c.constants.data(),c.constants.size());
 if(snapshot&&!diagnosticOnly){s.snapshots[snapshotIndex]=c;s.snapshots[snapshotIndex].diagnostic=true;c.readback.Reset();}
 if(!s.stream){logf("native color copy recorded sample=%u list=%p source=%p private=%p size=%llux%u format=%u; temporal pass",s.used,c.list.Get(),c.source.Get(),c.color.Get(),d.Width,d.Height,d.Format);
 logf("native eye sample eye=%u preparedFrame=%llu rig=%llu privateCamera=%p; temporal history NOT isolated, diagnostic only",c.eye,c.frame,c.rig,(void*)s.camera);}
}
// Native 15ae290 uses wrapper+a8 as the state tracker. 18b84b0
// stores resource pointers at +0, count +2000, parallel 40-byte
// state records at +2008, count +c008. Initial transitions are deferred
// to submission, so observing ResourceBarrier alone misses valid states.
bool nativeTrackedState(uintptr_t wrapper,uintptr_t resource,D3D12_RESOURCE_STATES& result){
 const auto tracker=wrapper+0xa8;uint32_t resources{},states{};
 if(!thief::readField(tracker+0x2000,resources)||!thief::readField(tracker+0xc008,states)||resources>1024||resources!=states)return false;
 for(uint32_t i=0;i<resources;++i){uintptr_t candidate{};uint32_t value{};
  if(!thief::readField(tracker+i*8,candidate))return false;
  if(candidate!=resource)continue;
  if(!thief::readField(tracker+0x2008+i*40,value)||(value&0x2000000))return false;
  result=static_cast<D3D12_RESOURCE_STATES>(value);return true;
 }
 return false;
}
void captureGradedColor(safetyhook::Context& ctx){
 // Immediately after the actual pre-post compute Dispatch. Native191eaaa
 // builds u0 through15f9560 from [RBP-48]. Its barrier stores the resource at
 // [RBP+68]. Tag82 is NOT the active target on every DLSS path. RSI belongs
 // to the exposure SRV (Device vtable90), not the color UAV (vtable98).
 auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 const auto params=reinterpret_cast<uintptr_t(*)()>(base+thief::gameRva(0x1520fc0,0x160c120))();
 if(!nativeEyeSampleActive(params))return;
 {auto& s=state();std::lock_guard lock(s.mutex);const auto& early=s.samples[s.eye];
  // The graded output must not reintroduce shared native TAA. DLSS/per-eye
  // TAA and the spatial replacement each establish a valid downstream source.
  if(!early.recorded||(!early.dlss&&!early.historyIdentity&&!early.nativeSpatialResolved))return;
 }
 uintptr_t surface{},selected{},resource{},declared{},wrapper{},list{};uint32_t tag{};D3D12_RESOURCE_STATES nativeState{};
 if(!thief::readField(ctx.rbp-0x48,surface)||!thief::readField(surface+8,resource)||!ownedByD3D12(resource)||
    !thief::readField(ctx.rbp+0x68,declared)||declared!=resource||
    !thief::readField(params+thief::gameRva(0xa370,0xa3d0),tag)||tag>=1024||!thief::readField(base+thief::gameRva(0x64d7770,0x6682d30)+40ull*tag,selected)||selected!=surface||
    !thief::readField(ctx.r14+0x120,wrapper)||!thief::readField(wrapper+8,list)||
    !nativeTrackedState(wrapper,resource,nativeState)||nativeState!=D3D12_RESOURCE_STATE_UNORDERED_ACCESS){
  rejected(16,resource,nativeState);return;
 }
 static std::atomic<unsigned> reports{};
 if(reports.fetch_add(1)<4){auto desc=reinterpret_cast<ID3D12Resource*>(resource)->GetDesc();uint64_t frame{};thief::readField(params,frame);
  logf("native grading actual UAV frame=%llu tag=%u surface=%p resource=%p list=%p size=%llux%u format=%u state=%u; captured after Dispatch",frame,tag,(void*)surface,(void*)resource,(void*)list,desc.Width,desc.Height,desc.Format,nativeState);
 }
 copyColor(params,list,resource,nativeState,true,false,false,wrapper,true);
}
bool sameTexture(const D3D12_RESOURCE_DESC& a,const D3D12_RESOURCE_DESC& b){
 return a.Dimension==b.Dimension&&a.Width==b.Width&&a.Height==b.Height&&a.DepthOrArraySize==b.DepthOrArraySize&&a.MipLevels==b.MipLevels&&a.SampleDesc.Count==b.SampleDesc.Count&&a.Format==b.Format;
}
DXGI_FORMAT stencilSrvFormat(DXGI_FORMAT f){
 switch(f){case DXGI_FORMAT_R8_TYPELESS:case DXGI_FORMAT_R8_UINT:return DXGI_FORMAT_R8_UINT;
 case DXGI_FORMAT_R16_TYPELESS:case DXGI_FORMAT_R16_UINT:return DXGI_FORMAT_R16_UINT;
 case DXGI_FORMAT_R32_TYPELESS:case DXGI_FORMAT_R32_UINT:return DXGI_FORMAT_R32_UINT;default:return DXGI_FORMAT_UNKNOWN;}
}
bool createHistoryImage(ID3D12Device* device,const D3D12_RESOURCE_DESC& source,ComPtr<ID3D12Resource>& target){
 auto d=source;d.Flags=D3D12_RESOURCE_FLAG_NONE;d.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
 auto hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&target));
 if(FAILED(hr))logf("per-eye TAA allocation failed hr=%08lx size=%llux%u format=%u",hr,d.Width,d.Height,d.Format);
 return SUCCEEDED(hr);
}
void writeHistorySrv(ID3D12Device* device,ID3D12Resource* image,DXGI_FORMAT format,SIZE_T descriptor){
 D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Format=format;view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
 view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;view.Texture2D.MipLevels=1;
 device->CreateShaderResourceView(image,&view,{descriptor});
}
void ssrHistoryDeclined(unsigned reason,uintptr_t resource=0,uint32_t value=0){
 static std::atomic<unsigned> seen{};
 if(!(seen.fetch_or(1u<<reason)&(1u<<reason)))logf("per-eye SSR history declined reason=%u resource=%p value=%u; native reflection retained",reason,(void*)resource,value);
}
bool ssrColorSource(uintptr_t params,uintptr_t& surface,uintptr_t& resource){
 // These branches use a different color domain/debug source in native SSR.
 // Do not substitute a normal HDR history for their alternate input.
 unsigned char alternate{},debug{};uint32_t tag{};
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 return thief::readField(params+thief::gameRva(0x11491,0x114f1),alternate)&&!alternate&&
  thief::readField(params+thief::gameRva(0x11249,0x112a9),debug)&&!debug&&
  thief::readField(params+thief::gameRva(0xa2e8,0xa340),tag)&&tag<1024&&
  thief::readField(base+thief::gameRva(0x64d7770,0x6682d30)+40ull*tag,surface)&&
  thief::readField(surface+8,resource)&&ownedByD3D12(resource);
}
bool ssrColorDesc(const D3D12_RESOURCE_DESC& d){
 return d.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D&&d.DepthOrArraySize==1&&d.MipLevels==1&&
  d.SampleDesc.Count==1&&d.Width>=256&&d.Width<=8192&&d.Height>=256&&d.Height<=8192&&
  (d.Format==DXGI_FORMAT_R11G11B10_FLOAT||d.Format==DXGI_FORMAT_R16G16B16A16_FLOAT);
}
thief::SsrHistoryKey ssrKey(const NativeTemporalSample& sample,uintptr_t resource,const D3D12_RESOURCE_DESC& d){
 return {sample.epoch,resource,d.Width,d.Height,uint32_t(d.Format)};
}
void bindSsrHistory(safetyhook::Context& ctx){
 if(!ssrHistoryInstalled.load(std::memory_order_relaxed))return;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 const auto params=reinterpret_cast<uintptr_t(*)()>(base+thief::gameRva(0x1520fc0,0x160c120))();
 NativeTemporalSample sample{};if(!nativeEyeTemporalSample(params,sample))return;
 uintptr_t surface{},resource{},bound{},context{},list{},table{};uint64_t stride{};
 if(!ssrColorSource(params,surface,resource)||!thief::readField(thief::lostLegacy()?ctx.rsp+0xd0:ctx.rbp-0x48,bound)||bound!=surface||
    !thief::readField(ctx.r13+0x120,context)||!thief::readField(context+8,list)||!ownedByD3D12(list)||
    !thief::readField(ctx.rsp+thief::gameRva(0x70,0x90),table)||!table||table!=ctx.rsi){ssrHistoryDeclined(0,resource);return;}
 auto* source=reinterpret_cast<ID3D12Resource*>(resource);const auto desc=source->GetDesc();
 if(!ssrColorDesc(desc)){ssrHistoryDeclined(1,resource,desc.Format);return;}
 D3D12_RESOURCE_STATES nativeState{};
 if(!nativeTrackedState(context,resource,nativeState)||!(nativeState&D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)){ssrHistoryDeclined(2,resource,nativeState);return;}
 ComPtr<ID3D12Device> device,listDevice;
 if(FAILED(source->GetDevice(IID_PPV_ARGS(&device)))||
    FAILED(reinterpret_cast<ID3D12GraphicsCommandList*>(list)->GetDevice(IID_PPV_ARGS(&listDevice)))||device.Get()!=listDevice.Get()||
    !thief::readField(base+thief::gameRva(0x6a83928,0x6c73db0),stride)||stride!=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV))return;
 auto& s=state();std::lock_guard lock(s.mutex);
 if(!s.active||s.baseline||!s.stream||s.params!=params||s.frame!=sample.frame||s.eye!=sample.eye)return;
 auto& h=s.ssr[s.eye];const auto key=ssrKey(sample,resource,desc);
 // The current eye's read slot is immutable throughout recording, including
 // parallel native jobs. Only finishNativeStereoFrame may commit the write slot.
 if(h.requestedValid&&(h.requestedFrame!=sample.frame||h.requested!=key)){ssrHistoryDeclined(3,resource);return;}
 h.requested=key;h.requestedFrame=sample.frame;h.requestedValid=true;h.source=source;
 const bool reuse=h.committed.reusable(s.eye,s.frame,key,s.previousViewValid)&&h.images[h.read].readable;
 if(reuse){
  // Native post-shape technique 0x48 uses PS_Ssr. Its shared descriptor
  // layout reserves CBV, u0, t0(depth), t1(previous scene color), t2..t7.
  // 0x79 is SsrDepthBuffer, NOT the color history. Replace only this draw's
  // t1 descriptor, without changing native wrappers, depth, motion or output.
  writeHistorySrv(device.Get(),h.images[h.read].color.Get(),desc.Format,table+3*stride);
 }
 static uint64_t bindings{};
 if(++bindings<=8||bindings%1200==0)logf("per-eye SSR color bound eye=%u frame=%llu reuse=%d previous=%llu source=%p history=%p size=%llux%u format=%u; native depth/motion unchanged",s.eye,s.frame,reuse,h.committed.frame,source,reuse?h.images[h.read].color.Get():nullptr,desc.Width,desc.Height,desc.Format);
}
void storeSsrHistory(safetyhook::Context& ctx){
 if(!ssrHistoryInstalled.load(std::memory_order_relaxed))return;
 // End of RenderPost, before UI: R14 is the native render context, RSI the
 // original FrameParams. Copy the exact native HDR source selected by SSR,
 // never the graded/DLSS output (different resolution and color domain).
 const auto params=ctx.rsi;NativeTemporalSample sample{};
 if(!nativeEyeTemporalSample(params,sample))return;
 auto& s=state();std::lock_guard lock(s.mutex);
 if(!s.active||s.baseline||!s.stream||s.params!=params||s.frame!=sample.frame||s.eye!=sample.eye)return;
 auto& h=s.ssr[s.eye];
 if(!h.requestedValid||h.requestedFrame!=s.frame||h.copied)return;
 uintptr_t surface{},resource{},context{},list{};D3D12_RESOURCE_STATES nativeState{};
 if(!ssrColorSource(params,surface,resource)||reinterpret_cast<uintptr_t>(h.source.Get())!=resource||
    !thief::readField(ctx.r14+0x120,context)||!thief::readField(context+8,list)||!ownedByD3D12(list)||
    !nativeTrackedState(context,resource,nativeState)||(uint32_t(nativeState)&0xffe00000)){
  ssrHistoryDeclined(4,resource,nativeState);return;
 }
 const auto desc=h.source->GetDesc();if(ssrKey(sample,resource,desc)!=h.requested)return;
 auto* commands=reinterpret_cast<ID3D12GraphicsCommandList*>(list);
 ComPtr<ID3D12Device> device,listDevice;
 if(commands->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT||FAILED(h.source->GetDevice(IID_PPV_ARGS(&device)))||
    FAILED(commands->GetDevice(IID_PPV_ARGS(&listDevice)))||device.Get()!=listDevice.Get())return;
 auto& image=h.images[h.write];
 if(!image.color||!sameTexture(image.color->GetDesc(),desc)){
  // beginNativeStereoFrame already retired BOTH previous native GPU jobs.
  // This is the write slot; an SSR job in this pair can only bind the other.
  ComPtr<ID3D12Resource> replacement;if(!createHistoryImage(device.Get(),desc,replacement))return;
  image.color=std::move(replacement);image.readable=false;
 }
 if(nativeState!=D3D12_RESOURCE_STATE_COPY_SOURCE){auto b=transition(h.source.Get(),nativeState,D3D12_RESOURCE_STATE_COPY_SOURCE);commands->ResourceBarrier(1,&b);}
 if(image.readable){auto b=transition(image.color.Get(),ssrReadState,D3D12_RESOURCE_STATE_COPY_DEST);commands->ResourceBarrier(1,&b);}
 commands->CopyResource(image.color.Get(),h.source.Get());
 if(nativeState!=D3D12_RESOURCE_STATE_COPY_SOURCE){auto b=transition(h.source.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,nativeState);commands->ResourceBarrier(1,&b);}
 auto b=transition(image.color.Get(),D3D12_RESOURCE_STATE_COPY_DEST,ssrReadState);commands->ResourceBarrier(1,&b);
 image.readable=true;h.pending={h.requested,s.frame,s.eye,false};h.copied=true;
 // The existing full-eye completion fence covers this native command list.
 // No new fence, CPU wait, or extra queue submission is introduced.
 static uint64_t copies{};
 if(++copies<=8||copies%1200==0)logf("per-eye SSR color stored eye=%u frame=%llu source=%p private=%p size=%llux%u format=%u restoredState=%u; native post list",s.eye,s.frame,h.source.Get(),image.color.Get(),desc.Width,desc.Height,desc.Format,nativeState);
}
void bindTemporalHistory(safetyhook::Context& ctx){
 if(!nativePerEyeTaaEnabled())return;
 auto& s=state();std::lock_guard lock(s.mutex);
 if(!s.active||s.baseline||s.eye>1||s.samples[s.eye].recorded||nativeUpscalerSelected(s.params))return;
 auto& h=s.taa[s.eye];if(h.pending)return;
 uintptr_t params{},camera{},wrapper{},list{},surface[4]{},resource[4]{};uint64_t frame{};
 auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 // Verified CS_TemporalAA (0xaa): CBV, t0..t8, u0,u1. At 15bd441
 // the native 12-descriptor table has been populated but not bound yet.
 // t3 is the PREVIOUS accumulation; u0 is the NEW accumulation (RGBA16F).
 // t2/t7 are current/previous stencil. u1 is the ordinary float color output.
 // Replace only this dispatch's t3/t7; never change a native resource wrapper.
 if(!thief::readField(ctx.rsp+0x98,params)||params!=s.params||!thief::readField(params,frame)||frame!=s.frame||
    !thief::readField(params+thief::gameRva(0x108b0,0x10910),camera)||camera!=s.camera||!thief::readField(ctx.rsi+0x120,wrapper)||!thief::readField(wrapper+8,list))return;
 unsigned offsets[]{0xa0,0xb0,0xd0,0xb8};
 for(unsigned i=0;i<4;++i)if(!thief::readField(ctx.rsp+offsets[i],surface[i])||!thief::readField(surface[i]+8,resource[i])||!ownedByD3D12(resource[i]))return;
 if(!ownedByD3D12(list))return;
 auto* current=reinterpret_cast<ID3D12Resource*>(resource[0]);auto* output=reinterpret_cast<ID3D12Resource*>(resource[1]);
 auto* stencil=reinterpret_cast<ID3D12Resource*>(resource[2]);auto* oldStencil=reinterpret_cast<ID3D12Resource*>(resource[3]);
 auto cd=current->GetDesc(),od=output->GetDesc(),sd=stencil->GetDesc(),ld=oldStencil->GetDesc();
 if(!matchesNativeEyeOutputSize(od.Width,od.Height))return;
 auto valid2d=[](const D3D12_RESOURCE_DESC& d){return d.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D&&d.DepthOrArraySize==1&&d.MipLevels==1&&d.SampleDesc.Count==1;};
 unsigned char flag6{},flag7{},special{},alternate{};
 if(!thief::readField(ctx.rsp+0x7e8,flag6)||!thief::readField(ctx.rsp+0x7f0,flag7)||!thief::readField(base+thief::gameRva(0x6454c30,0x66001e0),special)||!thief::readField(params+thief::gameRva(0x11496,0x114f6),alternate)||flag6||flag7||special||alternate){rejected(13,flag6|(flag7<<8),special|(alternate<<8));return;}
 if(!valid2d(cd)||!valid2d(od)||!valid2d(sd)||!valid2d(ld)||cd.Width!=od.Width||cd.Height!=od.Height||
    od.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT||stencilSrvFormat(sd.Format)==DXGI_FORMAT_UNKNOWN||
    sd.Width!=ld.Width||sd.Height!=ld.Height||stencilSrvFormat(sd.Format)!=stencilSrvFormat(ld.Format)){
  static bool reported{};if(!reported){reported=true;logf("per-eye TAA descriptor rejected current=%llux%u/%u output=%llux%u/%u stencil=%llux%u/%u previousStencil=%llux%u/%u",cd.Width,cd.Height,cd.Format,od.Width,od.Height,od.Format,sd.Width,sd.Height,sd.Format,ld.Width,ld.Height,ld.Format);}return;
 }
 D3D12_RESOURCE_STATES cs{},os{},ss{};
 if(!nativeTrackedState(wrapper,resource[0],cs)||!(cs&D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)||
    !nativeTrackedState(wrapper,resource[1],os)||os!=D3D12_RESOURCE_STATE_UNORDERED_ACCESS||
    !nativeTrackedState(wrapper,resource[2],ss)||!(ss&D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)){rejected(14,cs,ss);return;}
 ComPtr<ID3D12Device> device;
 if(FAILED(output->GetDevice(IID_PPV_ARGS(&device))))return;
 uint64_t stride{},descriptorBase{};
 if(!thief::readField(base+thief::gameRva(0x6a83928,0x6c73db0),stride)||stride!=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)||
    !thief::readField(ctx.rsp+0x80,descriptorBase)||descriptorBase!=ctx.rbx||!descriptorBase)return;
 bool recreate=!h.images[0].color||!h.images[1].color||!h.images[0].stencil||!h.images[1].stencil;
 if(!recreate)recreate=!sameTexture(h.images[0].color->GetDesc(),od)||!sameTexture(h.images[0].stencil->GetDesc(),sd);
 if(recreate){
  // beginNativeStereoFrame has retired both previous native submissions.
  // Keep old resources until the whole replacement allocation succeeds.
  std::array<TaaImage,2> images;
  for(auto& image:images)if(!createHistoryImage(device.Get(),od,image.color)||!createHistoryImage(device.Get(),sd,image.stencil))return;
  h.images=std::move(images);h.valid=false;h.sequence=0;
 }
 using namespace circlevr::stereo_seq;
 RenderTag tag;tag.eye=s.eye?Eye::Right:Eye::Left;tag.eyeSeq=h.sequence;
 auto read=pickAccumulation(AccumRole::History,&tag,true);auto write=pickAccumulation(AccumRole::Output,&tag,true);
 bool reuse=h.valid&&s.previousViewValid&&!s.taaPairReset&&h.epoch==s.pairRig.epoch&&h.frame+1==s.frame&&h.images[read.index].readable;
 auto* history=reuse?h.images[read.index].color.Get():current;
 auto* previousStencil=reuse?h.images[read.index].stencil.Get():stencil;
 // On a discontinuity seed from this eye's current image, never the other
 // eye or a previous mono frame. The shader accepts float textures in either
 // input format. No incompatible CopyResource or global shader variant change.
 if(!reuse){
  float identity[16]{};for(unsigned i=0;i<4;++i)identity[i*5]=1;
  MEMORY_BASIC_INFORMATION info{};
  if(!VirtualQuery(reinterpret_cast<void*>(ctx.r14),&info,sizeof(info))||info.State!=MEM_COMMIT||
     (info.Protect&PAGE_GUARD)||!(info.Protect&(PAGE_READWRITE|PAGE_WRITECOPY))||ctx.r14+128>reinterpret_cast<uintptr_t>(info.BaseAddress)+info.RegionSize)return;
  memcpy(reinterpret_cast<void*>(ctx.r14+0x20),identity,64);memset(reinterpret_cast<void*>(ctx.r14+0x68),0,8);
 }
 writeHistorySrv(device.Get(),history,history->GetDesc().Format,descriptorBase+4*stride);
 writeHistorySrv(device.Get(),previousStencil,stencilSrvFormat(sd.Format),descriptorBase+8*stride);
 h.write=write.index;h.list=list;h.output=resource[1];h.stencil=resource[2];h.stencilState=ss;h.pending=true;h.reset=!reuse;
 static uint64_t bindings{};if(++bindings<=8||bindings%1200==0)logf("per-eye TAA bound eye=%u frame=%llu reuse=%d sequence=%u read=%p write=%p stencil=%p format=%u size=%llux%u; native CS 0xaa t3/t7",s.eye,s.frame,reuse,h.sequence,history,h.images[h.write].color.Get(),previousStencil,od.Format,od.Width,od.Height);
}
bool storeTemporalHistory(uintptr_t params,uintptr_t list,uintptr_t output,uintptr_t wrapper){
 auto& s=state();std::lock_guard lock(s.mutex);if(!s.active||s.eye>1||params!=s.params)return false;
 auto& h=s.taa[s.eye];if(!h.pending||h.list!=list||h.output!=output)return false;
 auto* commands=reinterpret_cast<ID3D12GraphicsCommandList*>(list);auto& image=h.images[h.write];
 D3D12_RESOURCE_STATES os{},ss{};
 if(!nativeTrackedState(wrapper,output,os)||os!=D3D12_RESOURCE_STATE_UNORDERED_ACCESS||!nativeTrackedState(wrapper,h.stencil,ss)||ss!=h.stencilState){h.pending=false;h.valid=false;rejected(15,os,ss);return false;}
 auto copy=[&](ID3D12Resource* source,ID3D12Resource* dest,D3D12_RESOURCE_STATES sourceState){
  auto b=transition(source,sourceState,D3D12_RESOURCE_STATE_COPY_SOURCE);commands->ResourceBarrier(1,&b);
  if(image.readable){auto d=transition(dest,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);commands->ResourceBarrier(1,&d);}
  commands->CopyResource(dest,source);
  D3D12_RESOURCE_BARRIER end[]{transition(source,D3D12_RESOURCE_STATE_COPY_SOURCE,sourceState),transition(dest,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)};commands->ResourceBarrier(2,end);
 };
 copy(reinterpret_cast<ID3D12Resource*>(output),image.color.Get(),os);
 copy(reinterpret_cast<ID3D12Resource*>(h.stencil),image.stencil.Get(),ss);
 image.readable=true;h.pending=false;h.frame=s.frame;h.epoch=s.pairRig.epoch;h.valid=false;++h.sequence;
 // Identity describes the eye's accumulation chain, not its alternating slot.
 s.samples[s.eye].historyIdentity=reinterpret_cast<uint64_t>(&h);
 return true;
}
bool spatialResolve(uintptr_t params,uintptr_t list,uintptr_t output,uintptr_t wrapper){
 auto& source=spatialSource;if(source.params!=params||!nativeEyeSampleActive(params))return false;
 source.known=nativeTrackedState(wrapper,source.resource,source.state);
 if(!source.known||!(source.state&D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)){rejected(9,source.resource,source.state);return false;}
 D3D12_RESOURCE_STATES outputState{};
 if(!nativeTrackedState(wrapper,output,outputState)||outputState!=D3D12_RESOURCE_STATE_UNORDERED_ACCESS){rejected(11,output,outputState);return false;}
 if(source.resource==output||!ownedByD3D12(list)||!ownedByD3D12(source.resource)||!ownedByD3D12(output))return false;
 auto* input=reinterpret_cast<ID3D12Resource*>(source.resource);
 auto a=input->GetDesc();
 if(a.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||a.DepthOrArraySize!=1||a.MipLevels!=1||a.SampleDesc.Count!=1||!matchesNativeEyeOutputSize(a.Width,a.Height)){rejected(10,a.Width,a.Height);return false;}
 // TAA reads this input as SRV; capture it in its own format, without
 // copying across incompatible formats or consuming the shared TAA output.
 copyColor(params,list,source.resource,source.state,false,false,true,wrapper);
 auto& s=state();std::lock_guard lock(s.mutex);
 bool captured=s.samples[s.eye].recorded&&s.samples[s.eye].beforeTemporal;
 static std::atomic<unsigned> reports{};if(captured&&reports.fetch_add(1)<2)logf("eye pre-TAA input captured size=%llux%u format=%u; native temporal output excluded",a.Width,a.Height,a.Format);
 return captured;
}
void spatialTaaDispatch(safetyhook::Context& ctx){
 if(!fastSpatialTaa.load(std::memory_order_relaxed)||nativePerEyeTaaEnabled()||!spatialSource.params)return;
 static std::atomic<unsigned> rejectedBits{};auto reject=[](unsigned bit){if(!(rejectedBits.fetch_or(1u<<bit)&(1u<<bit)))logf("spatial TAA fast validation fallback stage=%u; original dispatch retained",bit);};
 uintptr_t params{},wrapper{},list{},rootOwner{},root{},surface[3]{},resource[3]{};
 auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 if(!thief::readField(ctx.rsp+0x98,params)||params!=spatialSource.params||!nativeEyeSampleActive(params)||
    !thief::readField(ctx.rsi+0x120,wrapper)||!thief::readField(wrapper+8,list)||!ownedByD3D12(list)||
    !thief::readField(ctx.rsi+0xb8,rootOwner)||!thief::readField(rootOwner,root)||!ownedByD3D12(root)){reject(1);return;}
 unsigned char flag6{},flag7{},special{},alternate{};
 if(!thief::readField(ctx.rsp+0x7e8,flag6)||!thief::readField(ctx.rsp+0x7f0,flag7)||
    !thief::readField(base+thief::gameRva(0x6454c30,0x66001e0),special)||!thief::readField(params+thief::gameRva(0x11496,0x114f6),alternate)||flag6||flag7||special||alternate){reject(2);return;}
 unsigned offsets[]{0xa0,0xb0,0x78};
 for(unsigned i=0;i<3;++i)if(!thief::readField(ctx.rsp+offsets[i],surface[i])||!thief::readField(surface[i]+8,resource[i])||!ownedByD3D12(resource[i])){reject(3);return;}
 if(resource[0]!=spatialSource.resource||resource[0]==resource[1]||resource[0]==resource[2]||resource[1]==resource[2]){reject(4);return;}
 D3D12_RESOURCE_DESC desc[3]{};D3D12_RESOURCE_STATES states[3]{};
 for(unsigned i=0;i<3;++i){desc[i]=reinterpret_cast<ID3D12Resource*>(resource[i])->GetDesc();
  if(desc[i].Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||desc[i].DepthOrArraySize!=1||desc[i].MipLevels!=1||desc[i].SampleDesc.Count!=1||
     !matchesNativeEyeOutputSize(desc[i].Width,desc[i].Height)||(desc[i].Format!=DXGI_FORMAT_R11G11B10_FLOAT&&desc[i].Format!=DXGI_FORMAT_R16G16B16A16_FLOAT)||
     !nativeTrackedState(wrapper,resource[i],states[i])){reject(5);return;}
  if(i&&states[i]!=D3D12_RESOURCE_STATE_UNORDERED_ACCESS){reject(6);return;}
 }
 if(!(states[0]&D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)||desc[1].Format!=DXGI_FORMAT_R16G16B16A16_FLOAT){reject(7);return;}
 auto* commands=reinterpret_cast<ID3D12GraphicsCommandList*>(list);ComPtr<ID3D12Device> device;
 if(FAILED(commands->GetDevice(IID_PPV_ARGS(&device))))return;
 static auto* pass=new SpatialTaaPass;auto* pipeline=pass->pipeline(device.Get(),reinterpret_cast<ID3D12RootSignature*>(root));if(!pipeline)return;
 commands->SetPipelineState(pipeline);
 commands->Dispatch(UINT((desc[0].Width+7)/8),(desc[0].Height+7)/8,1);
 {auto& s=state();std::lock_guard lock(s.mutex);if(s.active&&s.params==params&&s.eye<2)s.samples[s.eye].nativeSpatialResolved=true;}
 // Verified native BindComputePipeline unconditionally restores the PSO from
 // this context. Root signature/tables/heaps/constants were never changed.
 reinterpret_cast<void(*)(uintptr_t)>(base+thief::gameRva(0x15b1880,0x169d150))(ctx.rsi);
 ctx.rip=afterTaaDispatch;
 static std::atomic<unsigned> dispatches{};auto n=++dispatches;
 if(n<=2||n%1200==0)logf("spatial TAA fast dispatch count=%u size=%llux%u format=%u; current image + both native outputs, original PSO restored",n,desc[0].Width,desc[0].Height,desc[0].Format);
}
void captureSpatialFrameGeneration(uintptr_t params,uintptr_t list,uintptr_t wrapper,uintptr_t stack){
 auto& s=state();std::lock_guard lock(s.mutex);
 if(!s.active||s.eye>1||params!=s.params)return;
 const bool framegen=thief::frameGenerationCaptureEnabled();
 if(!framegen&&!s.ammo[s.eye].valid&&!s.ammo[s.eye].scopeValid&&!s.laser[s.eye].valid&&!s.shot[s.eye].valid&&!s.npcLasers.count)return;
 auto& c=s.samples[s.eye];
 if(!c.recorded||c.dlss||c.fsr||c.frameGeneration||c.list.Get()!=reinterpret_cast<ID3D12GraphicsCommandList*>(list))return;
 // DoTemporalAACompute: +c8 is the actual main depth selected via
 // FrameParams+a394; +e0 is t4, its current-to-previous UV motion buffer.
 // Native shader 0xaa adds motion.xy directly to current UV (DXIL %392/393).
 // This uses that frame's actual inputs, not DLSS-only global tag211.
 uintptr_t depthSurface{},motionSurface{},depth{},motion{};
 if(!thief::readField(stack+0xc8,depthSurface)||!thief::readField(depthSurface+8,depth)||
    !thief::readField(stack+0xe0,motionSurface)||!thief::readField(motionSurface+8,motion)||
    !ownedByD3D12(depth)||!ownedByD3D12(motion))return;
 D3D12_RESOURCE_STATES ds{},ms{};
 if(!nativeTrackedState(wrapper,depth,ds)||!nativeTrackedState(wrapper,motion,ms)||
    !(ds&(D3D12_RESOURCE_STATE_DEPTH_READ|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE))||
    !(ms&D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE))return;
 const auto color=c.source->GetDesc();float jitter[2]{};memcpy(jitter,c.camera.data()+0x3d0,8);
 if(!std::isfinite(jitter[0])||!std::isfinite(jitter[1]))return;
 c.frameGeneration=thief::captureFrameGenerationInput(c.list.Get(),reinterpret_cast<ID3D12Resource*>(depth),reinterpret_cast<ID3D12Resource*>(motion),c.camera,
  UINT(color.Width),color.Height,jitter[0]*float(color.Width)*.5f,jitter[1]*float(color.Height)*-.5f,float(color.Width),float(color.Height),0x63,ds,ms,!framegen);
 static std::atomic<unsigned> reports{};
 if(reports.fetch_add(1)<4){auto d=reinterpret_cast<ID3D12Resource*>(depth)->GetDesc(),m=reinterpret_cast<ID3D12Resource*>(motion)->GetDesc();
  logf("FG native non-DLSS inputs eye=%u frame=%llu captured=%d depth=%llux%u/%u state=%u motion=%llux%u/%u state=%u color=%llux%u; UV backward motion, native depth, same eye list",s.eye,s.frame,bool(c.frameGeneration),d.Width,d.Height,d.Format,ds,m.Width,m.Height,m.Format,ms,color.Width,color.Height);
 }
}
void copy(safetyhook::Context& ctx){
 uintptr_t params{},selected{},resource{},transitioned{},wrapper{},list{};uint32_t after{};
 if(!thief::readField(ctx.rsp+0x98,params)||!thief::readField(ctx.rsp+0xb0,selected)||!thief::readField(selected+8,resource)||
    !thief::readField(ctx.rsp+0x200,transitioned)||!thief::readField(ctx.rsp+0x210,after)||resource!=transitioned||after!=8)return;
 if(!thief::readField(ctx.rsi+0x120,wrapper)||!thief::readField(wrapper+8,list))return;
 // DLSS can run additional temporal helpers. Only its resolved output may
 // consume the stereo capture slot, even if a helper is full resolution.
 if(nativeUpscalerSelected(params))return;
 if(storeTemporalHistory(params,list,resource,wrapper)){
  copyColor(params,list,resource,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,false);
  captureSpatialFrameGeneration(params,list,wrapper,ctx.rsp);
  return;
 }
 if(spatialSource.params==params)spatialResolve(params,list,resource,wrapper);
 copyColor(params,list,resource,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,false);
 captureSpatialFrameGeneration(params,list,wrapper,ctx.rsp);
}
}
bool nativePerEyeTaaEnabled(){
 static const bool requested=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_LEGACY_SPATIAL_EYES",flag,2);return flag[0]!=L'1';}();
 return requested&&taaInstalled.load();
}
bool nativeEyeTemporalSample(uintptr_t params,NativeTemporalSample& out){
 thief::NativeEyeReadSample sample{};
 if(!validatedEyeSample(params,sample,false))return false;
 out={sample.frame,sample.epoch,sample.eye,sample.previousViewValid,sample.cinema,sample.baseline,sample.nativeHandFocus};return true;
}
bool captureNativeUpscaledColor(uintptr_t params,ID3D12GraphicsCommandList* list,ID3D12Resource* output,uintptr_t history,bool reset,unsigned inputWidth,unsigned inputHeight,ID3D12Resource* depth,ID3D12Resource* motion,float jitterX,float jitterY,float mvX,float mvY,unsigned flags,bool fsr){
 if(!history)return false;
 NativeTemporalSample sample{};if(!nativeEyeTemporalSample(params,sample))return false;
 copyColor(params,reinterpret_cast<uintptr_t>(list),reinterpret_cast<uintptr_t>(output),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,false,false,false,0,false,!fsr,fsr);
 auto& s=state();std::lock_guard lock(s.mutex);auto& c=s.samples[sample.eye];
 if(!s.active||s.frame!=sample.frame||s.params!=params||s.eye!=sample.eye||!c.recorded||c.source.Get()!=output||c.list.Get()!=list)return false;
 c.historyIdentity=history;c.historyReset=reset;c.dlss=!fsr;c.fsr=fsr;c.inputWidth=inputWidth;c.inputHeight=inputHeight;
 const bool framegen=thief::frameGenerationCaptureEnabled();
 if(framegen||s.ammo[sample.eye].valid||s.ammo[sample.eye].scopeValid||s.laser[sample.eye].valid||s.shot[sample.eye].valid||s.npcLasers.count)c.frameGeneration=thief::captureFrameGenerationInput(list,depth,motion,c.camera,inputWidth,inputHeight,jitterX,jitterY,mvX,mvY,flags,
  D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
  D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,!framegen);
 return true;
}
void pollSpatialTaaFast(){
 if(!fastSpatialTaaAllowed)return;static bool down{};const bool now=debugHotkeyDown(VK_F2);
 if(now&&!down&&diagnosticGameFocused()){fastSpatialTaa=!fastSpatialTaa.load();logf("spatial TAA fast enabled=%d; F2 comparison, VR source/resolution unchanged",fastSpatialTaa.load());}down=now;
}
void observeNativeColorBarriers(ID3D12GraphicsCommandList* list,UINT count,const D3D12_RESOURCE_BARRIER* barriers){
 // Track the source only on the thread recording this native TAA call.
 if(spatialSource.resource)for(UINT i=0;i<count;++i){auto& b=barriers[i];
  if(b.Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION&&reinterpret_cast<uintptr_t>(b.Transition.pResource)==spatialSource.resource){
   spatialSource.known=b.Flags!=D3D12_RESOURCE_BARRIER_FLAG_BEGIN_ONLY&&(b.Transition.Subresource==0||b.Transition.Subresource==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES);spatialSource.state=b.Transition.StateAfter;
  }
  if(b.Type==D3D12_RESOURCE_BARRIER_TYPE_ALIASING&&(!b.Aliasing.pResourceAfter||reinterpret_cast<uintptr_t>(b.Aliasing.pResourceAfter)==spatialSource.resource||reinterpret_cast<uintptr_t>(b.Aliasing.pResourceBefore)==spatialSource.resource))spatialSource.known=false;
 }
 // The global late-color map serves optional diagnostic readbacks only.
 // Do not serialize all game recording threads through it during normal VR.
 if(!diagnostics())return;
 auto resource=reinterpret_cast<ID3D12Resource*>(watchedColor.load());if(!resource)return;
 bool producerFinished=false;
 D3D12_RESOURCE_STATES finalState{};bool known=false;
 {
  std::lock_guard lock(barrierMutex);
  for(UINT i=0;i<count;++i){auto& b=barriers[i];
   if(b.Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION&&b.Transition.pResource==resource){
    if(diagnostics()&&watchedFrame.load()==diagnosticFrame.load()&&barrierRecords.fetch_add(1)<64)
     logf("diagnostic color barrier frame=%llu eye=%u list=%p resource=%p before=%u after=%u flags=%u",watchedFrame.load(),watchedEye.load(),list,resource,b.Transition.StateBefore,b.Transition.StateAfter,b.Flags);
    if(b.Flags==D3D12_RESOURCE_BARRIER_FLAG_BEGIN_ONLY||(b.Transition.Subresource!=0&&b.Transition.Subresource!=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES)){colorStates.erase(list);producerFinished=false;continue;}
    if(colorStates.size()<64||colorStates.contains(list))colorStates[list]=b.Transition.StateAfter;
    if(b.Transition.StateBefore==D3D12_RESOURCE_STATE_UNORDERED_ACCESS&&b.Transition.StateAfter==D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)
     producerFinished=true;
   }else if(b.Type==D3D12_RESOURCE_BARRIER_TYPE_ALIASING&&(!b.Aliasing.pResourceAfter||b.Aliasing.pResourceAfter==resource||b.Aliasing.pResourceBefore==resource)){
    colorStates.clear();producerFinished=false;
   }
  }
  auto it=colorStates.find(list);if(it!=colorStates.end()){known=true;finalState=it->second;}
 }
 // The wrapper has already executed the entire native barrier batch. Copy only
 // after the observed UAV producer, using the final state of that batch.
 // Our COPY_SOURCE transitions never match this producer condition. Do not hold
 // barrierMutex while recording copies (their barriers re-enter this observer).
 if(!diagnostics()||!producerFinished||!known||finalState!=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)return;
 uintptr_t params{};
 {auto& s=state();std::unique_lock lock(s.mutex,std::try_to_lock);
  if(!lock||!s.active||s.frame!=s.snapshotFrame||s.frame!=watchedFrame.load()||s.eye!=watchedEye.load())return;
  params=s.params;
 }
 copyColor(params,reinterpret_cast<uintptr_t>(list),reinterpret_cast<uintptr_t>(resource),finalState,true,true);
}
void observeNativeColorDispatch(ID3D12GraphicsCommandList* list,UINT x,UINT y,UINT z){
 if(!diagnostics()||watchedFrame.load()!=diagnosticFrame.load())return;
 {std::lock_guard lock(barrierMutex);auto it=colorStates.find(list);
  if(it==colorStates.end()||it->second!=D3D12_RESOURCE_STATE_UNORDERED_ACCESS)return;}
 static std::atomic<unsigned> count{};if(count.fetch_add(1)>=12)return;
 void* stack[12]{};USHORT depth=CaptureStackBackTrace(1,12,stack,nullptr);
 auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 logf("diagnostic producer dispatch frame=%llu eye=%u list=%p groups=(%u,%u,%u) resource=%p",watchedFrame.load(),watchedEye.load(),list,x,y,z,(void*)watchedColor.load());
 for(USHORT i=0;i<depth;++i){auto address=reinterpret_cast<uintptr_t>(stack[i]);
  if(address>=base&&address<base+0x8000000)logf("diagnostic producer caller depth=%u rva=%llx",i,address-base);}
}
void captureNativePostColor(uintptr_t,uintptr_t){
 // The former 0x192c235 point precedes the actual tag-82 GPU producer.
 // Post readbacks now originate from its observed UAV -> SRV barrier above.
}
namespace {
uintptr_t afterGradingCall{};
void checkGradingInputs(safetyhook::Context& ctx){
 const auto original7 = ctx.r8;
 const auto original8 = ctx.r9;
 const auto result = thief::resolveGradingInputs(ctx.r12, ctx.r8, ctx.r9, thief::readField<uintptr_t>);
 if(result == thief::GradingInputs::ready)return;
 // At this point RenderPost has prepared the arguments but has not started the
 // pass. Without a backed default, resume at the caller's next render marker.
 if(result == thief::GradingInputs::unavailable)ctx.rip = afterGradingCall;
 static std::atomic<unsigned> reports{};
 const auto n = ++reports;
 if(n <= 4 || n % 600 == 0)
  logf("native grading inputs %s slot7=%p slot8=%p selected7=%p selected8=%p count=%u",
       result == thief::GradingInputs::substituted ? "replaced" : "pass skipped",
       (void*)original7,(void*)original8,(void*)ctx.r8,(void*)ctx.r9,n);
}

void observeNativeBatchEnqueue(safetyhook::Context& ctx){
 static std::atomic<unsigned> observations{};
 auto& s=state();uint64_t frame{};
 {std::unique_lock lock(s.mutex,std::try_to_lock);if(!lock||!s.snapshotFrame)return;frame=s.snapshotFrame;}
 if(observations.fetch_add(1)>=3)return;
 uint64_t count{},nativeFrame{};uintptr_t items{};unsigned char flags{};
 if(!thief::readField(ctx.rcx,flags)||!thief::readField(ctx.rcx+0x10,nativeFrame)||!thief::readField(ctx.rcx+0x18,count)||!thief::readField(ctx.rcx+0x20,items))return;
 logf("native batch enqueue diagnostic capturedFrame=%llu batchFrame=%llu batch=%p items=%llu flags=%u thread=%lu return=%p",frame,nativeFrame,(void*)ctx.rcx,count,flags,GetCurrentThreadId(),*(void**)ctx.rsp);
 void* stack[16]{};auto depth=CaptureStackBackTrace(1,16,stack,nullptr);auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 for(USHORT i=0;i<depth;++i){auto address=reinterpret_cast<uintptr_t>(stack[i]);if(address>=base&&address<base+0x8000000)logf("native batch enqueue caller depth=%u rva=%llx",i,address-base);}
 // Bounded native command metadata, not manual D3D12 submission. Entry layout
 // is verified in 18cf5a0: stride50, wrapper0, queue10, type49.
 for(uint64_t i=0;i<count&&i<8;++i){uintptr_t wrapper{},queue{};unsigned char type{};
  if(thief::readField(items+i*0x50,wrapper)&&thief::readField(items+i*0x50+0x10,queue)&&thief::readField(items+i*0x50+0x49,type))
   logf("native batch item index=%llu type=%u wrapper=%p queue=%p",i,type,(void*)wrapper,(void*)queue);
 }
}
}
void installNativeColorCapture(){
 wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_CAMERA_PROBE",flag,2);if(flag[0]!=L'1')return;
 auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 // Verify both the native fallback chain and the exact call/continuation.
 constexpr std::array<unsigned char,11> stockLoad{0x49,0x8b,0x04,0x24,0x48,0x8b,0x08,0x48,0x8b,0x41,0x28};
 const std::array<unsigned char,28> gradeCall=thief::lostLegacy()?std::array<unsigned char,28>{0x4c,0x8b,0xcb,0x4c,0x8b,0x84,0x24,0x28,0x01,0x00,0x00,0x48,0x8b,0xd6,0x49,0x8b,0xce,0xe8,0x87,0xdb,0xfe,0xff,0x41,0xb8,0x31,0x00,0x00,0x00}:std::array<unsigned char,28>{
  0x4c,0x8b,0xcb,0x4c,0x8b,0x84,0x24,0x28,0x01,0x00,0x00,0x48,0x8b,0xd6,
  0x49,0x8b,0xce,0xe8,0xd9,0xdb,0xfe,0xff,0x41,0xb8,0x31,0x00,0x00,0x00};
 std::array<unsigned char,stockLoad.size()> actualLoad{};
 std::array<unsigned char,gradeCall.size()> actualCall{};
 if(thief::readField(base+thief::gameRva(0x192c11d,0x1a26c5c),actualLoad) && actualLoad==stockLoad &&
    thief::readField(base+thief::gameRva(0x192c331,0x1a26e63),actualCall) && actualCall==gradeCall){
  afterGradingCall=base+thief::gameRva(0x192c347,0x1a26e79);
  auto* guard=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+thief::gameRva(0x192c33c,0x1a26e6e)),checkGradingInputs));
  logf("native grading input guard installed=%d",bool(*guard));
 }else logf("native grading input guard signature mismatch");
 if(diagnostics()){
  std::array<unsigned char,10> expected{0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10},actual{};
  if(thief::readMemory(base+thief::gameRva(0x155b820,0x1646b70),actual.data(),actual.size())&&actual==expected){
   auto* enqueue=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+thief::gameRva(0x155b820,0x1646b70)),observeNativeBatchEnqueue));
   logf("native batch enqueue observer installed=%d; bounded read-only metadata",bool(*enqueue));
  }
 }
 const std::array<unsigned char,9> signature=thief::lostLegacy()?std::array<unsigned char,9>{0x80,0x3d,0xc4,0x55,0xfc,0x01,0x00,0x74,0x0a}:std::array<unsigned char,9>{0x80,0x3d,0x30,0xdc,0xf3,0x01,0x00,0x74,0x0a};std::array<unsigned char,9> actual{};
 if(!thief::readMemory(base+thief::gameRva(0x15bd602,0x16a8e82),actual.data(),actual.size())||actual!=signature){logf("native color capture refused: temporal post-dispatch signature mismatch");return;}
 auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+thief::gameRva(0x15bd602,0x16a8e82)),copy));
 installed=bool(*hook);logf("native color capture installed=%d rva=%llx",installed.load(),static_cast<unsigned long long>(thief::gameRva(0x15bd602,0x16a8e82)));
 // Install with the production eye capture, independently of diagnostic
 // observers. Verify the input argument/FrameParams stores as well as entry.
 constexpr std::array<unsigned char,19> entry{
  0x40,0x53,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xec,0x80,0x07,0,0};
 constexpr std::array<unsigned char,17> arguments{
  0x45,0x8b,0xf9,0x48,0x8b,0xf2,0x45,0x8b,0xc8,0x48,0x89,0x94,0x24,0x98,0,0,0};
 const auto temporal=base+thief::gameRva(0x15bc390,0x16a7c10);
 std::array<unsigned char,entry.size()> entryBytes{};
 std::array<unsigned char,arguments.size()> args{};
 bool sourceInstalled{};
 if(installed&&thief::readField(temporal,entryBytes)&&entryBytes==entry&&
    thief::readField(temporal+0x3c,args)&&args==arguments){
  spatialSourceHook=new safetyhook::InlineHook(safetyhook::create_inline(reinterpret_cast<void*>(temporal),reinterpret_cast<void*>(renderTemporalColor),safetyhook::InlineHook::StartDisabled));
  sourceInstalled=bool(*spatialSourceHook)&&spatialSourceHook->enable().has_value();
 }
 logf("native pre-TAA eye source installed=%d; per-call input for spatial stereo",sourceInstalled);
 wchar_t early[2]{};GetEnvironmentVariableW(L"THIEF_EARLY_HDR_COLOR",early,2);
 if(installed&&early[0]!=L'1'){
  constexpr std::array<unsigned char,10> gradingSignature{0x48,0x8b,0x8d,0xa0,0x05,0x00,0x00,0x48,0x33,0xcc};std::array<unsigned char,10> gradingActual{};
  if(thief::readMemory(base+thief::gameRva(0x191ec3c,0x1a1971c),gradingActual.data(),gradingActual.size())&&gradingActual==gradingSignature){
   auto* grading=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+thief::gameRva(0x191ec3c,0x1a1971c)),captureGradedColor));
   gradingInstalled=bool(*grading);
   logf("native graded eye capture installed=%d; SDR filmic/exposure/LUT, original eye guides retained",bool(*grading));
  }else logf("native graded eye capture signature mismatch; early HDR fallback retained");
 }
 wchar_t fast[2]{};GetEnvironmentVariableW(L"THIEF_SPATIAL_TAA_FAST",fast,2);
 if(installed&&(fast[0]==L'1'||early[0]!=L'1')){
  constexpr std::array<unsigned char,7> dispatchSignature{0x48,0x8b,0x86,0x20,0x01,0x00,0x00};std::array<unsigned char,7> dispatchActual{};
  constexpr std::array<unsigned char,10> bindSignature{0x48,0x89,0x5c,0x24,0x10,0x57,0x48,0x83,0xec,0x50};std::array<unsigned char,10> bindActual{};
  if(thief::readMemory(base+thief::gameRva(0x15bd5d6,0x16a8e56),dispatchActual.data(),dispatchActual.size())&&dispatchActual==dispatchSignature&&
     thief::readMemory(base+thief::gameRva(0x15b1880,0x169d150),bindActual.data(),bindActual.size())&&bindActual==bindSignature){
   afterTaaDispatch=base+thief::gameRva(0x15bd602,0x16a8e82);
   auto* fastHook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+thief::gameRva(0x15bd5d6,0x16a8e56)),spatialTaaDispatch));
   fastSpatialTaaAllowed=bool(*fastHook);fastSpatialTaa=fastSpatialTaaAllowed;
  }
  logf("spatial TAA fast installed=%d; F2 comparison; full-resolution spatial VR only, native TAA/DLSS/cinema unchanged",fastSpatialTaaAllowed);
 }
 constexpr std::array<unsigned char,11> taaSignature{0x48,0x8b,0x86,0x20,0x01,0x00,0x00,0x48,0x8b,0x48,0x08};std::array<unsigned char,11> taaActual{};
 if(installed&&thief::readMemory(base+thief::gameRva(0x15bd441,0x16a8cc1),taaActual.data(),taaActual.size())&&taaActual==taaSignature){
  auto* taa=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+thief::gameRva(0x15bd441,0x16a8cc1)),bindTemporalHistory));taaInstalled=bool(*taa);
 }
 logf("per-eye TAA descriptor hook installed=%d enabled=%d; isolated accumulation AND stencil, Circle history selection",taaInstalled.load(),nativePerEyeTaaEnabled());
 wchar_t sharedSsr[2]{};GetEnvironmentVariableW(L"THIEF_SHARED_SSR_HISTORY",sharedSsr,2);
 if(installed&&sharedSsr[0]!=L'1'){
  const auto bindSignature=thief::lostLegacy()?std::array<unsigned char,8>{0xe8,0xee,0x32,0xc2,0xff,0x48,0x85,0xc0}:std::array<unsigned char,8>{0xe8,0x4b,0x39,0xc3,0xff,0x48,0x85,0xc0};
  constexpr std::array<unsigned char,11> storeSignature{0x48,0x8b,0x8c,0x24,0xb0,0x10,0x00,0x00,0x48,0x33,0xcc};
  std::array<unsigned char,8> bindActual{};std::array<unsigned char,11> storeActual{};
  if(thief::readField(base+thief::gameRva(0x18ed670,0x19e8e2d),bindActual)&&bindActual==bindSignature&&
     thief::readField(base+thief::gameRva(0x192d5a0,0x1a280c0),storeActual)&&storeActual==storeSignature){
   auto* store=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+thief::gameRva(0x192d5a0,0x1a280c0)),storeSsrHistory));
   auto* bind=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+thief::gameRva(0x18ed670,0x19e8e2d)),bindSsrHistory));
   ssrHistoryInstalled=bool(*store)&&bool(*bind);
  }
 }
 logf("per-eye SSR color history installed=%d; previous color isolated, native reflection shader/depth/motion retained",ssrHistoryInstalled.load());
}
bool beginNativeStereoFrame(thief::StereoRig& rig){
 // Present's poll can precede GPU completion. Checking only its cached
 // `reported` bit here used to insert an ordinary mono render between eye pairs.
 // Recheck at the point of reuse and pace already submitted work, without
 // releasing or overwriting any resources whose fence has not completed.
 pollNativeColorCapture();
 {
  auto& s=state();std::lock_guard lock(s.mutex);
  if(!installed||s.active)return false;
  if(s.deferredFence){
   // A timed-out overlap fence can complete later. F7 re-arms rendering, but
   // the old non-null fence previously made admission fail forever. Retire it
   // only after BOTH native eye submissions (their full-completion tickets)
   // have completed. A pending/removed device keeps every resource retained.
   const auto deferred=s.deferredFence->GetCompletedValue();
   if(!thief::captureFenceReached(deferred,s.deferredValue))return false;
   for(const auto& c:s.samples)if(c.recorded){
    if(!c.submitted||!c.fence)return false;
    const auto complete=c.fence->GetCompletedValue();
    if(!thief::captureFenceReached(complete,c.fenceValues.complete))return false;
   }
   logf("stereo recovery retired delayed eye fence frame=%llu; both native GPU completions confirmed before reuse",s.deferredFrame);
   s.deferredFence.Reset();s.deferredQueue.Reset();s.deferredValue=0;
  }
  for(auto& c:s.samples)if(c.recorded){
   if(!c.submitted)return false; // Never wait for CPU submission under this lock.
   auto value=c.fence->GetCompletedValue();
   if(value==UINT64_MAX)return false;
   if(!thief::captureFenceReached(value,c.fenceValues.complete)){
    DWORD waited{};
    if(!waitNativeCompletion(c.fence.Get(),c.fenceValues.complete,50,waited)){logf("stereo pacing: prior eye GPU wait failed target=%llu wait=%lu; resources retained",c.fenceValues.complete,waited);return false;}
    static uint64_t waits{};if(++waits==1||waits%600==0)logf("stereo pacing: prior eye fence waits=%llu; avoiding mono interleave",waits);
   }
  }
 }
 // Publish the previous pair before resetting capture ownership.
 pollNativeColorCapture();
 // Latch gameplay tracking AFTER retirement, before building either eye.
 // Never relabel an already rendered image or change pose between eyes.
 // Cinema rigs have already been adapted to the authored camera and retain
 // that adapter's pose. Route changes abort instead of mixing generations.
 if(!rig.cinema){
  const auto latest=thief::stereoRig();
  if(!latest.valid||latest.epoch!=rig.epoch||latest.cameraOwner!=rig.cameraOwner||
     latest.generation!=rig.generation||latest.presentation!=rig.presentation||
     GetTickCount64()-latest.locatedAt>=150)return false;
  rig=latest;
 }
 // The native camera adapter already validated the current actor/task. Latch
 // once outside the capture lock: worker hooks neither poll gameplay objects
 // nor disagree between eyes if the action ends during CPU recording.
 const bool nativeHandFocus=!rig.cinema&&thief::firstPersonNativeHandFocus();
 auto& s=state();std::lock_guard lock(s.mutex);
 if(!installed||s.active||s.deferredFence)return false;
 // Do not recycle the CPU camera/constants until BOTH native submissions finish.
 // Completed textures keep COM ownership in the bridge/presenter; never overwritten.
 for(auto& c:s.samples)if(c.recorded&&(!c.reported||!c.submitted||!thief::captureFenceReached(c.fence->GetCompletedValue(),c.fenceValues.complete)))return false;
 for(auto& c:s.graded)if(c.recorded&&(!c.reported||!c.submitted||!thief::captureFenceReached(c.fence->GetCompletedValue(),c.fenceValues.ready)))return false;
 s.npcLasers=thief::lostLegacy()&&!rig.cinema?thief::nativeNpcLasers():thief::NpcLasers{};
 s.samples={};s.graded={};s.used=0;s.stream=true;s.verified=false;s.finished=false;s.published=false;s.pairRig=rig;s.nativeHandFocus=nativeHandFocus;s.laser={};s.shot={};s.ammo={};return true;
}
void finishNativeStereoFrame(bool verified){auto& s=state();std::lock_guard lock(s.mutex);s.verified=verified;s.finished=true;for(auto& c:s.snapshots)if(c.frame==s.frame)c.verified=verified;
 if(!verified)s.capturePolicy.observe({},false);
 for(unsigned eye=0;eye<2;++eye)s.taa[eye].valid=verified&&s.samples[eye].historyIdentity&&s.samples[eye].recorded&&s.taa[eye].frame==s.frame;
 if(verified&&s.taa[0].valid&&s.taa[1].valid)s.taaReset.onRight(s.frame);
 // A failed or partially recorded pair must never become a later eye's history.
 for(unsigned eye=0;eye<2;++eye){auto& h=s.ssr[eye];
  const bool valid=verified&&s.samples[eye].recorded&&h.copied&&h.pending.frame==s.frame&&h.pending.eye==eye;
  if(valid){h.committed=h.pending;h.committed.verified=true;h.read=h.write;h.write=1-h.read;}
  else h.committed.verified=false;
 }
}
void markNativeEyeHistoryReset(uintptr_t params){auto& s=state();std::lock_guard lock(s.mutex);if(s.active&&s.params==params&&s.eye<2)s.samples[s.eye].historyReset=true;}
void beginNativeEyeSample(uintptr_t params,uint64_t frame,uintptr_t camera,unsigned eye,uint64_t rig,bool previousViewValid){
 if(diagnostics()){
  uintptr_t surface{},resource{};auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  thief::readField(base+thief::gameRva(0x64d8440,0x6683a00),surface);thief::readField(surface+8,resource);
  {std::lock_guard lock(barrierMutex);colorStates.clear();watchedColor=resource;watchedFrame=frame;watchedEye=eye;}
  uint64_t unset{};diagnosticFrame.compare_exchange_strong(unset,frame);
 }
 auto& s=state();std::lock_guard lock(s.mutex);s.params=params;s.frame=frame;s.camera=camera;s.eye=eye;s.rig=rig;s.active=installed&&eye<2&&!s.samples[eye].recorded;
 s.previousViewValid=previousViewValid;
 if(s.active){auto& h=s.ssr[eye];h.requestedValid=false;h.copied=false;h.source.Reset();}
 publishEyeReadState(s);
 if(s.active&&s.stream&&!s.baseline)thief::beginLaserSightEye(params,frame,camera,eye);
 else thief::endLaserSightEye();
 if(s.active){s.taa[eye].pending=false;if(s.taaPlannedFrame!=frame){s.taaPlannedFrame=frame;s.taaPairReset=s.taaReset.onLeft(frame);}}
}
namespace {
bool flushNativeEyeContexts(uintptr_t params,uint64_t frame,unsigned eye){
 auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 const std::array<unsigned char,10> signature{0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c,0x24,0x18};std::array<unsigned char,10> actual{};
 if(!thief::readMemory(base+thief::gameRva(0x1521af0,0x160cc50),actual.data(),actual.size())||actual!=signature)return false;
 if(reinterpret_cast<uintptr_t(*)()>(base+thief::gameRva(0x1520fc0,0x160c120))()!=params){logf("native eye flush refused: TLS frame differs");return false;}
 uintptr_t lists[2]{},entries[2]{};LONG counts[2]{};uint64_t used{},currentFrame{};
 if(!thief::readField(params,currentFrame)||currentFrame!=frame||!thief::readField(params+thief::gameRva(0x12c98,0x12d08),used))return false;
 for(unsigned i=0;i<2;++i){
  if(!thief::readField(params+thief::gameRva(0x110f8,0x11158)+i*8,lists[i])||!thief::readField(lists[i],counts[i])||counts[i]<0||counts[i]>1536||!thief::readField(lists[i]+0x10,entries[i]))return false;
  for(LONG j=0;j<counts[i];++j){unsigned char type{};
   if(!thief::readField(entries[i]+j*0x30,type)||type>6||type==4){logf("native eye flush refused: presentation/unknown command type=%u",type);return false;}
  }
 }
 if(lists[0]==lists[1]||used+counts[0]+counts[1]>1536){logf("native eye flush refused: submission capacity used=%llu counts=%ld,%ld",used,counts[0],counts[1]);return false;}
 // MainDrawCore has joined its recording jobs. Use native batch construction
 // and queue/dependency handling, never ExecuteCommandLists on captured lists.
 reinterpret_cast<void(*)(uintptr_t)>(base+thief::gameRva(0x1521af0,0x160cc50))(params);
 // Native 18c5519 already atomically clears each consumed source count.
 // Keep ownership entirely native; verify its result instead of clearing again.
 bool consumed=true;LONG remaining[2]{};
 for(unsigned i=0;i<2;++i)if(!thief::readField(lists[i],remaining[i])||remaining[i]!=0)consumed=false;
 if(!consumed)logf("native eye flush has remaining contexts=%ld,%ld; refusing replay",remaining[0],remaining[1]);
 static std::atomic<unsigned> reports{};
 if(!consumed||reports.fetch_add(1)<2)logf("native eye contexts flushed frame=%llu eye=%u counts=%ld,%ld usedBefore=%llu consumed=%d",frame,eye,counts[0],counts[1],used,consumed);
 return consumed;
}
}
namespace {
bool waitNativeCompletion(ID3D12Fence* fence,uint64_t target,uint64_t timeout,DWORD& waited){
 uint64_t value=fence->GetCompletedValue();waited=WAIT_OBJECT_0;
 if(thief::captureFenceReached(value,target))return true;
 if(!target||value==UINT64_MAX)return false;
 // Retain the event: a timed-out GPU may still signal it after failure.
 static thread_local HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
 if(!event)return false;ResetEvent(event);
 if(FAILED(fence->SetEventOnCompletion(target,event))){waited=WAIT_FAILED;return false;}
 const auto started=GetTickCount64();
 while(!thief::captureFenceReached(value,target)&&value!=UINT64_MAX){
  const auto elapsed=GetTickCount64()-started;
  if(elapsed>=timeout){waited=WAIT_TIMEOUT;break;}
  waited=WaitForSingleObject(event,DWORD(timeout-elapsed));
  value=fence->GetCompletedValue();
  if(waited!=WAIT_OBJECT_0)break;
  // An older timed-out registration may signal this retained event. Only the
  // current ticket proves completion; keep waiting within the same deadline.
 }
 return thief::captureFenceReached(value,target);
}
}
bool finishDeferredNativeEyeGpu(){
 ComPtr<ID3D12Fence> fence;uint64_t frame{},target{};unsigned eye{};
 {auto& s=state();std::lock_guard lock(s.mutex);if(!s.deferredFence)return true;fence=s.deferredFence;frame=s.deferredFrame;eye=s.deferredEye;target=s.deferredValue;}
 DWORD waited{};const auto start=thief::performanceTick();
 bool valid=waitNativeCompletion(fence.Get(),target,gpuDiagnosticCapturing()?10000:250,waited);
 if(valid){
  collectNativeGpuTiming(frame,eye);
  auto& s=state();std::lock_guard lock(s.mutex);
  if(s.deferredFence.Get()!=fence.Get()||s.deferredFrame!=frame||s.deferredValue!=target)return false;
  s.deferredFence.Reset();s.deferredQueue.Reset();s.deferredValue=0;
 }
 static unsigned reports{};if(!valid||reports++<3)logf("overlap first eye retired frame=%llu eye=%u valid=%d waitedMs=%.3f; before pair publication/next native frame",frame,eye,valid,thief::performanceMs(thief::performanceTick()-start));
 return valid;
}
void orderDeferredNativeEyeSubmission(ID3D12CommandQueue* queue){
 ComPtr<ID3D12Fence> pending;uint64_t target{};
 {auto& s=state();std::lock_guard lock(s.mutex);
  if(s.active&&s.deferredFence&&s.frame==s.deferredFrame&&s.eye!=s.deferredEye&&queue!=s.deferredQueue.Get()){pending=s.deferredFence;target=s.deferredValue;}
 }
 if(!pending)return; // Same queue already orders all left commands before right.
 auto hr=queue->Wait(pending.Get(),target); // Cross-queue dependency, no CPU wait.
 if(FAILED(hr)){logf("overlap cross-queue wait failed hr=%08lx; draining first eye on CPU",hr);finishDeferredNativeEyeGpu();}
}
bool completeNativeEyeGpu(bool deferGpuWait,bool* missingColor,bool* delayedSubmission,ID3D12CommandQueue** retiredQueue){
 if(retiredQueue)*retiredQueue=nullptr;
 // Always flush and signal AFTER the whole native recording, not just the
 // early color copy. Experimental overlap postpones the first CPU wait until
 // the second eye is recorded; both fences retire before publishing the pair.
 ComPtr<ID3D12Fence> fence;ComPtr<ID3D12CommandQueue> queue;uint64_t frame{},target{};unsigned eye{};
 uintptr_t params{};if(missingColor)*missingColor=false;if(delayedSubmission)*delayedSubmission=false;
 {auto& s=state();std::lock_guard lock(s.mutex);if(!s.active||s.eye>1||!s.samples[s.eye].recorded){if(missingColor)*missingColor=s.active&&s.eye<2&&!s.samples[s.eye].recorded;logf("eye completion unavailable active=%d eye=%u recorded=%d frame=%llu",s.active,s.eye,s.eye<2?s.samples[s.eye].recorded:false,s.frame);return false;}params=s.params;frame=s.frame;eye=s.eye;}
 const auto flushStart=thief::performanceTick();
 if(!flushNativeEyeContexts(params,frame,eye))return false;
 const auto flushEnd=thief::performanceTick();
 // Capturing serialises resource data. Keep a bounded wait, allowing its extra
 // overhead only during an explicitly requested RenderDoc recording.
 const uint64_t waitLimit=gpuDiagnosticCapturing()?10000:250;
 {
  auto& s=state();std::unique_lock lock(s.mutex);
  if(!s.active||s.eye!=eye||s.frame!=frame)return false;
  auto& capture=s.samples[eye];
  capture.completion.flushed=true;
  capture.completion.trySignal(capture.submitted&&capture.queue,[&]{
   return capture.queue->Signal(capture.fence.Get(),capture.fenceValues.complete);
  });
  // Predicate under the same mutex as the queue callback prevents missed
  // notifications. wait_for releases it so the native submit worker can run.
  auto available=[&]{return !s.active||s.eye!=eye||s.frame!=frame||capture.completion.signaled||FAILED(capture.completion.result);};
  if(!submittedEye.wait_for(lock,std::chrono::milliseconds(waitLimit),available)){
   if(delayedSubmission)*delayedSubmission=true;
   logf("eye GPU submission timeout frame=%llu eye=%u thread=%lu; native recording returned before queue submission",frame,eye,GetCurrentThreadId());return false;
  }
  if(!s.active||s.eye!=eye||s.frame!=frame||!s.samples[eye].recorded)return false;
  if(FAILED(capture.completion.result)){logf("eye GPU completion signal failed hr=%08lx",capture.completion.result);return false;}
  fence=s.samples[eye].fence;queue=s.samples[eye].queue;target=s.samples[eye].fenceValues.complete;
 }
 auto waitStart=thief::performanceTick();
 DWORD waited=WAIT_OBJECT_0;
 bool valid=true;
 if(deferGpuWait){
  auto& s=state();std::lock_guard lock(s.mutex);if(s.deferredFence)return false;
  s.deferredFence=fence;s.deferredQueue=queue;s.deferredFrame=frame;s.deferredEye=eye;s.deferredValue=target;
  static unsigned reports{};if(reports++<3)logf("overlap first eye queued frame=%llu eye=%u completed=%llu; CPU records next eye before full GPU wait",frame,eye,fence->GetCompletedValue());
 }else{
  valid=waitNativeCompletion(fence.Get(),target,waitLimit,waited);
  const bool firstComplete=finishDeferredNativeEyeGpu();valid=valid&&firstComplete;
  if(valid){
   if(retiredQueue)queue.CopyTo(retiredQueue);
   collectNativeGpuTiming(frame,eye);
  }
 }
 auto waitEnd=thief::performanceTick();
 struct Timing {int64_t since{};unsigned n{};double flush{},submission{},wait{};};static Timing timing;static std::mutex timingMutex;std::lock_guard timingLock(timingMutex);
 if(!timing.since)timing.since=flushStart;
 ++timing.n;timing.flush+=thief::performanceMs(flushEnd-flushStart);timing.submission+=thief::performanceMs(waitStart-flushEnd);timing.wait+=thief::performanceMs(waitEnd-waitStart);
 if(thief::performanceMs(waitEnd-timing.since)>=1000){
  auto& out=thief::renderPerformanceState();std::lock_guard guard(out.mutex);out.value.submission=2*timing.submission/timing.n;out.value.gpuWait=2*timing.wait/timing.n;
  timing={};
 }
 static std::atomic<unsigned> reports{};
 if(!valid||reports.fetch_add(1)<2)logf("eye GPU completion frame=%llu eye=%u completed=%llu valid=%d deferred=%d elapsedMs=%.3f wait=%lu",frame,eye,fence->GetCompletedValue(),valid,deferGpuWait,thief::performanceMs(waitEnd-waitStart),waited);
 return valid;
}
bool nativeStereoRecoveryReady(){
 // A Present fence alone proves nothing about a capture still waiting for its
 // native submit worker (possibly on another queue). Require every retained
 // capture's own ticket before rearming, without clearing or reusing it here.
 auto& s=state();std::lock_guard lock(s.mutex);
 if(s.active||!s.finished)return false;
 for(const auto& c:s.samples)if(!thief::captureRecoveryReady(c.recorded,c.submitted&&c.fence,true,c.completion,c.fence?c.fence->GetCompletedValue():0,c.fenceValues))return false;
 for(const auto& c:s.graded)if(!thief::captureRecoveryReady(c.recorded,c.submitted&&c.fence,false,c.completion,c.fence?c.fence->GetCompletedValue():0,c.fenceValues))return false;
 if(s.deferredFence&&!thief::captureFenceReached(s.deferredFence->GetCompletedValue(),s.deferredValue))return false;
 return true;
}
void setNativeBaselineCapture(bool enabled){
 auto& s=state();std::lock_guard lock(s.mutex);s.baseline=enabled;
 publishEyeReadState(s);
 if(!enabled){s.snapshotFrame=0;diagnosticFrame=0;barrierRecords=0;}
}
bool endNativeEyeSample(){auto& s=state();std::lock_guard lock(s.mutex);s.active=false;publishEyeReadState(s);thief::endLaserSightEye();return s.eye<2&&s.samples[s.eye].recorded;}
bool nativeEyeProfilingTag(uint64_t& frame,unsigned& eye){thief::NativeEyeReadSample sample{};if(!eyeReadState.read(sample))return false;frame=sample.frame;eye=sample.eye;return sample.active&&sample.eye<2&&sample.stream;}
bool nativeEyeSampleActive(uintptr_t params){
 thief::NativeEyeReadSample sample{};return validatedEyeSample(params,sample,true);
}
void nativeColorListsSubmitted(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList* const* lists){
 thief::ShadowMapAudit::submitted(queue,count,lists);
 thief::LightingSurfaceAudit::submitted(queue,count,lists);
 if(!installed)return;auto& s=state();std::lock_guard lock(s.mutex);
 Capture* captures[]{&s.samples[0],&s.samples[1],&s.graded[0],&s.graded[1],&s.snapshots[0],&s.snapshots[1],&s.snapshots[2],&s.snapshots[3],&s.snapshots[4],&s.snapshots[5]};
 for(auto* ptr:captures){auto& c=*ptr;if(!c.recorded||c.submitted)continue;
  for(UINT i=0;i<count;++i)if(lists[i]==c.list.Get()){
   if(diagnostics()){
    static std::atomic<unsigned> traced{};
    if(traced.fetch_add(1)<2){
     logf("diagnostic native submission frame=%llu eye=%u thread=%lu list=%p",c.frame,c.eye,GetCurrentThreadId(),c.list.Get());
     void* stack[12]{};auto depth=CaptureStackBackTrace(1,12,stack,nullptr);auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
     for(USHORT j=0;j<depth;++j){auto address=reinterpret_cast<uintptr_t>(stack[j]);if(address>=base&&address<base+0x8000000)logf("diagnostic submission caller depth=%u rva=%llx",j,address-base);}
    }
   }
   auto hr=queue->Signal(c.fence.Get(),c.fenceValues.ready);c.submitted=SUCCEEDED(hr);if(c.submitted)c.queue=queue;
   // Also handles a late submission after completeNativeEyeGpu timed out.
   // Only early native-eye captures request full completion; graded/readback
   // captures retain their separate ready-only lifetime.
   if(ptr==&s.samples[0]||ptr==&s.samples[1])
    c.completion.trySignal(c.submitted,[&]{return queue->Signal(c.fence.Get(),c.fenceValues.complete);});
   if(c.submitted)submittedEye.notify_all();
   if(!s.stream||FAILED(hr))logf("native color copy submitted list=%p queue=%p signal=%08lx",c.list.Get(),queue,hr);break;
  }
 }
}
void pollNativeColorCapture(){
 thief::ShadowMapAudit::poll();
 thief::LightingSurfaceAudit::poll();
 thief::WindowLightAudit::poll();
 if(!installed)return;auto& s=state();std::lock_guard lock(s.mutex);
 static uint64_t lastReport{};auto now=GetTickCount64();
 if(now-lastReport>=10000&&s.active){lastReport=now;logf("native color capture visits=%llu gameplayVisits=%llu recordedOrFailed=%u",visits.load(),gameplayVisits.load(),s.used);}
 Capture* captures[]{&s.samples[0],&s.samples[1],&s.graded[0],&s.graded[1],&s.snapshots[0],&s.snapshots[1],&s.snapshots[2],&s.snapshots[3],&s.snapshots[4],&s.snapshots[5]};
 for(auto* ptr:captures){auto& c=*ptr;if(!(c.submitted&&!c.reported))continue;auto value=c.fence->GetCompletedValue();if(value!=UINT64_MAX&&!thief::captureFenceReached(value,c.fenceValues.ready))continue;
  if(c.diagnostic&&c.frame==s.frame&&!s.finished)continue;
  c.reported=true;
  if(!s.stream)logf("native color copy GPU completed=%d private=%p; source restored to UAV state",value!=UINT64_MAX,c.color.Get());
  if(value==UINT64_MAX)continue;
  if(!c.readback)continue;
  void* pixels{};D3D12_RANGE range{0,static_cast<SIZE_T>(c.readbackBytes)};
  if(FAILED(c.readback->Map(0,&range,&pixels)))continue;
  wchar_t path[32768]{};auto length=GetEnvironmentVariableW(L"THIEF_LOG",path,32768);
  if(length&&length<32768){
   for(unsigned index=0;index<c.depths.size();++index){auto& d=c.depths[index];if(!d.readback)continue;
    void* depthPixels{};D3D12_RANGE depthRange{0,static_cast<SIZE_T>(d.bytes)};
    if(FAILED(d.readback->Map(0,&depthRange,&depthPixels)))continue;
    auto depthName=std::wstring(path)+L".depth-"+std::to_wstring(c.eye)+L"-"+std::to_wstring(index)+L".raw";
    HANDLE df=CreateFileW(depthName.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(df!=INVALID_HANDLE_VALUE){const uint32_t header[]{0x31444854,d.footprint.Footprint.Width,d.footprint.Footprint.Height,d.footprint.Footprint.RowPitch,static_cast<uint32_t>(d.footprint.Footprint.Format)};DWORD written{};
     bool ok=WriteFile(df,header,sizeof(header),&written,nullptr)&&written==sizeof(header);
     ok=ok&&WriteFile(df,depthPixels,static_cast<DWORD>(d.bytes),&written,nullptr)&&written==d.bytes;CloseHandle(df);
     FILE* meta{};_wfopen_s(&meta,(depthName+L".json").c_str(),L"w");
     if(meta){fprintf(meta,"{\"eye\":%u,\"frame\":%llu,\"rig\":%llu,\"tag\":%d,\"sourceFormat\":%u,\"state\":%u,\"source\":\"%p\",\"fenceCompleted\":%llu,\"verified\":%s,\"writeSucceeded\":%s}\n",c.eye,c.frame,c.rig,d.tag,d.format,d.state,d.source.Get(),value,c.verified?"true":"false",ok?"true":"false");fclose(meta);}
     logf("depth diagnostic saved=%d eye=%u slot=%u frame=%llu",ok,c.eye,index,c.frame);
    }
    D3D12_RANGE none{};d.readback->Unmap(0,&none);
   }
   auto fileName=std::wstring(path)+(c.baseline?(c.tonemapped?L".diag-baseline-post-":L".diag-baseline-taa-"):c.diagnostic?(c.tonemapped?L".diag-post-":L".diag-taa-"):L".color-")+std::to_wstring(c.eye)+L".raw";
   HANDLE file=CreateFileW(fileName.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
   if(file!=INVALID_HANDLE_VALUE){
    const uint32_t header[]{0x31434854,c.footprint.Footprint.Width,c.footprint.Footprint.Height,c.footprint.Footprint.RowPitch,static_cast<uint32_t>(c.footprint.Footprint.Format)};DWORD written{};
    bool ok=WriteFile(file,header,sizeof(header),&written,nullptr)&&written==sizeof(header);
    ok=ok&&WriteFile(file,pixels,static_cast<DWORD>(c.readbackBytes),&written,nullptr)&&written==c.readbackBytes;
    CloseHandle(file);logf("native color readback saved=%d eye=%u stage=%s diagnostic=%d frame=%llu bytes=%llu",ok,c.eye,c.tonemapped?"post":"taa",c.diagnostic,c.frame,c.readbackBytes);
   auto cameraName=fileName+L".camera.bin";
   HANDLE cameraFile=CreateFileW(cameraName.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
   if(cameraFile!=INVALID_HANDLE_VALUE){WriteFile(cameraFile,c.camera.data(),static_cast<DWORD>(c.camera.size()),&written,nullptr);CloseHandle(cameraFile);}
   if(c.diagnostic){
    auto constantsName=fileName+L".constants.bin";HANDLE cf=CreateFileW(constantsName.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(cf!=INVALID_HANDLE_VALUE){WriteFile(cf,c.constants.data(),static_cast<DWORD>(c.constants.size()),&written,nullptr);CloseHandle(cf);}
    FILE* meta{};auto name=fileName+L".json";_wfopen_s(&meta,name.c_str(),L"w");
    if(meta){fprintf(meta,"{\"frame\":%llu,\"rig\":%llu,\"eye\":%u,\"stage\":\"%s\",\"width\":%u,\"height\":%u,\"format\":%u,\"restoredState\":%u,\"source\":\"%p\",\"privateColor\":\"%p\",\"commandList\":\"%p\",\"fenceCompleted\":%llu,\"verified\":%s,\"historyReset\":%s,\"writeSucceeded\":%s}\n",c.frame,c.rig,c.eye,c.tonemapped?"post":"taa",c.footprint.Footprint.Width,c.footprint.Footprint.Height,c.footprint.Footprint.Format,c.restoredState,c.source.Get(),c.color.Get(),c.list.Get(),value,c.verified?"true":"false",c.historyReset?"true":"false",ok?"true":"false");fclose(meta);}
   }
   }
  }
  D3D12_RANGE none{};c.readback->Unmap(0,&none);
 }
 if(s.stream&&s.finished&&!s.published&&s.samples[0].reported&&s.samples[1].reported&&
    (!s.graded[0].recorded||s.graded[0].reported)&&(!s.graded[1].recorded||s.graded[1].reported)){
  const auto readyColor=[](const Capture& c){return c.recorded&&c.submitted&&c.reported&&c.color&&c.fence&&thief::captureFenceReached(c.fence->GetCompletedValue(),c.fenceValues.ready);};
  const auto source=thief::choosePairColor(readyColor(s.samples[0]),readyColor(s.samples[1]),readyColor(s.graded[0]),readyColor(s.graded[1]));
  const bool graded=source==thief::PairColorSource::graded;
  s.published=true;bool accepted=s.verified&&s.samples[0].fsr==s.samples[1].fsr&&s.samples[0].dlss==s.samples[1].dlss&&s.samples[0].inputWidth==s.samples[1].inputWidth&&s.samples[0].inputHeight==s.samples[1].inputHeight&&source!=thief::PairColorSource::unavailable&&((s.samples[0].historyReset&&s.samples[1].historyReset)||(s.samples[0].beforeTemporal&&s.samples[1].beforeTemporal)||(s.samples[0].historyIdentity&&s.samples[1].historyIdentity&&s.samples[0].historyIdentity!=s.samples[1].historyIdentity));
  if(source==thief::PairColorSource::unavailable&&(s.samples[0].metadataOnly||s.samples[1].metadataOnly)){
   ++captureStats.missing;
   logf("graded capture missing frame=%llu metadataOnly=%d,%d gradedRecorded=%d,%d; pair withheld, early copies restored next pair, native GPU retirement unchanged",s.frame,s.samples[0].metadataOnly,s.samples[1].metadataOnly,s.graded[0].recorded,s.graded[1].recorded);
  }
  if(accepted&&thief::lostLegacy()&&!s.pairRig.cinema){
   thief::shareStereoLaserContact(s.laser[0],s.laser[1]);
   // The simulation can be tens of milliseconds ahead of the first image
   // containing a shot. Both eyes and Frame Generation inherit one timeline.
   static thief::ShotPresentationClock clock;
   for(auto& shot:s.shot)clock.stamp(shot,s.pairRig.locatedAt);
  }
  if(accepted)for(unsigned i=0;i<2;++i){auto& c=s.samples[i];auto& output=graded?s.graded[i]:c;thief::StereoEye eye;
   circlevr::Mat4 laserView;memcpy(laserView.m.data(),c.camera.data()+0x40,64);
   const auto& lp=s.pairRig.views[i].pose;
   const auto laser=thief::laserSightToLocal(s.laser[i],laserView.m.data(),{{lp.orientation.x,lp.orientation.y,lp.orientation.z,lp.orientation.w},{lp.position.x,lp.position.y,lp.position.z}},thief::alphaSettings().scale);
   eye.ammo=s.ammo[i];eye.depthPose=lp;
   if(eye.ammo.valid||eye.ammo.scopeValid){
    const circlevr::Pose localEye{{lp.orientation.x,lp.orientation.y,lp.orientation.z,lp.orientation.w},{lp.position.x,lp.position.y,lp.position.z}};
    auto worldToLocal=[&](circlevr::Vec3 p){const auto v=laserView*circlevr::Vec4{p.x,p.y,p.z,1};return circlevr::transformPoint(localEye,{-v.x/thief::alphaSettings().scale,v.y/thief::alphaSettings().scale,-v.z/thief::alphaSettings().scale});};
    auto convertPose=[&](circlevr::Pose& pose){
     const auto centre=worldToLocal(pose.position);
     const auto x=worldToLocal(circlevr::transformPoint(pose,{1,0,0}))-centre;
     const auto y=worldToLocal(circlevr::transformPoint(pose,{0,1,0}))-centre;
     const auto z=worldToLocal(circlevr::transformPoint(pose,{0,0,1}))-centre;
     pose={thief::reloadBasis(circlevr::normalize(x),circlevr::normalize(y),circlevr::normalize(z)),centre};
    };
    convertPose(eye.ammo.pose);convertPose(eye.ammo.scopePose);
   }
   eye.color=output.color;eye.storage=output.storage;eye.fence=output.fence;eye.readyValue=output.fenceValues.ready;eye.renderFrame=c.frame;eye.rig=s.pairRig;eye.eye=i;eye.laser=laser;
   if(thief::lostLegacy()&&!s.pairRig.cinema){
    eye.worldLaser=s.laser[i];eye.weaponRecenter=thief::firstPersonRecenterSerial();
    for(unsigned n=0;n<s.npcLasers.count;++n){
     const auto& beam=s.npcLasers.beams[n];
     thief::LaserSightRay segment;segment.from=beam.from;segment.to=beam.to;segment.valid=true;
     const auto local=thief::laserSightToLocal(segment,laserView.m.data(),{{lp.orientation.x,lp.orientation.y,lp.orientation.z,lp.orientation.w},{lp.position.x,lp.position.y,lp.position.z}},thief::alphaSettings().scale);
     if(local.valid)eye.npcLasers.beams[eye.npcLasers.count++]={local.from,local.to,beam.sampledAt,beam.tracer};
    }
    thief::attachShotFlash(s.shot[i],c.frame,i);
    eye.shotVisual=thief::laserSightToLocal(s.shot[i],laserView.m.data(),{{lp.orientation.x,lp.orientation.y,lp.orientation.z,lp.orientation.w},{lp.position.x,lp.position.y,lp.position.z}},thief::alphaSettings().scale);
   }
   eye.nativeViewApplied=true;eye.frozenStateVerified=s.verified;eye.historyReset=c.historyReset;eye.historyIdentity=c.historyIdentity;eye.beforeTemporal=c.beforeTemporal;eye.linearHdr=!graded;eye.tonemappedLinear=false;eye.colorSpace=graded?DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709:DXGI_COLOR_SPACE_CUSTOM;
   eye.dlss=c.dlss;eye.inputWidth=c.inputWidth;eye.inputHeight=c.inputHeight;
   eye.frameGeneration=c.frameGeneration;
   if(!thief::nativeEyeFov(c.camera,eye.renderedFov)){accepted=false;break;}
   static unsigned fovReports{};if(fovReports++<2){const auto& f=eye.renderedFov;const auto& requested=eye.rig.views[i].fov;logf("native eye raster FOV eye=%u frame=%llu rendered=(%.5f %.5f %.5f %.5f) located=(%.5f %.5f %.5f %.5f) matrixProtected=%u; XR uses rendered FOV",i,c.frame,f.angleLeft,f.angleRight,f.angleUp,f.angleDown,requested.angleLeft,requested.angleRight,requested.angleUp,requested.angleDown,c.camera[0x3e3]);}
   accepted=thief::publishStereoEye(std::move(eye))&&accepted;
  }
  if(thief::lostLegacy()&&!thief::cinemaGame())thief::finishWeaponFireView(s.frame,accepted&&!s.pairRig.cinema);
  s.capturePolicy.observe({s.samples[0].captureKey,s.samples[1].captureKey},accepted&&graded);
  if(accepted){
   const auto& left=s.samples[0];const auto& right=s.samples[1];
   const auto path=left.fsr?thief::EarlyColorPath::fsr:left.dlss?thief::EarlyColorPath::dlss:
     left.beforeTemporal?thief::EarlyColorPath::spatial:thief::EarlyColorPath::taa;
   static auto lastPath=thief::EarlyColorPath::unknown;
   if(path!=lastPath){
    logf("stereo render path=%s frame=%llu eyeSize=%llux%u graded=%d separateHistory=%d preTemporal=%d/%d",
     left.fsr?"FSR2":left.dlss?"DLSS":left.beforeTemporal?"native spatial":"native TAA",left.frame,
     left.captureKey.width,left.captureKey.height,graded,left.historyIdentity&&right.historyIdentity&&left.historyIdentity!=right.historyIdentity,left.beforeTemporal,right.beforeTemporal);
    lastPath=path;
   }
  }
  ++captureStats.pairs;reportCaptureStats();
  static uint64_t pairs{};if(++pairs==1||pairs%300==0)logf("native stereo pair=%llu frame=%llu accepted=%d beforeTemporal=%d,%d history=%p,%p nativeGraded=%d; paired color with original depth/motion guides",pairs,s.frame,accepted,s.samples[0].beforeTemporal,s.samples[1].beforeTemporal,(void*)s.samples[0].historyIdentity,(void*)s.samples[1].historyIdentity,graded);
 }
}
