#pragma once
#include <d3d12.h>
namespace thief {
// Producer writes have completed and consumers retain immutable image leases.
// Simultaneous readers use COMMON promotion/decay, not explicit transitions:
// transition operations would themselves conflict with another queue's reads.
inline bool implicitSharedImageRead(ID3D12Resource* image,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after){
 constexpr unsigned reads=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_COPY_SOURCE;
 return !(unsigned(before|after)&~reads)&&(image->GetDesc().Flags&D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS);
}
inline void imageBarrier(ID3D12GraphicsCommandList* list,const D3D12_RESOURCE_BARRIER& barrier){
 const auto& t=barrier.Transition;
 if(!implicitSharedImageRead(t.pResource,t.StateBefore,t.StateAfter))list->ResourceBarrier(1,&barrier);
}
}
