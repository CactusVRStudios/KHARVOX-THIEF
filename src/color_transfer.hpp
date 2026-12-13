#pragma once
// Adapted from Circle src/framegen/generator.cpp (Generator::pipelines/composite).
// Copyright (c) 2026 KHARVOX CIRCLE contributors, EternalVR contributors, Cactus.
// MIT license: ../licenses/CIRCLE-MIT.txt. No NGX/Motor dependency.
#include "transport.hpp"
#include <wrl/client.h>
#include <d3dcompiler.h>
#include <stdexcept>
#include <cstring>
class ColorTransfer {
 using Blob=Microsoft::WRL::ComPtr<ID3DBlob>;
 Microsoft::WRL::ComPtr<ID3D12RootSignature> root;
 Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline;
 Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> srvHeap,rtvHeap;
 static void require(HRESULT hr,const char* name) {if(FAILED(hr)){logf("color transfer %s failed %08lx",name,hr);throw std::runtime_error(name);}}
public:
 void initialize(ID3D12Device* device,DXGI_FORMAT target,bool linearHdr=false,bool tonemappedLinear=false,bool encodeSdr=false,bool rawSdr=false,bool hudAlpha=false,bool blendHud=false) {
  const char* shader=R"(
Texture2D<float4> source:register(t0);
SamplerState linearClamp:register(s0);
cbuffer TransferSize:register(b0) {float2 targetSize;float2 uvScale;float2 uvOffset;float featherCinema;}
float3 readColor(float2 p) {
 uint w,h;source.GetDimensions(w,h);
 if(w==uint(targetSize.x)&&h==uint(targetSize.y)&&all(uvScale==1)&&all(uvOffset==0))return source.Load(int3(uint(p.x),uint(p.y),0)).rgb;
 return source.SampleLevel(linearClamp,(p/targetSize)*uvScale+uvOffset,0).rgb;
}
float4 vs(uint id:SV_VertexID):SV_Position {float2 p=float2((id<<1)&2,id&2);return float4(p*float2(2,-2)+float2(-1,1),0,1);}
float4 transfer(float4 p) {
#if defined(HUD_ALPHA)
 float4 c=source.SampleLevel(linearClamp,(p.xy/targetSize)*uvScale+uvOffset,0);
 float a=saturate(c.a);float3 straight=saturate(c.rgb/max(a,0.0001));
 float3 linearColor=lerp(pow((straight+0.055)/1.055,2.4),straight/12.92,step(straight,0.04045));
 return float4(linearColor*a,a);
#elif defined(TONEMAPPED_LINEAR) || defined(RAW_SDR)
 return float4(saturate(readColor(p.xy)),1);
#elif defined(LINEAR_HDR)
 float3 c=max(0,readColor(p.xy));
 c=c/(1+c); // Provisional Reinhard; native final grading is pending.
#ifdef ENCODE_SDR
 c=lerp(1.055*pow(c,1.0/2.4)-0.055,12.92*c,step(c,0.0031308));
#endif
 return float4(c,1);
#else
 float3 c=saturate(readColor(p.xy));
 float3 low=c/12.92;float3 high=pow((c+0.055)/1.055,2.4);
 return float4(lerp(high,low,step(c,0.04045)),1);
#endif
}
float4 ps(float4 p:SV_Position):SV_Target {
 float4 color=transfer(p);
 if(featherCinema>0){
  // Fade inside the film. UVs, menu hit testing and the panel size stay 1:1.
  float aspect=targetSize.x/targetSize.y;
  float2 d=abs(p.xy/targetSize-.5)*float2(aspect,1)-float2(aspect*.5-.06,.44);
  float edge=length(max(d,0))+min(max(d.x,d.y),0)-.058;
  color*=1-smoothstep(-.018,0,edge);
 }
 return color;
})";
  Blob vs,ps,blob,errors;
  D3D_SHADER_MACRO defines[]{{"LINEAR_HDR","1"},{encodeSdr?"ENCODE_SDR":nullptr,"1"},{nullptr,nullptr}};
  if(tonemappedLinear)defines[0].Name="TONEMAPPED_LINEAR";
  if(rawSdr)defines[0].Name="RAW_SDR";
  if(hudAlpha)defines[0].Name="HUD_ALPHA";
  auto compile=[&](const char* entry,const char* model,Blob& out){auto hr=D3DCompile(shader,strlen(shader),"THIEF Circle color transfer",(linearHdr||tonemappedLinear||rawSdr||hudAlpha)?defines:nullptr,nullptr,entry,model,D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&out,&errors);if(FAILED(hr)&&errors)logf("shader: %s",(char*)errors->GetBufferPointer());require(hr,"compile");};
  compile("vs","vs_5_0",vs);compile("ps","ps_5_0",ps);
  D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};
  D3D12_ROOT_PARAMETER params[2]{};params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;params[0].DescriptorTable={1,&range};params[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
  params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;params[1].Constants={0,0,7};params[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
  D3D12_STATIC_SAMPLER_DESC sampler{};sampler.Filter=D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;sampler.MaxAnisotropy=1;sampler.MaxLOD=D3D12_FLOAT32_MAX;sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
  D3D12_ROOT_SIGNATURE_DESC rs{};rs.NumParameters=2;rs.pParameters=params;rs.NumStaticSamplers=1;rs.pStaticSamplers=&sampler;
  require(D3D12SerializeRootSignature(&rs,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&errors),"serialize root");
  require(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root)),"root");
  D3D12_GRAPHICS_PIPELINE_STATE_DESC gp{};gp.pRootSignature=root.Get();gp.VS={vs->GetBufferPointer(),vs->GetBufferSize()};gp.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
  gp.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
  if(blendHud){
   // HUD_ALPHA produces premultiplied LINEAR color. sRGB render-target views
   // decode the existing background before blending and re-encode afterwards.
   auto& blend=gp.BlendState.RenderTarget[0];blend.BlendEnable=TRUE;
   blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
   blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_INV_SRC_ALPHA;
   blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
  }
  gp.SampleMask=UINT_MAX;gp.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;gp.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;gp.RasterizerState.DepthClipEnable=TRUE;
  gp.DepthStencilState.DepthEnable=FALSE;gp.DepthStencilState.StencilEnable=FALSE;gp.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  gp.NumRenderTargets=1;gp.RTVFormats[0]=target;gp.SampleDesc.Count=1;
  require(device->CreateGraphicsPipelineState(&gp,IID_PPV_ARGS(&pipeline)),"pipeline");
  D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;hd.NumDescriptors=1;hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  require(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&srvHeap)),"SRV heap");
  hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
  require(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtvHeap)),"RTV heap");
 }
 // Caller fences every submission before descriptors can be overwritten.
 void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* source,ID3D12Resource* target,DXGI_FORMAT targetFormat,UINT width,UINT height,float scaleX=1,float scaleY=1,float offsetX=0,float offsetY=0,bool featherCinema=false) {
  D3D12_SHADER_RESOURCE_VIEW_DESC srv{};srv.Format=source->GetDesc().Format;srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;srv.Texture2D.MipLevels=1;
  device->CreateShaderResourceView(source,&srv,srvHeap->GetCPUDescriptorHandleForHeapStart());
  D3D12_RENDER_TARGET_VIEW_DESC rtv{};rtv.Format=targetFormat;rtv.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;
  auto handle=rtvHeap->GetCPUDescriptorHandleForHeapStart();device->CreateRenderTargetView(target,&rtv,handle);
  ID3D12DescriptorHeap* heaps[]={srvHeap.Get()};list->SetDescriptorHeaps(1,heaps);list->SetGraphicsRootSignature(root.Get());list->SetPipelineState(pipeline.Get());list->SetGraphicsRootDescriptorTable(0,srvHeap->GetGPUDescriptorHandleForHeapStart());
  float constants[]{float(width),float(height),scaleX,scaleY,offsetX,offsetY,featherCinema?1.f:0.f};list->SetGraphicsRoot32BitConstants(1,7,constants,0);
  D3D12_VIEWPORT vp{0,0,(float)width,(float)height,0,1};D3D12_RECT rect{0,0,(LONG)width,(LONG)height};list->RSSetViewports(1,&vp);list->RSSetScissorRects(1,&rect);list->OMSetRenderTargets(1,&handle,FALSE,nullptr);list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);list->DrawInstanced(3,1,0,0);
 }
 void retainInFlight(){root.Detach();pipeline.Detach();srvHeap.Detach();rtvHeap.Detach();}
};
