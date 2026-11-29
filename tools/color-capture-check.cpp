#include "color_capture_policy.hpp"
#include "capture_fence.hpp"
#include <dxgi1_6.h>
#include <d3d12sdklayers.h>
#include <cstdio>
#include <stdexcept>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace {
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
void gradingInputChecks(){
 using thief::GradingInputs;
 struct Surface { uintptr_t header, resource; };
 Surface transitional{123,0}, valid{456,1}, stock{789,2};
 const auto missing = reinterpret_cast<uintptr_t>(&transitional);
 const auto present = reinterpret_cast<uintptr_t>(&valid);
 const auto fallback = reinterpret_cast<uintptr_t>(&stock);
 std::array<uintptr_t,6> defaults{};
 defaults[5] = fallback;
 auto table = reinterpret_cast<uintptr_t>(defaults.data());
 auto root = reinterpret_cast<uintptr_t>(&table);
 const auto window = reinterpret_cast<uintptr_t>(&root);
 auto read = [](uintptr_t address,uintptr_t& value){
  SIZE_T bytes{};
  return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),&value,sizeof(value),&bytes) && bytes==sizeof(value);
 };
 auto check = [&](uintptr_t scene,uintptr_t a,uintptr_t b,GradingInputs expected,uintptr_t out7,uintptr_t out8){
  require(thief::resolveGradingInputs(scene,a,b,read)==expected,"grading pass decision");
  require(a==out7 && b==out8,"grading slot selection");
 };
 check(0,present,present,GradingInputs::ready,present,present);
 check(window,missing,present,GradingInputs::substituted,fallback,present);
 check(window,present,missing,GradingInputs::substituted,present,fallback);
 check(window,missing,missing,GradingInputs::substituted,fallback,fallback);
 check(window,0,1,GradingInputs::substituted,fallback,fallback);
 stock.resource = 0;
 check(window,missing,present,GradingInputs::unavailable,missing,present);
 check(window,fallback,fallback,GradingInputs::unavailable,fallback,fallback);
 check(0,present,0,GradingInputs::unavailable,present,0);
 transitional.resource = 3;
 check(window,missing,present,GradingInputs::ready,missing,present);
 std::puts("PASS grading inputs: missing resource inside live wrapper, both slots, stock fallback, recovery");
}
void completionOrderChecks(){
 using thief::NativeCaptureCompletion;
 unsigned signals{};auto signal=[&]{++signals;return S_OK;};
 NativeCaptureCompletion late;
 late.flushed=true;late.trySignal(false,signal);
 require(!late.signaled&&signals==0,"no completion before actual queue submission");
 // A caller timeout does not cancel the pending completion request.
 late.trySignal(true,signal);late.trySignal(true,signal);
 require(late.signaled&&signals==1,"late submission retires exactly once after timeout");
 NativeCaptureCompletion early;early.trySignal(true,signal);
 require(!early.signaled&&signals==1,"submitted color alone cannot retire native work");
 early.flushed=true;early.trySignal(true,signal);
 require(early.signaled&&signals==2,"flush after submission retires native work");
 NativeCaptureCompletion failed;failed.flushed=true;
 failed.trySignal(true,[]{return E_FAIL;});failed.trySignal(true,signal);
 require(!failed.signaled&&FAILED(failed.result)&&signals==2,"failed signal never fabricates completion");
 const thief::CaptureFenceValues ticket{11,12};
 require(thief::captureRecoveryReady(false,false,true,{},0,{}),"absent capture needs no fence");
 require(!thief::captureRecoveryReady(true,false,true,late,12,ticket),"never recover unsubmitted capture");
 require(!thief::captureRecoveryReady(true,true,true,late,11,ticket),"ready-only fence cannot recover full native work");
 require(thief::captureRecoveryReady(true,true,true,late,12,ticket),"late submission recovers after own full ticket");
 require(!thief::captureRecoveryReady(true,true,true,failed,12,ticket),"signal failure cannot recover");
 require(!thief::captureRecoveryReady(true,true,true,late,UINT64_MAX,ticket),"removed device cannot recover");
 require(thief::captureRecoveryReady(true,true,false,{},11,ticket),"graded copy uses its own ready ticket");
 std::puts("PASS native completion: both event orders, late submission, failed signal");
}
void check(HRESULT hr,const char* message){if(FAILED(hr)){std::printf("HRESULT %08lx\n",hr);throw std::runtime_error(message);}}
void wait(ID3D12Fence* fence,uint64_t value){
 HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);require(event!=nullptr,"create wait event");
 const auto hr=fence->SetEventOnCompletion(value,event);
 const auto result=SUCCEEDED(hr)?WaitForSingleObject(event,10000):WAIT_FAILED;
 if(result!=WAIT_OBJECT_0)throw std::runtime_error("GPU test timed out (event retained)");
 CloseHandle(event);require(thief::captureFenceReached(fence->GetCompletedValue(),value),"exact GPU ticket complete");
}
void policyChecks(){
 using namespace thief;
 GradedCapturePolicy policy;
 std::array<ColorCaptureKey,2> keys{{{7,2496,2688,26,EarlyColorPath::dlss},{7,2496,2688,26,EarlyColorPath::dlss}}};
 require(!policy.metadataOnly(0,keys[0],true,false),"initial frame keeps early color");
 policy.observe(keys,true);
 for(unsigned i=0;i<2;++i)require(policy.metadataOnly(i,keys[i],true,false),"confirmed path skips early color for both eyes");
 require(!policy.metadataOnly(2,keys[0],true,false),"invalid eye rejected");
 require(!policy.metadataOnly(0,keys[0],false,false),"disabled grading/AB option keeps copy");
 require(!policy.metadataOnly(0,keys[0],true,true),"diagnostics keep early color/depth readback");
 for(unsigned change=0;change<5;++change){auto altered=keys[0];
  if(change==0)++altered.epoch;if(change==1)++altered.width;if(change==2)++altered.height;
  if(change==3)++altered.format;if(change==4)altered.path=EarlyColorPath::taa;
  require(!policy.metadataOnly(0,altered,true,false),"scene/size/format/path switch re-proves grading");
 }
 require(choosePairColor(false,false,true,true)==PairColorSource::graded,"metadata-only pair uses both graded outputs");
 require(choosePairColor(true,true,true,false)==PairColorSource::early,"unproven path retains complete early fallback");
 require(choosePairColor(false,false,true,false)==PairColorSource::unavailable,"missing grade cannot publish null early color");
 require(choosePairColor(true,false,false,true)==PairColorSource::unavailable,"never mix eyes/stages");
 policy.observe(keys,false);
 require(!policy.metadataOnly(0,keys[0],true,false),"failed/partial pair restores early copies");
 // Exercise full pair planning through a missing grade, DLSS switch and resize.
 unsigned copies{},omitted{},withheld{};
 for(unsigned frame=0;frame<12;++frame){
  if(frame==6)for(auto& key:keys)key.path=EarlyColorPath::spatial;
  if(frame==9)for(auto& key:keys)key.width=2000;
  const bool gradingPresent=frame!=3;
  const bool early[2]{!policy.metadataOnly(0,keys[0],true,false),!policy.metadataOnly(1,keys[1],true,false)};
  copies+=early[0]+early[1]+1+gradingPresent;omitted+=!early[0]+!early[1];
  const auto source=choosePairColor(early[0],early[1],true,gradingPresent);
  if(source==PairColorSource::unavailable)++withheld;
  policy.observe(keys,source==PairColorSource::graded);
 }
 require(omitted==16&&withheld==1&&copies==31,"only missing pair withheld, fallback and path changes recover");
 // Same render size and epoch throughout. A path change alone must restore
 // early color for both eyes, including on the first frame after startup.
 GradedCapturePolicy switching;
 for(const auto path:{EarlyColorPath::spatial,EarlyColorPath::fsr,EarlyColorPath::dlss,
                      EarlyColorPath::spatial,EarlyColorPath::taa,EarlyColorPath::fsr,EarlyColorPath::spatial}){
  for(auto& key:keys)key.path=path;
  require(!switching.metadataOnly(0,keys[0],true,false)&&!switching.metadataOnly(1,keys[1],true,false),"renderer switch must capture fresh color for both eyes");
  switching.observe(keys,true);
  require(switching.metadataOnly(0,keys[0],true,false)&&switching.metadataOnly(1,keys[1],true,false),"same mode may reuse verified grading");
 }
 require(!captureFenceReached(0,1)&&!captureFenceReached(8,9)&&captureFenceReached(9,9)&&captureFenceReached(10,9),"ticket comparison");
 require(!captureFenceReached(UINT64_MAX,9)&&!captureFenceReached(100,0),"device removed/uninitialized cannot count as complete");
 std::puts("PASS capture policy: metadata, diagnostics, fallback, DLSS/size/scene changes");
}
void gpuChecks(){
 using namespace thief;
 ComPtr<ID3D12Debug> debug;if(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))debug->EnableDebugLayer();
 ComPtr<IDXGIFactory4> factory;check(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)),"DXGI factory");
 ComPtr<IDXGIAdapter> warp;check(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)),"WARP adapter");
 ComPtr<ID3D12Device> device;check(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)),"WARP device");
 ComPtr<ID3D12CommandQueue> queues[2];D3D12_COMMAND_QUEUE_DESC desc{};
 for(auto& q:queues)check(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&q)),"independent direct queues");
 CaptureFenceLane lanes[2];ComPtr<ID3D12Fence> fences[2];CaptureFenceValues values[2];bool created{};
 for(unsigned i=0;i<2;++i){check(lanes[i].acquire(device.Get(),true,fences[i],values[i],created),"first lane ticket");require(created,"first ticket creates fence");}
 require(fences[0]!=fences[1],"eyes never share completion timeline");
 check(queues[0]->Signal(fences[0].Get(),values[0].ready),"early submission");wait(fences[0].Get(),values[0].ready);
 ComPtr<ID3D12Fence> unused;CaptureFenceValues next;
 require(lanes[0].acquire(device.Get(),true,unused,next,created)==E_PENDING,"copy-ready alone cannot recycle native eye");
 check(queues[1]->Signal(fences[1].Get(),values[1].complete),"other eye completes");wait(fences[1].Get(),values[1].complete);
 require(!captureFenceReached(fences[0]->GetCompletedValue(),values[0].complete),"other queue cannot complete this eye");
 NativeCaptureCompletion delayed;delayed.flushed=true;delayed.trySignal(false,[]{return S_OK;});
 require(!captureRecoveryReady(true,false,true,delayed,fences[0]->GetCompletedValue(),values[0]),"late queue blocks auto recovery");
 check(queues[0]->Signal(fences[0].Get(),values[0].complete),"full native completion");wait(fences[0].Get(),values[0].complete);
 delayed.trySignal(true,[]{return S_OK;});
 require(captureRecoveryReady(true,true,true,delayed,fences[0]->GetCompletedValue(),values[0]),"actual delayed queue retirement permits recovery");
 auto retained=fences[0];const auto previous=values[0];
 check(lanes[0].acquire(device.Get(),true,fences[0],values[0],created),"reuse retired lane");
 require(!created&&fences[0]==retained&&values[0].ready>previous.complete,"same fence with increasing ticket");
 require(!captureFenceReached(fences[0]->GetCompletedValue(),values[0].ready),"old completion cannot publish next color");
 // Run the next generation on the other queue AFTER retirement. Its signal
 // waits for a gate to demonstrate safe retention of a pending generation.
 ComPtr<ID3D12Fence> gate;check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)),"test gate");
 check(queues[1]->Wait(gate.Get(),1),"queue gate");
 const auto queued=queues[1]->Signal(fences[0].Get(),values[0].complete);
 const auto blocked=lanes[0].acquire(device.Get(),true,unused,next,created);
 check(gate->Signal(1),"release gate"); // release before asserting to avoid stranded work
 check(queued,"pending completion");require(blocked==E_PENDING,"pending work not recycled");wait(fences[0].Get(),values[0].complete);
 // Graded output only needs its own ready ticket; no unsignaled native ticket.
 CaptureFenceLane graded;ComPtr<ID3D12Fence> colorFence;CaptureFenceValues colorValues;
 check(graded.acquire(device.Get(),false,colorFence,colorValues,created),"graded lane");require(created,"graded fence created once");
 auto retainedColor=colorFence;
 for(unsigned frame=0;frame<256;++frame){
  check(queues[frame%2]->Signal(colorFence.Get(),colorValues.ready),"graded ready");wait(colorFence.Get(),colorValues.ready);
  const auto old=colorValues.ready;
  check(graded.acquire(device.Get(),false,colorFence,colorValues,created),"reuse graded fence");
  require(!created&&colorFence==retainedColor&&colorValues.ready>old,"256 frames use one fence");
  require(captureFenceReached(colorFence->GetCompletedValue(),old)&&!captureFenceReached(colorFence->GetCompletedValue(),colorValues.ready),"retained old consumer valid, new one pending");
 }
 check(queues[0]->Signal(colorFence.Get(),colorValues.ready),"last color retire");wait(colorFence.Get(),colorValues.ready);
 // D3D12CreateDevice returns the same device for the same adapter in-process.
 // Use a different adapter, when available, to test a real device replacement.
 ComPtr<ID3D12Device> second;
 for(UINT i=0;!second;++i){ComPtr<IDXGIAdapter1> adapter;
  if(factory->EnumAdapters1(i,&adapter)==DXGI_ERROR_NOT_FOUND)break;
  DXGI_ADAPTER_DESC1 adapterDesc{};adapter->GetDesc1(&adapterDesc);
  if(!(adapterDesc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE))D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&second));
 }
 if(second){
  require(second!=device,"different physical adapter");
  check(graded.acquire(second.Get(),false,colorFence,colorValues,created),"new device fence");
  require(created&&colorFence!=retainedColor&&colorValues.ready==1,"device change replaces timeline without mutating old consumer");
  std::puts("PASS device change: new fence, old consumer retained");
 }else std::puts("SKIP device change: no second D3D12 adapter");
 ComPtr<ID3D12InfoQueue> info;
 if(SUCCEEDED(device.As(&info)))for(UINT64 i=0;i<info->GetNumStoredMessages();++i){
  SIZE_T bytes{};info->GetMessage(i,nullptr,&bytes);std::vector<unsigned char> data(bytes);
  auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());check(info->GetMessage(i,message,&bytes),"debug message");
  if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR){std::puts(message->pDescription);throw std::runtime_error("D3D12 debug error");}
 }
 std::puts("PASS D3D12 WARP: native retirement, independent queues, pending work, 256 reuses, retained consumers");
}
}
int main(){try{gradingInputChecks();completionOrderChecks();policyChecks();gpuChecks();return 0;}catch(const std::exception& e){std::printf("FAIL %s\n",e.what());return 1;}}
