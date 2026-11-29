#pragma once
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
void logf(const char* fmt,...);
void auditGraphicsHooks();
void observeColorSpace(DXGI_COLOR_SPACE_TYPE space);
bool matchesGameOutputSize(UINT64 width, UINT height);
void capture(IDXGISwapChain* swap, ID3D12CommandQueue* queue);
