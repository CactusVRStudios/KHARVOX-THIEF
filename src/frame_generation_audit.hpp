#pragma once
// Bounded, opt-in readback of the ACTUAL converted NGX guides. No extra render
// or GPU wait: the owner's existing generation fence retires these copies.
#include "frame_generation.hpp"
#include "framegen/bridge.hpp"
#include "common/mat4.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <vector>
namespace thief {
class FrameGenerationAudit {
 static constexpr unsigned Grid=8,Count=Grid*Grid,Stride=1024,Bytes=Count*Stride;
 struct Eye {
  Microsoft::WRL::ComPtr<ID3D12Resource> readback;
  std::array<unsigned char,0x400> current{},previous{};
  std::array<float,2> scale{};
  uint64_t pair{},frame{};unsigned width{},height{};bool pending{};
 };
 std::array<Eye,2> eyes;
 unsigned rounds{};uint64_t lastPair{};
 bool enabled=[] {wchar_t v[2]{};GetEnvironmentVariableW(L"THIEF_FG_INPUT_AUDIT",v,2);return v[0]==L'1';}();
 static circlevr::Mat4 matrix(const std::array<unsigned char,0x400>& b,size_t offset){circlevr::Mat4 m;memcpy(m.m.data(),b.data()+offset,64);return m;}
 static unsigned coordinate(unsigned k,unsigned extent){return (2*k+1)*extent/(2*Grid);}
 static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,bool copying){
  D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
   copying?D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_COPY_SOURCE,
   copying?D3D12_RESOURCE_STATE_COPY_SOURCE:D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};list->ResourceBarrier(1,&b);
 }
 static double median(std::vector<double> v){if(v.empty())return 0;std::sort(v.begin(),v.end());return v[v.size()/2];}
public:
 void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* depth,ID3D12Resource* motion,
             const FrameGenerationInput& current,const FrameGenerationInput* previous,const circle::fg::Camera& camera,uint64_t pair,uint64_t frame,unsigned eye){
  if(!enabled||rounds>=6||!previous||pair<lastPair+120||eye>1||current.width<Grid||current.height<Grid)return;
  auto& e=eyes[eye];if(e.pending)return;
  if(!e.readback){D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
   D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=Bytes;d.Height=d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&e.readback)))){enabled=false;logf("FG guide audit unavailable: readback allocation");return;}
  }
  e.current=current.camera;e.previous=previous->camera;e.scale=camera.motionScale;e.width=current.width;e.height=current.height;e.pair=pair;e.frame=frame;e.pending=true;
  for(unsigned kind=0;kind<2;++kind){auto* source=kind?motion:depth;transition(list,source,true);
   D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=source;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   for(unsigned n=0;n<Count;++n){unsigned x=coordinate(n%Grid,e.width),y=coordinate(n/Grid,e.height);
    D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=e.readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Offset=n*Stride+kind*512;dst.PlacedFootprint.Footprint={kind?DXGI_FORMAT_R32G32_FLOAT:DXGI_FORMAT_R32_FLOAT,1,1,1,256};
    D3D12_BOX box{x,y,0,x+1,y+1,1};list->CopyTextureRegion(&dst,0,0,0,&src,&box);
   }transition(list,source,false);
  }
  if(eye==1){lastPair=pair;++rounds;}
 }
 void retire(){
  for(unsigned eye=0;eye<2;++eye){auto& e=eyes[eye];if(!e.pending)continue;e.pending=false;
   void* memory{};D3D12_RANGE range{0,Bytes};if(FAILED(e.readback->Map(0,&range,&memory)))continue;
   auto inv=circlevr::inverse(matrix(e.current,0xc0));auto current=matrix(e.current,0x290),previous=matrix(e.previous,0x290);
   std::vector<double> motionPx,cameraPx,errorPx,legacyErrorPx;unsigned invalid{};
   wchar_t name[32768]{};FILE* file{};
   if(GetEnvironmentVariableW(L"THIEF_LOG",name,32768)){auto path=std::filesystem::path(name);path.replace_extension(L"fg-guides.jsonl");_wfopen_s(&file,path.c_str(),L"a");}
   if(file)fprintf(file,"{\"pair\":%llu,\"frame\":%llu,\"eye\":%u,\"width\":%u,\"height\":%u,\"ngxScale\":[%.9g,%.9g],\"samples\":[",e.pair,e.frame,eye,e.width,e.height,e.scale[0],e.scale[1]);
   unsigned written{};
   for(unsigned n=0;n<Count;++n){float d{},mv[2];memcpy(&d,static_cast<unsigned char*>(memory)+n*Stride,4);memcpy(mv,static_cast<unsigned char*>(memory)+n*Stride+512,8);
    if(!inv||!std::isfinite(d)||d<0||d>=1||!std::isfinite(mv[0])||!std::isfinite(mv[1])){++invalid;continue;}
    unsigned x=coordinate(n%Grid,e.width),y=coordinate(n/Grid,e.height);
    auto world=*inv*circlevr::Vec4{2*(x+.5f)/e.width-1,1-2*(y+.5f)/e.height,d,1};
    auto a=current*world,b=previous*world;
    if(!std::isfinite(a.w)||!std::isfinite(b.w)||a.w<=0||b.w<=0){++invalid;continue;}
    double cx=(b.x/b.w-a.x/a.w)*.5,cy=(a.y/a.w-b.y/b.w)*.5;
    double mx=mv[0]*e.scale[0],my=mv[1]*e.scale[1];
    motionPx.push_back(std::hypot(mx*e.width,my*e.height));cameraPx.push_back(std::hypot(cx*e.width,cy*e.height));
    errorPx.push_back(std::hypot((mx-cx)*e.width,(my-cy)*e.height));
    legacyErrorPx.push_back(std::hypot((mx*e.width-cx)*e.width,(my*e.height-cy)*e.height));
    if(file){fprintf(file,"%s{\"xy\":[%u,%u],\"depth\":%.9g,\"rawMV\":[%.9g,%.9g],\"cameraUV\":[%.9g,%.9g]}",written?",":"",x,y,d,mv[0],mv[1],cx,cy);++written;}
   }
   if(file){fprintf(file,"]}\n");fclose(file);}D3D12_RANGE none{};e.readback->Unmap(0,&none);
   logf("FG guide GPU audit pair=%llu eye=%u samples=%zu invalid=%u medianMotion=%.3f cameraOnly=%.3f residual=%.3f legacyResidual=%.3f pixels; dynamic objects may differ from camera-only prediction",e.pair,eye,errorPx.size(),invalid,median(motionPx),median(cameraPx),median(errorPx),median(legacyErrorPx));
  }
 }
};
}
