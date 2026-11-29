#include "decal_surface_copy.hpp"
#include "water_resource_check.hpp"
#include <dxgi1_6.h>
#include <d3d12sdklayers.h>
#include <wrl/client.h>
#include <array>
#include <vector>
#include <stdexcept>
#include <cstdio>
#include <cstring>
using Microsoft::WRL::ComPtr;
namespace {
void need(bool yes,const char* message){if(!yes)throw std::runtime_error(message);}
void ok(HRESULT hr,const char* message){need(SUCCEEDED(hr),message);}
D3D12_RESOURCE_BARRIER barrier(ID3D12Resource* r,D3D12_RESOURCE_STATES a,D3D12_RESOURCE_STATES b){
 D3D12_RESOURCE_BARRIER result{};result.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
 result.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,a,b};return result;
}
void run(){
 // From R247 on Quest. The dry TLL level had DA0E1BCA in the old count slot.
 std::array<unsigned char,0x1000> waterContext{};
 const auto base=reinterpret_cast<uintptr_t>(waterContext.data());
 auto readWater=[&](uintptr_t address,auto& value){
  if(address<base||address-base>waterContext.size()-sizeof(value))return false;
  memcpy(&value,waterContext.data()+address-base,sizeof(value));return true;
 };
 auto store=[&](size_t offset,auto value){memcpy(waterContext.data()+offset,&value,sizeof(value));};
 uintptr_t meshes[10]{};uint32_t count{};
 store(0xf30,uint32_t(0xda0e1bca));
 need(thief::readWaterMeshList(base,true,meshes,count,readWater)&&count==0,"dry TLL frame permits primary stereo");
 for(bool legacy:{false,true}){
  const auto at=legacy?0xf90:0xf30;
  store(at,uint32_t(10));store(at+8,uintptr_t(0xaaa0));store(at+80,uintptr_t(0xbbb0));
  need(thief::readWaterMeshList(base,legacy,meshes,count,readWater)&&count==10&&meshes[0]==0xaaa0&&meshes[9]==0xbbb0,"water register and draw layouts agree for both titles");
  store(at,uint32_t(11));need(!thief::readWaterMeshList(base,legacy,meshes,count,readWater),"refuse overflowing water registration");
 }
 ComPtr<ID3D12Debug> debug;if(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))debug->EnableDebugLayer();
 ComPtr<IDXGIFactory4> factory;ok(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)),"factory");
 ComPtr<IDXGIAdapter> warp;ok(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)),"WARP");
 ComPtr<ID3D12Device> device;ok(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)),"device");
 ComPtr<ID3D12CommandQueue> queue;D3D12_COMMAND_QUEUE_DESC q{};ok(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)),"queue");
 ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> list;
 ok(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"allocator");
 ok(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)),"list");
 auto resource=[&](D3D12_RESOURCE_DESC d,D3D12_HEAP_TYPE type,D3D12_RESOURCE_STATES state){
  D3D12_HEAP_PROPERTIES heap{};heap.Type=type;ComPtr<ID3D12Resource> r;
  ok(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,state,nullptr,IID_PPV_ARGS(&r)),"resource");return r;
 };
 D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=4;d.Height=2;
 d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Format=DXGI_FORMAT_R16G16B16A16_UINT;d.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
 const auto rt=D3D12_RESOURCE_STATE_RENDER_TARGET,ps=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
 auto source=resource(d,D3D12_HEAP_TYPE_DEFAULT,rt),copy=resource(d,D3D12_HEAP_TYPE_DEFAULT,ps);
 d.Width=8;auto wrongSize=resource(d,D3D12_HEAP_TYPE_DEFAULT,ps);
 need(!thief::refreshDecalSurfaceCopy(list.Get(),source.Get(),source.Get(),rt,ps),"reject alias without recording");
 need(!thief::refreshDecalSurfaceCopy(list.Get(),source.Get(),copy.Get(),D3D12_RESOURCE_STATE_COMMON,ps),"reject unknown state");
 need(!thief::refreshDecalSurfaceCopy(list.Get(),source.Get(),wrongSize.Get(),rt,ps),"reject incompatible size");
 d={};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=4096;d.Height=d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
 auto upload=resource(d,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
 const auto object=reinterpret_cast<uintptr_t>(upload.Get());
 uintptr_t table{};memcpy(&table,upload.Get(),sizeof(table));
 need(thief::plausibleWaterBuffer(object),"accept a live D3D12 buffer");
 need(!thief::plausibleWaterBuffer(table),"reject an interface table used as an object");
 need(!thief::plausibleWaterBuffer(UINT64_C(0x3fdfe454c09a3141)),"reject recorded invalid water pointer");
 need(thief::plausibleWaterBuffer(0),"allow a native null descriptor");
 // A pool miss leaves a stale third view. It can even contain a plausible
 // COM pointer from an earlier allocation, so pointer validation is insufficient.
 std::array<unsigned char,0x1808> mesh;
 mesh.fill(0x55);
 memcpy(mesh.data()+0x17e0,&object,sizeof(object));
 const auto liveMesh=mesh;
 need(!thief::discardFailedWaterAllocation(mesh.data(),1)&&mesh==liveMesh,"keep successful water allocation");
 auto emptyMesh=liveMesh;
 std::fill_n(emptyMesh.begin()+0x16e4,4,0);
 std::fill(emptyMesh.begin()+0x17a0,emptyMesh.begin()+0x1800,0);
 need(thief::discardFailedWaterAllocation(mesh.data(),0)&&mesh==emptyMesh,"discard all failed water views and draw count only");
 auto readback=resource(d,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
 std::array<std::array<uint16_t,32>,3> patterns{};
 void* mapped{};D3D12_RANGE none{};ok(upload->Map(0,&none,&mapped),"upload map");
 for(unsigned pass=0;pass<3;++pass){
  for(unsigned i=0;i<32;++i)patterns[pass][i]=uint16_t(101+pass*1000+i*19);
  for(unsigned row=0;row<2;++row)memcpy(static_cast<unsigned char*>(mapped)+pass*512+row*256,patterns[pass].data()+row*16,32);
 }
 upload->Unmap(0,nullptr);
 D3D12_RESOURCE_STATES copyState=ps;
 auto download=[&](ID3D12Resource* r,UINT64 offset,D3D12_RESOURCE_STATES state){
  auto b=barrier(r,state,D3D12_RESOURCE_STATE_COPY_SOURCE);list->ResourceBarrier(1,&b);
  D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=r;from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  to.pResource=readback.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint={offset,{DXGI_FORMAT_R16G16B16A16_UINT,4,2,1,256}};
  list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
  b=barrier(r,D3D12_RESOURCE_STATE_COPY_SOURCE,state);list->ResourceBarrier(1,&b);
 };
 // Eye0, eye1, then a later frame: the destination starts stale after each
 // source update. The second call uses combined native read-state flags.
 for(unsigned pass=0;pass<3;++pass){
  auto b=barrier(source.Get(),rt,D3D12_RESOURCE_STATE_COPY_DEST);list->ResourceBarrier(1,&b);
  D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=upload.Get();from.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
  from.PlacedFootprint={pass*512ull,{DXGI_FORMAT_R16G16B16A16_UINT,4,2,1,256}};
  to.pResource=source.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
  b=barrier(source.Get(),D3D12_RESOURCE_STATE_COPY_DEST,rt);list->ResourceBarrier(1,&b);
  if(pass==1){const auto next=D3D12_RESOURCE_STATES(ps|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);b=barrier(copy.Get(),copyState,next);list->ResourceBarrier(1,&b);copyState=next;}
  need(thief::refreshDecalSurfaceCopy(list.Get(),source.Get(),copy.Get(),rt,copyState),"record current surface copy");
  download(copy.Get(),pass*1024,copyState);download(source.Get(),pass*1024+512,rt);
 }
 ok(list->Close(),"close");ID3D12CommandList* lists[]{list.Get()};queue->ExecuteCommandLists(1,lists);
 ComPtr<ID3D12Fence> fence;ok(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"fence");
 ok(queue->Signal(fence.Get(),1),"signal");HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);need(event!=nullptr,"event");
 ok(fence->SetEventOnCompletion(1,event),"completion");need(WaitForSingleObject(event,10000)==WAIT_OBJECT_0,"GPU timeout");CloseHandle(event);
 D3D12_RANGE range{0,3072};ok(readback->Map(0,&range,&mapped),"readback map");
 for(unsigned pass=0;pass<3;++pass)for(unsigned which=0;which<2;++which)for(unsigned row=0;row<2;++row)
  need(!memcmp(static_cast<unsigned char*>(mapped)+pass*1024+which*512+row*256,patterns[pass].data()+row*16,32),
   "fresh normals per eye/frame; source preserved");
 readback->Unmap(0,&none);
 ComPtr<ID3D12InfoQueue> info;if(SUCCEEDED(device.As(&info)))for(UINT64 i=0;i<info->GetNumStoredMessages();++i){
  SIZE_T size{};info->GetMessage(i,nullptr,&size);std::vector<unsigned char> bytes(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
  ok(info->GetMessage(i,message,&size),"debug message");if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR){std::puts(message->pDescription);need(false,"D3D12 state validation error");}
 }
 std::printf("PASS decal surface copy: per-eye/frame readback, source preservation, native state restoration, rejection guards; D3D12 WARP debug=%d\n",bool(debug));
}
}
int main(){try{run();return 0;}catch(const std::exception& e){std::printf("FAIL %s\n",e.what());return 1;}}
