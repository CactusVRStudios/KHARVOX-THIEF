#pragma once
#include <string>
#include <cstdio>

// On-demand native final-output readback, using the existing capture queue and
// fence. Never blocks the GPU and never changes game or XR pixels. Create
// <run.log>.present-request to save one image (at most four per process).
struct PresentReadback {
 ComPtr<ID3D12Resource> buffer;
 D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
 UINT64 bytes{},ready{};
 unsigned count{};
 ULONGLONG lastPoll{};
 std::wstring prefix;
 std::wstring requestSuffix{L".present-request"},outputSuffix{L".present-"};
 void poll(ID3D12Fence* fence){
  if(!buffer||!ready||fence->GetCompletedValue()<ready)return;
  void* data{};D3D12_RANGE range{0,SIZE_T(bytes)};
  if(SUCCEEDED(buffer->Map(0,&range,&data))){
   auto name=prefix+outputSuffix+std::to_wstring(count)+L".raw";
   HANDLE file=CreateFileW(name.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
   bool ok=false;
   if(file!=INVALID_HANDLE_VALUE){
    const uint32_t header[]{0x31434854,footprint.Footprint.Width,footprint.Footprint.Height,footprint.Footprint.RowPitch,uint32_t(footprint.Footprint.Format)};DWORD written{};
    ok=WriteFile(file,header,sizeof(header),&written,nullptr)&&written==sizeof(header);
    ok=ok&&WriteFile(file,data,DWORD(bytes),&written,nullptr)&&written==bytes;CloseHandle(file);
   }
   D3D12_RANGE none{};buffer->Unmap(0,&none);
   logf("native final output saved=%d capture=%u size=%ux%u format=%u fence=%llu",ok,count,footprint.Footprint.Width,footprint.Footprint.Height,footprint.Footprint.Format,ready);
  }
  buffer.Reset();ready=0;
 }
 // Cinema capture already supplies COPY_SOURCE. During projection there is no
 // cinema copy; transition only for an actual requested diagnostic readback.
 bool takeRequest(){
  if(buffer||count>=4||GetTickCount64()-lastPoll<1000)return false;
  lastPoll=GetTickCount64();
  if(prefix.empty()){wchar_t path[32768]{};if(!GetEnvironmentVariableW(L"THIEF_LOG",path,32768))return false;prefix=path;}
  auto request=prefix+requestSuffix;
  return GetFileAttributesW(request.c_str())!=INVALID_FILE_ATTRIBUTES&&DeleteFileW(request.c_str());
 }
 void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* source,UINT64 fenceValue,D3D12_RESOURCE_STATES sourceState=D3D12_RESOURCE_STATE_COPY_SOURCE){
  if(takeRequest())recordRequested(device,list,source,fenceValue,sourceState);
 }
 void recordRequested(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* source,UINT64 fenceValue,D3D12_RESOURCE_STATES sourceState){
  if(buffer||count>=4)return;
  auto desc=source->GetDesc();
  if(desc.SampleDesc.Count!=1)return;
  device->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
  if(!bytes||bytes>512ull*1024*1024)return;
  D3D12_RESOURCE_DESC read{};read.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;read.Width=bytes;read.Height=1;read.DepthOrArraySize=1;read.MipLevels=1;read.SampleDesc.Count=1;read.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
  if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&read,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&buffer))))return;
  D3D12_TEXTURE_COPY_LOCATION from{};from.pResource=source;from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  D3D12_TEXTURE_COPY_LOCATION to{};to.pResource=buffer.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprint;
  auto transition=barrier(source,sourceState,D3D12_RESOURCE_STATE_COPY_SOURCE);
  if(sourceState!=D3D12_RESOURCE_STATE_COPY_SOURCE)list->ResourceBarrier(1,&transition);
  list->CopyTextureRegion(&to,0,0,0,&from,nullptr);ready=fenceValue;++count;
  if(sourceState!=D3D12_RESOURCE_STATE_COPY_SOURCE){std::swap(transition.Transition.StateBefore,transition.Transition.StateAfter);list->ResourceBarrier(1,&transition);}
 }
};
