#pragma once
#include "transport.hpp"
#include <cstdint>
#include "stereo_bridge.hpp"
// Copy on the native recording list; fence only after that exact list is submitted.
void installNativeColorCapture();
void nativeColorListsSubmitted(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList* const* lists);
void pollNativeColorCapture();
void beginNativeEyeSample(uintptr_t params,uint64_t frame,uintptr_t camera,unsigned eye,uint64_t rig,bool previousViewValid=false);
bool endNativeEyeSample();
bool nativeEyeSampleActive(uintptr_t params);
struct NativeTemporalSample {uint64_t frame{},epoch{};unsigned eye{};bool previousViewValid{},cinema{},baseline{},nativeHandFocus{};};
bool nativeEyeTemporalSample(uintptr_t params,NativeTemporalSample& out);
bool captureNativeUpscaledColor(uintptr_t params,ID3D12GraphicsCommandList* list,ID3D12Resource* output,uintptr_t history,bool reset,unsigned inputWidth,unsigned inputHeight,ID3D12Resource* depth,ID3D12Resource* motion,float jitterX,float jitterY,float mvX,float mvY,unsigned flags,bool fsr=false);
bool beginNativeStereoFrame(thief::StereoRig& rig);
void finishNativeStereoFrame(bool verified);
void markNativeEyeHistoryReset(uintptr_t params);
void observeNativeColorBarriers(ID3D12GraphicsCommandList* list, UINT count, const D3D12_RESOURCE_BARRIER* barriers);
void captureNativePostColor(uintptr_t params, uintptr_t deviceContext);

void observeNativeColorDispatch(ID3D12GraphicsCommandList* list, UINT x, UINT y, UINT z);

bool completeNativeEyeGpu(bool deferGpuWait=false,bool* missingColor=nullptr,bool* delayedSubmission=nullptr,ID3D12CommandQueue** retiredQueue=nullptr);
bool nativeStereoRecoveryReady();
bool finishDeferredNativeEyeGpu();
void orderDeferredNativeEyeSubmission(ID3D12CommandQueue* queue);

void setNativeBaselineCapture(bool enabled);

bool nativePerEyeTaaEnabled();
void pollSpatialTaaFast();
bool nativeEyeProfilingTag(uint64_t& frame,unsigned& eye);
