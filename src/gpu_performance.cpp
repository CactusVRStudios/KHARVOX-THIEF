#include "gpu_performance.hpp"
#include "stereo_timing.hpp"
#include "diagnostic_input.hpp"
#include <wrl/client.h>
#include <array>
#include <algorithm>
#include <vector>
#include <mutex>
#include <cstdio>
#include <string>
#include <atomic>
using Microsoft::WRL::ComPtr;
namespace {
struct Slot {
 ComPtr<ID3D12CommandAllocator> allocator;
 ComPtr<ID3D12GraphicsCommandList> begin,end;
 ComPtr<ID3D12QueryHeap> queries;
 ComPtr<ID3D12Resource> readback;
 ComPtr<ID3D12Fence> fence;
 ComPtr<ID3D12CommandQueue> queue;
 uint64_t value{},frame{},frequency{};unsigned eye{},lists{},ordinal{};bool pending{};
 bool create(ID3D12CommandQueue* q){
  ComPtr<ID3D12Device> device;if(FAILED(q->GetDevice(IID_PPV_ARGS(&device))))return false;
  D3D12_QUERY_HEAP_DESC query{};query.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP;query.Count=2;
  D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
  D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=16;desc.Height=1;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  if(FAILED(q->GetTimestampFrequency(&frequency))||!frequency||FAILED(device->CreateQueryHeap(&query,IID_PPV_ARGS(&queries)))||
     FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)))||
     FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)))||
     FAILED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&begin)))||
     FAILED(begin->Close())||
     FAILED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&end)))||
     FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))))return false;
  if(FAILED(end->Close()))return false;queue=q;return true;
 }
};
struct FrameSum {uint64_t frame{};double ms{};unsigned batches{},lists{};};
struct BatchSum {double ms{},lists{};unsigned count{};};
struct Profiler {std::mutex mutex;std::array<Slot,32> slots;std::array<FrameSum,2> sums;bool failed{};uint64_t skipped{},lastLog{};double sum[2]{};unsigned eyes[2]{},batches[2]{},lists[2]{};uint64_t ordinalFrame[2]{};unsigned nextOrdinal[2]{};BatchSum breakdown[2][16]{};
 uint64_t samplingFrame{},frameCount{};bool sampleFrame{};
};
// Timestamp/resolve lists and per-batch Signals are instrumentation, not native
// synchronization. Keep ordinary frames completely free of these GPU commands.
// A single decision covers BOTH eyes and every native batch of the sampled pair.
std::atomic<bool> continuousProfiling{false};
Profiler& profiler(){static auto* p=new Profiler;return *p;} // Keep pending GPU objects alive at shutdown.
void poll(Profiler& p){
 for(auto& slot:p.slots)if(slot.pending){
  auto completed=slot.fence->GetCompletedValue();if(completed==UINT64_MAX){p.failed=true;return;}if(completed<slot.value)continue;
  uint64_t* values{};D3D12_RANGE read{0,16};
  if(FAILED(slot.readback->Map(0,&read,reinterpret_cast<void**>(&values)))){p.failed=true;return;}
  uint64_t begin=values[0],end=values[1];D3D12_RANGE written{0,0};slot.readback->Unmap(0,&written);
  if(end>=begin){const double ms=double(end-begin)*1000/slot.frequency;auto& sum=p.sums[slot.eye];if(sum.frame!=slot.frame)sum={slot.frame};sum.ms+=ms;++sum.batches;sum.lists+=slot.lists;
   auto& batch=p.breakdown[slot.eye][slot.ordinal];batch.ms+=ms;batch.lists+=slot.lists;++batch.count;}
  slot.pending=false;
 }
}
}
void profileNativeSubmission(ID3D12CommandQueue* q,UINT count,ID3D12CommandList* const* lists,ExecuteNativeLists execute,uint64_t frame,unsigned eye){
 if(!count||count>1536||eye>1){execute(q,count,lists);return;}
 auto& p=profiler();std::unique_lock lock(p.mutex);
 if(p.samplingFrame!=frame){p.samplingFrame=frame;p.sampleFrame=continuousProfiling.load()||(p.frameCount%32==0);++p.frameCount;}
 if(!p.sampleFrame){lock.unlock();execute(q,count,lists);return;}
 poll(p);
 Slot* slot=nullptr;if(!p.failed)for(auto& s:p.slots)if(!s.pending&&(!s.queue||s.queue.Get()==q)){slot=&s;break;}
 if(!slot){++p.skipped;lock.unlock();execute(q,count,lists);return;}
 if((!slot->queue&&!slot->create(q))||FAILED(slot->allocator->Reset())||FAILED(slot->begin->Reset(slot->allocator.Get(),nullptr))){
  p.failed=true;logf("native GPU timestamps unavailable; native submission unchanged");lock.unlock();execute(q,count,lists);return;
 }
 slot->begin->EndQuery(slot->queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0);
 // One allocator can back multiple closed lists, but only ONE recording list.
 if(FAILED(slot->begin->Close())||FAILED(slot->end->Reset(slot->allocator.Get(),nullptr))){p.failed=true;logf("native GPU timestamp end-list reset failed");lock.unlock();execute(q,count,lists);return;}
 slot->end->EndQuery(slot->queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,1);
 slot->end->ResolveQueryData(slot->queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,2,slot->readback.Get(),0);
 if(FAILED(slot->end->Close())){p.failed=true;lock.unlock();execute(q,count,lists);return;}
 std::vector<ID3D12CommandList*> batch;batch.reserve(count+2);batch.push_back(slot->begin.Get());batch.insert(batch.end(),lists,lists+count);batch.push_back(slot->end.Get());
 if(p.ordinalFrame[eye]!=frame){p.ordinalFrame[eye]=frame;p.nextOrdinal[eye]=0;}
 slot->ordinal=std::min(p.nextOrdinal[eye]++,15u);
 slot->frame=frame;slot->eye=eye;slot->lists=count;slot->pending=true;
 execute(q,UINT(batch.size()),batch.data());
 if(FAILED(q->Signal(slot->fence.Get(),++slot->value))){p.failed=true;logf("native GPU timestamp signal failed; marker resources retained");}
}
void pollGpuPerformanceToggle(){
 static bool down{},reported{};const bool pressed=debugHotkeyDown(VK_F1);
 if(pressed&&!down&&diagnosticGameFocused()){continuousProfiling=!continuousProfiling.load();reported=false;}
 down=pressed;
 if(!reported){reported=true;logf("native GPU profiling continuous=%d sampledEvery=32; F1 comparison, native fences and fresh-pair counters unchanged",continuousProfiling.load());}
}
void collectNativeGpuTiming(uint64_t frame,unsigned eye){
 if(eye>1)return;auto& p=profiler();std::lock_guard lock(p.mutex);poll(p);if(p.failed)return;
 auto& sample=p.sums[eye];if(sample.frame!=frame||!sample.batches)return;
 p.sum[eye]+=sample.ms;++p.eyes[eye];p.batches[eye]+=sample.batches;p.lists[eye]+=sample.lists;sample={};
 auto now=GetTickCount64();if(!p.lastLog){p.lastLog=now;return;}if(now-p.lastLog<3000||!p.eyes[0]||!p.eyes[1])return;
 logf("native GPU timestamp batches eyeMs=(%.3f %.3f) batchesPerEye=(%.2f %.2f) listsPerEye=(%.2f %.2f) samples=(%u %u) skipped=%llu; queue batch spans include dependencies, exclude CPU recording",p.sum[0]/p.eyes[0],p.sum[1]/p.eyes[1],double(p.batches[0])/p.eyes[0],double(p.batches[1])/p.eyes[1],double(p.lists[0])/p.eyes[0],double(p.lists[1])/p.eyes[1],p.eyes[0],p.eyes[1],p.skipped);
 // Reuse the existing GPU queries. This is submission order, NOT a guessed
 // render-pass label. It adds no markers, barriers or Execute boundaries.
 for(unsigned eyeIndex=0;eyeIndex<2;++eyeIndex){std::string detail;
  for(unsigned ordinal=0;ordinal<16;++ordinal){auto& batch=p.breakdown[eyeIndex][ordinal];if(!batch.count)continue;
   char part[120]{};snprintf(part,sizeof(part)," %u:%.3fms/%.1flists/n%u",ordinal,batch.ms/batch.count,batch.lists/batch.count,batch.count);detail+=part;batch={};}
  logf("native GPU batch breakdown eye=%u%s; ordinal only, index15 includes overflow",eyeIndex,detail.c_str());}
 {auto& out=thief::renderPerformanceState();std::lock_guard guard(out.mutex);out.value.gpuBatches=p.sum[0]/p.eyes[0]+p.sum[1]/p.eyes[1];out.value.gpuUpdated=now;}
 p.lastLog=now;for(unsigned i=0;i<2;++i){p.sum[i]=0;p.eyes[i]=p.batches[i]=p.lists[i]=0;}p.skipped=0;
}
