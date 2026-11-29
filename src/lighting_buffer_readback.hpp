#pragma once
#include <d3dcompiler.h>

namespace thief {
// Diagnostic-only snapshot through the same NON_PIXEL_SHADER_RESOURCE access
// as deferred lighting. The engine's pooled light buffers are not in this
// recorder's barrier tracker, so do not invent COPY_SOURCE transitions for them.
class LightingBufferReadback {
 template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
 inline static Ptr<ID3D12RootSignature> root;
 inline static Ptr<ID3D12PipelineState> pso;
 static bool initialize(ID3D12Device* device){
  if(pso)return true;
  const char* code=R"(
ByteAddressBuffer lights:register(t0); ByteAddressBuffer counts:register(t1);
ByteAddressBuffer indices:register(t2); ByteAddressBuffer constants:register(t3);
RWByteAddressBuffer result:register(u0);
cbuffer Sizes:register(b0){uint a;uint b;uint c;uint d;}
[numthreads(64,1,1)] void main(uint3 tid:SV_DispatchThreadID){
 uint i=tid.x, v=0; if(i>=a+b+c+d)return;
 if(i<a)v=lights.Load(i*4);else if(i<a+b)v=counts.Load((i-a)*4);
 else if(i<a+b+c)v=indices.Load((i-a-b)*4);else v=constants.Load((i-a-b-c)*4);
 result.Store(i*4,v);
})";
  Ptr<ID3DBlob> shader,blob,error;
  if(FAILED(D3DCompile(code,strlen(code),"THIEF lighting diagnostic",nullptr,nullptr,"main","cs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&shader,&error)))return false;
  D3D12_ROOT_PARAMETER parameters[6]{};
  for(unsigned i=0;i<4;++i){parameters[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;parameters[i].Descriptor.ShaderRegister=i;}
  parameters[4].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
  parameters[5].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;parameters[5].Constants={0,0,4};
  D3D12_ROOT_SIGNATURE_DESC desc{6,parameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
  if(FAILED(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error))||
     FAILED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root))))return false;
  D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};pipeline.pRootSignature=root.Get();pipeline.CS={shader->GetBufferPointer(),shader->GetBufferSize()};
  return SUCCEEDED(device->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&pso)));
 }
public:
 static bool record(safetyhook::Context& c,uintptr_t prepared,ID3D12GraphicsCommandList* list,Ptr<ID3D12Resource>& output,std::array<unsigned,4>& sizes){
  uintptr_t wrapper{},nativeRoot{},nativeShader{};
  // These are the final native bindings, after all deferred permutations.
  struct RootArg{uint64_t value;uint32_t count,offset,index,type;};
  std::array<RootArg,2> args{};uint64_t cbv{};
  if(!readField(c.r14+0xb8,wrapper)||!readField(wrapper,nativeRoot)||!nativeRoot||
     !readField(c.r14+0xb0,nativeShader)||!nativeShader||!readField(c.rbp-0x58,args)||
     !readField(c.rbp+0x438,cbv)||!cbv)return false;
  for(const auto& a:args)if(a.type>1||!a.value||a.index>1)return false;
  std::array<uint64_t,4> addresses{};std::array<Ptr<ID3D12Resource>,3> sources;
  for(unsigned i=0;i<3;++i){uintptr_t resource{};uint32_t offset{},stride{},count{};const auto p=prepared+0x78+i*32;
   if(!readField(p,resource)||!resource||!readField(p+16,offset)||!readField(p+20,stride)||!readField(p+24,count))return false;
   auto* r=reinterpret_cast<ID3D12Resource*>(resource);const auto d=r->GetDesc();
   const uint64_t bytes=uint64_t(stride)*count;
   if(d.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER||!bytes||bytes%4||bytes>4*1024*1024||offset+bytes>d.Width)return false;
   sources[i]=r;addresses[i]=r->GetGPUVirtualAddress()+offset;sizes[i]=unsigned(bytes/4);
  }
  addresses[3]=cbv;sizes[3]=0x3d0/4;
  Ptr<ID3D12Device> device;if(FAILED(list->GetDevice(IID_PPV_ARGS(&device)))||!initialize(device.Get()))return false;
  D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=4ull*(sizes[0]+sizes[1]+sizes[2]+sizes[3]);d.Height=1;
  d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;d.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
  D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
  if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&output))))return false;
  list->SetComputeRootSignature(root.Get());list->SetPipelineState(pso.Get());
  for(unsigned i=0;i<4;++i)list->SetComputeRootShaderResourceView(i,addresses[i]);
  list->SetComputeRootUnorderedAccessView(4,output->GetGPUVirtualAddress());list->SetComputeRoot32BitConstants(5,4,sizes.data(),0);
  list->Dispatch((UINT(d.Width/4)+63)/64,1,1);
  // Heaps and graphics state were never changed. Restore the native compute
  // signature/tables and final permutation index, then its exact cached PSO.
  list->SetComputeRootSignature(reinterpret_cast<ID3D12RootSignature*>(nativeRoot));
  for(const auto& a:args)list->SetComputeRootDescriptorTable(a.index,{a.value});
  uint32_t mode{};readField(c.rsp+0x64,mode);if(mode>15)list->SetComputeRoot32BitConstant(2,18,0);
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  reinterpret_cast<void(*)(uintptr_t)>(base+0x15b1880)(c.r14);
  return true;
 }
};
}
