#pragma once
#include "shared_image.hpp"
#include "frame_generation.hpp"
#include "manual_reload.hpp"
#include "alpha_settings.hpp"
#include <d3dcompiler.h>
#include <stdexcept>
#include <cstring>
#include "rifle_round_mesh.hpp"

// Rifle cartridge and screen-space scope. Both eyes use latched poses and
// immutable scene depth. No separate XR layer, fresh pose, GPU wait or fence.
class AmmoProjection {
 template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
 Ptr<ID3D12RootSignature> root;Ptr<ID3D12PipelineState> pipeline;
 Ptr<ID3D12DescriptorHeap> targets,depths;UINT rtvStep{},srvStep{};
 // Separate upload/descriptor slots for the cartridge and scope in each eye. The
 // caller retires the submission before reusing this renderer.
 Ptr<ID3D12Resource> geometry;
 static constexpr UINT constantBytes=768;
 static circlevr::Mat4 projection(const XrFovf& f){
  const float l=std::tan(f.angleLeft),r=std::tan(f.angleRight),b=std::tan(f.angleDown),t=std::tan(f.angleUp);
  circlevr::Mat4 p{};if(!(r>l&&t>b))return p;
  p.set(0,0,2/(r-l));p.set(0,2,(r+l)/(r-l));p.set(1,1,2/(t-b));p.set(1,2,(t+b)/(t-b));p.set(2,2,-1);p.set(2,3,-.02f);p.set(3,2,-1);return p;
 }
 static void require(HRESULT hr,const char* what){if(FAILED(hr))throw std::runtime_error(what);}
public:
 void initialize(ID3D12Device* device,DXGI_FORMAT format){
  constexpr char shader[]=R"(
cbuffer Geometry:register(b0){
 column_major float4x4 screen;column_major float4x4 depthProjection;
 float4 shape;float4 depthInfo;float4 jitter;
 column_major float4x4 sourceColor[2];column_major float4x4 sourceDepth[2];column_major float4x4 sourceInverse[2];
 float4 sourceInfo[2];float4 sourceJitter[2];
 float4 occluderMin;float4 occluderMax;
}
Texture2D<float> sceneDepth:register(t0);
Texture2D<float4> scopeImage0:register(t1);Texture2D<float4> scopeImage1:register(t2);
Texture2D<float> scopeDepth0:register(t3);Texture2D<float> scopeDepth1:register(t4);
struct V{float4 p:SV_Position;float4 depth:TEXCOORD0;float shade:TEXCOORD1;float2 lens:TEXCOORD2;};
)" THIEF_RIFLE_MESH R"(
V vs(uint id:SV_VertexID){V o;float3 p;
 if(shape.w>0.5){float2 xy=float2(id&1,id>>1)*2-1;p=float3(xy*shape.y*shape.x,0);o.shade=1;o.lens=xy;}
 else {float3 v=roundMesh[id];p=v.yxz*shape.x;o.shade=v.y>.013?.55:1;o.lens=0;}
 o.p=mul(screen,float4(p,1));o.depth=mul(depthProjection,float4(p,1));return o;}
bool scopeSample(uint eye,float2 lens,out float3 color){
 color=0;if(sourceJitter[eye].z<.5)return false;
 float4 ray=float4(lens*.065,1,0);
 float4 c=mul(sourceColor[eye],ray),d=mul(sourceDepth[eye],ray);
 if(c.w<=0||d.w<=0)return false;
 float2 uv=float2(c.x/c.w*.5+.5,.5-c.y/c.w*.5);
 float2 ndc=d.xy/d.w,duv=float2(ndc.x*.5+.5,.5-ndc.y*.5)+sourceJitter[eye].xy/sourceInfo[eye].xy;
 if(any(uv<=0)||any(uv>=1)||any(duv<=0)||any(duv>=1))return false;
 int2 pixel=int2(duv*sourceInfo[eye].xy);
 // Reject the full captured rifle bounds, not just a fixed distance from
 // the head. Dilate the rejection by one depth pixel to cover AA edges.
 [unroll]for(int y=-1;y<=1;++y)[unroll]for(int x=-1;x<=1;++x){
  int2 q=clamp(pixel+int2(x,y),int2(0,0),int2(sourceInfo[eye].xy)-1);
  float z=eye==0?scopeDepth0.Load(int3(q,0)):scopeDepth1.Load(int3(q,0));
  if(sourceInfo[eye].z>.5?z>sourceJitter[eye].w:z<sourceJitter[eye].w)return false;
  float2 sampleUV=(float2(q)+.5-sourceJitter[eye].xy)/sourceInfo[eye].xy;
  float4 hit=mul(sourceInverse[eye],float4(sampleUV*float2(2,-2)+float2(-1,1),z,1));
  if(abs(hit.w)>.000001){float3 p=hit.xyz/hit.w;
   if(all(p>=occluderMin.xyz*shape.x)&&all(p<=occluderMax.xyz*shape.x))return false;
  }
 }
 uint w,h;if(eye==0)scopeImage0.GetDimensions(w,h);else scopeImage1.GetDimensions(w,h);
 color=eye==0?scopeImage0.Load(int3(uv*float2(w,h),0)).rgb:scopeImage1.Load(int3(uv*float2(w,h),0)).rgb;
 if(sourceInfo[eye].w>1.5){color=max(0,color);color=color/(1+color);}
 else if(sourceInfo[eye].w<.5){color=saturate(color);color=lerp(pow((color+.055)/1.055,2.4),color/12.92,step(color,.04045));}
 return true;
}
float4 ps(V v):SV_Target{
 if(v.depth.w<=0)discard;
 float3 ndc=v.depth.xyz/v.depth.w;float2 uv=float2(ndc.x*.5+.5,.5-ndc.y*.5);
 if(any(uv<0)||any(uv>=1))discard;
 uv+=jitter.xy/depthInfo.xy;uv=clamp(uv,0,1-1/depthInfo.xy);
 float z=sceneDepth.Load(int3(uv*depthInfo.xy,0));
 // Compare the same hardware depth convention as the game's immutable copy.
 if(depthInfo.z>.5 ? ndc.z<z-.00002 : ndc.z>z+.00002)discard;
 if(shape.w>.5){
 float r=length(v.lens);if(r>1)discard;
 if(r>.93)return float4(.015,.015,.018,1);
 // Both sources are the ORIGINAL immutable eye pair, never a target already
 // containing the reticle, cartridge or laser. Prefer one common eye so the
 // optical image does not jump between eyes; use the other for disocclusion.
 float3 leftColor,rightColor;bool leftValid=scopeSample(0,v.lens,leftColor);
 bool rightValid=false;rightColor=0;if(!leftValid)rightValid=scopeSample(1,v.lens,rightColor);
 if(!leftValid&&!rightValid)return float4(0,0,0,1);
 float3 c=leftValid?leftColor:rightColor;
 if(min(abs(v.lens.x),abs(v.lens.y))<.012)c*=.08;
 return float4(c,1);
 }
 return float4(float3(.65,.43,.15)*v.shade,1);
})";
  Ptr<ID3DBlob> vs,ps,blob,errors;
  auto compile=[&](const char* entry,const char* model,Ptr<ID3DBlob>& out){auto hr=D3DCompile(shader,strlen(shader),"THIEF manual reload",nullptr,nullptr,entry,model,D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&out,&errors);if(FAILED(hr)&&errors)logf("manual reload shader: %s",(char*)errors->GetBufferPointer());require(hr,"manual reload shader");};
  compile("vs","vs_5_0",vs);compile("ps","ps_5_0",ps);
  D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,5,0,0,0};
  D3D12_ROOT_PARAMETER parameters[2]{};parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;parameters[0].Descriptor={0,0};
  parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;parameters[1].DescriptorTable={1,&range};parameters[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
  D3D12_ROOT_SIGNATURE_DESC desc{};desc.NumParameters=2;desc.pParameters=parameters;
  require(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&errors),"manual reload root serialize");
  require(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root)),"manual reload root");
  D3D12_GRAPHICS_PIPELINE_STATE_DESC gp{};gp.pRootSignature=root.Get();gp.VS={vs->GetBufferPointer(),vs->GetBufferSize()};gp.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
  gp.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;gp.SampleMask=UINT_MAX;
  gp.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;gp.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;gp.RasterizerState.DepthClipEnable=TRUE;
  gp.DepthStencilState.DepthEnable=FALSE;gp.DepthStencilState.StencilEnable=FALSE;gp.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;gp.NumRenderTargets=1;gp.RTVFormats[0]=format;gp.SampleDesc.Count=1;
  require(device->CreateGraphicsPipelineState(&gp,IID_PPV_ARGS(&pipeline)),"manual reload pipeline");
  D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=2;
  require(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&targets)),"manual reload RTV heap");rtvStep=device->GetDescriptorHandleIncrementSize(hd.Type);
  hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;hd.NumDescriptors=20;
  require(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&depths)),"manual reload depth heap");srvStep=device->GetDescriptorHandleIncrementSize(hd.Type);
  D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_UPLOAD;
  D3D12_RESOURCE_DESC cb{};cb.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;cb.Width=4*constantBytes;cb.Height=1;cb.DepthOrArraySize=cb.MipLevels=1;cb.SampleDesc.Count=1;cb.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  require(device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&cb,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&geometry)),"manual reload geometry buffer");
 }
 unsigned record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* target,DXGI_FORMAT format,UINT width,UINT height,const thief::StereoEye& eye,unsigned index,bool scope=false,const thief::StereoPair* pair=nullptr){
  if(index>1||!pipeline||!(scope?eye.ammo.scopeValid:eye.ammo.valid)||!eye.frameGeneration||!eye.frameGeneration->depth)return 0;
  if(scope&&(!pair||pair->generated||pair->eyes[0].renderFrame!=eye.renderFrame||pair->eyes[1].renderFrame!=eye.renderFrame))return 0;
  const auto* optics=scope?thief::scopeProfile(eye.ammo.scopeType,eye.ammo.legacyScope):nullptr;
  if(scope&&!optics)return 0;
  const auto now=GetTickCount64(),tick=scope?eye.ammo.scopeTick:eye.ammo.tick;if(now<tick||now-tick>200||eye.rig.cinema)return 0;
  using namespace circlevr;const auto& e=eye.rig.views[index];const auto& d=eye.depthPose;const auto& guides=*eye.frameGeneration;
  auto pose=[](const XrPosef& p){return Pose{{p.orientation.x,p.orientation.y,p.orientation.z,p.orientation.w},{p.position.x,p.position.y,p.position.z}};};
  if(scope){
   const auto eyeLocal=transformPoint(inverse(eye.ammo.scopePose),pose(e.pose).position);
   // Only the rear ocular side can display an image. Side-on viewing keeps
   // the original scope housing/glass, without an exposed floating disk.
   if(eyeLocal.z>=-.025f||std::hypot(eyeLocal.x,eyeLocal.y)>-eyeLocal.z*.30f)return 0;
  }
  const auto model=toMatrix(scope?eye.ammo.scopePose:eye.ammo.pose);const auto screen=projection(e.fov)*toViewMatrix(pose(e.pose))*model;
  Mat4 nativeProjection;memcpy(nativeProjection.m.data(),guides.camera.data()+0x250,64);
  auto flip=Mat4::identity();const float scale=thief::alphaSettings().scale;flip.set(0,0,-scale);flip.set(1,1,scale);flip.set(2,2,-scale);
  const auto depthProjection=nativeProjection*flip*toViewMatrix(pose(d))*model;
  for(float v:screen.m)if(!std::isfinite(v))return 0;for(float v:depthProjection.m)if(!std::isfinite(v))return 0;
  D3D12_RENDER_TARGET_VIEW_DESC rd{};rd.Format=format;rd.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;
  auto rtv=targets->GetCPUDescriptorHandleForHeapStart();rtv.ptr+=index*rtvStep;device->CreateRenderTargetView(target,&rd,rtv);
  D3D12_SHADER_RESOURCE_VIEW_DESC sd{};sd.Format=guides.depthView;sd.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;sd.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;sd.Texture2D.MipLevels=1;
  const unsigned slot=index*2+unsigned(scope);
  auto srv=depths->GetCPUDescriptorHandleForHeapStart();srv.ptr+=slot*5*srvStep;device->CreateShaderResourceView(guides.depth.Get(),&sd,srv);
  auto gpu=depths->GetGPUDescriptorHandleForHeapStart();gpu.ptr+=slot*5*srvStep;
  std::array<float,164> constants{};memcpy(constants.data(),screen.m.data(),64);memcpy(constants.data()+16,depthProjection.m.data(),64);
  constants[32]=1/scale;constants[35]=scope?1.f:0.f;
  if(optics){constants[33]=optics->radius;
   constants[156]=optics->occluderMin.x;constants[157]=optics->occluderMin.y;constants[158]=optics->occluderMin.z;
   constants[160]=optics->occluderMax.x;constants[161]=optics->occluderMax.y;constants[162]=optics->occluderMax.z;
  }
  constants[36]=float(guides.width);constants[37]=float(guides.height);constants[38]=(guides.flags&8)?1.f:0.f;constants[40]=guides.jitterX;constants[41]=guides.jitterY;
  std::array<ID3D12Resource*,5> reads{guides.depth.Get()};unsigned readCount=1;
  auto addRead=[&](ID3D12Resource* resource){for(unsigned j=0;j<readCount;++j)if(reads[j]==resource)return;reads[readCount++]=resource;};
  for(unsigned i=0;i<2;++i){
   auto colorHandle=srv; colorHandle.ptr+=(1+i)*srvStep;
   auto depthHandle=srv; depthHandle.ptr+=(3+i)*srvStep;
   auto cv=sd;cv.Format=DXGI_FORMAT_R8G8B8A8_UNORM;auto dv=sd;dv.Format=DXGI_FORMAT_R32_FLOAT;
   const auto* src=scope?&pair->eyes[i]:nullptr;
   bool valid=src&&src->color&&src->frameGeneration&&src->frameGeneration->depth;
   if(valid){
    const auto& g=*src->frameGeneration;
    const auto colorProjection=projection(src->renderedFov)*toViewMatrix(pose(src->rig.views[i].pose))*model;
    Mat4 native;memcpy(native.m.data(),g.camera.data()+0x250,64);
    const auto depth=native*flip*toViewMatrix(pose(src->depthPose))*model;
    const auto inv=inverse(depth);
    valid=inv.has_value()&&inverse(colorProjection).has_value()&&g.width&&g.height;
    if(valid){
     memcpy(constants.data()+44+i*16,colorProjection.m.data(),64);memcpy(constants.data()+76+i*16,depth.m.data(),64);memcpy(constants.data()+108+i*16,inv->m.data(),64);
     cv.Format=src->color->GetDesc().Format;dv.Format=g.depthView;
     constants[140+i*4]=float(g.width);constants[141+i*4]=float(g.height);constants[142+i*4]=(g.flags&8)?1.f:0.f;
     const bool srgb=cv.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB||cv.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
     constants[143+i*4]=src->linearHdr?2.f:(src->tonemappedLinear||srgb)?1.f:0.f;
     constants[148+i*4]=g.jitterX;constants[149+i*4]=g.jitterY;constants[150+i*4]=1;
     const float nearZ=.60f*scale;
     constants[151+i*4]=(native.at(2,2)*nearZ+native.at(2,3))/(native.at(3,2)*nearZ+native.at(3,3));
     addRead(src->color.Get());addRead(g.depth.Get());
    }
   }
   device->CreateShaderResourceView(valid?src->color.Get():nullptr,&cv,colorHandle);
   device->CreateShaderResourceView(valid?src->frameGeneration->depth.Get():nullptr,&dv,depthHandle);
  }
  auto transition=[&](D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after){for(unsigned i=0;i<readCount;++i){D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={reads[i],D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};thief::imageBarrier(list,barrier);}};
  transition(D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  ID3D12DescriptorHeap* heaps[]{depths.Get()};list->SetDescriptorHeaps(1,heaps);list->SetGraphicsRootSignature(root.Get());list->SetPipelineState(pipeline.Get());list->SetGraphicsRootDescriptorTable(1,gpu);
  list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  D3D12_VIEWPORT vp{0,0,float(width),float(height),0,1};D3D12_RECT scissor{0,0,LONG(width),LONG(height)};list->RSSetViewports(1,&vp);list->RSSetScissorRects(1,&scissor);
  void* mapped{};D3D12_RANGE noRead{0,0};require(geometry->Map(0,&noRead,&mapped),"scope constants map");
  memcpy(static_cast<unsigned char*>(mapped)+slot*constantBytes,constants.data(),sizeof(constants));
  D3D12_RANGE written{slot*constantBytes,slot*constantBytes+sizeof(constants)};geometry->Unmap(0,&written);
  list->SetGraphicsRootConstantBufferView(0,geometry->GetGPUVirtualAddress()+slot*constantBytes);
  list->IASetPrimitiveTopology(scope?D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP:D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  list->DrawInstanced(scope?4:rifleRoundVertexCount,1,0,0);
  transition(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON);return 2;
 }
 void retainInFlight(){geometry.Detach();root.Detach();pipeline.Detach();targets.Detach();depths.Detach();}
};

