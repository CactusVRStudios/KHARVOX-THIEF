#pragma once
#include <d3d12.h>

namespace thief {
// The rough dirt decal masks itself with normals from GBuffer0Copy. Native
// mesh blending fills GBuffer0 AFTER that copy was made. Refresh immediately
// before the consumer, on its recording list, then restore both native states.
inline bool refreshDecalSurfaceCopy(ID3D12GraphicsCommandList* list,
 ID3D12Resource* source,ID3D12Resource* destination,
 D3D12_RESOURCE_STATES sourceState,D3D12_RESOURCE_STATES destinationState){
 if(!list||!source||!destination||source==destination||
    sourceState!=D3D12_RESOURCE_STATE_RENDER_TARGET||
    !(destinationState&D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE))return false;
 const auto a=source->GetDesc(),b=destination->GetDesc();
 if(a.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||b.Dimension!=a.Dimension||
    a.Width!=b.Width||a.Height!=b.Height||a.Format!=DXGI_FORMAT_R16G16B16A16_UINT||b.Format!=a.Format||
    a.SampleDesc.Count!=1||b.SampleDesc.Count!=1||a.SampleDesc.Quality!=b.SampleDesc.Quality||
    a.DepthOrArraySize!=1||b.DepthOrArraySize!=1||a.MipLevels!=1||b.MipLevels!=1)return false;
 D3D12_RESOURCE_BARRIER barriers[2]{};
 barriers[0].Type=barriers[1].Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
 barriers[0].Transition={source,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,sourceState,D3D12_RESOURCE_STATE_COPY_SOURCE};
 barriers[1].Transition={destination,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,destinationState,D3D12_RESOURCE_STATE_COPY_DEST};
 list->ResourceBarrier(2,barriers);
 list->CopyResource(destination,source);
 for(auto& barrier:barriers){
  const auto before=barrier.Transition.StateBefore;
  barrier.Transition.StateBefore=barrier.Transition.StateAfter;
  barrier.Transition.StateAfter=before;
 }
 list->ResourceBarrier(2,barriers);
 return true;
}
}
