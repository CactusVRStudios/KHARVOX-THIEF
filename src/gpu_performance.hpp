#pragma once
#include "transport.hpp"
#include <cstdint>
using ExecuteNativeLists=void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*,UINT,ID3D12CommandList* const*);
// Adds timestamp-only command lists around an otherwise unchanged native batch.
void profileNativeSubmission(ID3D12CommandQueue*,UINT,ID3D12CommandList* const*,ExecuteNativeLists,uint64_t frame,unsigned eye);
void collectNativeGpuTiming(uint64_t frame,unsigned eye);
// F1 compares sparse profiling with the former every-frame GPU instrumentation.
void pollGpuPerformanceToggle();
