#pragma once
#include <cstdint>
void initializeGpuDiagnostic();
bool gpuDiagnosticEnabled();
void pollGpuDiagnostic(void* device,void* window);
bool gpuDiagnosticCapturing();
void auditEffectCamera(const char* stage,uintptr_t params);
