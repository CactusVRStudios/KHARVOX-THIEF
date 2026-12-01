// Exercise the production replacement draw on D3D12 WARP, including restoring
// the native index view for the next draw. No game process or headset needed.
#include "../src/body_visibility.cpp"
#include <dxgi1_4.h>
#include <d3dcompiler.h>
#include <cassert>
#include <cstdio>
#include "body-draw-hook-fixture.hpp"
void logf(const char*,...){}
namespace thief {bool suppressReloadPartDraw(uintptr_t,uint64_t){return false;}}
template<size_t N,class T>void put(std::array<unsigned char,N>& b,size_t offset,T v){assert(offset+sizeof(v)<=N);memcpy(b.data()+offset,&v,sizeof(v));}
static void ok(HRESULT hr){assert(SUCCEEDED(hr));}
int main(int argc,char** argv){
 using namespace thief;
 bodyLayout=argc>1&&std::string_view(argv[1])=="tll"?tllBody:u4Body;
 SetEnvironmentVariableA("THIEF_BODY_VISIBILITY","hands_only");
 ComPtr<IDXGIFactory4> factory;ok(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
 ComPtr<IDXGIAdapter> warp;ok(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)));
 ComPtr<ID3D12Device> device;ok(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)));
 D3D12_COMMAND_QUEUE_DESC qd{};ComPtr<ID3D12CommandQueue> queue;ok(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue)));
 ComPtr<ID3D12CommandAllocator> allocator;ok(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)));
 ComPtr<ID3D12GraphicsCommandList> list;ok(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)));
 D3D12_ROOT_SIGNATURE_DESC rd{};rd.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
 ComPtr<ID3DBlob> rootBytes,error;ok(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&rootBytes,&error));
 ComPtr<ID3D12RootSignature> root;ok(device->CreateRootSignature(0,rootBytes->GetBufferPointer(),rootBytes->GetBufferSize(),IID_PPV_ARGS(&root)));
 const char shader[]=R"(
 struct V { float4 p:SV_Position; float4 c:COLOR0; };
 V vs(uint id:SV_VertexID){
  float2 p[6]={float2(-.9,-.8),float2(-.5,.8),float2(-.1,-.8),float2(.1,-.8),float2(.5,.8),float2(.9,-.8)};
  V v; v.p=float4(p[id],0,1);v.c=id<3?float4(1,0,0,1):float4(0,1,0,1);return v;
 }
 float4 ps(V v):SV_Target {return v.c;}
 )";
 ComPtr<ID3DBlob> vs,ps;ok(D3DCompile(shader,sizeof(shader),nullptr,nullptr,nullptr,"vs","vs_5_0",0,0,&vs,&error));ok(D3DCompile(shader,sizeof(shader),nullptr,nullptr,nullptr,"ps","ps_5_0",0,0,&ps,&error));
 D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};pd.pRootSignature=root.Get();pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()};pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
 pd.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;pd.SampleMask=UINT_MAX;
 pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;pd.RasterizerState.DepthClipEnable=TRUE;
 pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;pd.NumRenderTargets=1;pd.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;pd.SampleDesc.Count=1;
 ComPtr<ID3D12PipelineState> pso;ok(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&pso)));
 auto buffer=[&](UINT64 size,D3D12_HEAP_TYPE type,D3D12_RESOURCE_STATES state){
  D3D12_HEAP_PROPERTIES hp{};hp.Type=type;D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=size;d.Height=1;d.DepthOrArraySize=1;d.MipLevels=1;d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  ComPtr<ID3D12Resource> r;ok(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,state,nullptr,IID_PPV_ARGS(&r)));return r;
 };
 auto ib=buffer(12,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);void* ptr{};ok(ib->Map(0,nullptr,&ptr));const uint16_t indices[]{0,1,2,3,4,5};memcpy(ptr,indices,12);ib->Unmap(0,nullptr);
 D3D12_INDEX_BUFFER_VIEW view{ib->GetGPUVirtualAddress(),12,DXGI_FORMAT_R16_UINT};
 D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=64;td.Height=32;td.DepthOrArraySize=1;td.MipLevels=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;td.SampleDesc.Count=1;td.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
 D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;ComPtr<ID3D12Resource> target;ok(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&target)));
 D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=1;ComPtr<ID3D12DescriptorHeap> heap;ok(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)));const auto rtv=heap->GetCPUDescriptorHandleForHeapStart();device->CreateRenderTargetView(target.Get(),nullptr,rtv);
 auto rb=buffer(4*8192,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
 std::array<unsigned char,0x200> actor{},drawable{};std::array<unsigned char,32> handle{},mesh{};std::array<unsigned char,8> slot{};std::array<unsigned char,0x400> submesh{};std::array<unsigned char,0xb0> args{};std::array<unsigned char,0x50> frame{};
 constexpr uintptr_t owner=0x12345000,records=0x23456000,descriptor=0x34567000;
 put(handle,8,reinterpret_cast<uintptr_t>(actor.data()));put(actor,0xbc,17u);put(actor,0x198,reinterpret_cast<uintptr_t>(mesh.data()));put(mesh,8,records);put(slot,0,reinterpret_cast<uintptr_t>(drawable.data()));put(drawable,0x1d0,owner);put(submesh,0,6u);put(submesh,bodyLayout.count,6u);put(submesh,bodyLayout.owner,owner);put(submesh,bodyLayout.descriptor,descriptor);
 auto state=std::make_shared<Profile>();state->handle=reinterpret_cast<uintptr_t>(handle.data());state->generation=17;state->mesh=reinterpret_cast<uintptr_t>(mesh.data());
 auto part=std::make_shared<Part>();part->supported=true;part->originalCount=6;part->indices={3,4,5};part->mesh=owner;part->descriptor=descriptor;part->records=records;part->slot=reinterpret_cast<uintptr_t>(slot.data());part->drawable=reinterpret_cast<uintptr_t>(drawable.data());state->parts.emplace(reinterpret_cast<uintptr_t>(submesh.data()),part);profile.store(state);imageBase=0x100000;
 D3D12_VIEWPORT viewport{0,0,64,32,0,1};D3D12_RECT scissor{0,0,64,32};list->SetPipelineState(pso.Get());list->SetGraphicsRootSignature(root.Get());list->RSSetViewports(1,&viewport);list->RSSetScissorRects(1,&scissor);list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
 auto snapshot=[&](unsigned n){
  D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={target.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&barrier);
  D3D12_TEXTURE_COPY_LOCATION dest{};dest.pResource=rb.Get();dest.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dest.PlacedFootprint.Offset=n*8192;dest.PlacedFootprint.Footprint={DXGI_FORMAT_R8G8B8A8_UNORM,64,32,1,256};D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=target.Get();src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dest,0,0,0,&src,nullptr);
  std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);list->ResourceBarrier(1,&barrier);
 };
 for(unsigned batch=0;batch<2;++batch){
  const float black[]{0,0,0,1};list->ClearRenderTargetView(rtv,black,0,nullptr);list->IASetIndexBuffer(&view);
  BodyDrawHookFixture fixture(batch!=0,imageBase+bodyLayout.batchCaller,batch?drawBatched:draw);
  assert(fixture.run(reinterpret_cast<uintptr_t>(submesh.data()),list.Get(),&view)==0x12345678);snapshot(batch*2);
  list->DrawIndexedInstanced(3,1,0,0,0);snapshot(batch*2+1);
 }
 ok(list->Close());ID3D12CommandList* lists[]{list.Get()};queue->ExecuteCommandLists(1,lists);
 ComPtr<ID3D12Fence> fence;ok(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);assert(event);ok(queue->Signal(fence.Get(),1));ok(fence->SetEventOnCompletion(1,event));assert(WaitForSingleObject(event,10000)==WAIT_OBJECT_0);CloseHandle(event);
 ok(rb->Map(0,nullptr,&ptr));auto* pixels=static_cast<unsigned char*>(ptr);
 for(unsigned n=0;n<4;++n){const auto left=pixels+n*8192+16*256+16*4,right=pixels+n*8192+16*256+48*4;assert(left[0]==(n%2?255:0)&&left[1]==0);assert(right[0]==0&&right[1]==255);}
 rb->Unmap(0,nullptr);
 puts("PASS: both installed native draw hooks preserve their epilogues, render only selected indices, then restore the original index buffer; verified D3D12 WARP pixels.");
}
