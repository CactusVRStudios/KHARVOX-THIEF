#pragma once
#include "shared_image.hpp"
// THIEF D3D12 projection adapter. Beam geometry/coverage derived from Circle
// features/menu/panel_pointer.cpp and reticle_image.hpp. Copyright (c) 2026
// KHARVOX CIRCLE contributors. MIT: ../licenses/CIRCLE-MIT.txt.
// Bake the ray into the SAME projection texture as the weapon: no independent
// OpenXR quad reprojection, latest tracking sample, or extra queue/fence wait.
#include "stereo_bridge.hpp"
#include "frame_generation.hpp"
#include "alpha_settings.hpp"
#include "features/menu/panel_pointer.hpp"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

class LaserProjection {
 template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
 Ptr<ID3D12RootSignature> root;
 Ptr<ID3D12PipelineState> pipeline;
 Ptr<ID3D12DescriptorHeap> targets,depths;
 UINT step{},depthStep{};
 static void require(HRESULT hr,const char* text){if(FAILED(hr)){logf("laser projection %s failed=%08lx",text,hr);throw std::runtime_error(text);}}
public:
 void initialize(ID3D12Device* device,DXGI_FORMAT format){
  constexpr char shader[]=R"(
cbuffer Laser : register(b0) {float4 corners[4];float4 depthCorners[4];float4 style;float4 depthInfo;float4 jitter;}
Texture2D<float> sceneDepth:register(t0);
struct V {float4 p:SV_Position;float2 uv:TEXCOORD0;float4 depth:TEXCOORD1;};
V vs(uint id:SV_VertexID){V o;o.p=corners[id];o.depth=depthCorners[id];o.uv=float2(id&1,id>>1);return o;}
float4 ps(V i):SV_Target {
 if(i.depth.w<=0)discard;
 float3 ndc=i.depth.xyz/i.depth.w;
 float2 uv=float2(ndc.x*.5+.5,.5-ndc.y*.5)+jitter.xy/depthInfo.xy;
 if(any(uv<0)||any(uv>=1))discard;
 float scene=sceneDepth.Load(int3(uv*depthInfo.xy,0));
 // A small distance-based tolerance for the contact dot; never a screen-space
 // always-on-top beam. Both forward and reversed native depth are supported.
 float bias=max(0.0000001,depthInfo.w*(style.x<.5?.00025:.002)/(i.depth.w*i.depth.w));
 if(depthInfo.z>.5 ? ndc.z<scene-bias : ndc.z>scene+bias)discard;
 if(style.x>3.5){
  float coverage=saturate(1-abs(i.uv.x*2-1));
  if(style.x>4.5){
   coverage*=saturate(i.uv.y*3);
   return float4(float3(1,.68,.27)*coverage,coverage);
  }
  return float4(float3(1,.035,.012)*coverage,coverage);
 }
 if(style.x>1.5){
  float2 q=2*i.uv-1;
  if(style.x<2.5){
   float angle=atan2(q.y,q.x);
   float edge=.50+.18*cos(5*angle)+.10*cos(3*angle+.7);
   float intensity=saturate(1-length(q)/edge);
   return float4(lerp(float3(1,.31,.035),float3(1,.97,.76),intensity)*intensity,intensity);
  }
  float t=saturate(1-q.x*q.x)*(1-abs(q.y));
  return float4(float3(1,.75,.34)*t,t);
 }
 float a;
 if(style.x<.5){float x=i.uv.x*2-1;a=(.25+.6*i.uv.y)*saturate(1-x*x);}
 else {float r=length((i.uv-.5)*64);float dot=saturate(19.84-r+.5);float ring=saturate(32-r+.5)-dot;a=dot+.7*ring;}
 return float4(float3(1,.094,.047)*a,a);
})";
  Ptr<ID3DBlob> vs,ps,blob,errors;
  auto compile=[&](const char* entry,const char* model,Ptr<ID3DBlob>& out){
   auto hr=D3DCompile(shader,strlen(shader),"THIEF Circle laser projection",nullptr,nullptr,entry,model,D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&out,&errors);
   if(FAILED(hr)&&errors)logf("laser shader: %s",(char*)errors->GetBufferPointer());require(hr,"shader compile");
  };
  compile("vs","vs_5_0",vs);compile("ps","ps_5_0",ps);
  D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};
  D3D12_ROOT_PARAMETER parameters[2]{};parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;parameters[0].Constants={0,0,44};
  parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;parameters[1].DescriptorTable={1,&range};parameters[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
  D3D12_ROOT_SIGNATURE_DESC desc{};desc.NumParameters=2;desc.pParameters=parameters;
  require(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&errors),"root serialize");
  require(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root)),"root create");
  D3D12_GRAPHICS_PIPELINE_STATE_DESC gp{};gp.pRootSignature=root.Get();gp.VS={vs->GetBufferPointer(),vs->GetBufferSize()};gp.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
  auto& blend=gp.BlendState.RenderTarget[0];blend.BlendEnable=TRUE;blend.SrcBlend=D3D12_BLEND_ONE;blend.DestBlend=D3D12_BLEND_INV_SRC_ALPHA;blend.BlendOp=D3D12_BLEND_OP_ADD;
  blend.SrcBlendAlpha=D3D12_BLEND_ZERO;blend.DestBlendAlpha=D3D12_BLEND_ONE;blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
  gp.SampleMask=UINT_MAX;gp.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;gp.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;gp.RasterizerState.DepthClipEnable=TRUE;
  gp.DepthStencilState.DepthEnable=FALSE;gp.DepthStencilState.StencilEnable=FALSE;gp.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;gp.NumRenderTargets=1;gp.RTVFormats[0]=format;gp.SampleDesc.Count=1;
  require(device->CreateGraphicsPipelineState(&gp,IID_PPV_ARGS(&pipeline)),"pipeline");
  // Separate descriptors: neither eye may overwrite the other before Execute.
  D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=2;
  require(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&targets)),"RTV heap");step=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
  hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  require(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&depths)),"depth heap");depthStep=device->GetDescriptorHandleIncrementSize(hd.Type);
  logf("laser projection pipeline ready; matched per-eye scene depth including weapon, shared scene reprojection");
 }
 unsigned record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* target,DXGI_FORMAT format,UINT width,UINT height,const thief::StereoEye& eye,unsigned index,bool* contactSubmitted=nullptr){
  const auto& ray=eye.laser;const auto& shot=eye.shotVisual;const auto now=GetTickCount64();
  const bool laser=ray.valid&&now-ray.sampledAt<150;
  const uint64_t onset=shot.firstPairAt?shot.firstPairAt:shot.sampledAt;
  const uint64_t shotAge=eye.rig.locatedAt>=onset?eye.rig.locatedAt-onset:0;
  const bool firing=shot.valid&&shotAge<80&&now-shot.sampledAt<175;
  const bool npc=!eye.rig.cinema&&eye.npcLasers.count;
  if(!pipeline||(!laser&&!firing&&!npc)||index>1||!eye.frameGeneration||!eye.frameGeneration->depth)return 0;
  const auto& guides=*eye.frameGeneration;if(!guides.width||!guides.height)return 0;
  const auto& h=eye.rig.head;const circlevr::Vec3 centre{h.position.x,h.position.y,h.position.z};
  const auto& e=eye.rig.views[index];const circlevr::Pose pose{{e.pose.orientation.x,e.pose.orientation.y,e.pose.orientation.z,e.pose.orientation.w},{e.pose.position.x,e.pose.position.y,e.pose.position.z}};
  const auto inverse=circlevr::inverse(pose);
  const auto& dp=eye.depthPose;const circlevr::Pose depthPose{{dp.orientation.x,dp.orientation.y,dp.orientation.z,dp.orientation.w},{dp.position.x,dp.position.y,dp.position.z}};
  circlevr::Mat4 nativeProjection;memcpy(nativeProjection.m.data(),guides.camera.data()+0x250,64);
  auto flip=circlevr::Mat4::identity();const float scale=thief::alphaSettings().scale;
  flip.set(0,0,-scale);flip.set(1,1,scale);flip.set(2,2,-scale);
  const auto worldToDepth=nativeProjection*flip*circlevr::toViewMatrix(depthPose);
  for(float v:worldToDepth.m)if(!std::isfinite(v))return 0;
  const float l=std::tan(e.fov.angleLeft),r=std::tan(e.fov.angleRight),d=std::tan(e.fov.angleDown),u=std::tan(e.fov.angleUp);
  if(!(r>l&&u>d))return 0;
  D3D12_RENDER_TARGET_VIEW_DESC rd{};rd.Format=format;rd.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;
  auto handle=targets->GetCPUDescriptorHandleForHeapStart();handle.ptr+=index*step;device->CreateRenderTargetView(target,&rd,handle);
  D3D12_SHADER_RESOURCE_VIEW_DESC sd{};sd.Format=guides.depthView;sd.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;sd.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;sd.Texture2D.MipLevels=1;
  auto srv=depths->GetCPUDescriptorHandleForHeapStart();srv.ptr+=index*depthStep;device->CreateShaderResourceView(guides.depth.Get(),&sd,srv);
  auto gpu=depths->GetGPUDescriptorHandleForHeapStart();gpu.ptr+=index*depthStep;
  D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={guides.depth.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};thief::imageBarrier(list,barrier);
  ID3D12DescriptorHeap* heaps[]{depths.Get()};list->SetDescriptorHeaps(1,heaps);
  list->SetGraphicsRootSignature(root.Get());list->SetPipelineState(pipeline.Get());
  list->SetGraphicsRootDescriptorTable(1,gpu);
  list->OMSetRenderTargets(1,&handle,FALSE,nullptr);list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
  D3D12_VIEWPORT vp{0,0,float(width),float(height),0,1};D3D12_RECT scissor{0,0,LONG(width),LONG(height)};list->RSSetViewports(1,&vp);list->RSSetScissorRects(1,&scissor);
  unsigned draws{};
  auto submit=[&](std::array<float,44>& constants,float mode){
   constants[32]=mode;constants[36]=float(guides.width);constants[37]=float(guides.height);constants[38]=(guides.flags&8)?1.f:0.f;constants[39]=std::abs(nativeProjection.m[14])*scale;
   constants[40]=guides.jitterX;constants[41]=guides.jitterY;
   list->SetGraphicsRoot32BitConstants(0,44,constants.data(),0);list->DrawInstanced(4,1,0,0);++draws;
  };
  auto draw=[&](const circlevr::Pose& quad,float w,float height,float mode){
   std::array<float,44> constants{};
   for(unsigned v=0;v<4;++v){
    const auto world=circlevr::transformPoint(quad,{(v&1?w:-w)*.5f,(v&2?-height:height)*.5f,0});
    const auto point=circlevr::transformPoint(inverse,world);
    const auto depth=worldToDepth*circlevr::Vec4{world.x,world.y,world.z,1};
    const float z=-point.z;
    const float clip[]{2*point.x/(r-l)-(r+l)/(r-l)*z,2*point.y/(u-d)-(u+d)/(u-d)*z,z-.02f,z};
    for(unsigned c=0;c<4;++c){if(!std::isfinite(clip[c]))return;constants[v*4+c]=clip[c];}
    const float values[]{depth.x,depth.y,depth.z,depth.w};
    for(unsigned c=0;c<4;++c){if(!std::isfinite(values[c]))return;constants[16+v*4+c]=values[c];}
   }
   submit(constants,mode);
  };
  auto drawSegment=[&](const thief::NpcLaserSegment& beam){
   circlevr::Vec3 endpoints[]{beam.from,beam.to};
   float z[]{-circlevr::transformPoint(inverse,endpoints[0]).z,-circlevr::transformPoint(inverse,endpoints[1]).z};
   constexpr float nearZ=.04f;
   if(!std::isfinite(z[0])||!std::isfinite(z[1])||(z[0]<nearZ&&z[1]<nearZ))return;
   for(unsigned j=0;j<2;++j)if(z[j]<nearZ){
    const unsigned k=1-j;endpoints[j]=endpoints[j]+(endpoints[k]-endpoints[j])*((nearZ-z[j])/(z[k]-z[j]));z[j]=nearZ;
   }
   // Size the ribbon in eye pixels so a distant enemy aiming towards the
   // viewer remains readable. Each vertex uses the native beam's scene depth.
   float px[2],py[2];circlevr::Vec4 depth[2];
   for(unsigned j=0;j<2;++j){const auto& p=endpoints[j];auto v=circlevr::transformPoint(inverse,p);
    px[j]=(v.x/z[j]-l)/(r-l)*width;py[j]=(v.y/z[j]-d)/(u-d)*height;
    depth[j]=worldToDepth*circlevr::Vec4{p.x,p.y,p.z,1};
   }
   const float dx=px[1]-px[0],dy=py[1]-py[0],pixels=std::hypot(dx,dy);
   if(!std::isfinite(pixels))return;
   const float axisX=pixels>.001f?dx/pixels:1.f,axisY=pixels>.001f?dy/pixels:0.f;
   const float halfWidth=std::max(1.25f,.00085f*width);
   if(pixels<2*halfWidth){const float cap=halfWidth-.5f*pixels;
    px[0]-=cap*axisX;py[0]-=cap*axisY;px[1]+=cap*axisX;py[1]+=cap*axisY;
   }
   std::array<float,44> constants{};
   for(unsigned v=0;v<4;++v){const unsigned j=v/2;const float side=(v&1)?halfWidth:-halfWidth;
    const float x=(px[j]-side*axisY)*2.f/width-1.f,y=(py[j]+side*axisX)*2.f/height-1.f;
    const float clip[]{x*z[j],y*z[j],z[j]-.02f,z[j]};
    memcpy(constants.data()+v*4,clip,sizeof(clip));
    const auto& q=depth[j];const float guide[]{q.x,q.y,q.z,q.w};
    memcpy(constants.data()+16+v*4,guide,sizeof(guide));
   }
   submit(constants,beam.tracer?5.f:4.f);
  };
  if(npc)for(unsigned n=0;n<eye.npcLasers.count;++n)drawSegment(eye.npcLasers.beams[n]);
  if(laser&&!ray.pointOnly)if(auto beam=circlevr::menu::beamQuad(ray.from,ray.to,centre,.003f))draw(beam->pose,beam->width,beam->length,0);
  if(laser&&(ray.hit||ray.pointOnly)){
   const float distance=circlevr::length(ray.to-centre);
   // On the third-person cinema image the contact point replaces the native
   // reticle. Keep it readable at range, without moving it off the world hit.
   const float size=eye.rig.cinema?std::clamp(distance*.008f,.012f,1.6f):std::clamp(distance*.0015f,.006f,.04f);
   const auto before=draws;
   draw({{h.orientation.x,h.orientation.y,h.orientation.z,h.orientation.w},ray.to},size,size,1);
   if(contactSubmitted)*contactSubmitted=draws>before;
  }
  if(firing){
   // During the onset connect the visible barrel to the actual shot path.
   // Once detached, the streak only moves along the original world ray.
   const float onsetWeight=shot.flashAttached?std::max(0.f,1.f-float(shotAge)/25.f):0.f;
   const auto origin=shot.from+(shot.flashAt-shot.from)*onsetWeight;
   const auto delta=shot.to-origin;const float length=circlevr::length(delta);
   if(shotAge<45&&shot.flashAttached){
     const float size=shotAge<25?.18f:.135f;
     draw({{h.orientation.x,h.orientation.y,h.orientation.z,h.orientation.w},shot.flashAt},size,size,2);
   }
   if(length>.03f){
    const auto forward=delta*(1.f/length);
    // A convoy moves almost a metre in 50 ms. Start a mounted streak at
    // its simulation time so a delayed first pair cannot leave it on the deck.
    const auto flightAge=eye.rig.locatedAt>=shot.sampledAt?eye.rig.locatedAt-shot.sampledAt:0;
    const float tip=std::min(length,shot.mounted?.6f+.38f*float(flightAge):
     std::max(0.f,float(shotAge)-25.f)*.38f+.5f+.04f*std::min(float(shotAge),25.f));
    const float tail=shot.mounted?std::max(0.f,.38f*float(flightAge)-1.4f):std::max(0.f,float(shotAge)-25.f)*.38f;
    if(tip>tail){
     const auto a=origin+forward*tail,b=origin+forward*tip;
     if(shot.mounted)drawSegment({a,b,shot.sampledAt,true});
     else if(auto streak=circlevr::menu::beamQuad(a,b,centre,.009f))
      draw(streak->pose,streak->width,streak->length,3);
    }
   }
  }
  std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);thief::imageBarrier(list,barrier);return draws;
 }
 void retainInFlight(){root.Detach();pipeline.Detach();targets.Detach();depths.Detach();}
};
