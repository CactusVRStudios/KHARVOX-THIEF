#include "shared_image.hpp"
#include "internal_graphics.hpp"
#include "cinema_room.hpp"
#include "pause_bindings_image.hpp"
#include "transport.hpp"
#include "draw_probe.hpp"
#include <wrl/client.h>
#include <d3dcompiler.h>
#include <DirectXMath.h>
#include <fstream>
#include <filesystem>
#include <vector>
#include <array>
#include <stdexcept>
#include <cstring>
#include <limits>
using Microsoft::WRL::ComPtr;
using namespace DirectX;
namespace thief {
namespace {
void require(HRESULT h,const char* why){if(FAILED(h)){logf("3D Room %s HRESULT=%08lx",why,h);throw std::runtime_error(why);}}
void xrRequire(XrResult r,const char* why){if(XR_FAILED(r)){logf("3D Room %s XR=%d",why,r);throw std::runtime_error(why);}}
D3D12_RESOURCE_BARRIER transition(ID3D12Resource* r,D3D12_RESOURCE_STATES a,D3D12_RESOURCE_STATES b){D3D12_RESOURCE_BARRIER v{};v.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;v.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,a,b};return v;}
ComPtr<ID3D12Resource> buffer(ID3D12Device* d,uint64_t bytes,D3D12_HEAP_TYPE heap,D3D12_RESOURCE_STATES state,D3D12_RESOURCE_FLAGS flags=D3D12_RESOURCE_FLAG_NONE){
 D3D12_HEAP_PROPERTIES hp{};hp.Type=heap;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=bytes;desc.Height=1;desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;desc.Flags=flags;ComPtr<ID3D12Resource> r;require(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&r)),"buffer");return r;
}
ComPtr<ID3DBlob> shader(const char* text,const char* entry,const char* profile){ComPtr<ID3DBlob> b,e;auto h=D3DCompile(text,strlen(text),"THIEF 3D Room",nullptr,nullptr,entry,profile,D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&b,&e);if(FAILED(h)&&e)logf("3D Room shader: %s",static_cast<char*>(e->GetBufferPointer()));require(h,"shader compile");return b;}
ComPtr<ID3D12RootSignature> root(ID3D12Device* d,D3D12_ROOT_PARAMETER* p,UINT count,D3D12_SHADER_VISIBILITY visibility){
 D3D12_STATIC_SAMPLER_DESC sampler{};sampler.Filter=visibility==D3D12_SHADER_VISIBILITY_PIXEL?D3D12_FILTER_ANISOTROPIC:D3D12_FILTER_MIN_MAG_MIP_LINEAR;sampler.AddressU=D3D12_TEXTURE_ADDRESS_MODE_WRAP;sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;sampler.MaxLOD=D3D12_FLOAT32_MAX;sampler.MaxAnisotropy=8;sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;sampler.ShaderVisibility=visibility;
 D3D12_ROOT_SIGNATURE_DESC desc{};desc.NumParameters=count;desc.pParameters=p;desc.NumStaticSamplers=1;desc.pStaticSamplers=&sampler;desc.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
 ComPtr<ID3DBlob> b,e;require(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&b,&e),"root serialization");ComPtr<ID3D12RootSignature> r;require(d->CreateRootSignature(0,b->GetBufferPointer(),b->GetBufferSize(),IID_PPV_ARGS(&r)),"root");return r;
}
const char* graphicsShader=R"(
Texture2D<float4> image:register(t0);SamplerState wrapClamp:register(s0);
cbuffer Draw:register(b0){row_major float4x4 mvp;float4 tint;float4 response;float4 flameOrigin;float4 flameRight;}
cbuffer Ambient:register(b1){float4 edge[24];}
struct V{float3 position:POSITION;float2 uv:TEXCOORD0;};struct P{float4 position:SV_Position;float2 uv:TEXCOORD0;float3 local:TEXCOORD1;};
float3 edgeColor(uint start,uint count,float coordinate){float f=saturate(coordinate)*count-.5;uint lo=(uint)max(0,f);uint hi=min(lo+1,count-1);return lerp(edge[start+lo].rgb,edge[start+hi].rgb,saturate(f-lo));}
float3 spill(float3 pos){
 float2 p=pos.xy-float2(0,1.24);float2 extent=float2(3.5,1.96875);
 float2 outside=max(abs(p)-extent,0);float depth=pos.z+5;
 float fade=exp(-dot(outside,outside)/.65-depth*depth/1.2);
 float x=(p.x+extent.x)/(2*extent.x),y=(extent.y-p.y)/(2*extent.y);
 float3 h=edgeColor(p.y>0?0:8,8,x);float3 v=edgeColor(p.x<0?16:20,4,y);
 float dh=abs(abs(p.y)-extent.y),dv=abs(abs(p.x)-extent.x);
 return lerp(h,v,saturate(.5+(dh-dv)*2))*fade*.035;
}
P vs(V v){P p;float3 pos=v.position;
 if(response.z>2.5){float h=1-v.uv.y;float sway=.035*sin(response.y*3.1+h*5+flameOrigin.x)*h*h;
  pos=flameOrigin.xyz+flameRight.xyz*((v.uv.x-.5)*2*flameOrigin.w+sway)+float3(0,(.5-v.uv.y)*2*flameRight.w,0);}
 p.position=mul(float4(pos,1),mvp);p.uv=v.uv;p.local=pos;return p;}
float4 ps(P p):SV_Target{
 float2 uv=p.uv;float flicker=1;
 if(response.w>0){
  // The Amiga canvas is 4:3 on a 16:9 screen.
  uv.x=(uv.x-.5)*(16./9.)/(4./3.)+.5;
  if(uv.x<0||uv.x>1)return float4(0,0,0,1);
  return float4(image.Sample(wrapClamp,uv).rgb,1);
 }
 if(response.z>2.5){float h=1-uv.y;uv.x+=.018*sin(h*13-response.y*4+flameOrigin.x)*h;uv.y+=.008*sin(h*17-response.y*6)*h;
  clip(min(min(uv.x,1-uv.x),min(uv.y,1-uv.y)));flicker=.94+.045*sin(response.y*5.7+flameOrigin.x)+.025*sin(response.y*11.3);}
 float4 tex=image.Sample(wrapClamp,uv);float3 color=max(0,tex.rgb*tint.rgb*response.x*flicker);
 if(response.z<.5&&abs(p.local.z+5)<3)color+=tex.rgb*tint.rgb*spill(p.local);
 if(response.z>2.5){clip(tex.a-.004);return float4(color*tex.a,tex.a);}return float4(color,1);}
)";
const char* luminanceShader=R"(
Texture2D<float4> source:register(t0);RWStructuredBuffer<float> output:register(u0);SamplerState sampleClamp:register(s0);
cbuffer Sample:register(b0){float4 rect;uint encoding;float unused;}
groupshared float3 total[256];
[numthreads(256,1,1)]void cs(uint id:SV_GroupIndex,uint3 group:SV_GroupID){float3 sum=0;
 uint zone=group.x-1;uint count=group.x==0?2304:64;
 for(uint i=id;i<count;i+=256){float2 uv;
  if(group.x==0){uv=(float2(i%64,i/64)+.5)/float2(64,36);uv=uv*float2(.92,.8)+float2(.04,.1);}
  else {float2 q=(float2(i%8,i/8)+.5)/8.;
   if(zone<16)uv=float2((zone%8+q.x)/8.,zone<8?.015+q.y*.07:.915+q.y*.07);
   else uv=float2(zone<20?.015+q.x*.055:.93+q.x*.055,(zone%4+q.y)/4.);}
  float3 c=source.SampleLevel(sampleClamp,rect.xy+uv*rect.zw,0).rgb;
  if(encoding==2){c=max(0,c);c=c/(1+c);}else if(encoding==0){c=saturate(c);c=lerp(pow((c+.055)/1.055,2.4),c/12.92,step(c,.04045));}
  sum+=all(isfinite(c))?saturate(c):0;
 }
 total[id]=sum;GroupMemoryBarrierWithGroupSync();
 for(uint stepSize=128;stepSize>0;stepSize>>=1){if(id<stepSize)total[id]+=total[id+stepSize];GroupMemoryBarrierWithGroupSync();}
 if(id==0){float3 c=total[0]/count;if(group.x==0)output[0]=dot(c,float3(.2126,.7152,.0722));
  else {output[1+zone*4]=c.r;output[2+zone*4]=c.g;output[3+zone*4]=c.b;output[4+zone*4]=0;}}
})";
}
struct CinemaRoom::Impl {
 ComPtr<ID3D12Device> device;ComPtr<ID3D12CommandQueue> queue;
 ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> list;
 ComPtr<ID3D12Fence> fence;HANDLE event{};uint64_t serial{};bool safe{true},externalPending{};
 ComPtr<ID3D12RootSignature> drawRoot,lumRoot;ComPtr<ID3D12PipelineState> drawPso,flamePso,lumPso;
 ComPtr<ID3D12DescriptorHeap> textures,rtvs,dsvs,lumHeap;
 ComPtr<ID3D12Resource> depth,msaaColor,lumOutput,lumReadback,heldSource,ambientBuffer;
 std::vector<ComPtr<ID3D12Resource>> textureResources,uploads;
 struct Draw {ComPtr<ID3D12Resource> vertices,indices;D3D12_VERTEX_BUFFER_VIEW vb{};D3D12_INDEX_BUFFER_VIEW ib{};uint32_t count{},texture{},channel{};float color[4]{};XMFLOAT4 flameOrigin{};float flameHalfHeight{};bool standby{};};
 std::vector<Draw> draws;UINT width{},height{},srvStep{},rtvStep{},samples{1};uint32_t triangleCount{},textureCount{};DXGI_FORMAT format{};
 PFN_xrCreateSwapchain create{};PFN_xrEnumerateSwapchainImages enumerate{};PFN_xrAcquireSwapchainImage acquire{};PFN_xrWaitSwapchainImage wait{};PFN_xrReleaseSwapchainImage release{};PFN_xrDestroySwapchain destroy{};
 XrSwapchain swap[2]{};std::vector<XrSwapchainImageD3D12KHR> images[2];XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};std::array<XrCompositionLayerProjectionView,2> views{};
 RoomBrightness brightness;RoomAmbilight ambilight;RoomGains current{roomGains(.04f)};
 double animationTime{};bool animate{true};
 ~Impl(){for(auto s:swap)if(s&&destroy)destroy(s);if(event)CloseHandle(event);}
 void begin(){require(allocator->Reset(),"allocator reset");require(list->Reset(allocator.Get(),nullptr),"list reset");}
 void submit(){require(list->Close(),"close");ID3D12CommandList* l[]{list.Get()};safe=false;queue->ExecuteCommandLists(1,l);require(queue->Signal(fence.Get(),++serial),"signal");require(fence->SetEventOnCompletion(serial,event),"event");if(WaitForSingleObject(event,2000)!=WAIT_OBJECT_0)throw std::runtime_error("3D Room GPU timeout; resources retained");safe=true;heldSource.Reset();}
 void heap(ComPtr<ID3D12DescriptorHeap>& result,D3D12_DESCRIPTOR_HEAP_TYPE type,UINT n,bool visible=false){D3D12_DESCRIPTOR_HEAP_DESC h{};h.Type=type;h.NumDescriptors=n;h.Flags=visible?D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE:D3D12_DESCRIPTOR_HEAP_FLAG_NONE;require(device->CreateDescriptorHeap(&h,IID_PPV_ARGS(&result)),"descriptor heap");}
 ComPtr<ID3D12Resource> uploadBuffer(const void* bytes,size_t size,D3D12_RESOURCE_STATES final){
  auto up=buffer(device.Get(),size,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);void* p{};D3D12_RANGE none{};require(up->Map(0,&none,&p),"upload map");memcpy(p,bytes,size);up->Unmap(0,nullptr);
  auto dst=buffer(device.Get(),size,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST);list->CopyBufferRegion(dst.Get(),0,up.Get(),0,size);auto b=transition(dst.Get(),D3D12_RESOURCE_STATE_COPY_DEST,final);list->ResourceBarrier(1,&b);uploads.push_back(up);return dst;
 }
 void texture(BindingsImage image,UINT index){
  std::vector<BindingsImage> mip; mip.push_back(std::move(image));
  float decode[256];uint8_t encode[4097];for(unsigned i=0;i<256;++i){float s=i/255.f;decode[i]=s<=.04045f?s/12.92f:std::pow((s+.055f)/1.055f,2.4f);}for(unsigned i=0;i<=4096;++i){float v=i/4096.f;encode[i]=uint8_t(std::clamp(std::lround(255*(v<=.0031308f?v*12.92f:1.055f*std::pow(v,1/2.4f)-.055f)),0l,255l));}
  while(mip.back().width>1||mip.back().height>1){const auto& old=mip.back();BindingsImage n;n.width=std::max(1u,old.width/2);n.height=std::max(1u,old.height/2);n.rgba.resize(size_t(n.width)*n.height*4);
   for(unsigned y=0;y<n.height;++y)for(unsigned x=0;x<n.width;++x){const size_t o=(size_t(y)*n.width+x)*4;float rgb[3]{},alpha=0;
    for(unsigned dy=0;dy<2;++dy)for(unsigned dx=0;dx<2;++dx){const auto at=(size_t(std::min(old.height-1,y*2+dy))*old.width+std::min(old.width-1,x*2+dx))*4;const float a=old.rgba[at+3]/255.f;alpha+=a;for(unsigned c=0;c<3;++c)rgb[c]+=decode[old.rgba[at+c]]*a;}
    for(unsigned c=0;c<3;++c)n.rgba[o+c]=encode[std::clamp(int((alpha>0?rgb[c]/alpha:0)*4096+.5f),0,4096)];n.rgba[o+3]=uint8_t(std::clamp(int(alpha*63.75f+.5f),0,255));}mip.push_back(std::move(n));
  }
  D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=mip[0].width;d.Height=mip[0].height;d.DepthOrArraySize=1;d.MipLevels=UINT16(mip.size());d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.SampleDesc.Count=1;
  D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;ComPtr<ID3D12Resource> tex;require(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&tex)),"texture");
  std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> fp(mip.size());UINT64 size{};device->GetCopyableFootprints(&d,0,UINT(mip.size()),0,fp.data(),nullptr,nullptr,&size);auto upload=buffer(device.Get(),size,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);uint8_t* p{};D3D12_RANGE none{};require(upload->Map(0,&none,reinterpret_cast<void**>(&p)),"texture map");
  for(UINT i=0;i<mip.size();++i){for(UINT y=0;y<mip[i].height;++y)memcpy(p+fp[i].Offset+size_t(y)*fp[i].Footprint.RowPitch,mip[i].rgba.data()+size_t(y)*mip[i].width*4,size_t(mip[i].width)*4);D3D12_TEXTURE_COPY_LOCATION dst{tex.Get(),D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};dst.SubresourceIndex=i;D3D12_TEXTURE_COPY_LOCATION src{upload.Get(),D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};src.PlacedFootprint=fp[i];list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);}
  upload->Unmap(0,nullptr);uploads.push_back(upload);auto b=transition(tex.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);list->ResourceBarrier(1,&b);
  D3D12_SHADER_RESOURCE_VIEW_DESC s{};s.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;s.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;s.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;s.Texture2D.MipLevels=UINT(mip.size());auto h=textures->GetCPUDescriptorHandleForHeapStart();h.ptr+=size_t(index)*srvStep;device->CreateShaderResourceView(tex.Get(),&s,h);textureResources.push_back(tex);
 }
 ComPtr<ID3D12Resource> introTexture,introUpload;
 void uploadIntro(const uint32_t* pixels){
  constexpr UINT width=640,height=480,pitch=width*4;
  static_assert(pitch%D3D12_TEXTURE_DATA_PITCH_ALIGNMENT==0);
  if(!introTexture){
   D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   desc.Width=width;desc.Height=height;desc.DepthOrArraySize=desc.MipLevels=1;
   desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;desc.SampleDesc.Count=1;
   D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
   require(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,nullptr,IID_PPV_ARGS(&introTexture)),"intro texture");
   auto slot=textures->GetCPUDescriptorHandleForHeapStart();
   slot.ptr+=size_t(textureCount+1)*srvStep;
   device->CreateShaderResourceView(introTexture.Get(),nullptr,slot);
   introUpload=buffer(device.Get(),pitch*height,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
  }
  void* mapped{};D3D12_RANGE noRead{};
  require(introUpload->Map(0,&noRead,&mapped),"intro frame upload");
  memcpy(mapped,pixels,pitch*height);introUpload->Unmap(0,nullptr);
  auto barrier=transition(introTexture.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
  list->ResourceBarrier(1,&barrier);
  D3D12_TEXTURE_COPY_LOCATION dst{introTexture.Get(),D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
  D3D12_TEXTURE_COPY_LOCATION src{introUpload.Get(),D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
  src.PlacedFootprint.Footprint={DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,width,height,1,pitch};
  list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
  std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
  list->ResourceBarrier(1,&barrier);
 }
 void recordSample(ID3D12GraphicsCommandList* cmd,const RoomSample& input){
  auto desc=input.texture->GetDesc();if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||desc.SampleDesc.Count!=1)throw std::runtime_error("3D Room luminance input");
  D3D12_SHADER_RESOURCE_VIEW_DESC srv{};srv.Format=input.viewFormat==DXGI_FORMAT_UNKNOWN?desc.Format:input.viewFormat;srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;srv.Texture2D.MipLevels=1;device->CreateShaderResourceView(input.texture,&srv,lumHeap->GetCPUDescriptorHandleForHeapStart());
  auto b=transition(input.texture,input.state,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);thief::imageBarrier(cmd,b);
  ID3D12DescriptorHeap* h[]{lumHeap.Get()};cmd->SetDescriptorHeaps(1,h);cmd->SetComputeRootSignature(lumRoot.Get());cmd->SetPipelineState(lumPso.Get());auto gpu=lumHeap->GetGPUDescriptorHandleForHeapStart();cmd->SetComputeRootDescriptorTable(0,gpu);gpu.ptr+=srvStep;cmd->SetComputeRootDescriptorTable(1,gpu);
  struct SampleConstants {float uv[4];uint32_t encoding;float pad;} c{};c.uv[2]=c.uv[3]=1;
  if(input.crop.extent.width>0&&input.crop.extent.height>0){c.uv[0]=float(input.crop.offset.x)/float(desc.Width);c.uv[1]=float(input.crop.offset.y)/desc.Height;c.uv[2]=float(input.crop.extent.width)/float(desc.Width);c.uv[3]=float(input.crop.extent.height)/desc.Height;}
  const bool srgb=srv.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB||srv.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;c.encoding=input.linearHdr?2:input.linearSdr||srgb?1:0;cmd->SetComputeRoot32BitConstants(2,6,&c,0);cmd->Dispatch(25,1,1);
  std::swap(b.Transition.StateBefore,b.Transition.StateAfter);thief::imageBarrier(cmd,b);b=transition(lumOutput.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);cmd->ResourceBarrier(1,&b);cmd->CopyBufferRegion(lumReadback.Get(),0,lumOutput.Get(),0,388);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);cmd->ResourceBarrier(1,&b);
 }
 void readSample(){float* value{};D3D12_RANGE range{0,388};require(lumReadback->Map(0,&range,reinterpret_cast<void**>(&value)),"luminance readback");brightness.sample(*value);ambilight.sample(value+1);D3D12_RANGE none{};lumReadback->Unmap(0,&none);}
};
CinemaRoom::CinemaRoom():p(std::make_unique<Impl>()){}
CinemaRoom::~CinemaRoom(){if(p&&!gpuSafe()){logf("3D Room retaining in-flight resources until process exit");p.release();}}
bool CinemaRoom::gpuSafe()const{return p&&p->safe&&!p->externalPending;}
RoomGains CinemaRoom::gains()const{return p->current;}
std::array<RoomEdgeColor,24> CinemaRoom::edgeColors()const{return p->ambilight.colors();}
unsigned CinemaRoom::sampleCount()const{return p->samples;}
void CinemaRoom::initialize(PFN_xrGetInstanceProcAddr get,XrInstance instance,XrSession session,XrSpace space,ID3D12Device* dev,ID3D12CommandQueue* q,DXGI_FORMAT format,const XrViewConfigurationView* rec,const wchar_t* path){
 prepare(dev,q,format,rec,path);attachXr(get,instance,session,space);
}
void CinemaRoom::prepare(ID3D12Device* dev,ID3D12CommandQueue* q,DXGI_FORMAT format,const XrViewConfigurationView* rec,const wchar_t* path){
 const auto started=GetTickCount64();
 auto& a=*p;a.device=dev;a.queue=q;a.format=format;
 const auto extent=roomExtent(std::min(rec[0].recommendedImageRectWidth,rec[1].recommendedImageRectWidth),std::min(rec[0].recommendedImageRectHeight,rec[1].recommendedImageRectHeight),std::min(rec[0].maxImageRectWidth,rec[1].maxImageRectWidth),std::min(rec[0].maxImageRectHeight,rec[1].maxImageRectHeight));
 a.width=extent.width;a.height=extent.height;if(a.width<64||a.height<64)throw std::runtime_error("3D Room view size");
 unsigned requested=4;char aa[8]{};if(GetEnvironmentVariableA("THIEF_ROOM_MSAA",aa,8)){if(!strcmp(aa,"1"))requested=1;else if(!strcmp(aa,"2"))requested=2;}
 D3D12_FEATURE_DATA_FORMAT_SUPPORT support{format};
 const bool resolves=SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT,&support,sizeof(support)))&&(support.Support1&D3D12_FORMAT_SUPPORT1_MULTISAMPLE_RESOLVE);
 if(resolves)for(unsigned n:{4u,2u}){if(n>requested)continue;D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS color{format,n,D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE,0},depth{DXGI_FORMAT_D32_FLOAT,n,D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE,0};
  if(SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS,&color,sizeof(color)))&&color.NumQualityLevels&&SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS,&depth,sizeof(depth)))&&depth.NumQualityLevels){a.samples=n;break;}}
 std::ifstream file(std::filesystem::path(path),std::ios::binary);if(!file)throw std::runtime_error("3D Room asset missing");auto read=[&](void* data,size_t n){if(n>64*1024*1024||!file.read(static_cast<char*>(data),n))throw std::runtime_error("3D Room asset truncated");};char magic[8];uint32_t drawCount{},textureCount{};read(magic,8);read(&drawCount,4);read(&textureCount,4);if(memcmp(magic,"THROOM01",8)||!drawCount||drawCount>32||!textureCount||textureCount>16)throw std::runtime_error("3D Room asset header");
 require(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&a.allocator)),"allocator");require(dev->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,a.allocator.Get(),nullptr,IID_PPV_ARGS(&a.list)),"list");excludeDrawList(a.list.Get());require(dev->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&a.fence)),"fence");a.event=CreateEventW(nullptr,FALSE,FALSE,nullptr);if(!a.event)throw std::runtime_error("3D Room event");a.srvStep=dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);a.rtvStep=dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
 a.heap(a.textures,D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,textureCount+2,true);a.heap(a.rtvs,D3D12_DESCRIPTOR_HEAP_TYPE_RTV,3);a.heap(a.dsvs,D3D12_DESCRIPTOR_HEAP_TYPE_DSV,1);a.heap(a.lumHeap,D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,2,true);
 uint32_t triangles=0;
 constexpr uint32_t maxRoomTriangles=350000;
 for(uint32_t i=0;i<drawCount;++i){Impl::Draw draw;uint32_t count[4];read(count,16);read(draw.color,16);const auto nv=count[0],ni=count[1];draw.texture=count[2]==UINT_MAX?textureCount:count[2];draw.channel=count[3];if(!nv||nv>500000||!ni||ni%3||ni>3*maxRoomTriangles||draw.texture>textureCount||draw.channel>3||(triangles+=ni/3)>maxRoomTriangles)throw std::runtime_error("3D Room mesh bounds");std::vector<float> v(size_t(nv)*5);std::vector<uint32_t> ix(ni);read(v.data(),v.size()*4);read(ix.data(),ix.size()*4);for(float f:v)if(!std::isfinite(f))throw std::runtime_error("3D Room invalid vertex");for(float f:draw.color)if(!std::isfinite(f)||f<0||f>100)throw std::runtime_error("3D Room invalid material");for(auto index:ix)if(index>=nv)throw std::runtime_error("3D Room invalid index");draw.vertices=a.uploadBuffer(v.data(),v.size()*4,D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);draw.indices=a.uploadBuffer(ix.data(),ix.size()*4,D3D12_RESOURCE_STATE_INDEX_BUFFER);draw.vb={draw.vertices->GetGPUVirtualAddress(),UINT(v.size()*4),20};draw.ib={draw.indices->GetGPUVirtualAddress(),UINT(ix.size()*4),DXGI_FORMAT_R32_UINT};draw.count=ni;
  if(draw.channel==3){float lo[3]{FLT_MAX,FLT_MAX,FLT_MAX},hi[3]{-FLT_MAX,-FLT_MAX,-FLT_MAX};
   for(size_t j=0;j<v.size();j+=5)for(unsigned k=0;k<3;++k){lo[k]=std::min(lo[k],v[j+k]);hi[k]=std::max(hi[k],v[j+k]);}
   draw.flameOrigin={(lo[0]+hi[0])*.5f,(lo[1]+hi[1])*.5f,(lo[2]+hi[2])*.5f,std::hypot(hi[0]-lo[0],hi[2]-lo[2])*.5f};draw.flameHalfHeight=(hi[1]-lo[1])*.5f;
  }a.draws.push_back(std::move(draw));}
 // Opaque blank display only while no movie/game image exists. It is never
 // drawn underneath/over an active game quad, so it cannot darken that image.
 {Impl::Draw blank;blank.standby=true;blank.texture=textureCount;blank.color[3]=1;
  constexpr float x=CinemaRoom::screenWidth*.5f,y=x*9/16.f,cy=CinemaRoom::screenLift,z=-CinemaRoom::screenDistance;
  const float v[]{-x,cy-y,z,0,1, x,cy-y,z,1,1, x,cy+y,z,1,0, -x,cy+y,z,0,0};const uint32_t ix[]{0,1,2,0,2,3};
  blank.vertices=a.uploadBuffer(v,sizeof(v),D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);blank.indices=a.uploadBuffer(ix,sizeof(ix),D3D12_RESOURCE_STATE_INDEX_BUFFER);
  blank.vb={blank.vertices->GetGPUVirtualAddress(),sizeof(v),20};blank.ib={blank.indices->GetGPUVirtualAddress(),sizeof(ix),DXGI_FORMAT_R32_UINT};blank.count=6;a.draws.push_back(std::move(blank));}
 for(UINT i=0;i<textureCount;++i){wchar_t name[32];swprintf_s(name,L"texture_%02u.png",i);a.texture(loadBindingsImage((std::filesystem::path(path).parent_path()/name).c_str(),true),i);a.submit();a.uploads.clear();a.begin();}a.texture({1,1,{255,255,255,255}},textureCount);
 D3D12_DESCRIPTOR_RANGE ranges[2]{{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,0,0,0}};D3D12_ROOT_PARAMETER params[3]{};params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;params[0].DescriptorTable={1,&ranges[0]};params[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;params[1].Constants={0,0,32};params[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;params[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;params[2].Descriptor.ShaderRegister=1;params[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;a.drawRoot=root(dev,params,3,D3D12_SHADER_VISIBILITY_PIXEL);
 a.ambientBuffer=buffer(dev,512,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
 auto vs=shader(graphicsShader,"vs","vs_5_0"),ps=shader(graphicsShader,"ps","ps_5_0");D3D12_INPUT_ELEMENT_DESC input[]{{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},{"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,12,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};D3D12_GRAPHICS_PIPELINE_STATE_DESC gp{};gp.pRootSignature=a.drawRoot.Get();gp.VS={vs->GetBufferPointer(),vs->GetBufferSize()};gp.PS={ps->GetBufferPointer(),ps->GetBufferSize()};gp.InputLayout={input,2};gp.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;gp.SampleMask=UINT_MAX;gp.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;gp.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;gp.RasterizerState.DepthClipEnable=TRUE;gp.DepthStencilState.DepthEnable=TRUE;gp.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;gp.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS;gp.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;gp.NumRenderTargets=1;gp.RTVFormats[0]=format;gp.DSVFormat=DXGI_FORMAT_D32_FLOAT;gp.SampleDesc.Count=a.samples;gp.RasterizerState.MultisampleEnable=a.samples>1;require(dev->CreateGraphicsPipelineState(&gp,IID_PPV_ARGS(&a.drawPso)),"room PSO");
 gp.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;
 auto& blend=gp.BlendState.RenderTarget[0];blend.BlendEnable=TRUE;blend.SrcBlend=D3D12_BLEND_ONE;blend.DestBlend=D3D12_BLEND_INV_SRC_ALPHA;blend.BlendOp=D3D12_BLEND_OP_ADD;blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlendAlpha=D3D12_BLEND_INV_SRC_ALPHA;blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
 require(dev->CreateGraphicsPipelineState(&gp,IID_PPV_ARGS(&a.flamePso)),"flame PSO");
 params[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;params[1]={};params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;params[1].DescriptorTable={1,&ranges[1]};params[2]={};params[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;params[2].Constants={0,0,6};a.lumRoot=root(dev,params,3,D3D12_SHADER_VISIBILITY_ALL);auto cs=shader(luminanceShader,"cs","cs_5_0");D3D12_COMPUTE_PIPELINE_STATE_DESC cp{};cp.pRootSignature=a.lumRoot.Get();cp.CS={cs->GetBufferPointer(),cs->GetBufferSize()};require(dev->CreateComputePipelineState(&cp,IID_PPV_ARGS(&a.lumPso)),"luminance PSO");
 a.lumOutput=buffer(dev,388,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);a.lumReadback=buffer(dev,388,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};uav.ViewDimension=D3D12_UAV_DIMENSION_BUFFER;uav.Buffer.NumElements=97;uav.Buffer.StructureByteStride=4;auto uh=a.lumHeap->GetCPUDescriptorHandleForHeapStart();uh.ptr+=a.srvStep;dev->CreateUnorderedAccessView(a.lumOutput.Get(),nullptr,&uav,uh);
 D3D12_RESOURCE_DESC depth{};depth.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;depth.Width=a.width;depth.Height=a.height;depth.DepthOrArraySize=depth.MipLevels=1;depth.SampleDesc.Count=a.samples;depth.Format=DXGI_FORMAT_D32_FLOAT;depth.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_CLEAR_VALUE clear{};clear.Format=depth.Format;clear.DepthStencil.Depth=1;require(dev->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&depth,D3D12_RESOURCE_STATE_DEPTH_WRITE,&clear,IID_PPV_ARGS(&a.depth)),"depth");dev->CreateDepthStencilView(a.depth.Get(),nullptr,a.dsvs->GetCPUDescriptorHandleForHeapStart());
 if(a.samples>1){D3D12_RESOURCE_DESC color=depth;color.Format=format;color.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;D3D12_CLEAR_VALUE cv{};cv.Format=format;cv.Color[3]=1;
  require(dev->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&color,D3D12_RESOURCE_STATE_RENDER_TARGET,&cv,IID_PPV_ARGS(&a.msaaColor)),"MSAA color");
  D3D12_RENDER_TARGET_VIEW_DESC rt{};rt.Format=format;rt.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2DMS;auto handle=a.rtvs->GetCPUDescriptorHandleForHeapStart();handle.ptr+=size_t(2)*a.rtvStep;dev->CreateRenderTargetView(a.msaaColor.Get(),&rt,handle);}

 a.submit();a.uploads.clear();
 std::stable_sort(a.draws.begin(),a.draws.end(),[](const auto& l,const auto& r){return (l.channel==3)<(r.channel==3);});
 char animation[8]{};a.animate=!GetEnvironmentVariableA("THIEF_ROOM_ANIMATION",animation,8)||animation[0]!='0';
 a.triangleCount=triangles;a.textureCount=textureCount;
 logf("3D Room background preparation: %llu ms; bounded per-texture uploads, XR calls deferred",GetTickCount64()-started);
}
void CinemaRoom::attachXr(PFN_xrGetInstanceProcAddr get,XrInstance instance,XrSession session,XrSpace space){
 auto& a=*p;const auto format=a.format;
#define LOAD(field,name) xrRequire(get(instance,#name,reinterpret_cast<PFN_xrVoidFunction*>(&a.field)),#name)
 LOAD(create,xrCreateSwapchain);LOAD(enumerate,xrEnumerateSwapchainImages);LOAD(acquire,xrAcquireSwapchainImage);LOAD(wait,xrWaitSwapchainImage);LOAD(release,xrReleaseSwapchainImage);LOAD(destroy,xrDestroySwapchain);
#undef LOAD
 const auto started=GetTickCount64();
 for(unsigned eye=0;eye<2;++eye){XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};sc.usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT|XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;sc.format=format;sc.width=a.width;sc.height=a.height;sc.sampleCount=sc.faceCount=sc.arraySize=sc.mipCount=1;xrRequire(a.create(session,&sc,&a.swap[eye]),"room swapchain");uint32_t n{};xrRequire(a.enumerate(a.swap[eye],0,&n,nullptr),"room image count");if(!n||n>16)throw std::runtime_error("3D Room swapchain count");a.images[eye].assign(n,{XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR});xrRequire(a.enumerate(a.swap[eye],n,&n,reinterpret_cast<XrSwapchainImageBaseHeader*>(a.images[eye].data())),"room images");}
 a.projection.space=space;a.projection.viewCount=2;a.projection.views=a.views.data();logf("3D Room ready: triangles=%u draws=%u mipmapped textures=%u eye=%ux%u MSAA=%u anisotropy=8; XR attach=%llu ms; screen excluded, luminance shared across eyes",a.triangleCount,unsigned(a.draws.size()),a.textureCount,a.width,a.height,a.samples,GetTickCount64()-started);
}
void CinemaRoom::recordMonoSample(ID3D12GraphicsCommandList* cmd,const RoomSample& s){p->recordSample(cmd,s);p->externalPending=true;}
void CinemaRoom::monoSampleCompleted(){p->externalPending=false;p->readSample();}
const XrCompositionLayerBaseHeader* CinemaRoom::render(const XrView* eyeViews,const XrPosef& screen,const RoomSample* source,double dt,bool blankScreen,const uint32_t* introPixels){
 auto& a=*p;if(blankScreen){a.brightness.sample(0);float dark[96]{};a.ambilight.sample(dark);}a.current=a.brightness.advance(dt);a.ambilight.advance(dt);
 void* ambientData{};D3D12_RANGE noRead{};require(a.ambientBuffer->Map(0,&noRead,&ambientData),"ambient constants");memcpy(ambientData,a.ambilight.colors().data(),sizeof(RoomEdgeColor)*24);a.ambientBuffer->Unmap(0,nullptr);
 if(a.animate&&std::isfinite(dt)&&dt>0)a.animationTime+=std::min(dt,.1);a.begin();if(introPixels)a.uploadIntro(introPixels);if(source&&source->texture){a.heldSource=source->texture;a.recordSample(a.list.Get(),*source);}
 uint32_t index[2]{};for(unsigned eye=0;eye<2;++eye){XrSwapchainImageAcquireInfo ac{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};xrRequire(a.acquire(a.swap[eye],&ac,&index[eye]),"room acquire");if(index[eye]>=a.images[eye].size())throw std::runtime_error("3D Room image index");XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};wi.timeout=XR_INFINITE_DURATION;xrRequire(a.wait(a.swap[eye],&wi),"room wait");}
 auto rotation=XMMatrixRotationQuaternion(XMVectorSet(screen.orientation.x,screen.orientation.y,screen.orientation.z,screen.orientation.w));auto offset=XMVector3TransformNormal(XMVectorSet(0,-CinemaRoom::screenLift,CinemaRoom::screenDistance,0),rotation);auto origin=XMVectorAdd(offset,XMVectorSet(screen.position.x,screen.position.y,screen.position.z,0));XMFLOAT3 translation;XMStoreFloat3(&translation,origin);auto model=rotation*XMMatrixTranslation(translation.x,translation.y,translation.z);
 const auto& left=eyeViews[0].pose.position;const auto& right=eyeViews[1].pose.position;XMFLOAT3 localHead;
 XMStoreFloat3(&localHead,XMVector3TransformCoord(XMVectorSet((left.x+right.x)*.5f,(left.y+right.y)*.5f,(left.z+right.z)*.5f,1),XMMatrixInverse(nullptr,model)));
 for(unsigned eye=0;eye<2;++eye){const auto& v=eyeViews[eye];auto pose=XMMatrixRotationQuaternion(XMVectorSet(v.pose.orientation.x,v.pose.orientation.y,v.pose.orientation.z,v.pose.orientation.w))*XMMatrixTranslation(v.pose.position.x,v.pose.position.y,v.pose.position.z);auto view=XMMatrixInverse(nullptr,pose);const float nearZ=.05f;auto proj=XMMatrixPerspectiveOffCenterRH(std::tan(v.fov.angleLeft)*nearZ,std::tan(v.fov.angleRight)*nearZ,std::tan(v.fov.angleDown)*nearZ,std::tan(v.fov.angleUp)*nearZ,nearZ,150);
  struct Constants{XMFLOAT4X4 mvp;float tint[4];float response[4];XMFLOAT4 flameOrigin,flameRight;} c{};XMStoreFloat4x4(&c.mvp,model*view*proj);
  auto rtv=a.rtvs->GetCPUDescriptorHandleForHeapStart();rtv.ptr+=size_t(eye)*a.rtvStep;D3D12_RENDER_TARGET_VIEW_DESC rd{};rd.Format=a.format;rd.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;a.device->CreateRenderTargetView(a.images[eye][index[eye]].texture,&rd,rtv);if(a.samples>1){rtv=a.rtvs->GetCPUDescriptorHandleForHeapStart();rtv.ptr+=size_t(2)*a.rtvStep;}auto dsv=a.dsvs->GetCPUDescriptorHandleForHeapStart();float black[]{0,0,0,1};a.list->ClearRenderTargetView(rtv,black,0,nullptr);a.list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);a.list->OMSetRenderTargets(1,&rtv,FALSE,&dsv);D3D12_VIEWPORT vp{0,0,float(a.width),float(a.height),0,1};D3D12_RECT rect{0,0,LONG(a.width),LONG(a.height)};a.list->RSSetViewports(1,&vp);a.list->RSSetScissorRects(1,&rect);ID3D12DescriptorHeap* heaps[]{a.textures.Get()};a.list->SetDescriptorHeaps(1,heaps);a.list->SetGraphicsRootSignature(a.drawRoot.Get());a.list->SetGraphicsRootConstantBufferView(2,a.ambientBuffer->GetGPUVirtualAddress());a.list->SetPipelineState(a.drawPso.Get());a.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  for(const auto& draw:a.draws){if(draw.standby&&!blankScreen&&!introPixels)continue;c.response[3]=draw.standby&&introPixels?1.f:0.f;memcpy(c.tint,draw.color,16);c.response[0]=draw.channel==1?a.current.sky:draw.channel>=2?a.current.fire:a.current.room;c.response[1]=float(std::fmod(a.animationTime,62.83185307179586));c.response[2]=float(draw.channel);c.flameOrigin=draw.flameOrigin;
   if(draw.channel==3){const float dx=localHead.x-draw.flameOrigin.x,dz=localHead.z-draw.flameOrigin.z;const float length=std::max(.001f,std::hypot(dx,dz));c.flameRight={dz/length,0,-dx/length,draw.flameHalfHeight};}
   a.list->SetPipelineState(draw.channel==3?a.flamePso.Get():a.drawPso.Get());
   auto srv=a.textures->GetGPUDescriptorHandleForHeapStart();srv.ptr+=size_t(draw.standby&&introPixels?a.textureCount+1:draw.texture)*a.srvStep;a.list->SetGraphicsRootDescriptorTable(0,srv);a.list->SetGraphicsRoot32BitConstants(1,32,&c,0);a.list->IASetVertexBuffers(0,1,&draw.vb);a.list->IASetIndexBuffer(&draw.ib);a.list->DrawIndexedInstanced(draw.count,1,0,0,0);}
  if(a.samples>1){auto* destination=a.images[eye][index[eye]].texture;
   D3D12_RESOURCE_BARRIER barriers[]{transition(a.msaaColor.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_RESOLVE_SOURCE),transition(destination,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_RESOLVE_DEST)};
   a.list->ResourceBarrier(2,barriers);a.list->ResolveSubresource(destination,0,a.msaaColor.Get(),0,a.format);
   for(auto& b:barriers)std::swap(b.Transition.StateBefore,b.Transition.StateAfter);a.list->ResourceBarrier(2,barriers);}
  auto& out=a.views[eye];out={XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};out.pose=v.pose;out.fov=v.fov;out.subImage.swapchain=a.swap[eye];out.subImage.imageRect.extent={int32_t(a.width),int32_t(a.height)};
 }
 a.submit();if(source&&source->texture)a.readSample();for(unsigned eye=0;eye<2;++eye){XrSwapchainImageReleaseInfo r{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};xrRequire(a.release(a.swap[eye],&r),"room release");}
 return reinterpret_cast<const XrCompositionLayerBaseHeader*>(&a.projection);
}
std::future<CinemaRoomLoadResult> loadCinemaRoomAsync(ID3D12Device* dev,ID3D12CommandQueue* queue,DXGI_FORMAT format,const XrViewConfigurationView* rec,const wchar_t* path){
 std::array<XrViewConfigurationView,2> views{rec[0],rec[1]};std::wstring file(path);ComPtr<ID3D12Device> device=dev;ComPtr<ID3D12CommandQueue> q=queue;
 return std::async(std::launch::async,[device,q,format,views,file]{InternalGraphicsScope graphicsScope;CinemaRoomLoadResult result;result.room=std::make_unique<CinemaRoom>();
  try{result.room->prepare(device.Get(),q.Get(),format,views.data(),file.c_str());}catch(const std::exception& e){result.error=e.what();}return result;});
}

}
