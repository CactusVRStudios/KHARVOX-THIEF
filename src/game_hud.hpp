#pragma once
#include "transport.hpp"
#include <wrl/client.h>
#include <memory>
namespace thief {
struct GameHudImage {
 Microsoft::WRL::ComPtr<ID3D12Resource> color;
 Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvHeap;
 Microsoft::WRL::ComPtr<ID3D12Fence> fence;
 uint64_t serial{},ready{},capturedAt{};UINT width{},height{};
 bool cinema{},mainMenu{};
};
void installGameHud(ID3D12Device* device);
void hudRenderTargets(ID3D12GraphicsCommandList*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,BOOL,const D3D12_CPU_DESCRIPTOR_HANDLE*);
bool beginHudDraw(ID3D12GraphicsCommandList*);
void endHudDraw(ID3D12GraphicsCommandList*);
void hudListsSubmitted(ID3D12CommandQueue*,UINT,ID3D12CommandList* const*);
std::shared_ptr<const GameHudImage> completedGameHud();
}
