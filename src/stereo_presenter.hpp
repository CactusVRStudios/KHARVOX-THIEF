#pragma once
#include "shared_image.hpp"
#include "stereo_bridge.hpp"
#include "eye_resolution.hpp"
#include "alpha_settings.hpp"
#include "stereo_timing.hpp"
#include "laser_projection.hpp"
#include "ammo_projection.hpp"
#include "game_hud.hpp"
#include "cinema_canvas.hpp"
#include "cinema_room.hpp"
#include "present_readback.hpp"
#include "combat_control.hpp"
#include "world_effect_capture.hpp"

// D3D12/XR adapter for complete Circle-paired frames. No synthetic stereo source.
template<class Api> class StereoPresenter {
 Api& xr;
 XrSession session;XrSpace space;ID3D12Device* device;ID3D12CommandQueue* queue;
 DXGI_FORMAT targetFormat;
 bool featherCinema{};
 XrSwapchain swaps[2]{};
 bool readableShotTarget[2]{};
 std::vector<XrSwapchainImageD3D12KHR> images[2];
 UINT widths[2]{},heights[2]{};
 // Allocation stays at runtime eye size. Cinema uses a widescreen subImage
 // inside it, so route changes never destroy images still used by the runtime.
 UINT allocatedWidths[2]{},allocatedHeights[2]{};unsigned allocations[2]{};
 XrViewConfigurationView recommendations[2]{};
 const float outputScale=thief::alphaNumber("THIEF_RENDER_SCALE",1,.5f,1.5f);
 // Real DLSS HDR and generated SDR frames alternate every display interval.
 // Keep each conversion variant: replacing one slot on each format change
 // otherwise recompiles VS/PS and recreates the PSO twice per stereo output.
 std::array<std::array<ColorTransfer,8>,2> transfers;
 std::array<ColorTransfer,2> cinemaHudTransfers;
 std::shared_ptr<const thief::GameHudImage> heldCinemaHud;
 std::array<PresentReadback,3> menuReadback;
 std::array<PresentReadback,2> shotReadback;
 std::array<PresentReadback,2> npcLaserReadback;
 std::array<PresentReadback,2> npcTracerReadback;
 std::array<PresentReadback,2> waterImpactReadback,blastReadback;
 uint64_t waterImpactRequestAt{},blastRequestAt{};
 uint64_t npcLaserRequestAt{},npcTracerRequestAt{};
 uint64_t shotRequestAt{};
 LaserProjection laser;bool laserReady{};AmmoProjection rifle;bool rifleReady{};
 std::array<std::array<bool,8>,2> transferReady{};
 ComPtr<ID3D12CommandAllocator> allocator;
 ComPtr<ID3D12GraphicsCommandList> list;
 ComPtr<ID3D12Fence> fence;
 HANDLE event{};uint64_t fenceValue{},accepted{};
 std::shared_ptr<const thief::StereoPair> held;
 bool safe{true};
 std::array<XrCompositionLayerProjectionView,2> projectionViews{};
 struct TransferTiming {int64_t since{};unsigned samples{};std::array<double,7> sum{};} transferTiming;
 XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
 std::array<XrCompositionLayerQuad,2> cinemaQuads{};
 void ensureSwapchain(unsigned eye,UINT width,UINT height){
  if(swaps[eye]&&allocatedWidths[eye]>=width&&allocatedHeights[eye]>=height)return;
  width=std::max(width,allocatedWidths[eye]);height=std::max(height,allocatedHeights[eye]);
  const auto started=thief::performanceTick();
  XrSwapchain replacement{};
  XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};sc.usageFlags=(thief::alphaSettings().cinemaRoom?XR_SWAPCHAIN_USAGE_SAMPLED_BIT:0)|XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT|XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;sc.format=targetFormat;sc.sampleCount=1;sc.width=width;sc.height=height;sc.faceCount=1;sc.arraySize=1;sc.mipCount=1;
  const bool requestReadback=thief::lostLegacy()&&thief::alphaFlag("THIEF_SHOT_PAIR_CAPTURE",false);
  if(requestReadback)sc.usageFlags|=XR_SWAPCHAIN_USAGE_TRANSFER_SRC_BIT;
  auto created=xr.xrCreateSwapchain(session,&sc,&replacement);
  const bool readable=requestReadback&&XR_SUCCEEDED(created);
  if(requestReadback&&XR_FAILED(created)){
   sc.usageFlags&=~XR_SWAPCHAIN_USAGE_TRANSFER_SRC_BIT;
   created=xr.xrCreateSwapchain(session,&sc,&replacement);
  }
  xrcheck(created,"create retained stereo eye");readableShotTarget[eye]=readable;
  std::vector<XrSwapchainImageD3D12KHR> replacementImages;
  try{uint32_t count{};
   xrcheck(xr.xrEnumerateSwapchainImages(replacement,0,&count,nullptr),"stereo image count");replacementImages.assign(count,{XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR});
   xrcheck(xr.xrEnumerateSwapchainImages(replacement,count,&count,reinterpret_cast<XrSwapchainImageBaseHeader*>(replacementImages.data())),"stereo images");
   if(swaps[eye])xrcheck(xr.xrDestroySwapchain(swaps[eye]),"destroy grown stereo eye");
  }catch(...){xr.xrDestroySwapchain(replacement);throw;}
  swaps[eye]=replacement;images[eye]=std::move(replacementImages);allocatedWidths[eye]=width;allocatedHeights[eye]=height;
  logf("XR retained eye allocation eye=%u size=%ux%u count=%u setupMs=%.3f; cinema/gameplay share allocation",eye,width,height,++allocations[eye],thief::performanceMs(thief::performanceTick()-started));
 }
public:
 StereoPresenter(Api& a,XrSession s,XrSpace sp,ID3D12Device* d,ID3D12CommandQueue* q,DXGI_FORMAT format,const XrViewConfigurationView* recommendations)
 :xr(a),session(s),space(sp),device(d),queue(q),targetFormat(format){for(unsigned i=0;i<2;++i)this->recommendations[i]=recommendations[i];
  menuReadback[0].requestSuffix=L".menu-pair-request";
  shotReadback[0].requestSuffix=L".shot-pair-request";
  shotReadback[0].outputSuffix=L".shot-left-";shotReadback[1].outputSuffix=L".shot-right-";
  npcLaserReadback[0].requestSuffix=L".npc-laser-pair-request";
  npcLaserReadback[0].outputSuffix=L".npc-laser-left-";npcLaserReadback[1].outputSuffix=L".npc-laser-right-";
  npcTracerReadback[0].requestSuffix=L".npc-tracer-pair-request";
  npcTracerReadback[0].outputSuffix=L".npc-tracer-left-";npcTracerReadback[1].outputSuffix=L".npc-tracer-right-";
  waterImpactReadback[0].requestSuffix=L".water-impact-pair-request";
  waterImpactReadback[0].outputSuffix=L".water-impact-left-";waterImpactReadback[1].outputSuffix=L".water-impact-right-";
  blastReadback[0].requestSuffix=L".blast-pair-request";
  blastReadback[0].outputSuffix=L".blast-left-";blastReadback[1].outputSuffix=L".blast-right-";
  menuReadback[0].outputSuffix=L".menu-left-";menuReadback[1].outputSuffix=L".menu-right-";menuReadback[2].outputSuffix=L".menu-ui-";
  // Preallocate before the session frame loop, not at the first cinematic cut.
  try{for(unsigned i=0;i<2;++i){const auto& r=this->recommendations[i];
   const auto w=UINT(std::lround(r.recommendedImageRectWidth*outputScale));
   const auto h=UINT(std::lround(r.recommendedImageRectHeight*outputScale));
   if(w<64||h<64||w>r.maxImageRectWidth||h>r.maxImageRectHeight||w>16384||h>16384)throw std::runtime_error("invalid runtime eye allocation");
   ensureSwapchain(i,w,h);
  }}catch(...){destroy();throw;}
  try{laser.initialize(device,targetFormat);laserReady=true;}catch(const std::exception& e){logf("laser projection disabled: %s",e.what());}
  try{rifle.initialize(device,targetFormat);rifleReady=true;}catch(const std::exception& e){logf("rifle visuals disabled: %s",e.what());}
  // UI is composited after FrameGen, into each eye's final cinema image. A
  // separate coplanar UI quad can disappear with head rotation on Meta Link.
  // Warm these small pipelines before the frame loop, not at a cinematic cut.
  try{for(auto& hud:cinemaHudTransfers)hud.initialize(device,targetFormat,false,false,false,false,true,true);}
  catch(...){destroy();throw;}
 }
 bool gpuSafe()const{return safe;}
 std::shared_ptr<const thief::StereoPair> retainedPair()const{return safe&&held&&held->serial==accepted?held:nullptr;}
 UINT outputWidth()const{return widths[0];}
 UINT outputHeight()const{return heights[0];}
 bool cinemaHudReady()const{return held&&held->eyes[0].rig.cinema&&bool(heldCinemaHud);}
 UINT cinemaHudInputWidth()const{return heldCinemaHud?heldCinemaHud->width:0;}
 UINT cinemaHudInputHeight()const{return heldCinemaHud?heldCinemaHud->height:0;}
 XrRect2Di cinemaHudInputRect()const{
  const auto r=thief::cinemaCanvasRect(cinemaHudInputWidth(),cinemaHudInputHeight());
  return {{int32_t(r.x),int32_t(r.y)},{int32_t(r.width),int32_t(r.height)}};
 }
 const XrCompositionLayerBaseHeader* layer()const{return reinterpret_cast<const XrCompositionLayerBaseHeader*>(&projection);}
 unsigned cinemaLayers(const XrPosef& screen,float screenWidth,const XrCompositionLayerBaseHeader** layers){
  if(!held||!held->eyes[0].rig.cinema)return 0;
  for(unsigned i=0;i<2;++i){auto& q=cinemaQuads[i];q={XR_TYPE_COMPOSITION_LAYER_QUAD};
   if(featherCinema)q.layerFlags=XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
   q.space=space;q.pose=screen;q.size={screenWidth,screenWidth/held->eyes[0].rig.cinemaAspect};
   q.eyeVisibility=i?XR_EYE_VISIBILITY_RIGHT:XR_EYE_VISIBILITY_LEFT;
   q.subImage=projectionViews[i].subImage;
   layers[i]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&q);
  }
  return 2;
 }
 bool present(const std::shared_ptr<const thief::StereoPair>& pair,const std::shared_ptr<const thief::GameHudImage>& cinemaHud={},thief::CinemaRoom* room=nullptr,bool pimax=false){
  if(!pair)return false;
  if(pair->serial!=accepted){
   std::array<double,7> elapsed{};auto stamp=thief::performanceTick();
   auto mark=[&](unsigned stage){auto now=thief::performanceTick();elapsed[stage]+=thief::performanceMs(now-stamp);stamp=now;};
   thief::EyeOutputPlan output[2]{};bool convert[2]{};unsigned modes[2]{};
   // Reject unsupported sources before acquiring any XR image.
   for(unsigned i=0;i<2;++i){
    if(!pair->eyes[i].linearHdr&&!pair->eyes[i].tonemappedLinear&&pair->eyes[i].colorSpace!=DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)return false;
    auto desc=pair->eyes[i].color->GetDesc();
    bool hdrFormat=desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT||desc.Format==DXGI_FORMAT_R11G11B10_FLOAT;
    // Native graded SDR is stored in R11G11B10_FLOAT. Encoding is metadata,
    // not implied by the resource format; decode it just like native cinema.
    if((pair->eyes[i].linearHdr||pair->eyes[i].tonemappedLinear)&&!hdrFormat)return false;
    if(!hdrFormat&&desc.Format!=targetFormat&&desc.Format!=DXGI_FORMAT_R10G10B10A2_UNORM&&desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM&&desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM)return false;
    ComPtr<ID3D12Device> owner;check(pair->eyes[i].color->GetDevice(IID_PPV_ARGS(&owner)),"stereo source device");if(owner.Get()!=device)return false;
    if(desc.Width>UINT_MAX)return false;
    const auto& raster=pair->eyes[i].renderedFov;const auto& visible=pair->eyes[i].rig.views[i].fov;
    auto recommendation=recommendations[i];
    if(pair->eyes[i].rig.cinema){
     // Crop the centered native reserve to the authored film band, exactly
     // once. Do not stretch a portrait eye image onto the widescreen quad.
     recommendation.recommendedImageRectHeight=UINT(std::lround(recommendation.recommendedImageRectWidth/pair->eyes[i].rig.cinemaAspect));
    }
    output[i]=thief::planEyeOutput(recommendation,raster,visible,outputScale);
    if(!output[i].width)return false; // Never stretch a raster that lacks the requested rays.
    const auto& crop=output[i];
    convert[i]=(pimax&&pair->eyes[i].rig.cinema)||desc.Format!=targetFormat||desc.Width!=crop.width||desc.Height!=crop.height||crop.scaleX!=1||crop.scaleY!=1||crop.offsetX!=0||crop.offsetY!=0;
    ensureSwapchain(i,crop.width,crop.height);
    if(widths[i]!=crop.width||heights[i]!=crop.height){
     widths[i]=crop.width;heights[i]=crop.height;
     double effectiveW=desc.Width*double(crop.scaleX),effectiveH=desc.Height*double(crop.scaleY);
     logf("XR visible pixel audit eye=%u source=%ux%u visible=%.1fx%.1f recommended=%ux%u density=%.4fx%.4f beforeTemporal=%d; measured source/FOV, not allocation alone",i,UINT(desc.Width),desc.Height,effectiveW,effectiveH,recommendations[i].recommendedImageRectWidth,recommendations[i].recommendedImageRectHeight,effectiveW/recommendations[i].recommendedImageRectWidth,effectiveH/recommendations[i].recommendedImageRectHeight,pair->eyes[i].beforeTemporal);
     logf("XR cropped output eye=%u native=%ux%u output=%ux%u recommended=%ux%u scale=%.3f uvScale=%.6f,%.6f uvOffset=%.6f,%.6f; runtime FOV, centered reserve excluded from XR image",i,UINT(desc.Width),desc.Height,widths[i],heights[i],recommendations[i].recommendedImageRectWidth,recommendations[i].recommendedImageRectHeight,outputScale,crop.scaleX,crop.scaleY,crop.offsetX,crop.offsetY);
     logf("XR eye region eye=%u cinema=%d extent=%ux%u allocation=%ux%u allocations=%u; subImage only",i,pair->eyes[i].rig.cinema,widths[i],heights[i],allocatedWidths[i],allocatedHeights[i],allocations[i]);
    }
    const bool rawSdr=!hdrFormat&&desc.Format==targetFormat;
    const unsigned mode=unsigned(pair->eyes[i].linearHdr)|(unsigned(pair->eyes[i].tonemappedLinear)<<1)|(unsigned(rawSdr)<<2);
    modes[i]=mode;
    if(convert[i]&&!transferReady[i][mode]){transfers[i][mode].initialize(device,targetFormat,pair->eyes[i].linearHdr,pair->eyes[i].tonemappedLinear,false,rawSdr);transferReady[i][mode]=true;logf("XR transfer pipeline cached eye=%u mode=%u; retained across real/generated format changes",i,mode);}
   }
   if(!fence){
    check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"stereo fence");
    check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"stereo allocator");
    check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)),"stereo command list");excludeDrawList(list.Get());check(list->Close(),"initial stereo close");
    event=CreateEventW(nullptr,FALSE,FALSE,nullptr);if(!event)throw std::runtime_error("stereo completion event");
   }
   uint32_t indices[2]{};
   mark(0);
   for(unsigned i=0;i<2;++i){XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};xrcheck(xr.xrAcquireSwapchainImage(swaps[i],&ai,&indices[i]),"acquire stereo eye");mark(1);XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};wi.timeout=XR_INFINITE_DURATION;xrcheck(xr.xrWaitSwapchainImage(swaps[i],&wi),"wait stereo eye");mark(2);}
   held=pair;heldCinemaHud.reset();
   if(pair->eyes[0].rig.cinema&&cinemaHud&&cinemaHud->cinema&&
      cinemaHud->mainMenu==(pair->eyes[0].rig.presentation==3)&&
      GetTickCount64()-cinemaHud->capturedAt<500&&cinemaHud->color&&
      cinemaHud->width&&cinemaHud->height)heldCinemaHud=cinemaHud;
   check(allocator->Reset(),"stereo allocator reset");check(list->Reset(allocator.Get(),nullptr),"stereo list reset");
   featherCinema=pimax&&pair->eyes[0].rig.cinema;
   unsigned laserDraws[2]{};
   bool contactSubmitted[2]{};
   for(unsigned i=0;i<2;++i){auto source=pair->eyes[i].color.Get();auto target=images[i][indices[i]].texture;
    if(convert[i]){const auto& crop=output[i];auto b=barrier(source,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);thief::imageBarrier(list.Get(),b);transfers[i][modes[i]].record(device,list.Get(),source,target,targetFormat,widths[i],heights[i],crop.scaleX,crop.scaleY,crop.offsetX,crop.offsetY,featherCinema);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);thief::imageBarrier(list.Get(),b);}
    else{D3D12_RESOURCE_BARRIER bs[]{barrier(source,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE),barrier(target,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST)};thief::imageBarrier(list.Get(),bs[0]);list->ResourceBarrier(1,bs+1);D3D12_TEXTURE_COPY_LOCATION dst{target,D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX},src{source,D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);for(auto& b:bs)std::swap(b.Transition.StateBefore,b.Transition.StateAfter);thief::imageBarrier(list.Get(),bs[0]);list->ResourceBarrier(1,bs+1);}
    if(laserReady&&thief::weaponLaserPresentation(pair->eyes[i].rig.cinema,thief::cinemaGame()))laserDraws[i]=laser.record(device,list.Get(),target,targetFormat,widths[i],heights[i],pair->eyes[i],i,&contactSubmitted[i]);
    if(rifleReady){rifle.record(device,list.Get(),target,targetFormat,widths[i],heights[i],pair->eyes[i],i);rifle.record(device,list.Get(),target,targetFormat,widths[i],heights[i],pair->eyes[i],i,true,pair.get());}
    if(heldCinemaHud){
     const auto crop=thief::cinemaCanvasRect(heldCinemaHud->width,heldCinemaHud->height);
     auto* hud=heldCinemaHud->color.Get();
     auto b=barrier(hud,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);list->ResourceBarrier(1,&b);
     cinemaHudTransfers[i].record(device,list.Get(),hud,target,targetFormat,widths[i],heights[i],
      float(crop.width)/heldCinemaHud->width,float(crop.height)/heldCinemaHud->height,
      float(crop.x)/heldCinemaHud->width,float(crop.y)/heldCinemaHud->height,featherCinema);
     std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);
    }
    if(room&&i==0&&pair->eyes[0].rig.cinema)room->recordMonoSample(list.Get(),{target,false,true,{{0,0},{int(widths[i]),int(heights[i])}},D3D12_RESOURCE_STATE_RENDER_TARGET,targetFormat});
   }
   // Capture the actual eye inputs and shared text from one real menu pair.
   // The runtime's swapchain images do not need transfer-source permission.
   const bool measureMenu=heldCinemaHud&&heldCinemaHud->mainMenu&&!pair->generated&&menuReadback[0].takeRequest();
   bool measureShot=false;
   bool measureNpc=false,measureTracer=false,measureWater=false,measureBlast=false;
   if(thief::lostLegacy()&&!pair->eyes[0].rig.cinema&&!pair->generated){
    const auto now=GetTickCount64();
    if(readableShotTarget[0]&&readableShotTarget[1]){
     auto captureNpc=[&](auto& readback,uint64_t& requested,bool tracer){
      if(!requested&&readback[0].takeRequest())requested=now;
      if(!requested)return false;
      const auto& left=pair->eyes[0].npcLasers;const auto& right=pair->eyes[1].npcLasers;
      for(unsigned n=0;n<left.count&&n<right.count;++n){
      const auto& beam=left.beams[n];
      const auto emitted=beam.sampledAt,located=pair->eyes[0].rig.locatedAt;
      if(beam.tracer==tracer&&right.beams[n].tracer==tracer&&right.beams[n].sampledAt==emitted&&emitted>=requested&&located>=requested&&now>=emitted&&now-emitted<100&&
         (located>emitted?located-emitted:emitted-located)<100){
       for(unsigned i=0;i<2;++i){
        readback[i].prefix=readback[0].prefix;
        readback[i].recordRequested(device,list.Get(),images[i][indices[i]].texture,fenceValue+1,D3D12_RESOURCE_STATE_RENDER_TARGET);
        const auto& eye=pair->eyes[i];
        if(eye.frameGeneration){
         const auto& xrPose=eye.rig.views[i].pose;
         const auto view=circlevr::inverse(circlevr::Pose{{xrPose.orientation.x,xrPose.orientation.y,xrPose.orientation.z,xrPose.orientation.w},{xrPose.position.x,xrPose.position.y,xrPose.position.z}});
         const auto& fov=eye.rig.views[i].fov;
         const float l=std::tan(fov.angleLeft),r=std::tan(fov.angleRight),u=std::tan(fov.angleUp),d=std::tan(fov.angleDown);
         const auto project=[&](circlevr::Vec3 point){
          auto v=circlevr::transformPoint(view,point);v.z=-v.z;
          if(std::abs(v.z)<1.e-5f)return circlevr::Vec3{0,0,v.z};
          return circlevr::Vec3{(v.x/v.z-l)/(r-l)*widths[i],(u-v.y/v.z)/(u-d)*heights[i],v.z};
         };
         const auto& local=eye.npcLasers.beams[n];const auto a=project(local.from),b=project(local.to);
         logf("TLL NPC %s pixel guide frame=%llu eye=%u fromPx=(%.2f %.2f z=%.3f) toPx=(%.2f %.2f z=%.3f)",tracer?"tracer":"laser",eye.renderFrame,i,a.x,a.y,a.z,b.x,b.y,b.z);
        }
       }
       requested=0;
       logf("TLL native NPC %s stereo capture frame=%llu emitterAgeMs=%llu",tracer?"tracer":"laser",pair->eyes[0].renderFrame,now-emitted);
       return true;
      }
      }
      return false;
     };
     measureNpc=captureNpc(npcLaserReadback,npcLaserRequestAt,false);
     measureTracer=captureNpc(npcTracerReadback,npcTracerRequestAt,true);
     auto captureEffect=[&](auto& readback,uint64_t& requested,const thief::WorldEffectFrames& frames,bool water){
      if(!requested&&readback[0].takeRequest())requested=now;
      const auto& left=pair->eyes[0];const auto& right=pair->eyes[1];
      if(!requested||left.rig.locatedAt<requested||left.renderFrame!=right.renderFrame||!frames.paired(left.renderFrame))return false;
      if(water){
       const auto shot=thief::lastLegacyShotTick();
       if(shot<requested||left.rig.locatedAt<shot||left.rig.locatedAt-shot>350)return false;
      }
      for(unsigned i=0;i<2;++i){
       readback[i].prefix=readback[0].prefix;
       readback[i].recordRequested(device,list.Get(),images[i][indices[i]].texture,fenceValue+1,D3D12_RESOURCE_STATE_RENDER_TARGET);
      }
      logf("TLL native %s stereo capture frame=%llu",water?"water impact":"blast",left.renderFrame);
      requested=0;return true;
     };
     measureWater=captureEffect(waterImpactReadback,waterImpactRequestAt,thief::waterImpactDrawFrames,true);
     measureBlast=captureEffect(blastReadback,blastRequestAt,thief::blastDrawFrames,false);
    }
    if(!shotRequestAt&&shotReadback[0].takeRequest())shotRequestAt=now;
    const auto& leftShot=pair->eyes[0].shotVisual;
    const auto& rightShot=pair->eyes[1].shotVisual;
    const bool mountedPair=leftShot.mounted&&rightShot.mounted&&leftShot.serial==rightShot.serial&&thief::sameLaserSource(leftShot,rightShot);
    const auto fired=mountedPair?leftShot.sampledAt:thief::lastLegacyShotTick();
    // Gate on the real pair's pose time as well; an older queued image can
    // arrive at the presenter just after the simulation accepted a shot.
    const bool bothFlash=pair->eyes[0].shotVisual.flashAttached&&pair->eyes[1].shotVisual.flashAttached;
    if(shotRequestAt&&fired>=shotRequestAt&&pair->eyes[0].rig.locatedAt>=fired&&now-fired<125&&
       (!readableShotTarget[0]||!readableShotTarget[1]||((mountedPair||bothFlash)&&pair->eyes[0].rig.locatedAt-fired<45))){
     measureShot=true;shotRequestAt=0;
     for(unsigned i=0;i<2;++i){
      shotReadback[i].prefix=shotReadback[0].prefix;
      const bool composed=readableShotTarget[0]&&readableShotTarget[1];
      shotReadback[i].recordRequested(device,list.Get(),composed?images[i][indices[i]].texture:pair->eyes[i].color.Get(),fenceValue+1,
       composed?D3D12_RESOURCE_STATE_RENDER_TARGET:D3D12_RESOURCE_STATE_COMMON);
     }
     logf("TLL real shot stereo capture frame=%llu shotAgeMs=%llu composed=%d fx=%d/%d",pair->eyes[0].renderFrame,now-fired,
      readableShotTarget[0]&&readableShotTarget[1],pair->eyes[0].shotVisual.valid,pair->eyes[1].shotVisual.valid);
    }
   }
   if(measureMenu){
    ID3D12Resource* inputs[]{pair->eyes[0].color.Get(),pair->eyes[1].color.Get(),heldCinemaHud->color.Get()};
    for(unsigned i=0;i<menuReadback.size();++i){
     menuReadback[i].prefix=menuReadback[0].prefix;
     menuReadback[i].recordRequested(device,list.Get(),inputs[i],fenceValue+1,D3D12_RESOURCE_STATE_COMMON);
    }
    logf("menu stereo sample pair=%llu nativeFrame=%llu hud=%llu",pair->serial,pair->eyes[0].renderFrame,heldCinemaHud->serial);
   }
   static uint64_t laserReport{};
   if((laserDraws[0]||laserDraws[1])&&GetTickCount64()-laserReport>5000){laserReport=GetTickCount64();logf("laser projection baked pair=%llu frame=%llu generated=%d drawL=%u drawR=%u; same image/pose/reprojection as weapon",pair->serial,pair->eyes[0].renderFrame,pair->generated,laserDraws[0],laserDraws[1]);}
   check(list->Close(),"stereo close");mark(3);ID3D12CommandList* lists[]{list.Get()};safe=false;queue->ExecuteCommandLists(1,lists);check(queue->Signal(fence.Get(),++fenceValue),"stereo signal");mark(4);check(fence->SetEventOnCompletion(fenceValue,event),"stereo completion");if(WaitForSingleObject(event,2000)!=WAIT_OBJECT_0)throw std::runtime_error("stereo GPU timeout");safe=true;mark(5);
   if(room&&pair->eyes[0].rig.cinema)room->monoSampleCompleted();
   for(auto swap:swaps){XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};xrcheck(xr.xrReleaseSwapchainImage(swap,&ri),"release stereo eye");}
   if(thief::lostLegacy()&&!pair->generated){
    const bool dot=contactSubmitted[0]&&contactSubmitted[1]&&pair->eyes[0].weaponRecenter==pair->eyes[1].weaponRecenter;
    thief::presentWeaponLaser(dot?pair->eyes[0].worldLaser:thief::LaserSightRay{},dot?pair->eyes[1].worldLaser:thief::LaserSightRay{},pair->eyes[0].weaponRecenter);
   }
   if(measureMenu)for(auto& sample:menuReadback)sample.poll(fence.Get());
   if(measureShot)for(auto& sample:shotReadback)sample.poll(fence.Get());
   if(measureNpc)for(auto& sample:npcLaserReadback)sample.poll(fence.Get());
   if(measureTracer)for(auto& sample:npcTracerReadback)sample.poll(fence.Get());
   if(measureWater)for(auto& sample:waterImpactReadback)sample.poll(fence.Get());
   if(measureBlast)for(auto& sample:blastReadback)sample.poll(fence.Get());
   static uint64_t hudReport{};
   if(heldCinemaHud&&GetTickCount64()-hudReport>5000){hudReport=GetTickCount64();logf("cinema UI composited pair=%llu hud=%llu menu=%d generated=%d eyes=2; native alpha after FrameGen, no coplanar UI layer",pair->serial,heldCinemaHud->serial,heldCinemaHud->mainMenu,pair->generated);}
   mark(6);
   if(!transferTiming.since)transferTiming.since=stamp;
   ++transferTiming.samples;for(unsigned i=0;i<elapsed.size();++i)transferTiming.sum[i]+=elapsed[i];
   if(thief::performanceMs(stamp-transferTiming.since)>=5000){
    auto& t=transferTiming;logf("XR transfer timing samples=%u setup=%.3f acquire=%.3f xrImageWait=%.3f record=%.3f submit=%.3f gpuFenceWait=%.3f release=%.3f ms; CPU wall, GPU wait includes preceding queue work",t.samples,t.sum[0]/t.samples,t.sum[1]/t.samples,t.sum[2]/t.samples,t.sum[3]/t.samples,t.sum[4]/t.samples,t.sum[5]/t.samples,t.sum[6]/t.samples);t={};t.since=stamp;
   }
   accepted=pair->serial;
  }
  for(unsigned i=0;i<2;++i){auto& view=projectionViews[i];view={XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};view.pose=pair->eyes[i].rig.views[i].pose;view.fov=pair->eyes[i].rig.views[i].fov;view.subImage.swapchain=swaps[i];view.subImage.imageRect.extent={static_cast<int32_t>(widths[i]),static_cast<int32_t>(heights[i])};}
  projection.space=space;projection.viewCount=2;projection.views=projectionViews.data();return true;
 }
 void destroy(){
  if(safe){for(auto swap:swaps)if(swap)xr.xrDestroySwapchain(swap);}
  else{rifle.retainInFlight();laser.retainInFlight();allocator.Detach();list.Detach();fence.Detach();for(auto& eye:transfers)for(auto& t:eye)t.retainInFlight();for(auto& hud:cinemaHudTransfers)hud.retainInFlight();new std::shared_ptr<const thief::GameHudImage>(std::move(heldCinemaHud));auto* retained=new std::shared_ptr<const thief::StereoPair>(std::move(held));(void)retained;}
  if(event)CloseHandle(event);
 }
};
