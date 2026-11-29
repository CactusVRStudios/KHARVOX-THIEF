#pragma once
#include "transport.hpp"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <mutex>
#include <cstring>

// Uses the native TAA root layout, descriptors and resource states. Both native
// outputs remain initialized; only temporal filtering is replaced. The native
// pipeline is rebound by the caller before continuing the original function.
class SpatialTaaPass {
 using MicrosoftPtr=Microsoft::WRL::ComPtr<ID3D12PipelineState>;
 struct Entry {Microsoft::WRL::ComPtr<ID3D12RootSignature> root;MicrosoftPtr pipeline;};
 std::mutex mutex;std::array<Entry,4> entries;
 Microsoft::WRL::ComPtr<ID3DBlob> shader;bool failed{};
public:
 ID3D12PipelineState* pipeline(ID3D12Device* device,ID3D12RootSignature* root){
  std::lock_guard lock(mutex);if(failed||!root)return nullptr;
  for(auto& entry:entries)if(entry.root.Get()==root)return entry.pipeline.Get();
  if(!shader){
   constexpr char source[]=R"(
cbuffer NativeTaa : register(b0) {
 float4 imageSize; int hasBokeh; int circularClamp; int reduceGhosting; float healthDesaturation;
};
Texture2D<float4> currentColor : register(t0);
RWTexture2D<float4> accumulation : register(u0);
RWTexture2D<float4> primaryColor : register(u1);
[numthreads(8,8,1)] void main(uint3 id : SV_DispatchThreadID) {
 if(any(id.xy >= uint2(imageSize.xy))) return;
 float3 color=currentColor.Load(int3(id.xy,0)).rgb;
 accumulation[id.xy]=float4(color,1);
 if(healthDesaturation>0) {
  float3 squared=color*color;
  float luminance=dot(squared,float3(0.3340340853,0.4542602897,0.2117056102));
  color=sqrt(max(0,lerp(squared,luminance.xxx,healthDesaturation)));
 }
 primaryColor[id.xy]=float4(color,1);
})";
   Microsoft::WRL::ComPtr<ID3DBlob> errors;
   auto hr=D3DCompile(source,std::strlen(source),"THIEF spatial TAA",nullptr,nullptr,"main","cs_5_1",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&shader,&errors);
   if(FAILED(hr)){failed=true;logf("spatial TAA shader compile failed hr=%08lx %s",hr,errors?static_cast<const char*>(errors->GetBufferPointer()):"");return nullptr;}
  }
  for(auto& entry:entries)if(!entry.root){
   D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};desc.pRootSignature=root;desc.CS={shader->GetBufferPointer(),shader->GetBufferSize()};
   auto hr=device->CreateComputePipelineState(&desc,IID_PPV_ARGS(&entry.pipeline));
   if(FAILED(hr)){failed=true;logf("spatial TAA native-root compatibility failed hr=%08lx; original dispatch retained",hr);return nullptr;}
   entry.root=root;logf("spatial TAA pipeline ready root=%p; native t0/u0/u1, both outputs initialized",root);return entry.pipeline.Get();
  }
  return nullptr;
 }
};
