#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <cstdint>
#include <limits>

namespace thief {
struct CaptureFenceValues {uint64_t ready{},complete{};};
// Recording/flush and queue submission may finish in either order. Keep the
// completion request alive when the render thread's bounded wait expires.
// The caller serializes both events; the signal must run on the native queue.
struct NativeCaptureCompletion {
 bool flushed{},signaled{};
 HRESULT result{S_OK};
 template<class Signal> void trySignal(bool submitted,Signal&& signal){
  if(!flushed||!submitted||signaled||FAILED(result))return;
  result=signal();signaled=SUCCEEDED(result);
 }
};
inline bool captureFenceReached(uint64_t completed,uint64_t target){
 return target&&completed!=std::numeric_limits<uint64_t>::max()&&completed>=target;
}
inline bool captureRecoveryReady(bool recorded,bool submitted,bool full,const NativeCaptureCompletion& completion,uint64_t completed,CaptureFenceValues values){
 if(!recorded)return true;
 return submitted&&(!full||(completion.flushed&&completion.signaled&&SUCCEEDED(completion.result)))&&
  captureFenceReached(completed,full?values.complete:values.ready);
}
// One lane per eye/stage, never a global timeline shared by concurrent queues.
// Reuse requires the prior ticket's retirement, including full native completion
// for early captures. Consumers may retain old tickets: values never rewind.
class CaptureFenceLane {
 Microsoft::WRL::ComPtr<ID3D12Device> device_;
 Microsoft::WRL::ComPtr<ID3D12Fence> fence_;
 uint64_t next_{},retire_{};
public:
 HRESULT acquire(ID3D12Device* device,bool nativeCompletion,Microsoft::WRL::ComPtr<ID3D12Fence>& fence,
                 CaptureFenceValues& values,bool& created){
  created=false;
  if(!device)return E_INVALIDARG;
  if(fence_&&!captureFenceReached(fence_->GetCompletedValue(),retire_))return E_PENDING;
  if(!fence_||device_.Get()!=device){
   Microsoft::WRL::ComPtr<ID3D12Fence> fresh;
   const auto hr=device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fresh));
   if(FAILED(hr))return hr;
   fence_=fresh;device_=device;next_=0;created=true;
  }
  if(next_>=std::numeric_limits<uint64_t>::max()-2)return E_FAIL;
  values={next_+1,next_+2};next_=values.complete;
  retire_=nativeCompletion?values.complete:values.ready;
  fence=fence_;return S_OK;
 }
};
}
