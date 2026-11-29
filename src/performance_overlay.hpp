#pragma once
// Adapted from Circle src/motor/presenter_performance.cpp. Copyright (c) 2026
// KHARVOX CIRCLE contributors, EternalVR contributors, Cactus. MIT license:
// ../licenses/CIRCLE-MIT.txt. Same GDI panel, asynchronous D3D12 upload and
// view-space quad; no Motor, Vulkan interop or frame-generation dependency.
#include "overlay_measurement.hpp"
#include "stereo_timing.hpp"
#include "alpha_settings.hpp"
#include "native_color_capture.hpp"
#include "frame_generation.hpp"
#include <cstdint>
#include <vector>

template<class Api> class PerformanceOverlay {
 static constexpr UINT width=1024,height=480,pitch=width*4;
 Api& xr;XrSession session;XrSpace view;ID3D12Device* device;ID3D12CommandQueue* queue;
 XrSwapchain swap{};DXGI_FORMAT format{DXGI_FORMAT_UNKNOWN};
 std::vector<XrSwapchainImageD3D12KHR> images;
 ComPtr<ID3D12Resource> upload;ComPtr<ID3D12CommandAllocator> allocator;
 ComPtr<ID3D12GraphicsCommandList> list;ComPtr<ID3D12Fence> fence;
 uint64_t fenceValue{};uint32_t index{};double nextUpdate{};
 bool pending{},acquired{},ready{},failed{},on{thief::alphaFlag("THIEF_PERFORMANCE_OVERLAY",true)},keyDown{};
 UINT contentWidth{width},contentHeight{height},pendingWidth{width},pendingHeight{height};
 thief::OverlayMeasurement measurement;
 double reportedWindow{-1};unsigned reportedWindows{};
 bool cinema{};double targetHz{};uint64_t locatedAt{};UINT sourceWidth{},sourceHeight{},xrWidth{},xrHeight{};
 bool dlss{};UINT inputWidth{},inputHeight{};
 std::vector<std::uint8_t> pixels(){
  std::vector<std::uint8_t> pixels;
  HDC dc=CreateCompatibleDC(nullptr);if(!dc)return pixels;
  BITMAPINFO bmi{};bmi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);bmi.bmiHeader.biWidth=width;bmi.bmiHeader.biHeight=-LONG(height);
  bmi.bmiHeader.biPlanes=1;bmi.bmiHeader.biBitCount=32;bmi.bmiHeader.biCompression=BI_RGB;
  void* bits{};auto bitmap=CreateDIBSection(dc,&bmi,DIB_RGB_COLORS,&bits,nullptr,0);
  if(!bitmap){DeleteDC(dc);return pixels;}
  auto oldBitmap=SelectObject(dc,bitmap);
  auto font=CreateFontW(-25,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,ANSI_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,FIXED_PITCH,L"Consolas");
  auto oldFont=font?SelectObject(dc,font):nullptr;
  RECT area{0,0,width,height};auto brush=CreateSolidBrush(RGB(12,19,25));FillRect(dc,&area,brush);DeleteObject(brush);SetBkMode(dc,TRANSPARENT);
  char lines[13][128]{};auto render=thief::renderPerformance();
  const bool stereo=measurement.presentation!=0;
  const auto& rates=measurement.stats.rates;
  sprintf_s(lines[0],"KHARVOX THIEF | %s | F4 hide",stereo?"STEREO":cinema?"CINEMA":"WAITING");
  if(stereo&&rates.valid){
   if(reportedWindows<3&&reportedWindow!=measurement.stats.start){
    reportedWindow=measurement.stats.start;++reportedWindows;
    logf("performance overlay text window=%.3f presentation=%u fresh=%.1f submissions=%.1f repeats=%.1f%%",reportedWindow,measurement.presentation,rates.fresh,rates.submissions,rates.repeats);
   }
   sprintf_s(lines[1],"Fresh stereo pairs      %6.1f FPS",rates.fresh);
   sprintf_s(lines[2],"XR submissions / target %6.1f / %.0f Hz",rates.submissions,targetHz);
   sprintf_s(lines[3],"Repeated submissions    %6.1f %%",rates.repeats);
   const auto now=GetTickCount64();
   if(locatedAt&&now>=locatedAt)sprintf_s(lines[4],"Produced pairs %5.1f/s | Pose age %.1f ms",rates.produced,double(now-locatedAt));
   else sprintf_s(lines[4],"Produced pairs %5.1f/s | Pose age --",rates.produced);
  }else{sprintf_s(lines[1],stereo?"Measuring (1 second window)...":"Stereo pair rate: -- (no gameplay projection)");sprintf_s(lines[2],"Headset target          %6.0f Hz",targetHz);}
  if(stereo&&GetTickCount64()-render.updated<2000){
   sprintf_s(lines[5],"Pair interval / render  %6.2f / %.2f ms",render.interval,render.wrapper);
   sprintf_s(lines[6],"CPU record / retire     %6.2f / %.2f ms",render.record,render.retire);
   sprintf_s(lines[7],"Submit / GPU fence wait %6.2f / %.2f ms",render.submission,render.gpuWait);
  }
  if(stereo&&sourceWidth){sprintf_s(lines[8],"Native %ux%u -> XR %ux%u / eye",sourceWidth,sourceHeight,xrWidth,xrHeight);sprintf_s(lines[12],"TAA %s | FG off | XR density %.0f %%",nativePerEyeTaaEnabled()?"on":"off",100*thief::alphaNumber("THIEF_RENDER_SCALE",1,.5f,1.5f));}
  if(stereo&&dlss)sprintf_s(lines[12],"DLSS input %ux%u | FG off | XR %.0f %%",inputWidth,inputHeight,100*thief::alphaNumber("THIEF_RENDER_SCALE",1,.5f,1.5f));
  if(stereo&&GetTickCount64()-render.gpuUpdated<5000)sprintf_s(lines[11],"GPU batch timestamps    %6.2f ms / pair",render.gpuBatches);
  sprintf_s(lines[9],"CPU times include waits; GPU spans include dependencies.");
  sprintf_s(lines[10],"Fresh pairs exclude repeats and runtime reprojection.");
  if(thief::frameGenerationRequested()){
   auto fg=thief::frameGenerationStatus();
   sprintf_s(lines[10],"FG %s | real %.1f + generated %.1f FPS",fg.state,fg.realHz,fg.generatedHz);
   if(stereo&&fg.gpuMs>0)sprintf_s(lines[9],"FrameGen GPU (both eyes) %.2f ms | No filler images",fg.gpuMs);
   if(stereo&&dlss)sprintf_s(lines[12],"DLSS input %ux%u | FG requested 2x | XR %.0f %%",inputWidth,inputHeight,100*thief::alphaNumber("THIEF_RENDER_SCALE",1,.5f,1.5f));
  }
  if(thief::frameGenerationStatus().external){
   sprintf_s(lines[10],"OFXR external FG | THIEF FG off; see OFXR output FPS");
   if(stereo&&dlss)sprintf_s(lines[12],"DLSS input %ux%u | external FG | XR %.0f %%",inputWidth,inputHeight,100*thief::alphaNumber("THIEF_RENDER_SCALE",1,.5f,1.5f));
  }
  pendingWidth=36;int row{};
  for(unsigned i=0;i<13;++i){int count=int(strlen(lines[i]));if(!count)continue;SIZE extent{};
   if(GetTextExtentPoint32A(dc,lines[i],count,&extent))pendingWidth=std::max(pendingWidth,std::min(width,UINT(extent.cx+36)));
   SetTextColor(dc,i==0?RGB(105,220,194):i>=9?RGB(150,169,180):RGB(222,235,238));
   RECT line{18,12+row*33,LONG(width)-18,12+(row+1)*33};DrawTextA(dc,lines[i],count,&line,DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);++row;
  }
  pendingHeight=std::min(height,UINT(24+row*33));GdiFlush();pixels.resize(width*height*4);
  auto bgra=static_cast<const std::uint8_t*>(bits);bool isBgra=format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
  for(size_t i=0;i<pixels.size();i+=4){pixels[i]=bgra[i+(isBgra?0:2)];pixels[i+1]=bgra[i+1];pixels[i+2]=bgra[i+(isBgra?2:0)];pixels[i+3]=255;}
  if(font){SelectObject(dc,oldFont);DeleteObject(font);}SelectObject(dc,oldBitmap);DeleteObject(bitmap);DeleteDC(dc);return pixels;
 }
 bool fail(const char* why){failed=true;logf("performance overlay disabled: %s",why);return false;}
 bool initialize(){
  if(format==DXGI_FORMAT_UNKNOWN)return fail("no supported sRGB panel format");
  XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};sc.usageFlags=XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT|XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
  sc.format=format;sc.sampleCount=1;sc.width=width;sc.height=height;sc.faceCount=sc.arraySize=sc.mipCount=1;
  if(XR_FAILED(xr.xrCreateSwapchain(session,&sc,&swap)))return fail("swapchain");
  uint32_t count{};if(XR_FAILED(xr.xrEnumerateSwapchainImages(swap,0,&count,nullptr))||!count)return fail("image count");
  images.assign(count,{XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR});
  if(XR_FAILED(xr.xrEnumerateSwapchainImages(swap,count,&count,reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data()))))return fail("images");
  D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
  D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=pitch*height;desc.Height=1;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload)))||
     FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)))||
     FAILED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)))||
     FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))))return fail("upload resources");
  excludeDrawList(list.Get());if(FAILED(list->Close()))return fail("initial close");
  logf("performance overlay initialized: Circle panel, both eyes, 1s rates, 500ms async upload; F4 toggle");return true;
 }
public:
 PerformanceOverlay(Api& a,XrSession s,XrSpace v,ID3D12Device* d,ID3D12CommandQueue* q,const std::vector<int64_t>& formats):xr(a),session(s),view(v),device(d),queue(q){
  for(auto f:{DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB})if(std::find(formats.begin(),formats.end(),int64_t(f))!=formats.end()){format=f;break;}
 }
 void resetMeasurements(){measurement={};locatedAt=0;sourceWidth=0;dlss=false;cinema=false;reportedWindow=-1;reportedWindows=0;}
 void sample(unsigned presentation,bool showCinema,const thief::StereoPair* submitted,XrDuration period,UINT outputWidth,UINT outputHeight){
  if(presentation!=measurement.presentation){locatedAt=0;sourceWidth=0;dlss=false;}
  cinema=showCinema;targetHz=period>0?1e9/period:0;
  measurement.sample(GetTickCount64()*.001,presentation,thief::stereoPairsProduced(),submitted?submitted->serial:0,submitted&&submitted->generated);
  if(!presentation||!submitted)return;
  const auto& eye=submitted->eyes[0];
  const auto desc=eye.color->GetDesc();sourceWidth=UINT(desc.Width);sourceHeight=desc.Height;
  xrWidth=outputWidth;xrHeight=outputHeight;locatedAt=eye.rig.locatedAt;dlss=eye.dlss;
  if(dlss){inputWidth=eye.inputWidth;inputHeight=eye.inputHeight;}
 }
 bool fill(XrCompositionLayerQuad& quad,bool shouldRender){
  bool key=(GetAsyncKeyState(VK_F4)&0x8000)!=0;if(key&&!keyDown){on=!on;logf("performance overlay visible=%d",on);}keyDown=key;
  if(failed)return false;
  if(pending){auto done=fence->GetCompletedValue();if(done==UINT64_MAX)return fail("device removed");
   if(done>=fenceValue){XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};if(XR_FAILED(xr.xrReleaseSwapchainImage(swap,&ri)))return fail("release");
    pending=acquired=false;ready=true;contentWidth=pendingWidth;contentHeight=pendingHeight;
    static bool first=true;if(first){first=false;logf("performance overlay first texture GPU complete and released");}
   }
  }
  if(!on||!shouldRender)return false;
  if(!swap&&!initialize())return false;
  const double now=GetTickCount64()*.001;
  if(!pending&&now>=nextUpdate){
   if(!acquired){XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};if(XR_FAILED(xr.xrAcquireSwapchainImage(swap,&ai,&index)))return fail("acquire");acquired=true;}
   XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};wi.timeout=0;auto waited=xr.xrWaitSwapchainImage(swap,&wi);
   if(XR_FAILED(waited))return fail("wait");
   if(waited==XR_SUCCESS){
    if(index>=images.size())return fail("image index");auto image=pixels();if(image.empty())return fail("text rasterization");
    void* mapped{};if(FAILED(upload->Map(0,nullptr,&mapped)))return fail("map");memcpy(mapped,image.data(),image.size());upload->Unmap(0,nullptr);
    if(FAILED(allocator->Reset())||FAILED(list->Reset(allocator.Get(),nullptr)))return fail("reset");
    auto b=barrier(images[index].texture,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST);list->ResourceBarrier(1,&b);
    D3D12_TEXTURE_COPY_LOCATION dst{images[index].texture,D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX},src{upload.Get(),D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
    src.PlacedFootprint.Footprint={format,width,height,1,pitch};list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
    std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);if(FAILED(list->Close()))return fail("close");
    ID3D12CommandList* lists[]{list.Get()};pending=true;queue->ExecuteCommandLists(1,lists);
    if(FAILED(queue->Signal(fence.Get(),++fenceValue)))return fail("signal");nextUpdate=now+.5;
   }
  }
  if(!ready)return false;
  quad={XR_TYPE_COMPOSITION_LAYER_QUAD};quad.space=view;quad.eyeVisibility=XR_EYE_VISIBILITY_BOTH;quad.subImage.swapchain=swap;
  quad.subImage.imageRect.extent={int32_t(contentWidth),int32_t(contentHeight)};
  constexpr float metresPerPixel=.62f/width;quad.size={metresPerPixel*contentWidth,metresPerPixel*contentHeight};
  quad.pose={{0,0,0,1},{-.67f+quad.size.width*.5f,-.30f+metresPerPixel*height*.5f-quad.size.height*.5f,-1.2f}};return true;
 }
 bool destroy(){
  if(pending){auto completed=fence->GetCompletedValue();
   if(completed<fenceValue){HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);if(event){const bool registered=SUCCEEDED(fence->SetEventOnCompletion(fenceValue,event));if(registered)WaitForSingleObject(event,2000);completed=fence->GetCompletedValue();if(!registered||completed>=fenceValue)CloseHandle(event);}}
   if(completed<fenceValue||completed==UINT64_MAX){upload.Detach();allocator.Detach();list.Detach();fence.Detach();logf("performance overlay retaining in-flight GPU resources");return false;}
  }
  if(swap)xr.xrDestroySwapchain(swap);swap={};return true;
 }
};
